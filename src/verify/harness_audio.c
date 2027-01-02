// The sound harness: --audiotest, --songdirs, --songload, the mixer and driver fuzzers and replays, --sndassets and
// --sndtiming. Moved out of main.c (docs/ROADMAP.md D8), unchanged. ct only (the slim oracle links no audio).
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "rom_verify.h"
#include "ct_cpu_infra.h"
#include "dma.h"
#include "ct_shadow.h"
#include "harness_drive.h"
#include "harness_sweep_field.h"
#include "harness_sweep_battle.h"
#include "harness_util.h"
#include "harness_fieldcheck.h"
#include "harness_ow.h"
#include "harness_seq.h"
#include "harness_probe.h"
#include "main_args.h"
#include "lz.h"
#include "romview.h"
#include "scene.h"
#include "assets.h"
#include "oam.h"
#include "move.h"
#include "audio.h"
#include "battle.h"   // --sweepaitarget: C1/B8BB's resolvers (CtBattleAiResolveList)
#include "statehandler.h"
#include "harness_audio.h"

// --audiotest: does the port's bank-$C7 driver upload (src/audio/audio.c) reproduce the oracle's? As in
// disasm/notes/audio_boot.md sec. 7, run both uploads and compare only the six per-block ARAM destination
// ranges: the rest of ARAM is the driver's runtime state (stack, sequencer scratch, echo buffer).
// The block tables are read from the ROM ($C7:0010 / $C7:001C), so a port that hardcoded them is caught.
int runAudioTest(const char* romPath, int frames) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < frames; f++) CtOracleRunFrame(s);      // the oracle runs the ROM's own upload

  CtAudio* a = CtAudioInit(rom, len);                        // the port runs ours
  if (!a) { printf("audiotest: FAIL (CtAudioInit returned NULL)\n"); CtOracleDestroy(s); free(rom); return 3; }
  const uint8_t* pa = CtAudioAram(a);
  const uint8_t* oa = s->apu->ram;

  int totalBytes = 0, mism = 0, firstBad = -1, badBlock = -1;
  uint32_t h = 2166136261u;
  printf("audiotest: block  src     dest    size   result\n");
  for (int b = 0; b < 6; b++) {
    long sp = 0x70000 + 0x0010 + b * 2, dp = 0x70000 + 0x001C + b * 2;
    unsigned src = rom[sp] | (rom[sp + 1] << 8), dst = rom[dp] | (rom[dp + 1] << 8);
    long blk = 0x70000 + src;
    unsigned size = rom[blk] | (rom[blk + 1] << 8);
    int bad = 0;
    for (unsigned i = 0; i < size; i++) {
      uint8_t pv = pa[(dst + i) & 0xFFFF], ov = oa[(dst + i) & 0xFFFF];
      h = (h ^ pv) * 16777619u;
      if (pv != ov) { bad++; if (firstBad < 0) { firstBad = (int)((dst + i) & 0xFFFF); badBlock = b; } }
    }
    totalBytes += (int)size; mism += bad;
    printf("audiotest:   %d    $%04X   $%04X   %5u   %s\n", b, src, dst, size,
           bad ? "MISMATCH" : "match");
  }
  printf("audiotest: %d/%d bytes byte-exact over 6 blocks, %d mismatch%s (port fnv32=%08X)\n",
         totalBytes - mism, totalBytes, mism,
         firstBad >= 0 ? "" : "es", h);
  if (firstBad >= 0) printf("audiotest: first divergence in block %d at ARAM $%04X\n", badBlock, firstBad);
  uint8_t pin[4], pout[4];
  CtAudioPorts(a, pin, pout);
  printf("audiotest: port ports in=%02X %02X %02X %02X out=%02X %02X %02X %02X | oracle in=%02X %02X %02X %02X\n",
         pin[0], pin[1], pin[2], pin[3], pout[0], pout[1], pout[2], pout[3],
         s->apu->inPorts[0], s->apu->inPorts[1], s->apu->inPorts[2], s->apu->inPorts[3]);
  printf("audiotest: %s\n", mism == 0 ? "PASS -- the $C7 upload is byte-exact vs the oracle" : "FAIL");
  // The comparison window is bounded: the oracle's upload completes around frame 23, and from about
  // frame 28 its driver mutates its own scratch inside the uploaded region (block 0, from ARAM $109B up).
  // So the check samples at frame 25 unless --frames overrides it.
  CtAudioFree(a);
  CtOracleDestroy(s); free(rom);
  return mism == 0 ? 0 : 1;
}

// --songdirs [--from STATE]: check the port's song directory (src/audio/audio.c), which resolves a song id to
// its ROM blocks through bank $C7's eight tables, against the oracle's ARAM: the sequence at ARAM $2000
// must be one song's block, with the length taken from the block's own header.
int runSongDirs(const char* romPath, const char* statePath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  CtAudio* a = CtAudioInit(rom, len);
  if (!a) { printf("songdirs: FAIL (CtAudioInit)\n"); free(rom); return 3; }
  int nsong = CtAudioSongCount(a), ninst = CtAudioInstrumentCount(a);
  unsigned heap = CtAudioHeapBase(a);
  printf("songdirs: songs=%d instruments=%d heapBase=$%04X (all DERIVED: rom[$C7:0AE9], table extent,"
         " rom16($C7:40B4)+$4700)\n", nsong, ninst, heap);

  // every song's sequence block must resolve inside the ROM, and every instrument's sample block too
  int seqOk = 0, instOk = 0;
  for (int i = 0; i < nsong; i++) { int n = 0; if (CtAudioSeqBlock(a, i, &n) && n > 0) seqOk++; }
  for (int i = 1; i <= ninst; i++) { int n = 0; if (CtAudioSampleBlock(a, i, &n) && n > 0) instOk++; }
  printf("songdirs: sequence blocks resolve %d/%d, sample blocks %d/%d\n", seqOk, nsong, instOk, ninst);

  int rc = (seqOk == nsong && instOk == ninst) ? 0 : 1;
  if (statePath) {
    // $7E29AE does not name the resident song: it is the shadow, what to restore (C0/1B59 reuses it on a
    // return, C0/1C2E replays it after a battle), and it differs from ARAM when a location sets no song or
    // a battle is in progress. So search every song and require exactly one to match ARAM $2000, with the
    // length from the block's own header.
    uint8_t* r2 = NULL;
    Snes* st2 = ctLoadStateOracle(romPath, statePath, &r2);
    if (st2) {
      const uint8_t* ar = st2->apu->ram;
      int hit = -1, nhit = 0, hitLen = 0;
      for (int sid = 0; sid < nsong; sid++) {
        int n = 0; const uint8_t* seq = CtAudioSeqBlock(a, sid, &n);
        if (!seq || n <= 0 || 0x2000 + n > 0x10000) continue;
        if (!memcmp(seq, ar + 0x2000, (size_t)n)) { nhit++; if (hit < 0) { hit = sid; hitLen = n; } }
      }
      int shadow = st2->ram[0x29AE], edl = 0, scal = 0;
      if (hit >= 0) CtAudioSongRecord(a, hit, &edl, &scal);
      printf("songdirs: %s shadow$29AE=$%02X | ARAM $2000 == song $%02X (%d B, %d match) edl=%d esa=$%02X scalar=$%02X%s\n",
             statePath, shadow, hit < 0 ? 0 : hit, hitLen, nhit, edl,
             hit < 0 ? 0 : CtAudioEchoBase(a, hit), scal,
             hit == shadow ? "  (shadow agrees)" : "  (shadow differs -- it is the RESTORE target)");
      if (nhit != 1) { printf("songdirs: expected exactly ONE resident song, found %d\n", nhit); rc = 1; }
      CtOracleDestroy(st2); free(r2);
    }
  }
  printf("songdirs: %s\n", rc == 0 ? "PASS -- the song directory resolves the ROM's own blocks" : "FAIL");
  CtAudioFree(a); free(rom);
  return rc;
}

// --songload <songId>[,id...] [--from STATE]: run the ported song loader ($C7:01A1) and diff the ARAM
// against the oracle's. The port boots its own SPC700 (the $C7 IPL upload), seeds the $1E00 page as the
// upload tail does and issues the song through the game's mailbox. The regions the ROM writes are
// compared and reported separately, so a partial match localises the defect: the sequence at $2000, the
// DSP sample directory at $1E80, the parameter blocks at $1F40 / $1FC0, the per-song block at $F120 and
// the BRR heap from $4901.
// Note: a single cold load never fragments the instrument-set heap, so the `$C7:025A` defragmenter is
// unreachable from one id. `--songload A,B,C` runs a sequence on one SPC700 and prints the allocator's
// occupancy after each load.
int runSongLoad(const char* romPath, const char* songSpec, const char* statePath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM\n"); return 2; }
  CtAudio* a = CtAudioInit(rom, len);
  if (!a || !CtAudioReady(a)) { printf("songload: FAIL (driver upload)\n"); free(rom); return 3; }

  int seq[32], nseq = 0;
  for (const char* p = songSpec; *p && nseq < 32; ) {
    seq[nseq++] = (int)strtol(p, (char**)&p, 0);
    while (*p == ',' || *p == ' ') p++;
  }
  if (!nseq) { printf("songload: FAIL (no song ids in '%s')\n", songSpec); free(rom); return 2; }
  int songId = seq[nseq - 1];

  static uint8_t mem[0x20000];
  memset(mem, 0, sizeof mem);
  CtAudioSeedMailboxPage(a, mem);
  // CT_SONGLOAD_SEEDPAGE=1 with --from: run the loader on the oracle's own driver page ($1E00-$1FFF: the
  // resident-set tables $1E20/$1E40/$1E60, the echo delay $1EF0, the mode $1E10) instead of a cold one, so
  // its transfer decisions can be compared with what the oracle streamed from that state. The $81 pre-post
  // below is the field loader's (C0/1B5F); event op EA (C0/3C2F) posts $10 directly, so the seeded run
  // skips it too. CT_SONGLOAD_MODE / CT_SONGLOAD_LINE: see docs/DEBUG_SURFACE.md.
  if (getenv("CT_SONGLOAD_MODE")) CtAudioSetEngineMode(a, atoi(getenv("CT_SONGLOAD_MODE")));
  if (getenv("CT_SONGLOAD_LINE")) CtAudioSetPostLine(a, atoi(getenv("CT_SONGLOAD_LINE")));
  // CT_SONGLOAD_RULEPOST=<postAt>,<nmiWait>[,<irqLine>]: the caller's side of CtAudioSetRulePost /
  // CtAudioSetRuleIrq under the rule (docs/DEBUG_SURFACE.md).
  { const char* rp = getenv("CT_SONGLOAD_RULEPOST"); long pa = 0, nw = 0; int il = -1;
    if (rp && sscanf(rp, "%ld,%ld,%d", &pa, &nw, &il) >= 2) { CtAudioSetRulePost(a, pa, nw); CtAudioSetRuleIrq(a, il); } }
  int seededPage = 0;
  if (statePath && getenv("CT_SONGLOAD_SEEDPAGE")) {
    uint8_t* rom2 = NULL; Snes* sx = ctLoadStateOracle(romPath, statePath, &rom2);
    if (sx) { memcpy(mem + 0x1E00, sx->ram + 0x1E00, 0x200);
              if (getenv("CT_SONGLOAD_SEEDAPU")) { CtAudioSeedFromApu(a, sx->apu); printf("songload: SPC/DSP/ARAM seeded from the state's APU\n");
                // CT_SONGLOAD_APUFRAMES=n: run the seeded driver n frames before the post (the state may predate the post)
                if (getenv("CT_SONGLOAD_APUFRAMES")) { int nf = atoi(getenv("CT_SONGLOAD_APUFRAMES")); for (int q = 0; q < nf; q++) CtAudioFrame(a); } }
              snes_free(sx); free(rom2); seededPage = 1;
              printf("songload: driver page $1E00-$1FFF seeded from %s (no $81 pre-post)\n", statePath); }
  }

  // C0/1B5F-1B73 sends cmd $81 (00,FF,FF), "stop / prepare", before the play command on every location
  // load. Without it some songs load into ARAM but never start ($01, $1E).
  if (!seededPage) { mem[0x1E01] = 0x00; mem[0x1E02] = 0xFF; mem[0x1E03] = 0xFF; mem[0x1E00] = 0x81;
    CtAudioService(a, mem); }
  mem[0x1E01] = (uint8_t)songId;
  mem[0x1E00] = 0x10;                                   // the field play command (C0/1B86)
  // Call the loader directly, not through CtAudioService: the service gates song commands off by default
  // (CT_AUDIO_SONGLOAD), and through that gate this check would measure an all-zero ARAM.
  int rc = 0;
  for (int q = 0; q < nseq; q++) {
    mem[0x1E01] = (uint8_t)seq[q];
    mem[0x1E00] = 0x10;
    // CT_SONGLOAD_CMD=<hex> posts that command instead of $10 (the field's EA op); the battle entry
    // C0/1BC9 posts $14, and C0/1BC1 first writes $1E10 = $FF -- CT_SONGLOAD_1E10=<hex> stages that byte.
    { const char* ec = getenv("CT_SONGLOAD_CMD"); const char* e10 = getenv("CT_SONGLOAD_1E10");
      uint8_t cmd = (uint8_t)(ec ? strtol(ec, NULL, 16) : 0x10);
      if (e10) mem[0x1E10] = (uint8_t)strtol(e10, NULL, 16);
      mem[0x1E01] = (uint8_t)seq[q]; mem[0x1E00] = cmd;
      rc = CtAudioService(a, mem); }                     // through the service, so the loader clock brackets it
    // The occupancy after each load says whether the heap fragmented. firstFree is the first zeroed slot
    // in $1E20 and lastOcc the last non-zero one; the ROM skips the defragmenter when firstFree ==
    // lastOcc + 1, so any other pair means a hole.
    int firstFree = 0, lastOcc = -1;
    while (firstFree < 16 && (mem[0x1E20 + firstFree * 2] | (mem[0x1E21 + firstFree * 2] << 8)))
      firstFree++;
    for (int sl = 0; sl < 16; sl++)
      if (mem[0x1E20 + sl * 2] | (mem[0x1E21 + sl * 2] << 8)) lastOcc = sl;
    printf("songload: [%d/%d] song $%02X rc=%d  firstFree=%d lastOcc=%d%s\n",
           q + 1, nseq, seq[q], rc, firstFree, lastOcc,
           (firstFree == lastOcc + 1) ? "" : "   <-- FRAGMENTED (needs $C7:025A)");
    { long ub = 0, blk = 0, spc = 0, stl = 0, mv = 0, un = CtAudioLastLoadUnits(a, &ub, &blk, &spc, &stl, &mv);
      printf("songload: song $%02X transfer -> %ld token round-trips ($C7:09DA), %ld streamed bytes, %ld command blocks, %ld SPC cycles stepped (%.2f frames at 17038/frame), of which %ld settle; defrag moved %ld bytes\n", seq[q], un, ub, blk, spc, (double)spc / 17038.0, stl, mv); }
    { int fr = 0, el = 0; long pl = 0; long long mc = CtAudioLastPostRaster(a, &fr, &el, &pl);
      printf("  clock: %lld master cycles = %.2f frames; %d NMIs crossed, returned on line %d; %ld polls of $2140\n",
             mc, (double)mc / (1364.0 * 262.0), fr, el, pl); }
  }
  printf("songload: song $%02X service rc=%d  $1E05=%02X $1E84=%02X $1EF0=%02X $1EF2=%02X $1EF6=%04X\n",
         songId, rc, mem[0x1E05], mem[0x1E84], mem[0x1EF0], mem[0x1EF2],
         mem[0x1EF6] | (mem[0x1EF7] << 8));
  // ---- The heap invariant, checked against the ROM ----
  // A sequence has no cold-boot oracle state to diff against, so two things are checked after every load:
  //   1. the slots are contiguous: $1E60[s+1] == $1E60[s] + $1E40[s]
  //   2. the ARAM at $1E60[s] for $1E40[s] bytes is the ROM's own sample block for id $1E20[s]
  // A defragmenter that updated the tables but did not move the samples passes (1) and fails (2).
  int invBad = 0, invSlots = 0;
  { const uint8_t* ar = CtAudioAram(a);
    for (int sl = 0; sl < 16; sl++) {
      unsigned id = (unsigned)(mem[0x1E20 + sl * 2] | (mem[0x1E21 + sl * 2] << 8));
      if (!id) continue;
      unsigned base = (unsigned)(mem[0x1E60 + sl * 2] | (mem[0x1E61 + sl * 2] << 8));
      unsigned ln   = (unsigned)(mem[0x1E40 + sl * 2] | (mem[0x1E41 + sl * 2] << 8));
      unsigned nxt  = (unsigned)(mem[0x1E62 + sl * 2] | (mem[0x1E63 + sl * 2] << 8));
      invSlots++;
      if (nxt != base + ln) {
        printf("songload: INVARIANT slot %2d id $%04X: fence $%04X != base $%04X + len $%04X\n",
               sl, id, nxt, base, ln); invBad++;
      }
      int rl = 0;
      const uint8_t* blk = CtAudioSampleBlock(a, (int)id, &rl);
      if (!blk || rl <= 0) continue;
      unsigned n = (unsigned)rl < ln ? (unsigned)rl : ln;
      if (base + n > 0x10000) { printf("songload: INVARIANT slot %2d id $%04X runs off ARAM\n", sl, id);
                                invBad++; continue; }
      unsigned first = 0xFFFFFFFFu, ndiff = 0;
      for (unsigned q = 0; q < n; q++)
        if (ar[base + q] != blk[q]) { if (first == 0xFFFFFFFFu) first = q; ndiff++; }
      if (ndiff) {
        printf("songload: INVARIANT slot %2d id $%04X @ $%04X: %u/%u bytes differ from the ROM"
               " block, first at +%u\n", sl, id, base, ndiff, n, first);
        invBad++;
      }
    }
    // Note: the denominator is checked too. "0 violations over 0 resident slots" is what a total collapse
    // looks like (a driver that refuses the command and a rebuild that wipes the tables), so assert that
    // every instrument in the song's own set ($1F00, filled by the loader) is resident in $1E20.
    int want = 0, missing = 0;
    for (int k = 0; k < 16; k++) {
      unsigned id = (unsigned)(mem[0x1F00 + k * 2] | (mem[0x1F01 + k * 2] << 8));
      if (!id) break;
      want++;
      int res = 0;
      for (int sl = 0; sl < 16; sl++)
        if ((unsigned)(mem[0x1E20 + sl * 2] | (mem[0x1E21 + sl * 2] << 8)) == id) { res = 1; break; }
      if (!res) { printf("songload: INVARIANT song $%02X instrument $%04X NOT RESIDENT\n", songId, id);
                  missing++; }
    }
    if (rc == 1 && want == 0) {
      printf("songload: INVARIANT song $%02X loaded but declares NO instruments -- the set list is"
             " empty, so the residency test below is vacuous\n", songId);
      invBad++;
    }
    invBad += missing;
    printf("songload: heap invariant -- %d resident slot(s), %d/%d of song $%02X's set resident,"
           " %d violation(s)\n", invSlots, want - missing, want, songId, invBad);
  }

  // Snapshot the ARAM before running a single frame: once released the driver mutates its working areas
  // (the $1E80 directory, the $1F40/$1FC0 parameter blocks, the sequence cursor), so a later compare would
  // measure the driver running, not the upload. The voice count below is a separate, later sample.
  static uint8_t snap[0x10000];
  memcpy(snap, CtAudioAram(a), 0x10000);
  for (int f = 0; f < 120; f++) CtAudioFrame(a);         // let the driver pick the sequence up
  printf("songload: voices sounding after 120 frames = %d\n", CtAudioVoicesSounding(a));

  int bad = 0;
  if (statePath) {
    uint8_t* r2 = NULL;
    Snes* s = ctLoadStateOracle(romPath, statePath, &r2);
    if (s) {
      const uint8_t* oa = s->apu->ram;
      const uint8_t* pa = snap;   // the pre-release image, not the live one
      struct { const char* n; unsigned at; int n2; } reg[5];
      int nseq = 0; CtAudioSeqBlock(a, songId, &nseq);
      reg[0].n = "seq   $2000"; reg[0].at = 0x2000; reg[0].n2 = nseq;
      reg[1].n = "dir   $1E80"; reg[1].at = 0x1E80; reg[1].n2 = 0x40;
      reg[2].n = "parm  $1F40"; reg[2].at = 0x1F40; reg[2].n2 = 32;
      reg[3].n = "parm  $1FC0"; reg[3].at = 0x1FC0; reg[3].n2 = 32;
      reg[4].n = "song  $F120"; reg[4].at = 0xF120; reg[4].n2 = 36;
      for (int i = 0; i < 5; i++) {
        int m = 0, first = -1;
        for (int k = 0; k < reg[i].n2; k++) {
          unsigned ad = (reg[i].at + k) & 0xFFFF;
          if (pa[ad] != oa[ad]) { m++; if (first < 0) first = k; }
        }
        printf("songload:   %s %5d B -> %s%s\n", reg[i].n, reg[i].n2,
               m == 0 ? "BYTE-EXACT" : "MISMATCH", m ? "" : "");
        if (m) {
          printf("songload:      %d differ, first at +%d:", m, first);
          int shown = 0;
          for (int k = 0; k < reg[i].n2 && shown < 8; k++) {
            unsigned ad = (reg[i].at + k) & 0xFFFF;
            if (pa[ad] != oa[ad]) { printf(" +%d(%02X/%02X)", k, pa[ad], oa[ad]); shown++; }
          }
          printf("\n"); bad++;
        }
      }
      unsigned heap = CtAudioHeapBase(a), hw = (unsigned)(mem[0x1EF6] | (mem[0x1EF7] << 8));
      if (hw > heap) {
        int m = 0, first = -1;
        for (unsigned ad = heap; ad < hw; ad++)
          if (pa[ad] != oa[ad]) { m++; if (first < 0) first = (int)(ad - heap); }
        printf("songload:   heap  $%04X %5u B -> %s\n", heap, hw - heap, m == 0 ? "BYTE-EXACT" : "MISMATCH");
        if (m) {
          printf("songload:      %d differ, first at +%d:", m, first);
          int shown = 0;
          for (unsigned ad = heap; ad < hw && shown < 8; ad++)
            if (pa[ad] != oa[ad]) { printf(" +%u(%02X/%02X)", ad - heap, pa[ad], oa[ad]); shown++; }
          printf("\n"); bad++;
        }
      }
      CtOracleDestroy(s); free(r2);
    }
  }
  // The verdict names what it compared: without --from there is no oracle ARAM in play, so it says which
  // evidence it has.
  int okAll = (rc == 1 && bad == 0 && invBad == 0);
  printf("songload: %s\n",
         !okAll                ? "FAIL"
         : statePath           ? "PASS -- the ported loader reproduces the oracle ARAM"
                               : "PASS (no --from: NOTHING was compared against the oracle) -- only"
                                 " the heap invariant vs the ROM was checked");
  CtAudioFree(a); free(rom);
  return okAll ? 0 : 1;
}

#ifndef CT_ORACLE_ONLY   // modes main() dispatches only outside the oracle build (see main)
// --mixreplay <capture>: the native mixer (src/sound/mixer.c) against the vendored S-DSP, sample for sample, over a
// CT_MIXER_CAPTURE of a real run (src/verify/mixer_replay.c; tools/mixer_replay.py).
int runMixReplay(int argc, char** argv) {
  extern int CtMixerReplayMain(const char* path); return CtMixerReplayMain(argv[2]);
}

// --mixfuzz <cases> [seed]: the same comparison over random state, RAM and writes from power-on (GAIN, saturation).
int runMixFuzz(int argc, char** argv) {
  extern int CtMixerFuzzMain(int cases, uint32_t seed);
  return CtMixerFuzzMain(atoi(argv[2]), argc == 4 ? (uint32_t)strtoul(argv[3], NULL, 0) : 1u);
}

// --snddrvfuzz <actions> [seed] (with CT_AUDIO_SPC=lockstep): the sound machine in C against the original on a
// constructed command stream (src/verify/sound_fuzz.c); the lockstep's report is the verdict.
int runSndDrvFuzz(int argc, char** argv) {
  extern int CtSndFuzz(const uint8_t* rom, long romLen, long actions, uint32_t seed);
  long rl = 0; const uint8_t* rom = CtRomImage(&rl);
  return CtSndFuzz(rom, rl, strtol(argv[2], NULL, 0), argc == 4 ? (uint32_t)strtoul(argv[3], NULL, 0) : 1u);
}

// --snddrvsongs <cmd> <id|id+id...>... (with CT_AUDIO_SPC=lockstep): the game's song loader called directly on a fresh
// CtAudio per argument, each load's ARAM against its ROM blocks and the driver playing it (src/verify/sound_fuzz.c).
int runSndDrvSongs(int argc, char** argv) {
  extern int CtSndSongs(const uint8_t* rom, long romLen, uint8_t cmd, int nspec, char** spec);
  long rl = 0; const uint8_t* rom = CtRomImage(&rl);
  return CtSndSongs(rom, rl, (uint8_t)strtol(argv[2], NULL, 16), argc - 3, argv + 3);
}

// --keepmusic song|effects|over|play ... (with CT_AUDIO_SPC=machine): the mod "the music keeps its voices" against the console's
// machine without it, sample for sample (src/verify/keep_check.c).
int runKeepMusic(int argc, char** argv) {
  extern int CtKeepMusicCheck(const uint8_t* rom, long romLen, int argc, char** argv);
  long rl = 0; const uint8_t* rom = CtRomImage(&rl);
  return CtKeepMusicCheck(rom, rl, argc - 2, argv + 2);
}

// --sndassets <ct_assets.dat>: every datum the sound loader takes, from the ROM and from the container's CT_ASSET_SND_*
// entries side by side (src/audio/audio.c CtAudioDataCompare) -- `snd-data: N items identical`, or the first difference.
int runSndAssets(int argc, char** argv, int i) {
  CtAssets as; long rl = 0; const uint8_t* rimg = CtRomImage(&rl);
  if (!CtAssetsOpen(&as, argv[i + 1])) { printf("snd-data: cannot open %s\n", argv[i + 1]); return 2; }
  long n = CtAudioDataCompare(rimg, rl, &as);
  if (n < 0) { printf("snd-data: DIFFERS (stderr says where)\n"); return 1; }
  printf("snd-data: %ld items identical (the ROM's and the container's)\n", n);
  return 0;
}

// --sndtiming <out>: the sound machine's cost table from the ROM (CT_ASSET_SND_TIMING; src/sound/timing.h), the setup's
// generator tools/gen/snd_timing.py -- the reachable instructions of block 0 and the boot ROM timed on the vendored SPC700.
int runSndTiming(int argc, char** argv, int i) {
  long rl = 0; const uint8_t* rimg = CtRomImage(&rl);
  int n = CtAudioTimingExport(rimg, rl, argv[i + 1]);
  if (!n) { printf("snd-timing: FAILED\n"); return 1; }
  printf("snd-timing: %d bytes -> %s\n", n, argv[i + 1]);
  return 0;
}
#endif
