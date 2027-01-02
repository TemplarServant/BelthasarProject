// audio.c -- the CPU side of the sound system: bank $C7's driver upload, the song loader, the command
// channel and the loader clock that prices a `JSL $C7:0004`. The sound processor itself is the sound
// machine in C (sound/machine.h) or the vendored core (snes/apu.c) as the reference.
// Reference: disasm/notes/audio_boot.md (sec. N below refers to it unless another dossier is named).
// The six block sources and ARAM destinations come from the ROM's tables at $C7:0010 and $C7:001C, and
// each size from the block's own size word. The upload follows the SPC700 IPL boot ROM's protocol (sec. 4a).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rom_tables.h"
#include "audio_inside.h"
#include "assets.h"
#include "sound/timing.h"
#include "field_ram.h"
#include "battle_ram.h"

// Bank $C7 is HiROM: file offset = 0x70000 + addr.
#define C7_BASE      0x70000
#define C7_SRC_TABLE 0x0010     // 6 words: block source pointers, bank $C7
#define C7_DST_TABLE 0x001C     // 6 words: block ARAM destinations, one per block (sec. 2)

// The unclocked handshake (the IPL upload, --audiotest; the clocked JSL uses the loader clock below) has two
// numbers. The step (ctStepCycles) is the poll granularity while spinning; the IPL upload's result does not
// depend on it. The settle (sndSettle) stands for the CPU's time between an echo and the next unit's write
// (the 09DA tail, the token store, DEX x3, the branch): without it the port overwrites bytes the SPC has not
// read yet. Not fully derived: the instruction count gives ~10 APU cycles, the measured threshold is 16, and
// 32 is used with margin. disasm/notes/song_load_freeze.md, "The unclocked handshake".
// SPIN_LIMIT bounds every spin, so a protocol mismatch gives silence instead of a hang.
#define SPIN_LIMIT  200000

#ifndef CT_AUDIO_SPC_DEFAULT
#define CT_AUDIO_SPC_DEFAULT SPC_REF
#endif
static int spcModeWanted(void) {
  static int m = -1;
  if (m < 0) {
    const char* e = getenv("CT_AUDIO_SPC");
    m = !e || !*e ? CT_AUDIO_SPC_DEFAULT : !strcmp(e, "ref") ? SPC_REF : !strcmp(e, "machine") ? SPC_MACHINE
      : !strcmp(e, "lockstep") ? SPC_BOTH : CT_AUDIO_SPC_DEFAULT;
  }
  return m;
}
static int ctStepCycles(void) {   // the unclocked poll step (above); CT_AUDIO_QUANTUM overrides it
  static int n = -1;
  if (n < 0) { const char* e = getenv("CT_AUDIO_QUANTUM"); n = e ? atoi(e) : 16; }
  return n;
}
static long g_sndSettleCycles;   // ...of which the post-echo settle (the 65816's inter-unit time, handed to the SPC)
static long g_sndMovedBytes;     // bytes the defragmenter (command $07) had the SPC move: priced by the SPC's memmove
#define CT_SEAM 1602   // 50 ms
static int16_t under(int cut, int now, unsigned left) {   // the cut sound, going away in a straight line
  int v = now + cut * (int)left / CT_SEAM;
  return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}
static void fifoPut(CtAudio* a, const int16_t* lr, int n) {
  for (int i = 0; i < n; i++) {
    if (a->fifoLen == CT_AUD_FIFO) { a->fifoHead = (a->fifoHead + 1) % CT_AUD_FIFO; a->fifoLen--; a->fifoDropped++; }
    unsigned w = (a->fifoHead + a->fifoLen) % CT_AUD_FIFO;
    if (a->seam) {                                     // (what the cut left in the ring is what would have been heard here)
      a->fifo[w * 2] = under(a->fifo[w * 2], lr[i * 2], a->seam); a->fifo[w * 2 + 1] = under(a->fifo[w * 2 + 1], lr[i * 2 + 1], a->seam);
      a->seam--;
    } else { a->fifo[w * 2] = lr[i * 2]; a->fifo[w * 2 + 1] = lr[i * 2 + 1]; }
    a->fifoLen++;
  }
}
static void machineSink(void* c, const int16_t* lr, int n) { fifoPut((CtAudio*)c, lr, n); }
static void refSink(void* c, const int16_t* lr, int n) { if (lr) fifoPut((CtAudio*)c, lr, n); else ((CtAudio*)c)->fifoDropped += n; }
static long long g_apuTotal;   // CT_AUDIO_SPCCLOCK: every SPC cycle this CtAudio ran, printed per CtAudioFrame
static void keepStop(CtAudio* a) { SndKeepFree(a->keep); a->keep = NULL; a->songsSet = 0; }   // (the machine's own sound again)
int apuRun(CtAudio* a, int cycles) {
  int ran;
  if (a->tape) cycles = a->tape->room(a, cycles);
  if (cycles <= 0) return 0;
  if (a->spc == SPC_MACHINE) {
    ran = 0;
    if (a->machPending) {   // the seeded stretch, up to the main loop's top
      ran = SndRefRun(a->ref, cycles, 1);
      if (ran >= cycles) { g_apuTotal += ran; return ran; }
      SndRefHand(a->ref, a->mach);
      SndMachineSetSink(a->mach, machineSink, a);
      a->machPending = 0;
    }
    ran += SndMachineRun(a->mach, cycles - ran);
    if (a->keep && !SndKeepRun(a->keep)) {              // (out of step: keepWanted starts it again)
      fprintf(stderr, "[audio] the song's own machine lost its step at cycle %llu\n", (unsigned long long)SndMachineCycles(a->mach));
      a->songAt = SndKeepSongs(a->keep); a->songAtKnown = 1;
      keepStop(a);
    }
  } else ran = SndRefRun(a->ref, cycles, 0);
  g_apuTotal += ran;
  { static int rt = -1; if (rt < 0) rt = getenv("CT_AUDIO_RUNTRACE") ? 1 : 0;   // every run: asked, ran, the ports after
    if (rt) { uint8_t o[4]; for (int k = 0; k < 4; k++) o[k] = R(a, k);
              fprintf(stderr, "spcrun %d %d %02X%02X%02X%02X%c", cycles, ran, o[0], o[1], o[2], o[3], 10); } }
  return ran;
}
static void audReset(CtAudio* a) { a->fifoHead = a->fifoLen = a->seam = 0; if (a->ref) SndRefForget(a->ref); }
static void step(CtAudio* a)                { int c = ctStepCycles(); a->loadSpc += c; apuRun(a, c); }

// Spin the APU until out-port `k` echoes `want`. Returns 0 on timeout.
static int waitEcho(CtAudio* a, int k, uint8_t want) {
  for (long i = 0; i < SPIN_LIMIT; i++) {
    if (R(a, k) == want) return 1;
    step(a);
  }
  return 0;
}

// ---- The upload ($C7:0038, sec. 4) ----
// The six blocks: the container's (CT_ASSET_SND_BOOT: [dest u16] + bytes), or both tables read from the ROM. $001C is a
// six-entry table parallel to $0010; each block pushes its own destination to $2142/$2143 at $C7:00C6/$00CD (sec. 2).
// Block 0 is the driver: the container keeps only its data (code bytes zero, since the sound machine runs the driver
// in C); the vendored core takes its block 0 from the ROM.
static int sndBootLoad(CtAudio* a, const uint8_t* rom, long romLen) {
  for (int b = 0; b < C7_NBLOCKS; b++) {
    if (a->snd && !(b == 0 && a->spc != SPC_MACHINE && rom && romLen > C7_BASE + 0x40)) {
      uint32_t n = 0; const uint8_t* e = CtAssetGet(a->snd, CT_ASSET_SND_BOOT, (uint32_t)b, &n);
      if (!e || n < 2 || n - 2 > 0xFFFF) return 0;
      a->dst[b] = (uint16_t)(e[0] | (e[1] << 8)); a->size[b] = (uint16_t)(n - 2); a->blk[b] = e + 2; a->src[b] = 0;
      continue;
    }
    long s = C7_BASE + C7_SRC_TABLE + b * 2, d = C7_BASE + C7_DST_TABLE + b * 2;
    if (!rom || d + 1 >= romLen) return 0;
    a->src[b] = (uint16_t)(rom[s] | (rom[s + 1] << 8));
    a->dst[b] = (uint16_t)(rom[d] | (rom[d + 1] << 8));
    long p = C7_BASE + a->src[b];
    if (p + 1 >= romLen) return 0;
    a->size[b] = (uint16_t)(rom[p] | (rom[p + 1] << 8));
    if (p + 2 + a->size[b] > romLen) return 0;
    a->blk[b] = rom + p + 2;
  }
  return 1;
}

static int uploadDriver(CtAudio* a, const uint8_t* rom, long romLen) {
  if (!sndBootLoad(a, rom, romLen)) return 0;

  // $C7:004D: wait for the IPL's $BBAA ready signature. The CPU parks $FF/$F0
  // in the low ports while it waits; the SPC's boot ROM answers AA/BB.
  for (long i = 0; ; i++) {
    if (R(a, 0) == 0xAA && R(a, 1) == 0xBB) break;
    if (i >= SPIN_LIMIT) return 0;
    W(a, 1, 0xF0); W(a, 0, 0xFF);
    step(a);
  }

  // $C7:0062: first destination to ports 2/3, then the $CC kick, then echo.
  W(a, 2, (uint8_t)(a->dst[0] & 0xFF));
  W(a, 3, (uint8_t)(a->dst[0] >> 8));
  W(a, 1, 0xCC); W(a, 0, 0xCC);
  if (!waitEcho(a, 0, 0xCC)) return 0;

  uint8_t idx = 0;
  for (int b = 0; b < C7_NBLOCKS; b++) {
    const uint8_t* p = a->blk[b];                      // (after the size word)
    idx = 0;                                           // $C7:007D: reset per block, not per upload
    for (uint16_t y = 0; y < a->size[b]; y++) {
      W(a, 1, p[y]);      // data byte first ($2141),
      W(a, 0, idx);       // then the running index ($2140), which arms the SPC
      if (!waitEcho(a, 0, idx)) return 0;
      idx++;
    }
    // $C7:00B8-00BD: the block-boundary token. The IPL treats port0-Y in 1..127
    // as "block done" ($FFDA/$FFE9/$FFEB), and index 0 means "new transfer
    // starts here" ($FFD6), so the token may never be 0.
    idx = (uint8_t)(idx + 3);
    if (idx == 0) idx = 1;
    if (b == C7_NBLOCKS - 1) break;
    // $C7:00C6: the next block's destination, then the token in both ports.
    // port1 != 0 tells the IPL another transfer follows (sec. 4a).
    W(a, 2, (uint8_t)(a->dst[b + 1] & 0xFF));
    W(a, 3, (uint8_t)(a->dst[b + 1] >> 8));
    W(a, 1, idx); W(a, 0, idx);
    if (!waitEcho(a, 0, idx)) return 0;
  }

  // $C7:00E2: execute. port1 == 0 makes the IPL JMP to the address in ports
  // 2/3, block 0's destination: the driver entry.
  W(a, 3, (uint8_t)(a->dst[0] >> 8));
  W(a, 2, (uint8_t)(a->dst[0] & 0xFF));
  W(a, 1, 0x00);
  W(a, 0, idx);
  if (!waitEcho(a, 0, idx)) return 0;
  W(a, 0, 0x00);

  // $C7:0118: the CPU spins a delay loop before touching the driver; give the SPC
  // the same head start. Not measured (sec. 8 gap 4): it moves only when the driver
  // is ready, never the ARAM image.
  apuRun(a, 2938);
  return 1;
}

// ---- The song directory: bank $C7's eight per-song / per-instrument tables ----
// disasm/notes/audio_song_loader.md, audio_song_data.md, audio_song_loader_verify.md. Quantities the ROM derives are
// derived here too: the song count is rom[$C7:0AE9], the instrument count the sample table's own extent, the BRR heap
// base rom16($C7:40B4) + $4700 (block 2's size plus its destination, the same value CtAudioSeedMailboxPage computes as
// dst[2] + size[2]). Every block's length comes from its own [u16 len] header.
// $1E03 is the DSP echo delay (EDL): the echo buffer is the top EDL*2048 bytes of ARAM, $1EF2 = $F1 - EDL*8 its base page.
#define C7_SEQPTR    0x70D18u   // + id*3          -> 24-bit ptr to the sequence block
#define C7_SAMPLEPTR 0x70AEAu   // + (instr-1)*3   -> 24-bit ptr to a BRR sample block
#define C7_LOOPOFF   0x70BA4u   // (also the end fence of SAMPLEPTR)
#define C7_PARAM1F40 0x70C20u
#define C7_PARAM1FC0 0x70C9Cu
#define C7_INSTSET   0x70E11u   // + id*32         -> the song's instrument list
#define C7_PERC      0x71871u   // + id*36         -> the per-song block pushed to ARAM $F120
#define C7_REC       0x7241Du   // + id*2          -> {byte0 = EDL nibble, byte1 = the $004D scalar}
#define C7_SONGCOUNT 0x70AE9u   // the count itself lives in the ROM
#define C7_SFXSET_A  0x74309u   // driver mode 0 (field)  -- IPL block 1
#define C7_SFXSET_B  0x75B0Bu   // driver mode 1 (battle) -- the block the IPL never uploads
#define C7_IPL_BLK2  0x740B4u   // block 2's [u16 len]; its ARAM destination is $4700

// ---- the sound's data: the asset container's (CT_ASSET_SND_*, assets/extract_assets.py pack_sound) when CtAudioInitWith
// was given one that holds them, else the ROM's. Every read the loader makes of bank $C7 goes through these.
static const uint8_t* sndGet(const CtAudio* a, uint32_t type, uint32_t id, uint32_t* n) {
  return a && a->snd ? CtAssetGet(a->snd, type, id, n) : NULL;
}
int CtAudioFromAssets(const CtAudio* a) { return a && a->snd; }
static unsigned sndInstrWord(const CtAudio* a, unsigned id, int which);   // (below)
static const uint8_t* sndPerc(const CtAudio* a, int songId);
static const uint8_t* sndSfxData(const CtAudio* a, int setB, unsigned* len);
static int sndException(const CtAudio* a, int songId);
static int sndCmpBytes(const char* what, int id, const uint8_t* x, int nx, const uint8_t* y, int ny) {
  if (nx == ny && (!nx || (x && y && !memcmp(x, y, (size_t)nx)))) return 1;
  int k = 0;
  while (k < nx && k < ny && x && y && x[k] == y[k]) k++;
  fprintf(stderr, "snd-data: %s %d differs: rom %d bytes, container %d, first at %d\n", what, id, nx, ny, k);
  return 0;
}
long CtAudioDataCompare(const uint8_t* rom, long romLen, const CtAssets* snd) {
  static CtAudio r, c;                                       // two data sources, no SPC: only the accessors run
  memset(&r, 0, sizeof r); memset(&c, 0, sizeof c);
  r.rom = rom; r.romLen = romLen;
  c.rom = NULL; c.romLen = 0; c.snd = snd;
  if (!snd || !CtAssetGet(snd, CT_ASSET_SND_BOOT, 0, NULL)) { fprintf(stderr, "snd-data: the container holds no sound\n"); return -1; }
  while (CtAssetGet(snd, CT_ASSET_SND_SAMPLE, (uint32_t)(c.ninst + 1), NULL)) c.ninst++;
  if (!sndBootLoad(&r, rom, romLen) || !sndBootLoad(&c, NULL, 0)) { fprintf(stderr, "snd-data: the blocks\n"); return -1; }
  long items = 0;
  // block 0: its data the ROM's, its code's bytes zero (the cost table's code map); the table itself the ROM's
  uint32_t tn = 0;
  const uint8_t* tm = CtAssetGet(snd, CT_ASSET_SND_TIMING, 0, &tn);
  if (!tm) { fprintf(stderr, "snd-data: the container holds no cost table (CT_ASSET_SND_TIMING)\n"); return -1; }
  { const char* tp = "build/_snd_timing_check.bin";
    long n = CtAudioTimingExport(rom, romLen, tp);
    FILE* f = n > 0 ? fopen(tp, "rb") : NULL;
    uint8_t* x = f ? (uint8_t*)malloc((size_t)n) : NULL;
    int same = x && fread(x, 1, (size_t)n, f) == (size_t)n && n == (long)tn && !memcmp(x, tm, (size_t)n);
    if (f) fclose(f);
    free(x); remove(tp);
    if (!same) { fprintf(stderr, "snd-data: the cost table is not the ROM's\n"); return -1; }
    items++; }
  for (int b = 0; b < C7_NBLOCKS; b++, items++) {
    if (b == 0) {
      if (r.dst[0] != c.dst[0] || r.size[0] != c.size[0]) { fprintf(stderr, "snd-data: block 0's place\n"); return -1; }
      for (int k = 0; k < r.size[0]; k++) {
        int code = SndTimingIsCode(tm, (long)tn, (uint16_t)(r.dst[0] + k));
        if (c.blk[0][k] != (code ? 0 : r.blk[0][k])) { fprintf(stderr, "snd-data: block 0 byte $%04X (%s)\n", r.dst[0] + k, code ? "code" : "data"); return -1; }
      }
      continue;
    }
    if (r.dst[b] != c.dst[b] || !sndCmpBytes("block", b, r.blk[b], r.size[b], c.blk[b], c.size[b])) return -1;
  }
  if (CtAudioSongCount(&r) != CtAudioSongCount(&c) || CtAudioInstrumentCount(&r) != CtAudioInstrumentCount(&c)
      || CtAudioHeapBase(&r) != CtAudioHeapBase(&c)) { fprintf(stderr, "snd-data: counts / heap base\n"); return -1; }
  items += 3;
  for (int s = 0; s < CtAudioSongCount(&r); s++) {
    int nr = 0, nc = 0;
    const uint8_t* x = CtAudioSeqBlock(&r, s, &nr); const uint8_t* y = CtAudioSeqBlock(&c, s, &nc);
    if (!x || !y || !sndCmpBytes("sequence (+3 past it)", s, x, nr + 3, y, nc + 3)) return -1;
    if ((((x - rom) - 2) & 0xFFFF) != (long)(y[-2] | (y[-1] << 8))) { fprintf(stderr, "snd-data: sequence %d's address\n", s); return -1; }
    if (!sndCmpBytes("instrument list", s, CtAudioInstrSet(&r, s), 32, CtAudioInstrSet(&c, s), 32)) return -1;
    if (!sndCmpBytes("percussion", s, sndPerc(&r, s), 36, sndPerc(&c, s), 36)) return -1;
    int e1 = 0, s1 = 0, e2 = 0, s2 = 0;
    CtAudioSongRecord(&r, s, &e1, &s1); CtAudioSongRecord(&c, s, &e2, &s2);
    if (e1 != e2 || s1 != s2) { fprintf(stderr, "snd-data: record %d\n", s); return -1; }
    items += 5;
  }
  for (int i = 1; i <= CtAudioInstrumentCount(&r); i++, items++) {
    int nr = 0, nc = 0;
    const uint8_t* x = CtAudioSampleBlock(&r, i, &nr); const uint8_t* y = CtAudioSampleBlock(&c, i, &nc);
    if (!x || !y || !sndCmpBytes("sample", i, x, nr, y, nc)) return -1;
    if ((((x - rom) - 2) & 0xFFFF) != (long)(y[-2] | (y[-1] << 8))) { fprintf(stderr, "snd-data: sample %d's address\n", i); return -1; }
  }
  for (int i = 0; i <= CtAudioInstrumentCount(&r); i++)
    for (int w = 0; w < 3; w++, items++)
      if (sndInstrWord(&r, (unsigned)i, w) != sndInstrWord(&c, (unsigned)i, w)) { fprintf(stderr, "snd-data: instrument %d word %d\n", i, w); return -1; }
  for (int sb = 0; sb < 2; sb++, items++) {
    unsigned nr = 0, nc = 0;
    const uint8_t* x = sndSfxData(&r, sb, &nr); const uint8_t* y = sndSfxData(&c, sb, &nc);
    if (!sndCmpBytes("effect set", sb, x, (int)nr, y, (int)nc)) return -1;
  }
  for (int s = 0; s < 256; s++, items++)
    if (sndException(&r, s) != sndException(&c, s)) { fprintf(stderr, "snd-data: exception list, song %d\n", s); return -1; }
  for (int i = 0; i < 8; i++, items += 3)
    if (ldFdDmap(&r, i) != ldFdDmap(&c, i) || ldFdTable(&r, 0, i) != ldFdTable(&c, 0, i)
        || ldFdTable(&r, 1, i) != ldFdTable(&c, 1, i)) { fprintf(stderr, "snd-data: FD/C1EE channel %d\n", i); return -1; }
  return items;
}
int CtAudioSongCount(const CtAudio* a) {
  if (a && a->snd) { uint32_t n = 0; const uint8_t* m = sndGet(a, CT_ASSET_SND_MISC, 0, &n); return m && n ? m[0] : 0; }
  if (!a || !a->rom || (long)C7_SONGCOUNT >= a->romLen) return 0;
  return a->rom[C7_SONGCOUNT];
}
int CtAudioInstrumentCount(const CtAudio* a) {
  if (a && a->snd) return a->ninst;
  if (!a || !a->rom) return 0;
  return (int)((C7_LOOPOFF - C7_SAMPLEPTR) / 3);        // the table's own extent, not a constant
}
unsigned CtAudioHeapBase(const CtAudio* a) {
  if (a && a->snd) return (unsigned)a->size[2] + 0x4700u;   // block 2's length past its destination
  if (!a || !a->rom || (long)(C7_IPL_BLK2 + 2) > a->romLen) return 0;
  return (unsigned)(a->rom[C7_IPL_BLK2] | (a->rom[C7_IPL_BLK2 + 1] << 8)) + 0x4700u;
}
// One of an instrument's three words ($C7:0BA4 loop, $C7:0C20 / $C7:0C9C the $1F40 / $1FC0 params), at the loader's
// own index `(id - 1) * 2`: id 0 reads index -1, the long,X wrap into bank $C8.
static unsigned sndInstrWord(const CtAudio* a, unsigned id, int which) {
  if (a->snd) {
    uint32_t n = 0; const uint8_t* e = sndGet(a, CT_ASSET_SND_INSTR, id & 0xFFFF, &n);
    return e && n >= 6 ? (unsigned)(e[2 * which] | (e[2 * which + 1] << 8)) : 0;
  }
  static const unsigned tbl[3] = { C7_LOOPOFF, C7_PARAM1F40, C7_PARAM1FC0 };
  long tp = (long)tbl[which] + (long)(((id - 1) * 2) & 0xFFFF);
  return (tp + 2 <= a->romLen) ? (unsigned)(a->rom[tp] | (a->rom[tp + 1] << 8)) : 0;
}
// The song's percussion block (36 bytes, ARAM $F120).
static const uint8_t* sndPerc(const CtAudio* a, int songId) {
  if (a->snd) { uint32_t n = 0; const uint8_t* e = sndGet(a, CT_ASSET_SND_SONG, (uint32_t)songId, &n); return e && n >= 70 ? e + 32 : NULL; }
  long p = (long)C7_PERC + (long)songId * 36;
  return (p + 36 <= a->romLen) ? a->rom + p : NULL;
}
// An effect set ([u16 len][bytes]): set B is the battle's.
static const uint8_t* sndSfxData(const CtAudio* a, int setB, unsigned* len) {
  if (a->snd) { uint32_t n = 0; const uint8_t* e = sndGet(a, CT_ASSET_SND_SFXSET, setB ? 1u : 0u, &n); *len = n; return e; }
  long src = setB ? (long)C7_SFXSET_B : (long)C7_SFXSET_A;
  *len = (unsigned)(a->rom[src] | (a->rom[src + 1] << 8));
  return a->rom + src + 2;
}
// $C7:0734's song-exception list: 1 when the song is on it.
// The scan itself (C7/0740-074B): 1 on a match; *walked = the entries passed before the one that stopped it (the price).
static int sndExceptionWalk(const CtAudio* a, int songId, int* walked) {
  int n0 = 0;
  if (walked) *walked = 0;
  if (a->snd) {
    uint32_t n = 0; const uint8_t* m = sndGet(a, CT_ASSET_SND_MISC, 0, &n);
    for (uint32_t k = 1; m && k < n; k++, n0++) {
      if (m[k] & 0x80) break;
      if (m[k] == (uint8_t)songId) { if (walked) *walked = n0; return 1; } }
    if (walked) *walked = n0;
    return 0;
  }
  for (long p = ROM_SND_SONG_EXCEPTIONS; p < a->romLen; p++, n0++) {
    if (a->rom[p] & 0x80) break;                                // bit7 = end of list
    if (a->rom[p] == (uint8_t)songId) { if (walked) *walked = n0; return 1; }
  }
  if (walked) *walked = n0;
  return 0;
}
static int sndException(const CtAudio* a, int songId) { return sndExceptionWalk(a, songId, NULL); }
static long c7ptr24(const CtAudio* a, unsigned tbl, int idx) {   // a 24-bit bank:addr -> flat offset
  long p = (long)tbl + (long)idx * 3;
  if (!a || !a->rom || p + 3 > a->romLen) return -1;
  unsigned bank = a->rom[p + 2], adr = a->rom[p] | (a->rom[p + 1] << 8);
  if (bank < 0xC0) return -1;
  return (long)((bank - 0xC0) << 16) + adr;
}
// A [u16 len][payload] block: returns the payload pointer and writes its length. NULL on any bound
// failure; callers must not fall back to a table length (the ROM never does).
const uint8_t* CtAudioSeqBlock(const CtAudio* a, int songId, int* lenOut) {
  if (a && a->snd) {
    uint32_t n = 0; const uint8_t* e = sndGet(a, CT_ASSET_SND_SEQ, (uint32_t)songId, &n);
    if (!e || n < 5) return NULL;
    if (lenOut) *lenOut = (int)n - 5;                  // [addr u16] + the block + the 3 bytes read past it
    return e + 2;
  }
  long p = c7ptr24(a, C7_SEQPTR, songId);
  if (p < 0 || p + 2 > a->romLen) return NULL;
  int n = a->rom[p] | (a->rom[p + 1] << 8);
  if (p + 2 + n > a->romLen) return NULL;
  if (lenOut) *lenOut = n;
  return a->rom + p + 2;
}
const uint8_t* CtAudioSampleBlock(const CtAudio* a, int instr, int* lenOut) {
  if (instr < 1 || instr > CtAudioInstrumentCount(a)) return NULL;   // the table is 1-based
  if (a->snd) {
    uint32_t n = 0; const uint8_t* e = sndGet(a, CT_ASSET_SND_SAMPLE, (uint32_t)instr, &n);
    if (!e || n < 2) return NULL;
    if (lenOut) *lenOut = (int)n - 2;
    return e + 2;
  }
  long p = c7ptr24(a, C7_SAMPLEPTR, instr - 1);
  if (p < 0 || p + 2 > a->romLen) return NULL;
  int n = a->rom[p] | (a->rom[p + 1] << 8);
  if (p + 2 + n > a->romLen) return NULL;
  if (lenOut) *lenOut = n;
  return a->rom + p + 2;
}
const uint8_t* CtAudioInstrSet(const CtAudio* a, int songId) {
  if (a && a->snd) { uint32_t n = 0; const uint8_t* e = sndGet(a, CT_ASSET_SND_SONG, (uint32_t)songId, &n); return e && n >= 70 ? e : NULL; }
  long p = (long)C7_INSTSET + (long)songId * 32;
  return (a && a->rom && p + 32 <= a->romLen) ? a->rom + p : NULL;
}
// The per-song record: EDL = byte0's low nibble (the echo delay), and byte1 the opaque $004D scalar.
int CtAudioSongRecord(const CtAudio* a, int songId, int* edl, int* scalar) {
  if (a && a->snd) {
    uint32_t n = 0; const uint8_t* e = sndGet(a, CT_ASSET_SND_SONG, (uint32_t)songId, &n);
    if (!e || n < 70) return 0;
    if (edl) *edl = e[68] & 0x0F;
    if (scalar) *scalar = e[69];
    return 1;
  }
  long p = (long)C7_REC + (long)songId * 2;
  if (!a || !a->rom || p + 2 > a->romLen) return 0;
  if (edl)    *edl    = a->rom[p] & 0x0F;
  if (scalar) *scalar = a->rom[p + 1];
  return 1;
}
// The echo buffer's base page: ESA = $F1 - EDL*8, so the buffer is [ESA*$100, $F100).
int CtAudioEchoBase(const CtAudio* a, int songId) {
  int edl = 0;
  if (!CtAudioSongRecord(a, songId, &edl, NULL)) return -1;
  return (0xF1 - edl * 8) & 0xFF;
}


// ---- The song loader: $C7:01A1-$0619 (audio_song_loader_verify.md) ----
//  * One blocking busy-wait: no frame wait, WAI or $42xx in $C7:01A1-$0726, so a load runs to completion in one
//    call, advancing the APU inside every spin.
//  * A unit ($C7:06CD) is 3 data bytes to $2141-$2143, then one rolling-token handshake on $2140. A block head
//    ($C7:0680) writes dest-lo -> $2142, dest-hi -> $2143, command -> $2141, handshakes, then checks $2141 echoed it.
//  * The token is seeded per song command from the command byte ($C7:0A7B); without the seed the handshake never ends.
// The $7E:1E00 page is the state, as in the ROM: $1E20[16] resident ids, $1E40[16] lengths, $1E60[17] ARAM bases
// (each slot's end is the next slot's base), $1F00/$1F20 the song's set and the to-load set, $1F80 the DIR staging.
#define M8(m,a)     ((m)[(a)])
#define M16(m,a)    ((unsigned)((m)[(a)] | ((m)[(a)+1] << 8)))
#define SM8(m,a,v)  ((m)[(a)] = (uint8_t)(v))
#define SM16(m,a,v) do { (m)[(a)] = (uint8_t)(v); (m)[(a)+1] = (uint8_t)((unsigned)(v) >> 8); } while (0)

// $C7:09DA: write the token, spin until the SPC echoes it, advance (t+1)&$7F.
// sndSettle: the unclocked post-echo settle (see SPIN_LIMIT above); CT_AUDIO_SETTLE overrides it.
static int sndSettle(void) {
  static int n = -1;
  if (n < 0) { const char* e = getenv("CT_AUDIO_SETTLE"); n = e ? atoi(e) : 32; }
  return n;
}
static uint8_t sndTok(CtAudio* a, uint8_t t) {
  if (!a->c7.active) {                                   // unclocked caller: the poll-quantum + settle model
    W(a, 0, t);
    for (long i = 0; i < SPIN_LIMIT; i++) { if (R(a, 0) == t) break; step(a); }
    int st = sndSettle();
    if (st > 0) { apuRun(a, st); a->loadSpc += st; g_sndSettleCycles += st; }
    return (uint8_t)((t + 1) & 0x7F);
  }
  // C7/09DA, instruction by instruction (the caller has paid up to and including its JSR):
  ldRun(a, I_PHP + I_SEP);                               // 09DA PHP / 09DB SEP #20
  ldRun(a, I_STA_BB); Wc(a, 0, t);                       // 09DD STA $2140 -- the write lands at the end of its B-bus cycle
  long guard = 0x200000; long p0 = a->c7.polls;
  a->c7.waiting++;
  for (;;) {
    ldRun(a, I_CMP_BB); if (Rc(a, 0) == t) break;        // 09E0 CMP $2140 -- the read at the end of its B-bus cycle
    ldRun(a, I_BR_T); a->c7.polls++;                        // 09E3 BNE taken
    if (--guard == 0) break;                          // a dead driver: leave, do not spin the raster forever
  }
  a->c7.waiting--;
  { long k = a->c7.polls - p0; a->c7.hist[k > 64 ? 64 : k]++; }
  ldRun(a, I_BR_NT + I_IMPL + I_IMM8 + I_PLP + I_RTS);   // 09E3 not taken / 09E5 INC A / 09E6 AND #7F / 09E8 PLP / 09E9 RTS
  return (uint8_t)((t + 1) & 0x7F);
}
// Load counters. The ROM's transfer unit is one $C7:09DA token handshake: a 3-byte streaming unit (C7/06CD-06F3) or a
// block head's acknowledgement. The CPU stays inside `JSL $C7:0004` for the whole upload, so the freeze is roughly
// units x the per-unit round trip (disasm/notes/anim_family_delegation.md sec. 4).
static long g_sndUnits, g_sndBytes, g_sndBlocks;
long CtAudioLastLoadUnits(const CtAudio* a, long* bytes, long* blocks, long* spcCycles, long* settleCycles, long* movedBytes) {
  if (bytes) *bytes = g_sndBytes; if (blocks) *blocks = g_sndBlocks; if (spcCycles) *spcCycles = a->loadSpc;
  if (settleCycles) *settleCycles = g_sndSettleCycles; if (movedBytes) *movedBytes = g_sndMovedBytes;
  return g_sndUnits;
}
static int sndLoadTrace(void) { static int n = -1; if (n < 0) { const char* e = getenv("CT_AUDIO_LOADTRACE"); n = (e && *e) ? 1 : 0; } return n; }
// CT_AUDIO_LOADTRACE: a mark at a block's head: master cycles since C7 began, the CPU's share, the taken polls and the
// handshakes so far (compare with the cartridge's --cputrace at the same head PC).
static void sndMark(const CtAudio* a, const char* what, unsigned dst) {
  if (sndLoadTrace() && a->c7.active)
    fprintf(stderr, "[loadmark] %s $%04X clk=%lld cpu=%lld polls=%ld units=%ld\n", what, dst, a->c7.clk - a->c7.clk0, a->c7.dbgCpuAll - a->c7.cpu0, a->c7.polls, g_sndUnits);
}
// C7/09EA: the resync a block head takes when the driver did not echo its command. It writes the current token again
// (`LDA $84 / STA $2140`, not the next one), waits for its echo and restarts the token at $E0.
static void sndResync(CtAudio* a, uint8_t* m) {
  uint8_t t = M8(m, FR_SOUND_TOKEN);
  if (!a->c7.active) { sndTok(a, t); SM8(m, FR_SOUND_TOKEN, 0xE0); return; }   // (the unclocked callers' poll-quantum model)
  ldRun(a, I_PHP + I_SEP + I_LDA_DP + I_STA_BB); Wc(a, 0, t);          // 09EA PHP / SEP #20 / LDA $84 / STA $2140
  a->c7.waiting++;
  for (long guard = 0x200000; guard > 0; guard--) {                 // 09F2 CMP $2140 / 09F5 BNE
    ldRun(a, I_CMP_BB); if (Rc(a, 0) == t) break;
    ldRun(a, I_BR_T); a->c7.polls++;
  }
  a->c7.waiting--;
  ldRun(a, I_BR_NT + I_IMM8 + I_LDA_DP + I_PLP + I_RTS);               // 09F7 LDA #E0 / STA $84 / PLP / RTS
  SM8(m, FR_SOUND_TOKEN, 0xE0);
}
// Every block head's ack: `LDA $84 / JSR C7/09DA / STA $84 / LDA #cmd / CMP $2141 / BEQ`. 1 = the driver echoed the
// command; 0 = BEQ fell through into `JSR C7/09EA` and the head's `BRA` back to its own start.
static int sndHeadAck(CtAudio* a, uint8_t* m, uint8_t cmd) {
  ldRun(a, I_LDA_DP + I_JSR);
  SM8(m, FR_SOUND_TOKEN, sndTok(a, M8(m, FR_SOUND_TOKEN))); g_sndUnits++;
  ldRun(a, I_LDA_DP + I_IMM8 + I_CMP_BB);
  if (Rc(a, 1) == cmd) { ldRun(a, I_BR_T); return 1; }
  ldRun(a, I_BR_NT + I_JSR); sndResync(a, m); ldRun(a, I_BR_T);
  return 0;
}
// The heads the loader writes inline (C7/03C8 $1E80, 040D $1F40, 045B $1FC0, 04DB $2000, 059A $F120): `pre` cycles of the
// head's own work from its BRA target, then `LDA #hi / STA $2143 / LDA #lo / STA $2142 / LDA #cmd / STA $2141` and the
// ack, without the sample head's C7/0656 bookkeeping.
static void sndHeadLit(CtAudio* a, uint8_t* m, unsigned dst, uint8_t cmd, long pre) {
  g_sndBlocks++;
  if (sndLoadTrace()) fprintf(stderr, "[loadtrace] block cmd=%02X dst=$%04X (units so far %ld) clock %.2f f\n", cmd, dst, g_sndUnits, (double)a->c7.clk / 357368.0);
  sndMark(a, "open", dst);
  for (int attempt = 0; attempt < 8; attempt++) {
    ldRun(a, pre + I_IMM8 + I_STA_BB); Wc(a, 3, (uint8_t)(dst >> 8));
    ldRun(a, I_IMM8 + I_STA_BB);       Wc(a, 2, (uint8_t)(dst & 0xFF));
    ldRun(a, I_IMM8 + I_STA_BB);       Wc(a, 1, cmd);
    if (sndHeadAck(a, m, cmd)) return;
  }
}
// C7/0655-069B: a sample's head (the append's `JSR C7/0655`): PHP, the instrument's pointer from $C7:0AEA and the slot's
// destination from $1E60, and the ack; a miss goes back to 0656 (after the PHP).
static void sndCmdBlk(CtAudio* a, uint8_t* m, unsigned dst, uint8_t cmd) {
  g_sndBlocks++;
  if (sndLoadTrace()) fprintf(stderr, "[loadtrace] block cmd=%02X dst=$%04X (units so far %ld) clock %.2f f\n", cmd, dst, g_sndUnits, (double)a->c7.clk / 357368.0);
  sndMark(a, "open", dst);
  ldRun(a, I_PHP);                                                     // 0655 PHP
  for (int attempt = 0; attempt < 8; attempt++) {
    // 0656-067E: REP / LDX $1C / LDA $20,X / DEC A / STA $82 / ASL / CLC / ADC $82 / TAX / SEP, the pointer (LDA $C70AEA,X /
    // STA $12, three bytes), LDY $12 / STZ $12 / STZ $13 / LDX $1C: 448 cycles, as --cputrace counts them
    ldRun(a, I_SEP + I_LDA_DP16 + I_LDA_DPX16 + I_IMPL + I_LDA_DP16 + 2 * I_IMPL + I_LDA_DP16 + I_IMPL + I_SEP
          + 3 * (I_LONGX_ROM8 + I_LDA_DP) + I_LDA_DP16 + 2 * I_LDA_DP + I_LDA_DP16);
    ldRun(a, I_LDA_DPX + I_STA_BB); Wc(a, 2, (uint8_t)(dst & 0xFF));   // 0680 LDA $60,X / 0682 STA $2142
    ldRun(a, I_LDA_DPX + I_STA_BB); Wc(a, 3, (uint8_t)(dst >> 8));     // 0685 LDA $61,X / 0687 STA $2143
    ldRun(a, I_IMM8 + I_STA_BB); Wc(a, 1, cmd);                        // 068A LDA #03  / 068C STA $2141
    if (sndHeadAck(a, m, cmd)) return;                              // 068F-069B; 069D JSR C7/09EA / 06A0 BRA ->0656
  }
}
// The streams: units of three bytes to $2141-$2143, one C7/09DA handshake each. Three loops in the ROM, three counts:
//   SND_SAMPLE  C7/06A2-071C (an instrument, under the sample head): the size word, then `LDX $0C` and `DEX DEX DEX / BNE`,
//               an unsigned count to zero: size/3 units (every sample is BRR, 9-byte blocks). Ends `LDA #E0 /
//               STA $84 / PLP / RTS` (the head's PHP).
//   SND_SEQ     C7/0527-0599 (the song's sequence): the size word, then `DEX DEX DEX / BPL`, signed: size/3 + 1 units,
//               the last one reading past the block. Ends `LDA #E0 / STA $84`, inline.
//   (C7/05E0's $F120 block: `LDX #000C / ... / DEX / BNE`, twelve units: sndPercBlock.)
// Each picks, once, at its `TYA / CLC / ADC $0C / BCC` (06C1-06CB, 0542-054A), the FAST loop (06F9 / 0578: the block stays
// in its 64 KB bank) or the one that follows every INY with `BNE / INC $14` (06CD / 054C: a taken branch per byte, and
// the bank bump where Y wraps). The size word's own two INYs have the same `BNE / INC $14`.
enum { SND_SAMPLE = 0, SND_SEQ = 1 };
static void sndStream(CtAudio* a, uint8_t* m, const uint8_t* src, int n, int kind) {
  long y = a->snd ? (long)(src[-2] | (src[-1] << 8))               // Y at the size word (the container keeps its address)
                  : ((long)(src - a->rom) - 2) & 0xFFFF;
  long head = 0;                                                    // the size word: LDA [$12],Y / STA / (STA / ADC / STA) / INY / BNE
  for (int k = 0; k < 2; k++) { y = (y + 1) & 0xFFFF; head += I_LDA_DPIY_ROM + I_LDA_DP + I_IMPL + (y ? I_BR_T : I_BR_NT + I_INC_DP); }
  int slow = (y + n) > 0xFFFF;                                      // ADC $0C carries: the block crosses its bank
  if (kind == SND_SAMPLE)                                           // 06A6 STA $40,X / CLC / ADC $60,X / STA $62,X, 06B6-06BA the high bytes;
    head += 2 * I_LDA_DPX + I_IMPL + 2 * I_LDA_DPX + 2 * I_LDA_DPX  //   06C1 LDX $0C / REP / TYA / CLC / ADC $0C / SEP / BCC
            + I_LDA_DP16 + I_SEP + 2 * I_IMPL + I_LDA_DP16 + I_SEP + (slow ? I_BR_NT : I_BR_T);
  else                                                              // 0539 LDX $0C / CPX #0F00 / BCC (INC $F3: a long sequence), 0542-054A
    head += I_LDA_DP16 + I_IMM16 + (n >= 0x0F00 ? I_BR_NT + I_INC_DP : I_BR_T)
            + I_SEP + 2 * I_IMPL + I_LDA_DP16 + I_SEP + (slow ? I_BR_NT : I_BR_T);
  if (kind == SND_SEQ && n >= 0x0F00) SM8(m, FR_SOUND_EFFECT_SET_STALE, M8(m, FR_SOUND_EFFECT_SET_STALE) + 1);   // 0540 INC $F3
  ldRun(a, head);
  int units = 0;
  if (kind == SND_SAMPLE) { uint16_t x = (uint16_t)n; do { units++; x = (uint16_t)(x - 3); } while (x != 0); }
  else { int16_t x = (int16_t)n; do { units++; x = (int16_t)(x - 3); } while (x >= 0); }
  if (sndLoadTrace()) fprintf(stderr, "[loadtrace] stream %d bytes -> %d units (%s, %s loop)\n", n, units,
                              kind == SND_SAMPLE ? "sample 06CD/06F9 BNE" : "sequence 054C/0578 BPL", slow ? "bank-crossing" : "fast");
  for (int u = 0; u < units; u++) {
    for (int k = 0; k < 3; k++) {                                   // LDA [$12],Y / STA $214x / INY (+ BNE, INC $14 at a wrap)
      ldRun(a, I_LDA_DPIY_ROM + I_STA_BB); Wc(a, 1 + k, src[k]);
      y = (y + 1) & 0xFFFF;
      ldRun(a, I_IMPL + (!slow ? 0 : y ? I_BR_T : I_BR_NT + I_INC_DP)); }
    ldRun(a, I_LDA_DP + I_JSR);                                        // LDA $84 / JSR C7/09DA
    SM8(m, FR_SOUND_TOKEN, sndTok(a, M8(m, FR_SOUND_TOKEN)));
    ldRun(a, I_LDA_DP + 3 * I_IMPL + (u + 1 < units ? I_BR_T : I_BR_NT));   // STA $84 / DEX DEX DEX / BNE|BPL
    src += 3; g_sndUnits++; g_sndBytes += 3;
  }
  ldRun(a, (slow ? I_BR_T : 0) + I_IMM8 + I_LDA_DP + (kind == SND_SAMPLE ? I_PLP + I_RTS : 0));   // (06F7|0576 BRA) LDA #E0 / STA $84 (/ PLP / RTS)
  SM8(m, FR_SOUND_TOKEN, 0xE0);
}
// C7/059A-05FF -- the song's 36-byte block -> ARAM $F120: Y = song x 36 (REP / LDA $05 / AND / STA $82 / ASL / CLC / ADC /
// ASL / ASL / STA / ASL / CLC / ADC / TAY / SEP) and the pointer $C7:1871 (three LDA # / STA dp), all inside the head's
// retry; then `LDX #000C` and twelve units with `DEX / BNE`, and 05FF SEP #20.
static void sndPercBlock(CtAudio* a, uint8_t* m, const uint8_t* src) {
  sndHeadLit(a, m, 0xF120, 0x03, I_SEP + I_LDA_DP16 + I_IMM16 + I_LDA_DP16 + 2 * I_IMPL + I_LDA_DP16 + 2 * I_IMPL + I_LDA_DP16
                                 + 2 * I_IMPL + I_LDA_DP16 + I_IMPL + I_SEP + 3 * (I_IMM8 + I_LDA_DP));
  if (sndLoadTrace()) fprintf(stderr, "[loadtrace] stream 36 bytes -> 12 units ($F120 05E3 DEX/BNE)\n");
  ldRun(a, I_IMM16);                                                   // 05E0 LDX #000C
  for (int u = 0; u < 12; u++) {
    for (int k = 0; k < 3; k++) { ldRun(a, I_LDA_DPIY_ROM + I_STA_BB); Wc(a, 1 + k, src[k]); ldRun(a, I_IMPL); }
    ldRun(a, I_LDA_DP + I_JSR);
    SM8(m, FR_SOUND_TOKEN, sndTok(a, M8(m, FR_SOUND_TOKEN)));
    ldRun(a, I_LDA_DP + I_IMPL + (u + 1 < 12 ? I_BR_T : I_BR_NT));    // STA $84 / DEX / BNE
    src += 3; g_sndUnits++; g_sndBytes += 3;
  }
  ldRun(a, I_SEP);                                                     // 05FF SEP #20
}
// `CMP $2140 / B?? ->itself`: poll out-port `k` until (read == want) is `untilEqual`. The ROM's loops are
// unbounded; this one stops at SPIN_LIMIT. Clocked, each poll is charged; unclocked, the SPC is stepped.
static int sndSpin(CtAudio* a, int k, uint8_t want, int untilEqual) {
  a->c7.waiting++;
  for (long i = 0; i < SPIN_LIMIT; i++) {
    ldRun(a, I_CMP_BB);
    if ((Rc(a, k) == want) == (untilEqual != 0)) { ldRun(a, I_BR_NT); a->c7.waiting--; return 1; }
    ldRun(a, I_BR_T); if (a->c7.active) a->c7.polls++; else step(a);
  }
  a->c7.waiting--;
  return 0;
}
// $C7:0922: the $2F00 SFX-set upload, with two callers: the song loader's mode swap (C7/04D8 `JSR C7/0922`, when $1E10
// changed or $F3 is armed) and command $70 (C7/0904). It is its own routine, not the block head C7/0680 + stream C7/06CD:
//   0922-093A  $2143 = 2F, $2142 = 00, $2141 = (cmd $70 ? 05 : 03), no C7/0656 bookkeeping
//   093D-0950  STA $86 / LDA $84 / JSR C7/09DA / STA $84 / LDA $86 / CMP $2141 / BEQ ->0952,
//              else JSR C7/09EA (re-sync on $84, then $84 = E0) and BRA ->0922
//   0952-0970  LDA $10 / BNE ->0998: set A = $C7:4309 (size) / $C7:430B, set B = $C7:5B0B / $C7:5B0D
//   0973-098F  three `LDA [$12],Y / STA $214x / INY`, `LDA $84 / JSR C7/09DA / STA $84`,
//              `DEX DEX DEX / BNE`, an unsigned count to zero: size/3 units (both sets are
//              6144 bytes = 2048 units).
//   0991-0997  STZ $F3 / LDA #E0 / STA $84 / RTS
static void sndSfxSet(CtAudio* a, uint8_t* m) {
  uint8_t cmd = (M8(m, BR_SOUND_CMD) == 0x70) ? 0x05 : 0x03;
  g_sndBlocks++;
  sndMark(a, "swap", 0x2F00);
  for (int attempt = 0; attempt < 8; attempt++) {
    ldRun(a, I_SEP + I_IMM8 + I_STA_BB); Wc(a, 3, 0x2F);                       // 0922 SEP / LDA #2F / STA $2143
    ldRun(a, I_IMM8 + I_STA_BB); Wc(a, 2, 0x00);                               // 0929 LDA #00 / STA $2142
    ldRun(a, I_LDA_DP + I_IMM8 + (cmd == 0x05 ? I_BR_NT + I_IMM8 + I_BR_T : I_BR_T + I_IMM8));   // 092E LDA $00 / CMP #70 / BNE / LDA #05 / BRA | LDA #03
    ldRun(a, I_STA_BB); Wc(a, 1, cmd);                                         // 093A STA $2141
    ldRun(a, I_LDA_DP + I_LDA_DP + I_JSR);                                     // 093D STA $86 / LDA $84 / JSR C7/09DA
    SM8(m, FR_SOUND_TOKEN, sndTok(a, M8(m, FR_SOUND_TOKEN))); g_sndUnits++;
    ldRun(a, I_LDA_DP + I_LDA_DP + I_CMP_BB);                                  // 0944 STA $84 / LDA $86 / CMP $2141
    if (Rc(a, 1) == cmd) { ldRun(a, I_BR_T); break; }                          // 094B BEQ ->0952
    ldRun(a, I_BR_NT + I_JSR + I_PHP + I_SEP + I_LDA_DP + I_STA_BB);           // 094D JSR C7/09EA: PHP / SEP / LDA $84 / STA $2140
    Wc(a, 0, M8(m, FR_SOUND_TOKEN));
    sndSpin(a, 0, M8(m, FR_SOUND_TOKEN), 1);                                // 09F2 CMP $2140 / BNE
    ldRun(a, I_IMM8 + I_LDA_DP + I_PLP + I_RTS + I_BR_T);                      // 09F7 LDA #E0 / STA $84 / PLP / RTS, 0950 BRA ->0922
    SM8(m, FR_SOUND_TOKEN, 0xE0);
  }
  int setB = M8(m, FR_SOUND_DRIVER_MODE) != 0;
  unsigned x = 0; const uint8_t* sfx = sndSfxData(a, setB, &x);
  ldRun(a, I_LDA_DP + (setB ? I_BR_T : I_BR_NT) + 2 * (5 * RA + I_LDA_DP) + 3 * (I_IMM8 + I_LDA_DP) + I_LDA_DP16 + I_IMM16);   // 0952-0970
  const uint8_t* p = sfx;
  do {
    for (int k = 0; k < 3; k++) { ldRun(a, I_LDA_DPIY_ROM + I_STA_BB); Wc(a, 1 + k, p[k]); ldRun(a, I_IMPL); }   // LDA [$12],Y / STA $214x / INY
    ldRun(a, I_LDA_DP + I_JSR);                                                // LDA $84 / JSR C7/09DA
    SM8(m, FR_SOUND_TOKEN, sndTok(a, M8(m, FR_SOUND_TOKEN)));
    x = (x - 3) & 0xFFFF;
    ldRun(a, I_LDA_DP + 3 * I_IMPL + (x ? I_BR_T : I_BR_NT));                  // STA $84 / DEX DEX DEX / BNE
    p += 3; g_sndUnits++; g_sndBytes += 3;
  } while (x);
  ldRun(a, I_LDA_DP + I_IMM8 + I_LDA_DP + I_RTS);                              // 0991 STZ $F3 / LDA #E0 / STA $84 / RTS
  SM8(m, FR_SOUND_EFFECT_SET_STALE, 0); SM8(m, FR_SOUND_TOKEN, 0xE0);
}
// $C7:08E3: command $70, the driver mode without a song. $1E01 non-zero = battle (set B), zero = field.
//   08E3  SEP / LDA $01 / CLC / ADC #FF / LDA #00 / ROL A   ; mode = ($1E01 != 0)
//   08ED  CMP $11 / BEQ ->091F                             ; already in that mode: nothing
//   08F1  STA $10 / STA $11
//   08F5  LDA #FE / STA $2140 / CMP $2140 / BNE            ; open, and wait for the echo
//   08FF  INC A / AND #7F / STA $84                        ; token 7F
//   0904  JSR C7/0922                                      ; the set
//   0907  LDA #E0 / LDX #0400 / STA $2141 / STA $2140      ; GO
//   0912  CMP $2140 / BEQ ->091A / DEX / BNE               ; up to $400 polls for the echo
//   091A  CMP $2140 / BEQ ->091A                           ; then until the driver moves off it
//   091F  JMP C7/0192
// The field posts it around a battle whose location sets $2A1F bit 6 (C0/1BD5 `70 01`, C0/1C7F `70 00`), e.g. the
// attract's demo battle.
static int sndMode70(CtAudio* a, uint8_t* m) {
  int mode = M8(m, BR_SOUND_CMD + 1) ? 1 : 0;
  ldRun(a, I_SEP + I_LDA_DP + I_IMPL + 2 * I_IMM8 + I_IMPL + I_LDA_DP);        // 08E3-08ED
  if (mode == (int)M8(m, FR_SOUND_MODE_LOADED)) { ldRun(a, I_BR_T + 3 * RA); return 0; }   // 08EF BEQ ->091F JMP
  ldRun(a, I_BR_NT + 2 * I_LDA_DP);                                            // 08F1 STA $10 / STA $11
  SM8(m, FR_SOUND_DRIVER_MODE, (unsigned)mode); SM8(m, FR_SOUND_MODE_LOADED, (unsigned)mode);
  ldRun(a, I_IMM8 + I_STA_BB); Wc(a, 0, 0xFE);                                 // 08F5 LDA #FE / STA $2140
  sndSpin(a, 0, 0xFE, 1);                                                   // 08FA CMP $2140 / BNE
  ldRun(a, I_IMPL + I_IMM8 + I_LDA_DP + I_JSR);                                // 08FF INC A / AND #7F / STA $84 / JSR
  SM8(m, FR_SOUND_TOKEN, 0x7F);
  sndSfxSet(a, m);
  ldRun(a, I_IMM8 + I_IMM16 + I_STA_BB); Wc(a, 1, 0xE0);                       // 0907 LDA #E0 / LDX #0400 / STA $2141
  ldRun(a, I_STA_BB); Wc(a, 0, 0xE0);                                          // 090F STA $2140
  if (a->c7.active) ldPoll400(a, 0xE0);                                        // 0912 CMP $2140 / BEQ / DEX / BNE
  else for (long c = 0; c < 0x400L * 16; c += ctStepCycles()) { if (R(a, 0) == 0xE0) break; step(a); }
  sndSpin(a, 0, 0xE0, 0);                                                   // 091A CMP $2140 / BEQ ->091A
  ldRun(a, 3 * RA);                                                            // 091F JMP C7/0192
  return 1;
}
// $C7:025A: the ARAM defragmenter, driver command $07 (audio_song_loader_verify.md sec. 2.1).
// An eviction zeroes $1E20[s] in place, so a live set can sit above a hole. The samples are in ARAM, so the SPC moves
// them: the 65816 opens command $07 once, then per move streams three words (the source's end, the destination base,
// the length) with one $C7:09DA handshake each, and the driver does the move.
// Note: the driver's acceptance is checked once, on the first move (`0290 LDA $0C / BNE` skips it later; $1E0C is a
// first-time flag). If $2141 no longer echoes $07 the ROM abandons the compaction and takes the rebuild path below.
// Returns 1 if the heap was compacted, 0 if the driver refused and the rebuild ran.
enum { TMP_SOUND_DEFRAG_CHECKED = 0x1E0C };   // the loader's scratch $0C: here non-zero once the driver's answer to command 07 has been looked at (C7/0264, 0290-0294)
static int sndDefrag(CtAudio* a, uint8_t* m) {
  ldRun(a, I_SEP + I_IMM8 + I_STA_BB); Wc(a, 1, 0x07);     // 025A SEP #20 / 025C LDA #07 / 025E STA $2141
  ldRun(a, I_IMM16 + I_LDA_DP16 + I_SEP);                  // 0261 LDY #0000 / 0264 STY $0C / 0266 REP #20
  SM16(m, TMP_SOUND_DEFRAG_CHECKED, 0);                 // 0264 STY $0C (16-bit STY, Y = 0)
  for (int y = 0; y < 0x20; y += 2) {                   // 02DB INY / INY / CPY #0020 / BNE ->0266
    ldRun(a, I_ABSY_W16 + I_BR_NT + 2 * I_IMPL + I_IMM16 + I_BR_T);   // 0268 LDA $1E20,Y / 026B BNE / (02DB INY INY CPY BNE)
    if (M16(m, FR_SOUND_RESIDENT_INSTR + y)) continue;   // 0268 / 026B BNE -- destination occupied
    int x = y;                                          // 026D TYX: search upward from here
    while (x < 0x20 && !M16(m, FR_SOUND_RESIDENT_INSTR + x)) x += 2;   // 0270-0279
    if (x >= 0x20) break;                               // 027B BRL ->0320 -- nothing left to move
    unsigned srcEnd = M16(m, FR_SOUND_INSTR_ARAM_START + x);   // 027E LDA $60,X (DP = $1E00)
    ldRun(a, 2 * I_IMPL + I_LDA_DPX16 + I_BR_NT + I_LDA_DPX16 + I_SEP + I_STA_BB); Wc(a, 2, (uint8_t)srcEnd);   // 026D TYX / 0270-0279 / 027E LDA $60,X / 0280 SEP / 0282 STA $2142
    ldRun(a, I_XBA + I_STA_BB); Wc(a, 3, (uint8_t)(srcEnd >> 8));                       // 0285 XBA / 0286 STA $2143
    ldRun(a, I_LDA_DP + I_JSR);                                                         // 0289 LDA $84 / 028B JSR
    SM8(m, FR_SOUND_TOKEN, sndTok(a, M8(m, FR_SOUND_TOKEN)));   // 0289-028E
    ldRun(a, I_LDA_DP + I_LDA_DP + I_BR_T);                                             // 028E STA $84 / 0290 LDA $0C / 0292 BNE
    g_sndUnits++;
    if (!M8(m, TMP_SOUND_DEFRAG_CHECKED)) {             // 0290 LDA $0C / 0292 BNE ->029D
      SM8(m, TMP_SOUND_DEFRAG_CHECKED, (uint8_t)(M8(m, TMP_SOUND_DEFRAG_CHECKED) + 1));   // 0294 INC $0C (8-bit)
      ldRun(a, -I_BR_T + I_BR_NT + I_INC_DP + I_IMM8 + I_CMP_BB);   // (0292 not taken) 0294 INC $0C / 0296 LDA #07 / 0298 CMP $2141
      if (Rc(a, 1) != 0x07) {                           // 0296 LDA #07 / 0298 CMP $2141 / BNE
        // 02E4: the driver refused command $07. Close the transfer with a zero word, then rebuild
        // the tables from the song's own set in ROM. The handshake's result is not stored back to
        // $1E84 here, as in the ROM.
        W(a, 2, 0x00); W(a, 3, 0x00);                   // 02E6-02EB
        sndTok(a, M8(m, FR_SOUND_TOKEN));               // 02EE LDA $84 / 02F0 JSR C7/09DA
        int xr = ((M8(m, FR_SOUND_DRIVER_READY) + 1) & 0xFF) << 5;   // 02F8 LDA $05 / INC A / AND #00FF / ASL x5
        for (int yr = 0x20; yr > 0; yr -= 2, xr -= 2) { // 031A DEX / DEX / DEY / DEY / BNE
          unsigned v = 0;                               // 0304 LDA $C70E0F,X: the song's own instrument list
          if (a->snd) {                                 //   (word xr/2 - 1 of the set $C7:0E11 + ($05 + 1) * 32 - 32)
            const uint8_t* set = xr >= 2 ? CtAudioInstrSet(a, (xr >> 5) - 1) : NULL;
            int w = ((xr - 2) & 0x1F) >> 1;
            if (set) v = (unsigned)(set[2 * w] | (set[2 * w + 1] << 8));
          } else {
            long tp = (long)ROM_SND_INSTR_SETS_M2 + xr;
            v = (tp + 2 <= a->romLen) ? (unsigned)(a->rom[tp] | (a->rom[tp + 1] << 8)) : 0;
          }
          SM16(m, FR_SOUND_SONG_INSTR - 2 + yr, v);     // 0308
          SM16(m, FR_SOUND_INSTR_TO_LOAD - 2 + yr, v);   // 030B
          SM16(m, FR_SOUND_RESIDENT_INSTR - 2 + yr, 0);   // 0311
          SM16(m, FR_SOUND_RESIDENT_LENGTH - 2 + yr, 0);   // 0314
          SM16(m, FR_SOUND_INSTR_ARAM_START + yr, 0);   // 0317
        }
        SM8(m, FR_SOUND_TOKEN, 0xE0);                   // 0320-0324
        return 0;
      }
    }
    unsigned base = M16(m, FR_SOUND_INSTR_ARAM_START + y);   // 02A6 LDA $1E60,Y: the destination base
    SM16(m, FR_SOUND_RESIDENT_INSTR + y, M16(m, FR_SOUND_RESIDENT_INSTR + x));   // 029F / 02A1: move the id down
    SM16(m, FR_SOUND_RESIDENT_INSTR + x, 0);            // 02A4 STZ $20,X: free the source
    ldRun(a, I_SEP + I_LDA_DPX16 + I_ABSY_W16 + I_LDA_DPX16 + I_ABSY_W16 + I_SEP + I_STA_BB); Wc(a, 2, (uint8_t)base);   // 029D REP / 029F LDA $20,X / 02A1 STA / 02A4 STZ / 02A6 LDA $1E60,Y / 02A9 SEP / 02AB STA $2142
    ldRun(a, I_XBA + I_STA_BB); Wc(a, 3, (uint8_t)(base >> 8));                         // 02AE XBA / 02AF STA $2143
    SM16(m, FR_SOUND_INSTR_ARAM_START + 2 + y, base + M16(m, FR_SOUND_RESIDENT_LENGTH + x));   // 02B5 CLC / ADC $40,X / 02B8 STA $1E62,Y
    ldRun(a, I_XBA + I_SEP + I_IMPL + I_LDA_DPX16 + I_ABSY_W16 + I_SEP + I_LDA_DP + I_JSR);   // 02B2 XBA / REP / CLC / ADC $40,X / STA $1E62,Y / SEP / LDA $84 / JSR
    SM8(m, FR_SOUND_TOKEN, sndTok(a, M8(m, FR_SOUND_TOKEN)));   // 02BD-02C2
    g_sndUnits++;
    unsigned lenx = M16(m, FR_SOUND_RESIDENT_LENGTH + x);   // 02C6 LDA $40,X
    if (sndLoadTrace()) fprintf(stderr, "[loadtrace] defrag move %u bytes, clock %.2f f\n", M16(m, FR_SOUND_RESIDENT_LENGTH + x), (double)a->c7.clk / 357368.0);
    g_sndMovedBytes += (long)lenx;
    SM16(m, FR_SOUND_RESIDENT_LENGTH + y, lenx);        // 02C8 STA $1E40,Y
    ldRun(a, I_LDA_DP + I_SEP + I_LDA_DPX16 + I_ABSY_W16 + I_SEP + I_STA_BB); Wc(a, 2, (uint8_t)lenx);   // 02C2 STA $84 / REP / 02C6 LDA $40,X / 02C8 STA $1E40,Y / SEP / 02CD STA $2142
    ldRun(a, I_XBA + I_STA_BB); Wc(a, 3, (uint8_t)(lenx >> 8));                         // XBA / 02D1 STA $2143
    ldRun(a, I_LDA_DP + I_JSR);                                                         // 02D4 LDA $84 / JSR
    SM8(m, FR_SOUND_TOKEN, sndTok(a, M8(m, FR_SOUND_TOKEN)));   // 02D4-02D9
    ldRun(a, I_LDA_DP);                                                                 // 02D9 STA $84
    g_sndUnits++;
  }
  SM8(m, FR_SOUND_TOKEN, 0xE0);                         // 0320 SEP #20 / LDA #E0 / STA $84
  return 1;
}
// $C7:03EF: the cmd-$02 pushes use a different unit from the cmd-$03 streams ($C7:06CD): two bytes per handshake,
// $2141 then $2142, with $2143 untouched.
static void sndStream2(CtAudio* a, uint8_t* m, const uint8_t* src, int n) {
  if (sndLoadTrace()) fprintf(stderr, "[loadtrace] stream2 %d bytes -> %d units\n", n, (n + 1) / 2);
  ldRun(a, I_IMM16);                                                   // 03EC LDX #0000
  for (int x = 0; x < n; x += 2) {
    ldRun(a, I_ABSX_W8_X16 + I_STA_BB); Wc(a, 1, src[x]);             // 03EF LDA $1F80,X / 03F2 STA $2141
    ldRun(a, I_ABSX_W8_X16 + I_STA_BB); Wc(a, 2, src[x + 1]);         // 03F5 LDA $1F81,X / 03F8 STA $2142
    ldRun(a, I_LDA_DP + I_JSR);                                        // 03FB LDA $84 / 03FD JSR C7/09DA
    SM8(m, FR_SOUND_TOKEN, sndTok(a, M8(m, FR_SOUND_TOKEN)));
    ldRun(a, I_LDA_DP + 2 * I_IMPL + I_IMM16 + (x + 2 < n ? I_BR_T : I_BR_NT));   // 0400 STA $84 / INX INX / CPX #0040 / BNE
    g_sndUnits++; g_sndBytes += 2;
  }
  ldRun(a, I_IMM8 + I_LDA_DP);                                         // 0409 LDA #E0 / STA $84
  SM8(m, FR_SOUND_TOKEN, 0xE0);
}
// C7/0431-0459 / C7/047F-04A7: a 16-slot parameter block: `LDY #0000`, then per slot REP / LDA $1F00,Y / DEC A / ASL A /
// TAX / LDA $C70C20|$C70C9C,X / SEP / STA $2141 / XBA / STA $2142 and the handshake, INY INY / CPY #0020 / BNE; LDA #E0 /
// STA $84. (`src` = the 16 words those reads produce, the caller's.)
static void sndParamStream(CtAudio* a, uint8_t* m, const uint8_t* src) {
  if (sndLoadTrace()) fprintf(stderr, "[loadtrace] param 32 bytes -> 16 units\n");
  ldRun(a, I_IMM16);                                                   // LDY #0000
  for (int k = 0; k < 16; k++) {
    ldRun(a, I_SEP + I_ABSX_W16_X16 + 3 * I_IMPL + I_LONGX_ROM16 + I_SEP + I_STA_BB); Wc(a, 1, src[k * 2]);
    ldRun(a, I_XBA + I_STA_BB); Wc(a, 2, src[k * 2 + 1]);
    ldRun(a, I_LDA_DP + I_JSR);
    SM8(m, FR_SOUND_TOKEN, sndTok(a, M8(m, FR_SOUND_TOKEN)));
    ldRun(a, I_LDA_DP + 2 * I_IMPL + I_IMM16 + (k < 15 ? I_BR_T : I_BR_NT));   // STA $84 / INY INY / CPY #0020 / BNE
    g_sndUnits++; g_sndBytes += 2;
  }
  ldRun(a, I_IMM8 + I_LDA_DP);                                         // LDA #E0 / STA $84
  SM8(m, FR_SOUND_TOKEN, 0xE0);
}
// $C7:0A12: the echo-buffer cull. From slot 0 up, the first resident whose end high byte has reached the new ESA page is
// evicted, and everything from there to slot $1F is cleared. On the clock: `LDA $63,X / BEQ ->0A37` (an empty slot ends
// the walk), `CMP $F2 / BCS ->0A29`, `INX INX / CPX #0020 / BNE`; then `STA $20,X / STA $40,X / STA $62,X / INX /
// CPX #0020 / BNE` zeroes the three tables byte by byte.
static void sndCull(CtAudio* a, uint8_t* m) {
  unsigned esa = M8(m, FR_SOUND_ECHO_START_PAGE);
  ldRun(a, I_PHP + I_SEP + I_IMM16);                                     // 0A12 PHP / SEP #20 / LDX #0000
  for (int s = 0; s < 16; s++) {
    unsigned end = M8(m, FR_SOUND_INSTR_ARAM_START + 3 + s * 2);      // $1E60[s+1] high byte = this sample's end
    ldRun(a, I_LDA_DPX);                                                 // 0A18 LDA $63,X
    if (!end) { ldRun(a, I_BR_T + I_PLP + I_RTS); return; }              // 0A1A BEQ ->0A37 / PLP / RTS
    ldRun(a, I_BR_NT + I_LDA_DP);                                        // 0A1C CMP $F2
    if (end >= esa) {
      ldRun(a, I_BR_T + I_IMM8);                                         // 0A1E BCS ->0A29 / LDA #00
      for (int x = s * 2; x < 0x20; x++) ldRun(a, 3 * I_LDA_DPX + I_IMPL + I_IMM16 + (x < 0x1F ? I_BR_T : I_BR_NT));
      for (int k = s; k < 16; k++) {
        SM16(m, FR_SOUND_RESIDENT_INSTR + k * 2, 0); SM16(m, FR_SOUND_RESIDENT_LENGTH + k * 2, 0);
        SM16(m, FR_SOUND_INSTR_ARAM_START + 2 + k * 2, 0);
      }
      ldRun(a, I_PLP + I_RTS);                                           // 0A37 PLP / RTS
      return;
    }
    ldRun(a, I_BR_NT + 2 * I_IMPL + I_IMM16 + (s < 15 ? I_BR_T : I_BR_NT));   // 0A20 INX INX / CPX #0020 / BNE
  }
  ldRun(a, I_BR_T + I_PLP + I_RTS);                                      // 0A27 BRA ->0A37
}

// The loader proper. `cmd` is the mailbox command ($10/$11/$14/$15); `m` is the engine's $7E page.
// Returns 1 when the song was loaded, 0 when the driver aborted it ($C7:0A80) or the load hit an
// unported boundary, -1 on a structural refusal. Blocking, as in the ROM.
int CtAudioLoadSong(CtAudio* a, uint8_t* m, int songId, uint8_t cmd) {
  if (!a || !a->ready || !m || (!a->rom && !a->snd)) return -1;   // m == NULL is a real case: the overworld has no VM
  g_sndUnits = g_sndBytes = g_sndBlocks = 0; a->loadSpc = 0; g_sndSettleCycles = 0; g_sndMovedBytes = 0;
  int nsong = CtAudioSongCount(a);
  if (songId < 0 || songId >= nsong) return -1;                 // $C7:01A5 CMP $C70AE9 / BCS -> drop
  // The ROM's loader reads its inputs from the mailbox (the id at C7/01A3 and C7/0A64 `LDA $01`, the command at C7/0737
  // and C7/0A69 `LDA $00`), so they are staged there for callers that did not post the page (the driver fuzz).
  SM8(m, BR_SOUND_CMD, cmd); SM8(m, BR_SOUND_CMD + 1, (unsigned)songId);
  ldRun(a, I_SEP + I_LDA_DP + 30 + I_BR_NT + I_JSR);              // $01A1-$01AB: SEP, LDA $01, CMP $C70AE9, BCS, JSR C7/0734

  // ---- $C7:0734: bit 2 for cmd >= $14, else the song-exception scan ----
  // The scan runs even though rom[$C7:0AD8] starts with $FF on this ROM (the list ends at once).
  { int walked = 0, hit = cmd >= 0x14 ? 1 : sndExceptionWalk(a, songId, &walked);
    ldRun(a, I_PHP + I_SEP + I_LDA_DP + I_IMM8);                   // 0734 PHP / SEP #20 / LDA $00 / CMP #14
    if (cmd >= 0x14) ldRun(a, I_BR_T);                             // 073B BCS ->074D
    else ldRun(a, I_BR_NT + I_IMM16 + walked * (30 + I_BR_NT + I_LDA_DP + I_BR_NT + I_IMPL + I_BR_T)   // 073D LDX; per entry LDA long,X / BMI / CMP $01 / BEQ / INX / BRA
               + 30 + (hit ? I_BR_NT + I_LDA_DP + I_BR_T : I_BR_T));   // the entry that stops it: the match (BEQ) or the end (BMI)
    if (hit) { ldRun(a, I_IMM8 + 2 * I_LDA_DP); SM8(m, BR_SOUND_CMD, M8(m, BR_SOUND_CMD) | 4); }   // 074D LDA #04 / ORA $00 / STA $00
    ldRun(a, I_PLP + I_RTS); }                                     // 0753 PLP / RTS

  // ---- $C7:0A39: the record, the echo-delay switch, the port block, the token seed, the abort ----
  int edl = 0, scalar = 0;
  CtAudioSongRecord(a, songId, &edl, &scalar);
  SM8(m, BR_SOUND_CMD + 2, scalar);
  SM8(m, BR_SOUND_CMD + 3, edl);
  ldRun(a, I_JSR + I_PHP + I_SEP + I_LDA_DP16 + I_IMM16 + 2 * I_IMPL + I_SEP + 2 * (30 + I_LDA_DP) + I_IMM8);   // 01AE JSR C7/0A39: 0A39-0A51, the record's 12
  ldRun(a, I_LDA_DP);                                              // $0A53 CMP $F0
  if (edl != (int)M8(m, FR_SOUND_ECHO_DELAY)) {                 // $0A53 CMP $F0, before the port block
    ldRun(a, I_BR_NT + I_JSR + I_PHP + I_SEP + I_LDA_DP + 3 * I_IMPL + I_IMM8 + 3 * I_IMPL + I_LDA_DP + I_JSR);   // 0A55 BEQ / JSR C7/09FD: 09FD-0A0D, the ESA page
    SM8(m, FR_SOUND_ECHO_DELAY, edl);
    SM8(m, FR_SOUND_ECHO_START_PAGE, (0xF1 - edl * 8) & 0xFF);   // ESA page; buffer = [ESA*$100,$F100)
    sndCull(a, m);                                                 // $0A0D JSR C7/0A12, the cull's slot walk
    ldRun(a, I_PLP + I_RTS);                                       // 0A10 PLP / RTS
  } else ldRun(a, I_BR_T);                                         // 0A55 BEQ ->0A5A
  for (int attempt = 0; ; attempt++) {                          // $0A5A, resent unboundedly on timeout
    ldRun(a, I_LDA_DP + I_STA_BB); Wc(a, 3, M8(m, BR_SOUND_CMD + 3));   // 0A5A LDA $03 / 0A5C STA $2143
    ldRun(a, I_LDA_DP + I_STA_BB); Wc(a, 2, M8(m, BR_SOUND_CMD + 2));   // 0A5F / 0A61
    ldRun(a, I_LDA_DP + I_STA_BB); Wc(a, 1, M8(m, BR_SOUND_CMD + 1));   // 0A64 / 0A66
    ldRun(a, I_LDA_DP + I_STA_BB); Wc(a, 0, M8(m, BR_SOUND_CMD));   // 0A69 LDA $00 / 0A6B STA $2140
    ldRun(a, I_IMM16);                                             // 0A6E LDX #0400
    int ok = 0;
    if (a->c7.active) ok = ldPoll400(a, M8(m, BR_SOUND_CMD));      // 0A71 CMP $2140 / BEQ / DEX / BNE
    else for (long c = 0; c < 0x400L * 16; c += ctStepCycles()) { if (R(a, 0) == M8(m, BR_SOUND_CMD)) { ok = 1; break; } step(a); }   // 0x400 polls x 16 cycles, as a cycle budget
    if (ok || attempt > (a->c7.active ? 255 : 16)) break;          // the ROM's loop is unbounded; the clocked one allows ~16 frames
    ldRun(a, I_BR_T);                                              // 0A79 BRA ->0A5A
  }
  ldRun(a, I_IMPL + I_IMM8 + I_LDA_DP + I_LDA_BB);                 // 0A7B INC A / AND #7F / STA $84 / 0A80 LDA $2141 (then BPL)
  SM8(m, FR_SOUND_TOKEN, (uint8_t)((M8(m, BR_SOUND_CMD) + 1) & 0x7F));   // $0A7B the token seed
  if (Rc(a, 1) & 0x80) {                                        // $0A80 the driver refused the song
    uint8_t t = M8(m, FR_SOUND_TOKEN);
    if (a->c7.active) {                                            // C7/0A85-0A8E: `DEC A / CMP $2140 / BEQ` waits while the old
      ldRun(a, I_BR_NT + I_LDA_DP + I_STA_BB); Wc(a, 0, t);        //   echo stands (until the driver's timer routine writes its
      ldRun(a, I_IMPL);                                            //   port 0, SPC $02DD), on the clock; unclocked callers step the SPC
      sndSpin(a, 0, (uint8_t)(t - 1), 0);
    } else {
      W(a, 0, t);
      for (long i = 0; i < SPIN_LIMIT && R(a, 0) == (uint8_t)(t - 1); i++) step(a);
    }
    SM8(m, BR_SOUND_CMD, 0);                                    // $1E05 is not set on this path
    return 0;
  }
  ldRun(a, I_BR_T + I_PLP + I_RTS + 2 * I_LDA_DP);                 // 0A83 BPL ->0A96 / PLP / RTS; 01B1 LDA $01 / STA $05
  SM8(m, FR_SOUND_DRIVER_READY, (unsigned)songId);              // $01B3: busy, and the id register

  // ---- $C7:01B5-$0375: the instrument-set diff ----
  // Charged instruction by instruction as the port walks the same tables (the loops have the ROM's shape). The resident
  // search dominates: up to 16 x 16 compares at 88 cycles each (song_load_freeze.md sec. 6).
  ldRun(a, I_SEP + I_IMM16 + 16 * (40 + 40 + 2 * I_IMPL + I_BR_T) - I_BR_T + I_BR_NT);   // 01B5-01C2: zero $1F00/$1F20 (STZ abs,X x2, DEX DEX, BNE) x16
  for (int k = 0; k < 16; k++) { SM16(m, FR_SOUND_SONG_INSTR + k * 2, 0); SM16(m, FR_SOUND_INSTR_TO_LOAD + k * 2, 0); }
  int lastOcc = -1;
  for (int s = 0; s < 16; s++) if (M16(m, FR_SOUND_RESIDENT_INSTR + s * 2)) lastOcc = s;
  ldRun(a, I_IMM16 + (lastOcc >= 0 ? (15 - lastOcc) * 88 + 34 + I_BR_T : 16 * 88 - I_BR_T + I_BR_NT)   // 01C4-01CE: the topmost resident, from slot 15 down (LDA abs,Y / BNE / DEY DEY / BNE)
        + I_LDA_DP16 + 2 * (I_IMM16 + I_LDA_DP16) + I_LDA_DP16 + 18 + 3 * I_IMPL + I_IMPL + 18 + I_LDA_DP16);   // 01D0-01E8: STY $0C, the two staging pointers, the set's end index
  const uint8_t* set = CtAudioInstrSet(a, songId);
  int nset = 0, ntl = 0;
  for (int k = 0; k < 16 && set; k++) {
    unsigned id = (unsigned)(set[k * 2] | (set[k * 2 + 1] << 8));
    ldRun(a, 30 + I_BR_NT);                                        // 01EA LDA $C70E11,X / 01EE BEQ
    if (!id) { ldRun(a, I_BR_T - I_BR_NT); break; }                // the list is zero-terminated
    SM16(m, FR_SOUND_SONG_INSTR + nset * 2, id); nset++;
    ldRun(a, 44 + 2 * 50 + I_LDA_DP16 + I_BR_NT);                  // 01F0 STA ($12) / INC $12 x2 / 01F6 LDY $0C / 01F8 BEQ
    int resident = 0;
    for (int s = lastOcc; s >= 0; s--) { ldRun(a, 34); if (M16(m, FR_SOUND_RESIDENT_INSTR + s * 2) == id) { resident = 1; ldRun(a, I_BR_T); break; } ldRun(a, I_BR_NT + 2 * I_IMPL + (s ? I_BR_T : I_BR_NT)); }   // 01FA CMP $1E1E,Y / BEQ / DEY DEY / BNE
    if (!resident) { SM16(m, FR_SOUND_INSTR_TO_LOAD + ntl * 2, id); ntl++; ldRun(a, 44 + 2 * 50); }   // only missing ones are loaded: 0203 STA ($14) / INC $14 x2
    ldRun(a, 2 * I_IMPL + I_LDA_DP16 + I_BR_T);                    // 0209 INX INX / CPX $0E / BNE ->01EA
  }
  ldRun(a, 34 + (ntl ? I_BR_T + I_SEP + I_IMM16 : I_BR_NT + 18));  // 020F LDA $1F20 / BNE ->0217 (else JMP C7/037B)
  if (ntl) {
    for (int s = 0; s < 16; s++) {                              // evict anything the song does not use
      unsigned id = M16(m, FR_SOUND_RESIDENT_INSTR + s * 2);
      ldRun(a, I_LDA_DPX16 + I_BR_NT);                             // 021C LDA $20,X / 021E BEQ
      if (!id) { ldRun(a, I_BR_T - I_BR_NT); break; }
      int used = 0; ldRun(a, I_IMM16);                             // 0220 LDY #0000
      for (int k = 0; k < 16; k++) { ldRun(a, 34); if (M16(m, FR_SOUND_SONG_INSTR + k * 2) == id) { used = 1; ldRun(a, I_BR_T); break; } ldRun(a, I_BR_NT + 2 * I_IMPL + I_IMM16 + (k < 15 ? I_BR_T : I_BR_NT)); }   // 0223 CMP $1F00,Y / BEQ / INY INY / CPY / BNE (the ROM walks all 16 slots)
      if (!used) { SM16(m, FR_SOUND_RESIDENT_INSTR + s * 2, 0); ldRun(a, I_LDA_DPX16); }   // 022F STZ $20,X: the id only; $1E40 keeps its length (the append or 0367 rewrites it)
      ldRun(a, 2 * I_IMPL + I_IMM16 + (s < 15 ? I_BR_T : I_BR_NT));   // 0231 INX INX / CPX #0020 / BNE
    }
    int firstFree = 0;
    while (firstFree < 16 && M16(m, FR_SOUND_RESIDENT_INSTR + firstFree * 2)) firstFree++;
    ldRun(a, I_IMM16 + firstFree * (I_LDA_DPX16 + I_BR_NT + 2 * I_IMPL + I_IMM16 + I_BR_T) + (firstFree < 16 ? I_LDA_DPX16 + I_BR_T : 0) + I_LDA_DP16);   // 0238-0246: the first free slot, STX $0C
    int lastOcc2 = -1;
    for (int s = 0; s < 16; s++) if (M16(m, FR_SOUND_RESIDENT_INSTR + s * 2)) lastOcc2 = s;
    ldRun(a, I_IMM16 + (lastOcc2 >= 0 ? (15 - lastOcc2) * 88 + I_LDA_DPX16 + I_BR_T : 16 * 88 - I_BR_T + I_BR_NT) + I_LDA_DP16 + I_BR_NT);   // 0248-0255: the topmost resident from slot 15 down, CPX $0C / BNE
    if (firstFree != lastOcc2 + 1) {
      // $C7:0250: a hole below a live entry. The ROM compacts the heap through driver command $07
      // before appending; two songs in a row are enough to reach this (load $10 then $01).
      if (!sndDefrag(a, m)) {
        // The driver refused command $07 and sndDefrag rebuilt the tables from ROM. There is no
        // heap left to append into, so report and stop.
        fprintf(stderr, "[audio] song $%02X: the driver refused command $07; tables rebuilt, load"
                        " abandoned\n", songId);
        SM8(m, FR_SOUND_DRIVER_READY, 0xE0); SM8(m, BR_SOUND_CMD, 0);
        return 0;
      }
      // The compaction moved every live entry down, so the append cursor is found again.
      firstFree = 0;
      while (firstFree < 16 && M16(m, FR_SOUND_RESIDENT_INSTR + firstFree * 2)) firstFree++;
    } else ldRun(a, 18);                                           // 0257 JMP C7/0326
    // $C7:0326-$033F: the append prologue: SEP / STZ $0A / LDX #0000, the first slot whose low byte is 0 (`LDA $20,X` with
    // M=8 / BEQ / INX INX / CPX #0020 / BNE); none -> 0338 `LDA #00 / STA $1F,X / DEX / BNE` clears $1E20-$1E3F and X = 0.
    SM8(m, FR_SOUND_SCRATCH_0A, 0);
    firstFree = 0;
    while (firstFree < 16 && M8(m, FR_SOUND_RESIDENT_INSTR + firstFree * 2)) firstFree++;
    ldRun(a, I_SEP + I_LDA_DP + I_IMM16 + firstFree * (I_LDA_DPX + I_BR_NT + 2 * I_IMPL + I_IMM16 + I_BR_T));
    if (firstFree < 16) ldRun(a, I_LDA_DPX + I_BR_T);
    else { ldRun(a, I_BR_NT - I_BR_T + I_IMM8 + 0x20 * (I_LDA_DPX + I_IMPL + I_BR_T) - I_BR_T + I_BR_NT);
           for (int x = 0x20; x > 0; x--) SM8(m, FR_SOUND_RESIDENT_INSTR - 1 + x, 0);
           firstFree = 0; }
    ldRun(a, I_IMM16);                                             // 033F LDY #0000
    int k = 0;
    for (; k < ntl; k++) {                                      // $C7:0342 append
      unsigned id = M16(m, FR_SOUND_INSTR_TO_LOAD + k * 2);
      int len = 0;
      const uint8_t* blk = CtAudioSampleBlock(a, (int)id, &len);
      ldRun(a, I_SEP + I_ABSX_W16_X16 + I_BR_NT + I_LDA_DPX16 + 2 * I_LDA_DP16 + I_JSR);   // 0342 REP / LDA $1F20,Y / BEQ / STA $20,X / STX $1C / STY $1E / JSR C7/0655
      if (!blk || firstFree >= 16) break;
      unsigned base = M16(m, FR_SOUND_INSTR_ARAM_START + firstFree * 2);
      SM16(m, FR_SOUND_RESIDENT_INSTR + firstFree * 2, id);
      SM16(m, FR_SOUND_RESIDENT_LENGTH + firstFree * 2, (unsigned)len);
      SM16(m, FR_SOUND_INSTR_ARAM_START + 2 + firstFree * 2, base + (unsigned)len);   // = $1E60[slot+1], the fence
      sndCmdBlk(a, m, base, 0x03);
      sndStream(a, m, blk, len, SND_SAMPLE);
      firstFree++;
      ldRun(a, 2 * I_LDA_DP16 + 4 * I_IMPL + I_IMM16 + (k < 15 ? I_BR_T : I_BR_NT));   // 0352 LDX $1C / LDY $1E / INY INY INX INX / CPY #0020 / BNE ->0342
    }
    if (k < 16) {                                               // 0342 REP / LDA $1F20,Y / BEQ ->0361: the list's zero entry
      ldRun(a, I_SEP + I_ABSX_W16_X16 + I_BR_T + I_SEP + I_LDA_DPX16 + I_LDA_DP16);   // 0361 REP / LDA $60,X / STA $F6
      for (int x = firstFree * 2; x < 0x20; x += 2) {           // 0367 LDA #0000 / STA $62,X / STA $40,X / INX INX / CPX #0020 / BNE
        SM16(m, FR_SOUND_INSTR_ARAM_START + 2 + x, 0); SM16(m, FR_SOUND_RESIDENT_LENGTH + x, 0);
        ldRun(a, I_IMM16 + 2 * I_LDA_DPX16 + 2 * I_IMPL + I_IMM16 + (x + 2 < 0x20 ? I_BR_T : I_BR_NT));
      }
    } else ldRun(a, I_BR_T);                                       // 035F BRA ->0375 (all sixteen loaded)
    ldRun(a, I_SEP + I_IMM8 + I_LDA_DP);                           // 0375 SEP / LDA #E0 / STA $84
    SM16(m, FR_SOUND_ARAM_NEXT_FREE, M16(m, FR_SOUND_INSTR_ARAM_START + firstFree * 2));   // the heap high-water mark
  }

  // ---- $C7:037B-$03C6: the DSP sample directory, staged at $1F80 then pushed to ARAM $1E80 ----
  // `REP / LDA #1F80 / STA $12 / LDX #0000`; per song slot X: `LDA $1F00,X / BEQ ->03C8` (the first empty slot ends the
  // build), the resident search `LDY #0000 / CMP $1E20,Y / BEQ / INY INY / CPY #0040 / BNE` (32 words: the ids and the
  // lengths after them); found -> 039E the slot's start `$1E60,Y` and start + the loop offset `$C70BA4 + (id-1)*2`; not
  // found -> 0399 two zeros; both `STA ($12)` with the pointer stepped 4.
  ldRun(a, I_SEP + I_IMM16 + I_LDA_DP16 + I_IMM16);
  { unsigned ptr = FR_SOUND_SAMPLE_DIR_STAGE;
    for (int x = 0; x < 0x20; x += 2) {
      unsigned id = M16(m, FR_SOUND_SONG_INSTR + x);
      ldRun(a, I_ABSX_W16_X16);                                    // 0385 LDA $1F00,X
      if (!id) { ldRun(a, I_BR_T); break; }                        // 0388 BEQ ->03C8
      ldRun(a, I_BR_NT + I_IMM16);                                 // 038A LDY #0000
      int y = 0, found = 0;
      for (; y < 0x40; y += 2) {
        ldRun(a, I_ABSX_W16_X16);                                  // 038D CMP $1E20,Y
        if (M16(m, FR_SOUND_RESIDENT_INSTR + y) == id) { found = 1; ldRun(a, I_BR_T); break; }
        ldRun(a, I_BR_NT + 2 * I_IMPL + I_IMM16 + (y + 2 < 0x40 ? I_BR_T : I_BR_NT));
      }
      if (found) {
        unsigned base = M16(m, FR_SOUND_INSTR_ARAM_START + y);
        unsigned loop = sndInstrWord(a, id, 0);
        SM16(m, ptr, base); SM16(m, ptr + 2, (base + loop) & 0xFFFF);
        ldRun(a, I_PHX16 + 3 * I_IMPL + I_ABSX_W16_X16 + I_STA_DPI16 + 2 * I_INC_DP16 + I_IMPL + I_LONGX_ROM16 + I_STA_DPI16
              + I_PLX16 + I_BR_T);                              // 039E PHX / DEC / ASL / TAX / LDA $1E60,Y / STA ($12) / INC $12 x2 / CLC / ADC / STA ($12) / PLX / BRA
      } else {
        SM16(m, ptr, 0); SM16(m, ptr + 2, 0);
        ldRun(a, I_IMM16 + I_BR_T + 2 * I_STA_DPI16 + 2 * I_INC_DP16);   // 0399 LDA #0000 / BRA / 03B5 STA ($12) / INC $12 x2 / STA ($12)
      }
      ptr += 4;
      ldRun(a, 2 * I_INC_DP16 + 2 * I_IMPL + I_IMM16 + (x + 2 < 0x20 ? I_BR_T : I_BR_NT));   // 03BD INC $12 x2 / INX INX / CPX #0020 / BNE
    }
  }
  sndHeadLit(a, m, 0x1E80, 0x02, I_SEP); sndStream2(a, m, m + FR_SOUND_SAMPLE_DIR_STAGE, 0x40);   // 03C8 SEP / the head / 03EC the stream

  // ---- $C7:040D / $045B: the two 16-slot parameter blocks ----
  // $C7:0431 / $047F walk $1F00 (the song's instrument list, not the $1E20 residency slots) and push two bytes per
  // handshake. An empty entry gives X = 0xFFFE (`LDA $1F00,Y / DEC A / ASL A / TAX`), so the long,X read wraps into
  // bank $C8 and returns the bytes at $C8:0C1E / $C8:0C9A (sndInstrWord reads them).
  { uint8_t buf[32];
    for (int k = 0; k < 16; k++) {
      unsigned id = M16(m, FR_SOUND_SONG_INSTR + k * 2);
      unsigned v = sndInstrWord(a, id, 1);
      buf[k * 2] = (uint8_t)v; buf[k * 2 + 1] = (uint8_t)(v >> 8);
    }
    sndHeadLit(a, m, 0x1F40, 0x02, I_SEP); sndParamStream(a, m, buf);
    for (int k = 0; k < 16; k++) {
      unsigned id = M16(m, FR_SOUND_SONG_INSTR + k * 2);
      unsigned v = sndInstrWord(a, id, 2);
      buf[k * 2] = (uint8_t)v; buf[k * 2 + 1] = (uint8_t)(v >> 8);
    }
    sndHeadLit(a, m, 0x1FC0, 0x02, I_SEP); sndParamStream(a, m, buf);
  }

  // ---- $C7:04A9-04BE: the first instrument's slot, doubled -> $FC ----
  // `LDA $1F00 / BNE` (M=8: the low byte; zero -> JMP C7/04C0), `LDX #0020`, `CMP $1E,X / BEQ / DEX DEX / BNE` from slot 15
  // down on the low bytes, then `DEX DEX / STX $FC`: the slot x 2, or $FFFE when nothing matched (X ran out at 0).
  ldRun(a, I_ABSX_W8);                                             // 04A9 LDA $1F00 (abs, M=8: 26)
  if (!M8(m, FR_SOUND_SONG_INSTR)) ldRun(a, I_BR_NT + 18);         // 04AE JMP C7/04C0
  else {
    ldRun(a, I_BR_T + I_IMM16);                                    // 04AC BNE / 04B1 LDX #0020
    int x = 0x20;
    for (;;) {
      ldRun(a, I_LDA_DPX);                                         // 04B4 CMP $1E,X
      if (M8(m, FR_SOUND_RESIDENT_INSTR - 2 + x) == M8(m, FR_SOUND_SONG_INSTR)) { ldRun(a, I_BR_T); break; }
      x -= 2; ldRun(a, I_BR_NT + 2 * I_IMPL + (x ? I_BR_T : I_BR_NT));
      if (!x) break;
    }
    x = (x - 2) & 0xFFFF;
    ldRun(a, 2 * I_IMPL + I_LDA_DP16);                             // 04BC DEX DEX / STX $FC
    SM16(m, FR_SOUND_FIRST_INSTR_SLOT, (unsigned)x);
  }

  // ---- $C7:04C0: the driver mode, and the $2F00 block swap it forces ----
  // SEP / LDA $10 / CLC / ADC #FF / LDA #00 / ROL (A = $10 != 0) / CMP $11 / BEQ ->04D4 | STA $10 / STA $11 / INC $F3;
  // 04D4 LDA $F3 / BEQ ->04DB | JSR C7/0922.
  { int mode = M8(m, FR_SOUND_DRIVER_MODE) ? 1 : 0;
    ldRun(a, I_SEP + I_LDA_DP + 3 * I_IMPL + I_IMM8 + I_LDA_DP);
    if (mode != (int)M8(m, FR_SOUND_MODE_LOADED)) { SM8(m, FR_SOUND_DRIVER_MODE, (unsigned)mode); SM8(m, FR_SOUND_MODE_LOADED, (unsigned)mode);
                                      SM8(m, FR_SOUND_EFFECT_SET_STALE, M8(m, FR_SOUND_EFFECT_SET_STALE) + 1); ldRun(a, I_BR_NT + 2 * I_LDA_DP + I_INC_DP); }
    else ldRun(a, I_BR_T);
    ldRun(a, I_LDA_DP);
    if (M8(m, FR_SOUND_EFFECT_SET_STALE)) { ldRun(a, I_BR_NT + I_JSR); sndSfxSet(a, m); }   // 04D8 JSR C7/0922 (it clears $F3 itself, 0991)
    else ldRun(a, I_BR_T); }

  // ---- $C7:04DB: the sequence -> ARAM $2000 ----
  // The head (04DB SEP, the literal $2000 / 03), then 04FF-0525: REP / LDA $05 / AND #00FF / STA $82 / ASL / CLC / ADC $82
  // / TAX / SEP, the pointer from $C7:0D18,X (LDA long,X / STA dp, three bytes), LDY $12 / STZ $12 / STZ $13; the size word
  // and the BPL loop in sndStream.
  { int n = 0; const uint8_t* seq = CtAudioSeqBlock(a, songId, &n);
    if (seq) { sndHeadLit(a, m, 0x2000, 0x03, I_SEP);
               ldRun(a, I_SEP + I_LDA_DP16 + I_IMM16 + I_LDA_DP16 + 2 * I_IMPL + I_LDA_DP16 + I_IMPL + I_SEP
                     + 3 * (I_LONGX_ROM8 + I_LDA_DP) + I_LDA_DP16 + 2 * I_LDA_DP);
               sndStream(a, m, seq, n, SND_SEQ); } }

  // ---- $C7:059A: the 36-byte per-song block -> ARAM $F120 ----
  { const uint8_t* perc = sndPerc(a, songId);
    if (perc) sndPercBlock(a, m, perc); }

  // ---- $C7:0601: GO. Without this final $E0 the driver never starts playing. ----
  sndMark(a, "go", 0);
  if (sndLoadTrace()) fprintf(stderr, "[loadtrace] GO, clock %.2f f (clk %lld, polls %ld, units %ld, cpu %lld)\n", (double)a->c7.clk / 357368.0, a->c7.clk, a->c7.polls, g_sndUnits, a->c7.dbgCpuAll);
  ldRun(a, I_IMM8 + I_IMM16 + I_STA_BB); Wc(a, 1, 0xE0);           // 0601 LDA #E0 / 0603 LDX #0400 / 0606 STA $2141
  ldRun(a, I_STA_BB); Wc(a, 0, 0xE0);                              // 0609 STA $2140
  if (a->c7.active) ldPoll400(a, 0xE0);                            // 060C CMP $2140 / BEQ / DEX / BNE
  else for (long c = 0; c < 0x400L * 16; c += ctStepCycles()) { if (R(a, 0) == 0xE0) break; step(a); }
  ldRun(a, I_LDA_DP + I_JSR);                                      // 0614 STA $05 / 0616 JSR C7/0A12
  SM8(m, FR_SOUND_DRIVER_READY, 0xE0);                          // $0614: ready again
  sndCull(a, m);                                                   // $0616: the cull's slot walk, priced as it walks
  SM8(m, BR_SOUND_CMD, 0);                                      // $0192
  return 1;
}

// ==== C7/0038 AGAIN, ON A RUNNING DRIVER: the reset's `JSL $C7:0000` (C0/0053), CLOCKED ===============================
// A reset does not reset the SPC. C0/000E calls the same upload as power-on, whose first loop is `LDA #F0 / STA $2141 /
// LDA #FF / STA $2140 / CPX $2140 / BNE` until the ports read $BBAA: the running driver takes the F0 and hands the SPC
// back to its IPL, and the whole driver is uploaded again. Same protocol as uploadDriver, on the loader clock with the
// reset background (no NMI, no HDMA: FD:C000's `$4200 = 0`). The master cycles returned are CPU time the reset spends
// before C0/0057; the host holds the screen black for them.
int CtAudioColdBoot(CtAudio* a, long long* master, int* frames) {
  if (master) *master = 0; if (frames) *frames = 0;
  if (!a || (!a->rom && !a->snd)) return 0;
  ldStart(a, 2, 0);
  a->c7.waiting++;                                        // (the reset's upload is priced whole: it is on no tape)
  ldRun(a, I_PHP + 28 + I_PHP + 2 * I_SEP + 3 * 28 + I_SEP + I_IMM8 + I_PHP + 26 + I_IMM16 + 28 + 34 + I_IMM16);  // 0038-004D prologue
  int ok = 0;
  for (long i = 0; i < SPIN_LIMIT; i++) {
    ldRun(a, I_IMM8); Wc(a, 1, 0xF0);                                   // 0050 LDA #F0 / 0052 STA $2141
    ldRun(a, I_STA_BB + I_IMM8); Wc(a, 0, 0xFF);                         // 0055 LDA #FF / 0057 STA $2140
    ldRun(a, I_STA_BB);
    ldRun(a, 3 * RA + 2 * BA);                                           // 005A CPX $2140 (16-bit: ports 0 and 1)
    if (Rc(a, 0) == 0xAA && Rc(a, 1) == 0xBB) { ldRun(a, I_BR_NT); ok = 1; break; }
    ldRun(a, I_BR_T);                                                    // 005D BNE ->0050
  }
  if (!ok) { a->c7.active = 0; return 0; }
  uint8_t idx = 0;
  ldRun(a, I_IMM16 + 30); Wc(a, 2, (uint8_t)(a->dst[0] & 0xFF));         // 005F LDX #0 / 0062 LDA $C7001C / STA $2142
  ldRun(a, I_STA_BB + 30); Wc(a, 3, (uint8_t)(a->dst[0] >> 8));          // 0069 LDA $C7001D / STA $2143
  ldRun(a, I_STA_BB + I_IMM8); Wc(a, 1, 0xCC);                           // 0070 LDA #CC / STA $2141
  ldRun(a, I_STA_BB); Wc(a, 0, 0xCC);                                    // 0075 STA $2140
  ldRun(a, I_STA_BB);
  for (;;) { ldRun(a, I_CMP_BB); if (Rc(a, 0) == 0xCC) { ldRun(a, I_BR_NT); break; } ldRun(a, I_BR_T); a->c7.polls++; }   // 0078
  for (int b = 0; b < C7_NBLOCKS; b++) {
    const uint8_t* src = a->blk[b];
    // 007D LDA #00 / XBA / LDA $C70010,X / STA $12 / LDA $C70011,X / STA $13 / LDA #C7 / STA $14 / LDY #0 /
    // LDA [$12],Y / CLC / ADC #02 / STA $0C / INY / LDA [$12],Y / ADC #00 / STA $0D / INY
    ldRun(a, I_IMM8 + I_XBA + 30 + I_LDA_DP + 30 + I_LDA_DP + I_IMM8 + I_LDA_DP + I_IMM16 + I_LDA_DPIY_ROM + I_IMPL +
          I_IMM8 + I_LDA_DP + I_IMPL + I_LDA_DPIY_ROM + I_IMM8 + I_LDA_DP + I_IMPL);
    idx = 0;
    for (uint16_t y = 0; y < a->size[b]; y++) {
      a->c7.unlike = b == 0 && a->src[0] == 0;                           // (the container's block 0: its code zeroed)
      ldRun(a, I_LDA_DPIY_ROM); Wc(a, 1, src[y]); a->c7.unlike = 0;     // 00A2 LDA [$12],Y / STA $2141
      ldRun(a, I_STA_BB + I_XBA); Wc(a, 0, idx);                         // 00A7 XBA / STA $2140
      ldRun(a, I_STA_BB);
      for (;;) { ldRun(a, I_CMP_BB); if (Rc(a, 0) == idx) { ldRun(a, I_BR_NT); break; } ldRun(a, I_BR_T); a->c7.polls++; }   // 00AB
      idx++;
      ldRun(a, I_IMPL + I_XBA + I_IMPL + 2 * RA + 2 * WA + (y + 1 < a->size[b] ? I_BR_T : I_BR_NT));   // 00B0 INC/XBA/INY/CPY $0C/BNE
    }
    idx = (uint8_t)(idx + 3);                                         // 00B7 XBA / INC A x3 / BNE / INC A
    ldRun(a, I_XBA + 3 * I_IMPL + (idx ? I_BR_T : I_BR_NT + I_IMPL));
    if (idx == 0) idx = 1;
    ldRun(a, 2 * I_IMPL + I_IMM16 + (b == C7_NBLOCKS - 1 ? I_BR_T : I_BR_NT));   // 00BE INX INX / CPX #000C / BEQ
    if (b == C7_NBLOCKS - 1) break;
    ldRun(a, I_XBA + 30); Wc(a, 2, (uint8_t)(a->dst[b + 1] & 0xFF));     // 00C5 XBA / LDA $C7001C,X / STA $2142
    ldRun(a, I_STA_BB + 30); Wc(a, 3, (uint8_t)(a->dst[b + 1] >> 8));    // 00CD / 00D1
    ldRun(a, I_STA_BB + I_XBA); Wc(a, 1, idx);                           // 00D4 XBA / STA $2141
    ldRun(a, I_STA_BB); Wc(a, 0, idx);                                   // 00D8 STA $2140
    ldRun(a, I_STA_BB);
    for (;;) { ldRun(a, I_CMP_BB); if (Rc(a, 0) == idx) { ldRun(a, I_BR_NT); break; } ldRun(a, I_BR_T); a->c7.polls++; }   // 00DB
    ldRun(a, I_BR_T);                                                    // 00E0 BRA ->007D
  }
  ldRun(a, I_XBA + I_IMM8); Wc(a, 3, (uint8_t)(a->dst[0] >> 8));          // 00E2 XBA / LDA #02 / STA $2143
  ldRun(a, I_STA_BB + I_IMM8); Wc(a, 2, (uint8_t)(a->dst[0] & 0xFF));     // 00E8 LDA #00 / STA $2142
  ldRun(a, I_STA_BB + I_IMM8); Wc(a, 1, 0x00);                           // 00ED LDA #00 / STA $2141
  ldRun(a, I_STA_BB + I_XBA); Wc(a, 0, idx);                             // 00F2 XBA / STA $2140
  ldRun(a, I_STA_BB);
  for (;;) { ldRun(a, I_CMP_BB); if (Rc(a, 0) == idx) { ldRun(a, I_BR_NT); break; } ldRun(a, I_BR_T); a->c7.polls++; }   // 00F6
  ldRun(a, I_XBA); Wc(a, 0, 0x00);                                       // 00FB XBA / STA $2140
  ldRun(a, I_STA_BB + I_IMM16);                                          // 00FF LDX #0100
  ldRun(a, 0x100L * (3 * RA + IA + WA + I_IMPL) + 0xFFL * I_BR_T + I_BR_NT);   // 0102 STA $1DFF,X / DEX / BNE, 256 times
  ldRun(a, I_SEP + 5 * RA + I_IMPL + 3 * RA + 3 * I_LDA_DP16);           // 0108 REP / LDA $C740B4 / CLC / ADC #4700 / STA x3
  ldRun(a, I_IMM16 + 0x800L * I_IMPL + 0x7FFL * I_BR_T + I_BR_NT);       // 0118 LDX #0800 / DEX / BNE: the delay loop
  ldRun(a, I_SEP + 2 * (I_IMM8 + I_LDA_DP) + I_IMM8 + I_LDA_DP + 3 * I_IMPL + I_IMM8 + I_IMPL + I_IMPL + I_IMM8 +
        I_LDA_DP + I_LDA_DP + I_IMM8 + I_LDA_DP + 18);                // 011E-013D ... JMP C7/0192
  ldRun(a, 296);                                                         // $0192-$01A0: the epilogue and the RTL
  ldCatch(a);
  a->lastMaster = a->c7.clk; a->lastCode = a->c7.clk - a->c7.clk0; a->lastFrames = a->c7.nmis; a->lastEndLine = a->c7.vPos; a->lastPolls = a->c7.polls;
  a->c7.active = 0;
  a->cycleCarry -= (double)a->c7.ran;                                    // the SPC time it already ran
  a->ready = 1;
  if (master) *master = a->lastMaster; if (frames) *frames = a->lastFrames;
  return 1;
}

// ---- Measuring the driver (disasm/notes/audio_spc_driver.md) ----
// CT_SPC_COVERAGE=<file>: every SPC700 address the driver executed, `ADDR COUNT` a line, written at exit (the listing
// tools/spc700dis.py --coverage marks). CT_DSP_LOG=<file>: every S-DSP register write, `frame apucycle reg value`.
static FILE* g_dspLog;
static long g_audFrameNo;
static void dspLogClose(void) { if (g_dspLog) fclose(g_dspLog); }
static void measureInit(void) {
  static int done;
  if (done) return;
  done = 1;
  const char* d = getenv("CT_DSP_LOG");
  if (d && *d && (g_dspLog = fopen(d, "w"))) atexit(dspLogClose);
}

static void machineDspLog(void* c, char k, uint8_t reg, uint8_t val, uint64_t io) {
  (void)c;
  if (k == 'D' && g_dspLog) fprintf(g_dspLog, "%ld %llu %02X %02X%c", g_audFrameNo, (unsigned long long)io, reg, val, 10);
}

// The sound machine's cost table (sound/timing.h): each instruction of block 0 (the driver) and of the boot ROM, timed
// on the vendored SPC700, once a process. Taken from the container (CT_ASSET_SND_TIMING, made at setup by
// ct.exe --sndtiming), else built here from the ROM's block 0.
static const SndTiming* sndTiming(CtAudio* a, const uint8_t* rom, long romLen) {
  static SndTiming* t;
  static int tried;
  if (tried) return t;
  tried = 1;
  uint32_t n = 0;
  const uint8_t* e = a->snd ? CtAssetGet(a->snd, CT_ASSET_SND_TIMING, 0, &n) : NULL;
  if (e) {
    SndTiming* nt = (SndTiming*)calloc(1, sizeof *nt);
    if (nt && SndTimingRead(nt, e, (long)n)) { t = nt; return t; }
    free(nt);
    fprintf(stderr, "[audio] the container's sound cost table is unreadable\n");
  }
  int keep = a->spc;
  a->spc = SPC_REF;                                    // (block 0's code: the ROM's)
  int ok = rom && sndBootLoad(a, rom, romLen) && (long)a->dst[0] + a->size[0] <= 0xFFC0;
  a->spc = keep;
  if (!ok) return NULL;
  SndTiming* nt = (SndTiming*)calloc(1, sizeof *nt);
  if (!nt) return NULL;
  if (SndRefTiming(nt, a->blk[0], a->dst[0], a->size[0])) t = nt;
  else free(nt);
  return t;
}

// `ct.exe --sndtiming <out>`: the cost table's asset (timing.h) from the ROM's block 0 and the boot ROM; the setup's
// generator for CT_ASSET_SND_TIMING (tools/gen/snd_timing.py).
int CtAudioTimingExport(const uint8_t* rom, long romLen, const char* path) {
  static CtAudio r;
  memset(&r, 0, sizeof r);
  if (!sndBootLoad(&r, rom, romLen) || (long)r.dst[0] + r.size[0] > 0xFFC0) return 0;
  uint8_t* out = NULL;
  long n = SndRefTimingExport(r.blk[0], r.dst[0], r.size[0], &out);
  FILE* f = n > 0 ? fopen(path, "wb") : NULL;
  int ok = f && fwrite(out, 1, (size_t)n, f) == (size_t)n;
  if (f) fclose(f);
  free(out);
  return ok ? (int)n : 0;
}

CtAudio* CtAudioInit(const uint8_t* rom, long romLen) { return CtAudioInitWith(rom, romLen, NULL); }

static CtAudio* audioInit(const uint8_t* rom, long romLen, const CtAssets* snd, int powerOn);
CtAudio* CtAudioInitWith(const uint8_t* rom, long romLen, const CtAssets* snd) { return audioInit(rom, romLen, snd, 0); }
// The power-on SPC: the boot ROM running from its first cycle, the driver not uploaded; the reset's `JSL $C7:0000`
// (CtAudioColdBoot, on the loader clock) does that, as C0/0053 does. The blocks are read (sndBootLoad).
CtAudio* CtAudioInitPowerOn(const uint8_t* rom, long romLen, const CtAssets* snd) { return audioInit(rom, romLen, snd, 1); }
static CtAudio* audioInit(const uint8_t* rom, long romLen, const CtAssets* snd, int powerOn) {
  if (snd && !CtAssetGet(snd, CT_ASSET_SND_BOOT, 0, NULL)) snd = NULL;   // a container without the sound: the ROM
  if (!snd && (!rom || romLen < C7_BASE + 0x6000)) return NULL;
  measureInit();
  CtAudio* a = (CtAudio*)calloc(1, sizeof *a);
  if (!a) return NULL;
  a->rom = rom; a->romLen = romLen;
  a->snd = snd;
  if (snd) while (CtAssetGet(snd, CT_ASSET_SND_SAMPLE, (uint32_t)(a->ninst + 1), NULL)) a->ninst++;
  a->evenFrame = 1;                                    // power-on: the PPU flips its field at (0,0), the first frame is even
  a->engineMode = 0; a->postLine = 12;
  a->rulePostAt = LD_PAD_WAIT; a->ruleNmiWait = LD_PAD_WAIT;   // the rule: the field's main loop, after its NMI's pad latch
  a->ruleIrqLine = -1;                                         // ...and no V-IRQ until the host says one is armed
  a->ref = SndRefNew(refSink, a);                      // SPC PC -> $FFC0, the IPL
  a->spc = a->ref ? spcModeWanted() : SPC_MACHINE;
  if (a->ref) SndRefMeasure(g_dspLog, &g_audFrameNo);
  if (a->spc != SPC_REF) {                             // the sound machine, powered on beside it
    const SndTiming* tim = sndTiming(a, rom, romLen);
    a->mach = tim ? SndMachineNew(tim) : NULL;
    if (!a->mach && !a->ref) { fprintf(stderr, "[audio] the sound machine has no cost table -- no sound\n"); free(a); return NULL; }
    if (!a->mach) { fprintf(stderr, "[audio] the sound machine has no cost table -- the reference SPC700 runs\n"); a->spc = SPC_REF; }
    else if (a->spc == SPC_MACHINE) {
      SndMachineSetSink(a->mach, machineSink, a);
      a->mach->traces = 1;
      if (g_dspLog) SndMachineSetObserver(a->mach, machineDspLog, a);   // CT_DSP_LOG, the vendored hook's line
    }
    else SndRefBeside(a->ref, a->mach);
  }
  if (a->ref) SndRefFollow(a->ref);
  if (getenv("CT_AUDIO_PORTTRACE") && a->spc == SPC_REF) SndRefTracePorts(a->ref);
  a->ready = powerOn ? sndBootLoad(a, rom, romLen) : uploadDriver(a, rom, romLen);
  audReset(a);                                         // the IPL transfer's own output is not the game's
  if (!a->ready) fprintf(stderr, "[audio] $C7 upload did not complete -- running silent\n");
  return a;
}

void CtAudioFree(CtAudio* a) {
  if (!a) return;
  keepStop(a);
  if (a->ref) SndRefFree(a->ref);                      // (before the machine it may run beside)
  SndMachineFree(a->mach);
  free(a);
}

int CtAudioReady(const CtAudio* a) { return a && a->ready; }

// One frame's SPC time. A frame is 262 lines of 1364 master cycles, but in a non-interlaced odd frame line 240 is 4 cycles
// short (snes.c: `hPos == 1360 && vPos == 240 && !evenFrame`): 17,088 APU cycles an even frame, 17,087.81 an odd one. A
// constant (or a mean) drifts a song's markers across frame boundaries over a long stage (check
// ending-stage-logic-ff2a-ff2f-vs-oracle). The field flips at each frame's start, power-on's included (the first frame is
// even); a slice runs vblank to vblank, so it holds line 240 of the frame it starts in: its parity is used, then flipped.
#define APU_CYCLES_PER_MASTER (APU_CYCLES_PER_SEC / (1364.0 * 262.0 * 60.0))
static double apuFrameCycles(const CtAudio* a) { return APU_CYCLES_PER_FRAME - (a->evenFrame ? 0.0 : 4.0 * APU_CYCLES_PER_MASTER); }
void CtAudioFrame(CtAudio* a) {
  if (!a) return;
  g_audFrameNo++;
  { static int ck = -1; static long fr = 0; if (ck < 0) { const char* e = getenv("CT_AUDIO_SPCCLOCK"); ck = (e && *e) ? 1 : 0; }
    if (ck) fprintf(stderr, "spcclock pass%ld total=%lld carry=%.1f" "\n", fr++, g_apuTotal, a->cycleCarry); }
  double want = apuFrameCycles(a) + a->cycleCarry;
  { static int pt = -1; if (pt < 0) pt = getenv("CT_AUDIO_PORTTRACE") ? 1 : 0;   // (CT_AUDIO_PORTTRACE: each slice's start)
    if (pt) { static int ab = -2; if (ab == -2) { const char* e = getenv("CT_AUDIO_ARAMBYTE"); ab = (e && *e) ? (int)strtol(e, NULL, 16) & 0xFFFF : -1; }
      fprintf(stderr, "porttrace FRAME n=%ld apuc=%llu carry=%.1f spcpc=%04X", g_audFrameNo,
              spcCycles(a),
              a->cycleCarry, machineRuns(a) ? 0 : SndRefPc(a->ref));
      if (ab >= 0) fprintf(stderr, " aram[%04X]=%02X", ab, CtAudioAram(a)[ab]);   // CT_AUDIO_ARAMBYTE=<hex>: one ARAM byte
      fprintf(stderr, "\n"); } }
  a->evenFrame ^= 1;                                   // (the next slice's frame)
  if (want < 1.0) { a->cycleCarry = want; a->mutedFrame = 1; return; }   // a clocked JSL already ran this frame's SPC time
  a->mutedFrame = 0;
  int n = (int)want;
  int ran = apuRun(a, n);                              // overshoots by at most one opcode
  a->cycleCarry = want - (double)ran;                  // carry it, so long runs do not drift
  if (a->spc == SPC_BOTH) SndRefCompareRam(a->ref);
}

static uint64_t s_hash = 0xCBF29CE484222325u; static int s_hashOn;   // CT_STATEHASH: every sample played so far
void CtAudioHashOn(void) { s_hashOn = 1; }
uint64_t CtAudioHash(void) { return s_hash; }
void CtAudioSamples(CtAudio* a, int16_t* out, int samples) {
  if (!a || !out || samples <= 0) return;
  if (!machineRuns(a)) SndRefTake(a->ref);             // a translated stage's bus runs this SPC without apuRun
  // One frame of the stream: the next 534 samples (17088 APU cycles = 534 x 32), resampled to `samples` the way
  // dsp_getSamples does. With the stream empty (a host tick with no SPC time behind it) the frame is the DSP's newest
  // 534, as the reference reads it.
  int16_t fr[536 * 2];
  int take = 534;
  // CT_AUDIO_FIFOTRACE=<n>: every n output frames, how many samples wait in the FIFO (the output's latency behind the
  // SPC; 534 = one frame). A backlog that only grows is sound drifting behind the picture.
  { static int every = -2; static long calls = 0;
    if (every == -2) { const char* e = getenv("CT_AUDIO_FIFOTRACE"); every = e ? atoi(e) : -1; }
    if (every > 0 && (calls++ % every) == 0)
      fprintf(stderr, "audiofifo out%ld queued=%u (%.1f frames) dropped=%ld carry=%.1f muted=%d\n", calls - 1, a->fifoLen,
              a->fifoLen / 534.0, a->fifoDropped, a->cycleCarry, a->mutedFrame); }
  // The drain, a host output mechanism (the SPC's own clock is left alone). Some host paths give the SPC time no displayed
  // frame stands for (an unclocked handshake at a location load, a clocked session's last opcode), which would leave the
  // sound behind the picture. While at least 4 samples wait beyond this frame's 534 and the SPC time a load legitimately
  // pre-ran (`cycleCarry` < 0, carry/32 samples), a frame takes 536 samples instead of 534 (0.4% faster, inaudible).
  // A frame's SPC makes 533-535 samples, so the threshold keeps 2 in hand (disasm/notes/audio_output_pacing.md sec. 7).
  if (a->fifoLen >= 536) {
    long debt = (a->cycleCarry < 0) ? (long)(-a->cycleCarry / 32.0) : 0;
    if ((long)a->fifoLen - 534 - debt >= 4) take = 536;
  }
  if (a->fifoLen >= (unsigned)take) {
    for (int i = 0; i < take; i++) { unsigned r = (a->fifoHead + (unsigned)i) % CT_AUD_FIFO; fr[i * 2] = a->fifo[r * 2]; fr[i * 2 + 1] = a->fifo[r * 2 + 1]; }
    a->fifoHead = (a->fifoHead + (unsigned)take) % CT_AUD_FIFO; a->fifoLen -= (unsigned)take;
  } else if (a->fifoLen > 0) {
    // Short of a frame with samples queued (a translated stage that exited mid-frame ran only part of its last frame's
    // SPC time): play what there is, hold the last sample for the rest, and consume it, so the partial frame does not
    // stay behind the picture.
    unsigned n = a->fifoLen, i = 0;
    for (; i < n; i++) { unsigned r = (a->fifoHead + i) % CT_AUD_FIFO; fr[i * 2] = a->fifo[r * 2]; fr[i * 2 + 1] = a->fifo[r * 2 + 1]; }
    for (; i < 534; i++) { fr[i * 2] = fr[(n - 1) * 2]; fr[i * 2 + 1] = fr[(n - 1) * 2 + 1]; }
    a->fifoHead = (a->fifoHead + n) % CT_AUD_FIFO; a->fifoLen = 0;
  } else if (a->keep) SndKeepNewest(a->keep, fr, 534);
  else if (machineRuns(a)) SndMachineNewest(a->mach, fr, 534);
  else SndRefNewest(a->ref, fr, 534);
  if (s_hashOn) for (int i = 0; i < take * 2; i++) s_hash = (s_hash ^ (uint16_t)fr[i]) * 0x100000001B3u;
  // CT_AUDIO_PCM=<path>: the frame as played at 32040 Hz (int16 L,R), 534 samples a frame; a drained frame's 536 are read
  // down to 534 by the nearest sample, centred, so frame k of the file is output frame k (the same layout as ct.exe
  // --peek's PEEK_PCM).
  { static FILE* pcm = (FILE*)1;
    if (pcm == (FILE*)1) { const char* pp = getenv("CT_AUDIO_PCM"); pcm = (pp && *pp) ? fopen(pp, "wb") : NULL; }
    if (pcm) { int16_t pf[534 * 2];
               for (int i = 0; i < 534; i++) { int r = (int)((i + 0.5) * take / 534.0); pf[i * 2] = fr[r * 2]; pf[i * 2 + 1] = fr[r * 2 + 1]; }
               fwrite(pf, sizeof pf, 1, pcm); fflush(pcm); } }
  // With a pack's songs the samples between are a curve through the four around them (a recording has the treble that the nearest
  // sample turns into noise), 62 us later: the frame's first ones need the last of the one before.
  if (a->songs) {
    int16_t x[(3 + 536) * 2];
    memcpy(x, a->outLast, sizeof a->outLast); memcpy(x + 6, fr, (size_t)take * 4); memcpy(a->outLast, x + take * 2, sizeof a->outLast);
    for (int i = 0; i < samples; i++) {
      const double at = (double)i * take / samples; const int k = (int)at; const double t = at - k;
      for (int c = 0; c < 2; c++) {
        const double p0 = x[k * 2 + c], p1 = x[k * 2 + 2 + c], p2 = x[k * 2 + 4 + c], p3 = x[k * 2 + 6 + c];
        const double v = p1 + 0.5 * t * (p2 - p0 + t * (2 * p0 - 5 * p1 + 4 * p2 - p3 + t * (3 * (p1 - p2) + p3 - p0)));
        out[i * 2 + c] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v < 0 ? v - 0.5 : v + 0.5);
      }
    }
    return;
  }
  double adder = (double)take / samples, location = 0.0;
  for (int i = 0; i < samples; i++) {
    int r = (int)location; if (r > take - 1) r = take - 1;
    out[i * 2] = fr[r * 2]; out[i * 2 + 1] = fr[r * 2 + 1];
    location += adder;
  }
}

int CtAudioPost(CtAudio* a, uint8_t p0, uint8_t p1, uint8_t p2, uint8_t p3) {
  if (!a || !a->ready) return 0;
  // $C7:061C, in the ROM's order: high port first, $2140 last ($2140 is
  // the one the driver polls, so it is written after its operands).
  if (!a->c7.active) { W(a, 3, p3); W(a, 2, p2); W(a, 1, p1); W(a, 0, p0); return 1; }
  // Clocked: C7/061C's loop: the four stores, up to $400 polls for the echo of $2140, and again while
  // $1E00 is non-zero. Bounded here; the ROM's is not.
  for (int tries = 0; tries < 64; tries++) {
    ldRun(a, I_SEP + I_LDA_DP + I_STA_BB); Wc(a, 3, p3);         // 061C SEP #20 / 061E LDA $03 / 0620 STA $2143
    ldRun(a, I_LDA_DP + I_STA_BB); Wc(a, 2, p2);                 // 0623 / 0625
    ldRun(a, I_LDA_DP + I_STA_BB); Wc(a, 1, p1);                 // 0628 / 062A
    ldRun(a, I_LDA_DP + I_IMM16 + I_STA_BB); Wc(a, 0, p0);       // 062D LDA $00 / 062F LDX #0400 / 0632 STA $2140
    if (ldPoll400(a, p0)) break;                              // 0635 CMP $2140 / 0638 BEQ ->0643
    ldRun(a, I_LDA_DP + I_BR_NT + I_BR_T);                       // 063D LDA $00 / 063F BEQ / 0641 BRA ->061C
  }
  ldRun(a, 80);                                                  // 0643 CMP #FC ... the short tail
  return 1;
}

int g_ctAudioTraceFrame = 0;
// The instant uploads (a mod, CtAudioSetInstant; src/app/host_clock.c hostSoundInstant): a JSL that crosses frames (a song's or a
// sound set's upload, the title's spin) happens between two frames and the host freezes none for it. Only the stretch
// before the post is debited from the following frames, and the output from the post on is dropped (the FIFO goes back
// to where the post found it), so the new song starts with the picture. A JSL inside its frame stays vanilla.
// A fight's song starts over the map's while it dies away (0.7 s of it are dropped): its first 50 ms go on under the new
// one, so the cut is not heard as a click. Where the old song had ended there is nothing to add.
// Returns 1 when that applied.
static int instantJsl(CtAudio* a, unsigned fifoAt) {
  if (!a->instant || a->c7.nmis <= 0) return 0;
  if (a->fifoLen > fifoAt) { a->seam = a->fifoLen - fifoAt < CT_SEAM ? a->fifoLen - fifoAt : CT_SEAM; a->fifoLen = fifoAt; }
  a->cycleCarry -= (double)a->c7.clk0 * LD_APU_PER_MASTER;
  return 1;
}
// ...but command $70 changes the effects' set under a song that goes on (the demo's fights: C0/1BDF, C0/1C89): dropping
// its output would cut the song short by the upload's 0.2 seconds. There the S-DSP and the timers stand while the upload
// runs (SndMachineHold), the song goes on from the same note, and the following frames are owed only the time they ran.
// By the command, never by the scene; on the vendored core (CT_AUDIO_SPC=ref), which cannot stand, it is as above.
static int instantHolds(const CtAudio* a, uint8_t cmd) { return a->instant && cmd == 0x70 && machineRuns(a); }
static void instantHold(CtAudio* a, int on) {
  SndMachineHold(a->mach, on);
  if (a->keep) SndKeepHold(a->keep, on);
}
void CtAudioSetInstant(CtAudio* a, int on) { if (a) a->instant = on ? 1 : 0; }
// CT_KEEP_MUSIC_TAP=<path>: every sample of the mod's two parts and of the console's machine, int16 L,R each: 12 bytes.
static void keepTap(void* c, const int16_t* music, const int16_t* sfx, const int16_t* con) {
  FILE* f = (FILE*)c;
  fwrite(music, 2, 2, f); fwrite(sfx, 2, 2, f); fwrite(con, 2, 2, f);
}
static void keepTapOn(CtAudio* a) {
  static FILE* f = (FILE*)1;
  if (f == (FILE*)1) { const char* e = getenv("CT_KEEP_MUSIC_TAP"); f = (e && *e) ? fopen(e, "wb") : NULL; }
  if (f && a->keep) SndKeepSetTap(a->keep, keepTap, f);
}
static int battleSet(void* c, const uint8_t* aram) {   // the effects' table the sound RAM holds is the fights'
  unsigned n = 0; const uint8_t* b = sndSfxData((const CtAudio*)c, 1, &n);
  return b && n >= 0x400 && !memcmp(aram + 0x2F00, b, 0x400);
}
static void keepWanted(CtAudio* a) {                  // the mod runs for the voices, for a pack's songs, or for both
  if (!a->keepVoices && !a->songs) { if (a->keep) keepStop(a); return; }
  if (!a->keep) {
    if (!a->ready || !machineRuns(a)) return;
    a->keep = SndKeepNew(a->mach, machineSink, a);     // (NULL inside an upload: the next frame asks again)
    keepTapOn(a);
  }
  if (!a->keep || a->songsSet == (a->songs ? 2 : 1)) return;
  SndKeepSetWhich(a->keep, battleSet, a);
  SndKeepSetFiles(a->keep, a->songs, a->keepVoices, a->songAtKnown ? &a->songAt : NULL);
  a->songsSet = a->songs ? 2 : 1; a->songAtKnown = 0;
}
void CtAudioSetKeepMusic(CtAudio* a, int on) {
  if (!a) return;
  if (a->keepVoices != on && a->keep) { a->songAt = SndKeepSongs(a->keep); a->songAtKnown = a->songs != NULL; a->songsSet = 0; }
  a->keepVoices = on;
  keepWanted(a);
}
void CtAudioSetSongs(CtAudio* a, const CtSongFiles* songs, int turn) {
  if (!a) return;
  if (a->songs != songs || a->songsTurn != turn) a->songsSet = a->songAtKnown = 0;   // (another pack: the song under way from its beginning)
  a->songs = songs; a->songsTurn = turn;
  keepWanted(a);
}
int CtAudioSongNow(CtAudio* a) {
  if (!a || !a->ready || !machineRuns(a)) return -1;
  const SndSongNow s = SndDrvSongNow(&a->mach->d);
  return s.playing && s.song != 0xFF ? s.song : -1;
}
long CtAudioQueued(const CtAudio* a) { return a ? (long)a->fifoLen : 0; }
struct SndKeep* CtAudioKeep(CtAudio* a) { return a ? a->keep : NULL; }
// C7/0157's dispatch from `LDA $05` to the handler's first instruction, by the command's path (the listing at
// CtAudioService's call).
static long sndDispatchCost(int latch, uint8_t cmd) {
  long d = I_LDA_DP;
  if (!latch) d += I_BR_T;
  else { d += I_BR_NT + I_LDA_DP;
    if (cmd == 0x00) d += I_BR_T;
    else { d += I_BR_NT;
      if (cmd & 0x80) d += I_BR_T + 18;
      else { d += I_BR_NT + I_IMM8;
        if (cmd < 0x10) d += I_BR_T;
        else { d += I_BR_NT + I_IMM8;
          if (cmd < 0x18) d += I_BR_NT + 2 * I_IMM8 + I_XBA + I_IMM8 + I_PHP + I_XBA + I_PHP + I_PLX16 + 36;
          else { d += I_BR_T + I_IMM8;
            if (cmd < 0x30) d += I_BR_NT + 18;
            else { d += I_BR_T + I_IMM8;
              if (cmd < 0x40) d += I_BR_NT + 18;
              else { d += I_BR_T + I_IMM8;
                if (cmd == 0x70) d += I_BR_NT + 18;
                else d += I_BR_T + I_IMM8 + (cmd == 0x71 ? I_BR_NT + 18 : I_BR_T); } } } } } } }
  return d;
}
int CtAudioService(CtAudio* a, uint8_t* mem7E) {
  if (!a || !mem7E) return 0;      // NULL mem7E = no scene VM (overworld); nothing stages commands there
  unsigned fifoAt;
  int rc;
  // Under the rule, a JSL that never touches the ports (the driver latch down at C7/0157, nothing staged at C7/015B, a
  // command the dispatch drops or has no derived handler for) is CPU work only: it costs nothing and moves no SPC. (The
  // host's per-frame catch-all calls this with an empty mailbox every frame; the ROM has no such JSL.)
  { uint8_t c0 = mem7E[BR_SOUND_CMD];
    if (c0 >= 0x30 && c0 < 0x40 && a->rom && ROM_SND_COMMAND_MACROS + 64 <= a->romLen)   // C7/071D's table entry is what re-dispatches
      c0 = a->rom[ROM_SND_COMMAND_MACROS + (c0 & 0x0F) * 4];
    int touches = (mem7E[FR_SOUND_DRIVER_READY] & 0x80) && c0 && ((c0 & 0x80) || c0 == 0x10 || c0 == 0x11 || c0 == 0x14 || c0 == 0x15 ||
                                              (c0 >= 0x18 && c0 < 0x30) || c0 == 0x70);
    if (CtAudioRuleOn() && !a->ruleOff && a->engineMode != 2 && !a->ruleNmiOff && !touches) {
      int undone = (mem7E[FR_SOUND_DRIVER_READY] & 0x80) && ((c0 >= 0x30 && c0 < 0x40) || c0 == 0x71);   // (the dispatch below says -1)
      mem7E[BR_SOUND_CMD] = 0x00;                      // $C7:0192's STZ $00, every exit
      a->lastMaster = 0; a->lastCode = 0; a->lastFrames = 0; a->lastPolls = 0;
      return undone ? -1 : 0;
    } }
  // CT_SNDPOSTS=1: every JSL that reaches the ports, `sndpost f<host frame> cmd=<$1E00> p1=<$1E01>`: the port's side of
  // tools/sound_post_cmp.py, which reads the cartridge's $2140 command writes (C7/0635, a song's C7/0A6E) and their $2141.
  { static int sp = -1; if (sp < 0) sp = getenv("CT_SNDPOSTS") ? 1 : 0;
    if (sp && (mem7E[FR_SOUND_DRIVER_READY] & 0x80) && mem7E[BR_SOUND_CMD]) printf("sndpost f%d cmd=%02X p1=%02X p2=%02X p3=%02X\n", g_ctAudioTraceFrame, mem7E[BR_SOUND_CMD], mem7E[BR_SOUND_CMD + 1], mem7E[BR_SOUND_CMD + 2], mem7E[BR_SOUND_CMD + 3]); }
  { static int pt = -1; if (pt < 0) pt = getenv("CT_AUDIO_PORTTRACE") ? 1 : 0;
    if (pt && (mem7E[FR_SOUND_DRIVER_READY] & 0x80) && mem7E[BR_SOUND_CMD]) fprintf(stderr, "porttrace JSL cmd=%02X %02X mode=%d rule=%d off=%d nmioff=%d\n", mem7E[BR_SOUND_CMD], mem7E[BR_SOUND_CMD + 1],
                                                    a->engineMode, CtAudioRuleOn(), a->ruleOff, a->ruleNmiOff); }
  if (!ldStartRule(a))                                 // (the rule: from where the SPC and the CPU's last wait stand)
    ldStart(a, a->engineMode, a->postLine);               // the JSL begins: the clock runs until the RTL
  fifoAt = a->fifoLen;                                 // (the output up to the post: the instant mod keeps it)
  uint8_t cmd = mem7E[BR_SOUND_CMD];
  // The dispatch's cost, by the command's path (disasm/notes/patches/c7_dispatch_preamble_listing.diff): the JSL 54 (the
  // caller's, free under the rule), C7/0004 `JMP $0140` 18, the prologue C7/0140-0155 362 (PHB PHD PHP REP REP PHA PHX
  // PHY SEP LDA #00 PHA PLB LDX #1E00 PHX PLD SEP), then C7/0157 `LDA $05 / BPL ->0192` / `LDA $00 / BEQ ->0192` /
  // `BMI ->017A` (>= $80: `JMP C7/061C`) / `CMP #10 / BCC ->0192` / `CMP #18 / BCS ->0176` / C7/0169-0173 the $0AD9 table
  // (AND ASL XBA LDA PHA XBA PHA PLX `JMP ($0AD9,X)`) | C7/0176 `CMP #30 / BCS / JMP 061C` | 017D `CMP #40 / BCS / JMP
  // 071D` | 0184 `CMP #70 / BNE / JMP 08E3` | 018B `CMP #71 / BNE / JMP 0755`.
  ldRun(a, (a->c7.ifast ? 0 : 54) + 18 + 362 + sndDispatchCost(mem7E[FR_SOUND_DRIVER_READY] & 0x80, cmd));
  // $30-$3F, C7/071D: `REP #20 / AND #000F / ASL / ASL / TAX / LDA $C70A9A,X / STA $02 / LDA $C70A98,X / STA $00 /
  // JMP $0155` -- the four mailbox bytes come from the 16 x 4 table at C7:0A98 and the dispatch runs again from its
  // `SEP #20` (C7/0155). (Every entry of this ROM's table is `10 nn FF FF`: song nn, audio_commands.md sec. 3.)
  if ((mem7E[FR_SOUND_DRIVER_READY] & 0x80) && cmd >= 0x30 && cmd < 0x40 && a->rom && ROM_SND_COMMAND_MACROS + 64 <= a->romLen) {
    const uint8_t* t = a->rom + ROM_SND_COMMAND_MACROS + (cmd & 0x0F) * 4;
    mem7E[BR_SOUND_CMD] = t[0]; mem7E[BR_SOUND_CMD + 1] = t[1]; mem7E[BR_SOUND_CMD + 2] = t[2]; mem7E[BR_SOUND_CMD + 3] = t[3];
    cmd = mem7E[BR_SOUND_CMD];
    ldRun(a, I_SEP + I_IMM16 + 2 * I_IMPL + I_IMPL + I_LONGX_ROM16 + I_LDA_DP16 + I_LONGX_ROM16 + I_LDA_DP16 + 18
          + I_SEP + sndDispatchCost(1, cmd));
  }
  const int holds = (mem7E[FR_SOUND_DRIVER_READY] & 0x80) && instantHolds(a, cmd);
  const uint64_t held0 = holds ? SndMachineHeld(a->mach) : 0;
  if (holds) instantHold(a, 1);
  // The two early tests branch to the common exit at $0192 (the `STZ $00` teardown), so a command
  // staged while the driver latch is down is still consumed.
  if (!(mem7E[FR_SOUND_DRIVER_READY] & 0x80))      rc = 0;   // $C7:0157: driver-present latch, -> $0192
  else if (cmd == 0x00)        rc = 0;                 // $C7:015B: nothing pending,      -> $0192
  else if (cmd & 0x80)         rc = CtAudioPost(a, mem7E[BR_SOUND_CMD], mem7E[BR_SOUND_CMD + 1], mem7E[BR_SOUND_CMD + 2], mem7E[BR_SOUND_CMD + 3]) ? 1 : 0;   // $015F -> $061C
  else if (cmd < 0x10)         rc = 0;                 // $0161: below the API, ignored
  else if (cmd < 0x18) {                               // $0169: the $C7:0AD9 jump table
    // The table is 10 -> $01A1, 11 -> $01A1, 12 -> $0192, 13 -> $0192, 14 -> $01A1, 15 -> $01A1,
    // 16 -> $0192, 17 -> $0192 (raw bytes A1 01 A1 01 92 01 92 01 A1 01 A1 01 92 01 92 01). The
    // $0192 entries are the common exit: real no-ops, not unimplemented handlers.
    if (cmd == 0x10 || cmd == 0x11 || cmd == 0x14 || cmd == 0x15) {
      // CT_AUDIO_SONGLOAD=0 disables just the loader; CT_NOAUDIO=1 disables the whole subsystem.
      static int gate = -1;
      if (gate < 0) { const char* e = getenv("CT_AUDIO_SONGLOAD"); gate = (e && *e == '0') ? 0 : 1; }
      rc = gate ? CtAudioLoadSong(a, mem7E, mem7E[BR_SOUND_CMD + 1], cmd) : -1;
    }
    else rc = 0;
  }
  else if (cmd < 0x30)         rc = CtAudioPost(a, mem7E[BR_SOUND_CMD], mem7E[BR_SOUND_CMD + 1], mem7E[BR_SOUND_CMD + 2], mem7E[BR_SOUND_CMD + 3]) ? 1 : 0;   // $0176 -> $061C
  else if (cmd < 0x40)         rc = -1;                // $017D -> $C7:071D (taken above; a table entry that maps into $30-$3F again)
  else if (cmd == 0x70)        rc = sndMode70(a, mem7E);   // $0184 -> $C7:08E3, the driver mode without a song
  else if (cmd == 0x71)        rc = -1;                // $018B -> $C7:0755: not ported
  else                         rc = 0;                 // falls to $0192
  mem7E[BR_SOUND_CMD] = 0x00;                          // $C7:0192: STZ $1E00 on every exit
  // (The exit's own code is real time whatever the clock: a call whose last poll ended just short of a vblank returns past it.)
  if (a->tape) a->tape->last(a);
  a->c7.waiting++;
  ldRun(a, I_SEP + I_LDA_DP + 2 * I_SEP + 3 * I_PLX16 + I_PLP + I_PLX16 + I_PLP + 42);   // $0192 SEP / STZ $00 / REP / REP / PLY PLX PLA (16) / PLP / PLD / PLB / RTL = 304
  a->c7.waiting--;
  ldCatch(a);                                          // the SPC is level with the CPU at the RTL
  if (holds) instantHold(a, 0);
  if (a->spc == SPC_BOTH) SndRefCompareRam(a->ref);
  a->lastMaster = a->c7.clk; a->lastCode = a->c7.clk - a->c7.clk0; a->lastFrames = a->c7.nmis; a->lastEndLine = a->c7.vPos; a->lastPolls = a->c7.polls;
  if (ldTrace() && a->c7.polls) { fprintf(stderr, "[ldtrace] polls per token:"); for (int k = 0; k <= 64; k++) if (a->c7.hist[k]) fprintf(stderr, " %d:%ld", k, a->c7.hist[k]);
    fprintf(stderr, "  | %lld master, %d NMIs, line %d\n", a->c7.clk, a->c7.nmis, a->c7.vPos); }
  // CT_AUDIO_RULETRACE=1: every JSL under the rule's clock: the command, where it began, the SPC time it took and the
  // frame boundaries it crossed (the oracle's side: PEEK_APUTRACE=<from>:<to> with PEEK_WRITEWATCH=1E00:4).
  if (a->c7.ifast && getenv("CT_AUDIO_RULETRACE"))
    fprintf(stderr, "[ruleaudio] cmd=%02X %02X %02X %02X from %ld master past the vblank (asked %ld): %lld master, %d NMI(s) "
                    "crossed, returns on line %d h %d, %ld polls\n", cmd, mem7E[BR_SOUND_CMD + 1], mem7E[BR_SOUND_CMD + 2], mem7E[BR_SOUND_CMD + 3], a->lastRuleStart, a->rulePostAt,
            a->c7.clk, a->c7.nmis, a->c7.vPos, a->c7.hPos, a->c7.polls);
  if (a->tape) a->tape->over(a, cmd);
  // CT_COSTBIAS=snd:<n> (a measurement switch, ROADMAP D6): a transfer that cost frames costs n more.
  { const char* e = getenv("CT_COSTBIAS"); int d = 0;
    if (e && a->lastFrames > 0 && sscanf(e, "snd:%d", &d) == 1 && d) { int was = a->lastFrames; a->lastFrames += d; if (a->lastFrames < 1) a->lastFrames = 1;
             printf("costbias: snd f%d %d -> %d\n", g_ctAudioTraceFrame, was, a->lastFrames); } }
  a->c7.active = 0; a->c7.ifast = 0;
  // The caller freezes for lastFrames; debit the SPC time this JSL ran from CtAudioFrame's budget so
  // the SPC is not advanced twice, here and once per frozen frame.
  if (holds) a->cycleCarry -= (double)a->c7.ran - (double)(SndMachineHeld(a->mach) - held0);
  else if (!instantJsl(a, fifoAt)) a->cycleCarry -= (double)a->c7.ran;
  return rc;
}
// $7E:5AAA `LDA $2143 / AND #$0F / BEQ ->5AAA`: the title setup's wait, after the song load's JSL has
// returned and the last thing $7E:5978 does before the sequence's first NMI. On the oracle it spins just over
// six frames (boot frames 133-139). It runs on the loader clock, so the frames it costs come out of the run.
// Note: the ROM's loop is unbounded; this one stops at SPIN_LIMIT and returns 0.
int CtAudioWaitReplyNibble(CtAudio* a, int* frames) {
  if (frames) *frames = 0;
  if (!a || !a->ready) return 0;
  unsigned fifoAt = a->fifoLen;
  ldStart(a, a->engineMode, a->postLine);
  int got = 0;
  a->c7.waiting++;
  for (long i = 0; i < SPIN_LIMIT; i++) {
    ldRun(a, I_LDA_BB + I_IMM8);                          // 5AAA LDA $2143 / 5AAD AND #$0F
    if (Rc(a, 3) & 0x0F) { ldRun(a, I_BR_NT); got = 1; break; }
    ldRun(a, I_BR_T);                                     // 5AAF BEQ ->5AAA
  }
  a->c7.waiting--;
  ldCatch(a);
  a->lastMaster = a->c7.clk; a->lastCode = a->c7.clk - a->c7.clk0; a->lastFrames = a->c7.nmis; a->lastEndLine = a->c7.vPos; a->lastPolls = a->c7.polls;
  a->c7.active = 0;
  if (!instantJsl(a, fifoAt)) a->cycleCarry -= (double)a->c7.ran;        // the SPC time this spin already ran
  if (frames) *frames = a->lastFrames;
  return got;
}

// The reference has just been given a state: its driver's moment, and the machine follows at its next $0299.
static void refTakesOver(CtAudio* a) {
  a->ready = 1; a->cycleCarry = 0.0; a->mutedFrame = 0;
  audReset(a);
  if (a->spc == SPC_MACHINE) a->machPending = 1;
}

// Seed this instance from a LakeSnes Apu (a loaded savestate's): ARAM, the SPC's registers and the
// DSP's state are copied whole and only the object pointers are re-planted, so the driver is in the
// oracle's state (song, resident sets, timers) and a clocked load runs the transfer the oracle runs.
void CtAudioSeedFromApu(CtAudio* a, const struct Apu* src) {
  if (!a || !src || !a->ref) return;
  keepStop(a);
  const int even = SndRefSeed(a->ref, src);
  if (even >= 0) a->evenFrame = even;                  // the state's field: the next frame flips it
  refTakesOver(a);
}
#define CT_KEEPSTATE_MAGIC 0x4D4B5443u  /* 'CTKM' LE */
// The sound machine's savestate (sound/machine.h: its restore point and the host's inputs since) is "CTSM"; the
// reference's is the vendored core's state, "CTAP". Either loads into the machine (a "CTAP" one runs to $0299 first).
int CtAudioSaveState(CtAudio* a, const char* path) {
  if (!a || !path) return 0;
  if (machineRuns(a)) {
    uint8_t* b = NULL; long n = 0;
    if (!SndMachineSave(a->mach, &b, &n)) return 0;
    FILE* f = fopen(path, "wb");
    int ok = f && fwrite(b, 1, (size_t)n, f) == (size_t)n;
    // With the mod "the music keeps its voices" the song's own machine follows, then its length and "CTKM".
    uint8_t* kb = NULL; long kn = 0;
    if (ok && a->keep && SndKeepSave(a->keep, &kb, &kn)) {
      uint32_t tail[2] = { (uint32_t)kn, CT_KEEPSTATE_MAGIC };
      ok = fwrite(kb, 1, (size_t)kn, f) == (size_t)kn && fwrite(tail, 4, 2, f) == 2;
    }
    free(kb);
    if (f) fclose(f);
    free(b);
    return ok;
  }
  FILE* f = fopen(path, "wb");
  int ok = f && SndRefSave(a->ref, f);
  if (f) fclose(f);
  return ok;
}
int CtAudioLoadState(CtAudio* a, const char* path) {
  if (!a || !path) return 0;
  FILE* f = fopen(path, "rb");
  if (!f) return 0;
  const int keepWas = a->keep != NULL;                 // (the mod is on: it goes on from the state)
  keepStop(a);
  uint32_t hdr[1] = { 0 }; uint8_t* buf = NULL;
  if (fread(hdr, 4, 1, f) == 1 && hdr[0] == 0x4D535443u) {   // the machine's
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    int ok = 0;
    if (a->mach && a->spc == SPC_MACHINE && n > 0 && (buf = (uint8_t*)malloc((size_t)n)) && fread(buf, 1, (size_t)n, f) == (size_t)n) {
      audReset(a);
      uint32_t tail[2] = { 0, 0 };                     // (the mod's part, left out where the mod is off)
      if (n > 8) memcpy(tail, buf + n - 8, 8);
      long kn = tail[1] == CT_KEEPSTATE_MAGIC && (long)tail[0] < n - 8 ? (long)tail[0] : -1;
      long mn = kn >= 0 ? n - 8 - kn : n;
      ok = SndMachineLoad(a->mach, buf, mn);
      if (ok) { a->machPending = 0; a->ready = 1; a->cycleCarry = 0.0; a->mutedFrame = 0; audReset(a);
                if (keepWas && kn >= 0) { a->keep = SndKeepLoad(a->mach, buf + mn, kn, machineSink, a); keepTapOn(a);
                                             if (a->keep) { a->songAt = SndKeepSongs(a->keep); a->songAtKnown = 1; } } }
    }
    if (!ok) fprintf(stderr, "[loadstate] %s: a sound machine state, this SPC cannot take it\n", path);
    fclose(f); free(buf);
    return ok;
  }
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  int ok = a->ref && n > 0 && n < (1 << 20) + 8 && (buf = (uint8_t*)malloc((size_t)n)) && fread(buf, 1, (size_t)n, f) == (size_t)n && SndRefLoad(a->ref, buf, n);
  fclose(f); free(buf);
  if (ok) refTakesOver(a);
  else if (!a->ref) fprintf(stderr, "[loadstate] %s: a state of the reference SPC700's, which this program does not have\n", path);
  return ok;
}
void CtAudioSetEngineMode(CtAudio* a, int mode) { if (a) a->engineMode = (mode >= 0 && mode <= 2) ? mode : 0; }   // 2 = the loader's quiet background
void CtAudioSeedMailboxPage(const CtAudio* a, uint8_t* mem7E) {
  if (!a || !mem7E) return;
  uint8_t* m = mem7E;
  memset(m + BR_SOUND_CMD, 0, 0x100);                  // $C7:00FF tail (sec. 7 step 6)
  // Block 2's end address (dest + size), stored three times.
  uint16_t endB2 = (uint16_t)(a->dst[2] + a->size[2]);
  m[FR_SOUND_INSTR_ARAM_START] = (uint8_t)(endB2 & 0xFF); m[FR_SOUND_INSTR_ARAM_START + 1] = (uint8_t)(endB2 >> 8);
  m[FR_SOUND_ARAM_NEXT_FREE] = (uint8_t)(endB2 & 0xFF); m[FR_SOUND_ARAM_NEXT_FREE + 1] = (uint8_t)(endB2 >> 8);
  m[FR_SOUND_ARAM_BASE] = (uint8_t)(endB2 & 0xFF); m[FR_SOUND_ARAM_BASE + 1] = (uint8_t)(endB2 >> 8);
  SM16(m, FR_SOUND_BOOT_WORD, 0xC700);                 // (who reads it is not known: sec. 8 gap 3)
  SM16(m, FR_SOUND_ECHO_DELAY, 5);
  m[FR_SOUND_ECHO_START_PAGE] = (uint8_t)(0xF1 - m[FR_SOUND_ECHO_DELAY] * 8);   // ESA page = $F1 - EDL*8 (0xC9 for EDL 5)
  m[FR_SOUND_DRIVER_READY] = 0xE0;                                    // bit7 = the driver-present latch
  m[BR_SOUND_CMD] = 0x00;
}

const uint8_t* CtAudioAram(const CtAudio* a) { return !a ? NULL : machineRuns(a) ? a->mach->d.m : SndRefRam(a->ref); }
struct Apu* CtAudioApu(CtAudio* a) { return a && a->ref ? SndRefApu(a->ref) : NULL; }
struct SndMachine* CtAudioMachine(CtAudio* a) { return a ? a->mach : NULL; }
void CtAudioPortWrite(CtAudio* a, int k, uint8_t v) { if (a) { if (a->tape) a->tape->store(a, k & 3, v); W(a, k & 3, v); } }
int CtAudioRunCycles(CtAudio* a, int cycles) { return a ? apuRun(a, cycles) : 0; }
// CtAudioFrameOrigin: the frame grid starts `master` cycles before this point, so the next slices run that much less
// SPC (none is run here).
// CtAudioAdvance: the SPC time of `master` CPU cycles before a post inside this frame's slice (a location load's CPU work
// from the vblank to its first `JSL C7/0004`), run now and owed by the slice (cycleCarry), so no time is run twice.
void CtAudioFrameOrigin(CtAudio* a, long master) { if (a && master > 0) a->cycleCarry -= (double)master * LD_APU_PER_MASTER; }
// The rule: the CPU reads the SPC's ports where its NMI's waits leave the beam (rulePostAt, where it posts too: ldStartRule).
void CtAudioRunToCpu(CtAudio* a) {
  if (!a || !CtAudioRuleOn() || a->ruleOff || a->engineMode == 2 || a->ruleNmiOff) return;
  long at = a->cycleCarry < 0 ? (long)(-a->cycleCarry / LD_APU_PER_MASTER) : 0;
  CtAudioAdvance(a, a->rulePostAt - at);
}
void CtAudioAdvance(CtAudio* a, long master) {
  if (!a || master <= 0) return;
  double want = (double)master * LD_APU_PER_MASTER;
  int ran = apuRun(a, (int)want);
  a->cycleCarry -= (double)ran;
}
// The same, up to the SPC's own cycle `target` (nothing when it is already there or past it): places a load's init post
// where the cartridge's CPU reaches it inside the frame (the host, the load's last JSLs).
void CtAudioAdvanceTo(CtAudio* a, uint32_t target) {
  if (!a) return;
  int32_t d = (int32_t)(target - CtAudioApuCycles(a));
  if (d <= 0) return;
  int ran = apuRun(a, d);
  a->cycleCarry -= (double)ran;
}
uint32_t CtAudioApuCycles(const CtAudio* a) { return !a ? 0 : (uint32_t)spcCycles(a); }

uint32_t CtAudioAramFnv(const CtAudio* a) {
  if (!a) return 0;
  uint32_t h = 2166136261u;
  const uint8_t* r = CtAudioAram(a);
  for (int i = 0; i < 0x10000; i++) h = (h ^ r[i]) * 16777619u;
  return h;
}

void CtAudioPorts(const CtAudio* a, uint8_t in[4], uint8_t out[4]) {
  if (!a) return;
  if (machineRuns(a)) { for (int i = 0; i < 4; i++) { if (in) in[i] = a->mach->in[i]; if (out) out[i] = a->mach->out[i]; } return; }
  for (int i = 0; i < 4; i++) { if (in) in[i] = SndRefPortIn(a->ref, i); if (out) out[i] = SndRefPortOut(a->ref, i); }
}

int CtAudioVoicesSounding(const CtAudio* a) {
  if (!a) return 0;
  if (machineRuns(a)) return SndMachineVoicesSounding(a->mach);
  return SndRefVoices(a->ref);
}
