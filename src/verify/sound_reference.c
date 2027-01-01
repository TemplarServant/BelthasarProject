// verify/sound_reference.c -- the sound machine's reference on the vendored SPC700 and S-DSP (sound/reference.h).
#include "sound/reference.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <process.h>     // getpid: CT_SPC_COVERAGE's per-process file
#else
#include <unistd.h>
#endif
#include "snes.h"
#include "lockstep.h"
#include "sound/machine.h"
#include "sound/timing.h"

struct SndRef {
  Snes* shell;             // zeroed stand-in: dsp_getSamples reads only its palTiming, and apu.c/spc.c/dsp.c touch no other field
  Apu* apu;
  SndMachine* beside;      // the machine compared with it (the lockstep), or NULL
  uint16_t taken;          // dsp->sampleOffset already taken
  void (*sink)(void* c, const int16_t* lr, int n); void* c;
};
void CtSndMachineAdoptApu(SndMachine* m, const Apu* apu);   // (verify/lockstep.c)

// ---- Measuring the driver (disasm/notes/audio_spc_driver.md) ----
static uint32_t* g_spcCov;
static FILE* g_dspLog; static const long* g_frameNo;   // audio.c's log and its frame
static void spcCovHook(Apu* apu, uint16_t pc) { (void)apu; g_spcCov[pc]++; }
// CT_MIXER_CAPTURE=<file>: what the S-DSP was given and what it made, for the native mixer's replay (ct.exe --mixreplay,
// tools/mixer_replay.py; disasm/notes/audio_mixer.md sec. 9). Binary, little-endian: "CTMX", u32 version 1, then records:
//   'S' u32 apucycles, u32 n, n bytes of dsp_handleState, 64 KB ARAM: a segment starts (power-on, a seeded or loaded SPC)
//   'W' varint dcyc, reg, val      an S-DSP register write ($F3), dcyc APU cycles after the previous record
//   'A' varint dcyc, u16 adr, val  an SPC write to its RAM that changes the byte (not the DSP's own echo writes,
//                                  which both replays make)
//   'R' varint dcyc, reg, val      an S-DSP register read and the value the SPC got
//   'H' u32 n, u32 fnv             the next n samples the DSP made (FNV-1a/32 over int16 L,R), 4096 a record
// One SPC is followed: the last CtAudio made, seeded or loaded (each starts a new segment).
static FILE* g_mixCap;
static const Apu* g_mixApu;
static uint32_t g_mixLast;              // the APU cycle of the last record
static uint32_t g_mixHash, g_mixHashN;
#define MIXCAP_CHUNK 4096
static void mixPut32(uint32_t v) { uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) }; fwrite(b, 1, 4, g_mixCap); }
static void mixStamp(int tag, const Apu* apu) {
  uint32_t d = apu->cycles - g_mixLast;
  g_mixLast = apu->cycles;
  fputc(tag, g_mixCap);
  do { uint8_t b = d & 0x7f; d >>= 7; fputc(b | (d ? 0x80 : 0), g_mixCap); } while (d);
}
static void mixFlushHash(void) {
  if (!g_mixHashN) return;
  fputc('H', g_mixCap); mixPut32(g_mixHashN); mixPut32(g_mixHash);
  g_mixHash = 2166136261u; g_mixHashN = 0;
}
static void mixSampleHook(Dsp* dsp, int16_t l, int16_t r) {
  if (dsp->apu != g_mixApu) return;
  uint8_t b[4] = { (uint8_t)l, (uint8_t)((uint16_t)l >> 8), (uint8_t)r, (uint8_t)((uint16_t)r >> 8) };
  for (int i = 0; i < 4; i++) g_mixHash = (g_mixHash ^ b[i]) * 16777619u;
  if (++g_mixHashN == MIXCAP_CHUNK) mixFlushHash();
}
static void mixRamHook(Apu* apu, uint16_t adr, uint8_t val) {
  if (apu != g_mixApu || apu->ram[adr] == val) return;
  mixStamp('A', apu); fputc(adr & 0xff, g_mixCap); fputc(adr >> 8, g_mixCap); fputc(val, g_mixCap);
}
static void mixReadHook(Apu* apu, uint8_t adr, uint8_t val) {
  if (apu != g_mixApu) return;
  mixStamp('R', apu); fputc(adr, g_mixCap); fputc(val, g_mixCap);
}
static void mixSnapshot(const Apu* apu) {   // a segment begins: the DSP's whole state and the RAM it reads
  if (!g_mixCap) return;
  mixFlushHash();
  g_mixApu = apu; g_mixLast = apu->cycles;
  StateHandler* sh = sh_init(true, NULL, 0);
  dsp_handleState(apu->dsp, sh);
  fputc('S', g_mixCap); mixPut32(apu->cycles); mixPut32((uint32_t)sh->offset);
  fwrite(sh->data, 1, (size_t)sh->offset, g_mixCap); fwrite(apu->ram, 1, 0x10000, g_mixCap);
  sh_free(sh);
}
static void mixCapClose(void) { if (g_mixCap) { mixFlushHash(); fclose(g_mixCap); g_mixCap = NULL; } }

static void dspLogHook(Apu* apu, uint8_t adr, uint8_t val) {
  if (g_mixCap && apu == g_mixApu) { mixStamp('W', apu); fputc(adr, g_mixCap); fputc(val, g_mixCap); }
  if (g_dspLog) fprintf(g_dspLog, "%ld %llu %02X %02X\n", *g_frameNo, (unsigned long long)apu->cycles, adr, val);
}
static void spcCovWrite(void) {
  const char* p = getenv("CT_SPC_COVERAGE");
  char path[1024];
  if (p && strstr(p, "%d")) { snprintf(path, sizeof path, p, (int)getpid()); p = path; }   // one file per process
  FILE* f = p ? fopen(p, "w") : NULL;
  if (!f) return;
  for (int i = 0; i < 0x10000; i++) if (g_spcCov[i]) fprintf(f, "%04X %u\n", i, g_spcCov[i]);
  fclose(f);
}
static void hooksOn(void) {
  const char* c = getenv("CT_SPC_COVERAGE");
  if (c && *c && (g_spcCov = (uint32_t*)calloc(0x10000, sizeof *g_spcCov))) { g_apuOpHook = spcCovHook; atexit(spcCovWrite); }
  if (g_dspLog) g_apuDspWriteHook = dspLogHook;
  const char* x = getenv("CT_MIXER_CAPTURE");
  if (x && *x && (g_mixCap = fopen(x, "wb"))) {
    static char buf[1 << 20];
    setvbuf(g_mixCap, buf, _IOFBF, sizeof buf);
    fwrite("CTMX", 1, 4, g_mixCap); mixPut32(1);
    g_mixHash = 2166136261u; g_mixHashN = 0;
    g_apuDspWriteHook = dspLogHook; g_apuRamWriteHook = mixRamHook; g_apuDspReadHook = mixReadHook;
    g_dspSampleHook = mixSampleHook;
    atexit(mixCapClose);
  }
}
void SndRefMeasure(FILE* dspLog, const long* frameNo) {
  static int done;
  g_dspLog = dspLog; g_frameNo = frameNo;
  if (!done) { done = 1; hooksOn(); }
}
void SndRefFollow(SndRef* r) { mixSnapshot(r->apu); }

// CT_AUDIO_PORTTRACE on the reference SPC (CT_AUDIO_SPC=ref) also prints the SPC's side, as PEEK_APUTRACE does: every
// store to its port 0 ($F4; the driver's timer routine writes 00 at $02DD each tick) and its first read of each new
// value, with PC and cycle count, to line up with the cartridge's `aputrace` lines by `apuc`.
static SpcWriteHandler g_ptSpcW; static SpcReadHandler g_ptSpcR; static uint8_t g_ptSeen = 0xFF;
static void ptSpcWrite(void* mem, uint16_t adr, uint8_t val) { Apu* apu = (Apu*)mem; uint16_t pc = apu->spc->pc;
  g_ptSpcW(mem, adr, val);
  if (adr == 0xF4 || adr == 0xF5) fprintf(stderr, "porttrace SPC $%02X := %02X at pc %04X apuc=%u\n", adr, val, pc, apu->cycles); }
static uint8_t ptSpcRead(void* mem, uint16_t adr) { Apu* apu = (Apu*)mem; uint16_t pc = apu->spc->pc;
  uint8_t v = g_ptSpcR(mem, adr);
  if (adr == 0xF4 && v != g_ptSeen) { g_ptSeen = v; fprintf(stderr, "porttrace SPC reads $F4 = %02X at pc %04X apuc=%u\n", v, pc, apu->cycles); }
  return v; }
void SndRefTracePorts(SndRef* r) {
  Spc* const s = r->apu->spc;
  g_ptSpcW = s->write; s->write = ptSpcWrite; g_ptSpcR = s->read; s->read = ptSpcRead;
}

// ---- The processor ----
SndRef* SndRefNew(void (*sink)(void* c, const int16_t* lr, int n), void* c) {
  SndRef* r = (SndRef*)calloc(1, sizeof *r);
  if (!r || !(r->shell = (Snes*)calloc(1, sizeof(Snes)))) { free(r); return NULL; }   // palTiming = false = NTSC
  r->sink = sink; r->c = c;
  r->apu = apu_init(r->shell);
  apu_reset(r->apu);                                   // SPC PC -> $FFC0, the IPL
  return r;
}
void SndRefFree(SndRef* r) {
  if (!r) return;
  if (r->apu == g_mixApu) { mixFlushHash(); g_mixApu = NULL; }
  if (r->beside) CtSndLockstepDetach(r->apu);
  apu_free(r->apu);
  free(r->shell); free(r);
}
void SndRefBeside(SndRef* r, SndMachine* m) { r->beside = m; CtSndLockstepAttach(r->apu, m, 1); }

// Every sample the DSP emitted since the last take (snes/dsp.c writes sampleBuffer[(sampleOffset & 0x3ff) * 2] then
// sampleOffset++). More than the ring's 0x400 between two takes cannot be recovered; SndRefRun never lets that happen.
void SndRefTake(SndRef* r) {
  const Dsp* dsp = r->apu->dsp;
  unsigned n = (uint16_t)(dsp->sampleOffset - r->taken);
  if (n > 0x400) { r->sink(r->c, NULL, (int)(n - 0x400)); r->taken = (uint16_t)(dsp->sampleOffset - 0x400); n = 0x400; }
  int16_t buf[0x400 * 2];
  for (unsigned i = 0; i < n; i++) {
    unsigned k = ((unsigned)r->taken + i) & 0x3FF;
    buf[i * 2] = dsp->sampleBuffer[k * 2]; buf[i * 2 + 1] = dsp->sampleBuffer[k * 2 + 1];
  }
  r->sink(r->c, buf, (int)n);
  if (r->beside && n) CtSndLockstepSamples(r->apu, buf, (int)n, ((uint64_t)r->apu->cycles + 31) / 32 - n);
  r->taken = dsp->sampleOffset;
}
void SndRefForget(SndRef* r) { r->taken = r->apu->dsp->sampleOffset; }

// apu_runCycles, taking the samples as it goes: 0x400 samples are 32768 APU cycles, so a run is cut into pieces well
// under that.
int SndRefRun(SndRef* r, int cycles, int toLoop) {
  int ran = 0;
  const uint32_t start = r->apu->cycles;
  if (r->beside) CtSndLockstepRunStart(r->apu);
  while (ran < cycles) {
    if (toLoop && r->apu->spc->pc == 0x0299 && !r->apu->spc->resetWanted) break;
    int chunk = cycles - ran; if (chunk > 16000) chunk = 16000;
    ran += apu_runCycles(r->apu, toLoop ? 1 : chunk);
    SndRefTake(r);
  }
  if (r->beside) {
    int mr = 0;
    if (CtSndLockstepActive(r->apu)) mr = SndMachineRun(r->beside, (int)(uint32_t)(start + (uint32_t)cycles - (uint32_t)SndMachineCycles(r->beside)));
    CtSndLockstepRunEnd(r->apu, ran, mr);
  }
  return ran;
}
void SndRefHand(SndRef* r, SndMachine* m) { CtSndMachineAdoptApu(m, r->apu); }
void SndRefCompareRam(SndRef* r) { CtSndLockstepRam(r->apu); }

uint32_t SndRefCycles(const SndRef* r) { return r->apu->cycles; }
int SndRefPc(const SndRef* r) { return r->apu->spc->pc; }
const uint8_t* SndRefRam(const SndRef* r) { return r->apu->ram; }
void SndRefPortWrite(SndRef* r, int k, uint8_t v) { r->apu->inPorts[k] = v; }
uint8_t SndRefPortIn(const SndRef* r, int k) { return r->apu->inPorts[k]; }
uint8_t SndRefPortOut(const SndRef* r, int k) { return r->apu->outPorts[k]; }
void SndRefNewest(SndRef* r, int16_t* lr, int n) { dsp_getSamples(r->apu->dsp, lr, n); }
struct Apu* SndRefApu(SndRef* r) { return r->apu; }
int SndRefVoices(const SndRef* r) {
  int n = 0;
  for (int c = 0; c < 8; c++) if (r->apu->dsp->channel[c].gain) n++;
  return n;
}

// ---- States ----
static void adopted(SndRef* r) {
  mixSnapshot(r->apu);
  if (r->beside) CtSndLockstepAdoptNext(r->apu);
}
int SndRefSeed(SndRef* r, const Apu* src) {
  Apu* d = r->apu; Snes* shell = d->snes; Spc* spc = d->spc; Dsp* dsp = d->dsp;
  memcpy(d, src, sizeof *d); d->snes = shell; d->spc = spc; d->dsp = dsp;
  { void* mem = spc->mem; SpcReadHandler rd = spc->read; SpcWriteHandler w = spc->write; SpcIdleHandler i = spc->idle;
    memcpy(spc, src->spc, sizeof *spc); spc->mem = mem; spc->read = rd; spc->write = w; spc->idle = i; }
  memcpy(dsp, src->dsp, sizeof *dsp); dsp->apu = d;
  adopted(r);
  return src->snes && src->snes->ppu ? (src->snes->ppu->evenFrame ? 1 : 0) : -1;
}
#define CT_APUSTATE_MAGIC 0x50415443u   /* 'CTAP' LE: the vendored core's state behind it */
int SndRefSave(SndRef* r, FILE* f) {
  StateHandler* sh = sh_init(true, NULL, 0);
  apu_handleState(r->apu, sh);
  uint32_t hdr[2] = { CT_APUSTATE_MAGIC, (uint32_t)sh->offset };
  int ok = fwrite(hdr, 4, 2, f) == 2 && fwrite(sh->data, 1, (size_t)sh->offset, f) == (size_t)sh->offset;
  sh_free(sh);
  return ok;
}
int SndRefLoad(SndRef* r, const uint8_t* b, long n) {
  uint32_t hdr[2];
  if (n < 8) return 0;
  memcpy(hdr, b, 8);
  if (hdr[0] != CT_APUSTATE_MAGIC || !hdr[1] || hdr[1] >= (1u << 20) || (long)hdr[1] > n - 8) return 0;
  StateHandler* sh = sh_init(false, b + 8, (int)hdr[1]);
  apu_handleState(r->apu, sh);
  sh_free(sh);
  adopted(r);
  return 1;
}

// ---- The cost table ----
static uint8_t* timedRam(const uint8_t* b, uint16_t at, uint16_t size) {
  uint8_t* img = (uint8_t*)calloc(0x10000, 1);
  if (img) { memcpy(img + at, b, size); memcpy(img + 0xFFC0, apu_bootRom(), 0x40); }
  return img;
}
int SndRefTiming(SndTiming* t, const uint8_t* b, uint16_t at, uint16_t size) {
  uint8_t* img = timedRam(b, at, size);
  int ok = img && SndTimingBuild(t, img, at, (uint16_t)(at + size)) && SndTimingBuild(t, img, 0xFFC0, 0x0000);
  free(img);
  return ok;
}
long SndRefTimingExport(const uint8_t* b, uint16_t at, uint16_t size, uint8_t** out) {
  uint8_t* img = timedRam(b, at, size);
  long n = img ? SndTimingExport(img, at, size, out) : 0;
  free(img);
  return n;
}
