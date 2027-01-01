// no_reference.c - the released program's side of the two ports to the emulator: there is none. The checks' programs link
// src/verify and snes/ in its place (CT_REFERENCE, CMakeLists.txt).
#include <stdio.h>
#include <stdlib.h>
#include "field_lock.h"
#include "sound/reference.h"
#include "vram_image.h"

// ---- sound/reference.h: SndRefNew says so, and the sound machine runs alone ----
SndRef* SndRefNew(void (*sink)(void* c, const int16_t* lr, int n), void* c) { (void)sink; (void)c; return 0; }
void SndRefFree(SndRef* r) { (void)r; }
void SndRefBeside(SndRef* r, struct SndMachine* m) { (void)r; (void)m; }
int SndRefRun(SndRef* r, int cycles, int toLoop) { (void)r; (void)cycles; (void)toLoop; return 0; }
void SndRefHand(SndRef* r, struct SndMachine* m) { (void)r; (void)m; }
void SndRefCompareRam(SndRef* r) { (void)r; }
uint32_t SndRefCycles(const SndRef* r) { (void)r; return 0; }
int SndRefPc(const SndRef* r) { (void)r; return 0; }
const uint8_t* SndRefRam(const SndRef* r) { (void)r; return 0; }
void SndRefPortWrite(SndRef* r, int k, uint8_t v) { (void)r; (void)k; (void)v; }
uint8_t SndRefPortIn(const SndRef* r, int k) { (void)r; (void)k; return 0; }
uint8_t SndRefPortOut(const SndRef* r, int k) { (void)r; (void)k; return 0; }
void SndRefTake(SndRef* r) { (void)r; }
void SndRefForget(SndRef* r) { (void)r; }
void SndRefNewest(SndRef* r, int16_t* lr, int n) { (void)r; (void)lr; (void)n; }
int SndRefVoices(const SndRef* r) { (void)r; return 0; }
int SndRefSeed(SndRef* r, const struct Apu* src) { (void)r; (void)src; return 0; }
int SndRefSave(SndRef* r, FILE* f) { (void)r; (void)f; return 0; }
int SndRefLoad(SndRef* r, const uint8_t* b, long n) { (void)r; (void)b; (void)n; return 0; }
struct Apu* SndRefApu(SndRef* r) { (void)r; return 0; }
void SndRefMeasure(FILE* dspLog, const long* frameNo) { (void)dspLog; (void)frameNo; }
void SndRefFollow(SndRef* r) { (void)r; }
void SndRefTracePorts(SndRef* r) { (void)r; }
int SndRefTiming(struct SndTiming* t, const uint8_t* b, uint16_t at, uint16_t size) { (void)t; (void)b; (void)at; (void)size; return 0; }
long SndRefTimingExport(const uint8_t* b, uint16_t at, uint16_t size, uint8_t** out) { (void)b; (void)at; (void)size; (void)out; return 0; }

// The debug traces' count of samples and file (snes/dsp.c keeps them for both S-DSPs where it is linked).
unsigned long ctDspSamples = 0;
void dsp_ctRawPcm(int16_t l, int16_t r) {
  static FILE* raw; static int asked;
  if (!asked) { const char* p = getenv("CT_DSP_RAWPCM"); asked = 1; raw = p && *p ? fopen(p, "wb") : NULL; }
  if (raw) { int16_t s[2] = { l, r }; fwrite(s, sizeof s, 1, raw); }
}

// ---- field_lock.h ----
static int none(const char* what) { fprintf(stderr, "%s: this program was made without the reference emulator -- ignored\n", what); return 0; }
void fieldLockInit(const char* statePath) { (void)statePath; none("CT_FIELDLOCK"); }
void fieldLockOracleFrame(FieldMain* fm) { (void)fm; }
void fieldLockWorldFrame(FieldMain* fm) { (void)fm; }
void fieldLockGrade(int frameNo) { (void)frameNo; }
int  fieldSeedVramFromEnv(const char* tag) { const char* p = getenv("CT_SEED_VRAM"); (void)tag; fieldCharsKnown(0); return p && *p ? none("CT_SEED_VRAM") : 0; }
int  fieldSeedState(const char* path) { return path && *path ? none("CT_AUDIO_SEEDSTATE") : 0; }
int  fieldSeedStateVram(uint16_t* vram) { (void)vram; return 0; }
void fieldSeedStateSound(struct CtAudio* a) { (void)a; }
int  fieldModeMapBuildTest(void) { none("--mapbuildtest"); return 2; }
