// sound/reference.h -- the sound machine's reference: the vendored SPC700 and S-DSP (snes/), for CT_AUDIO_SPC=ref / lockstep and
// for a run seeded from a state of the cartridge's. A program made without the emulator has none: SndRefNew gives NULL, and
// nothing else here is called (src/app/no_reference.c). With it: src/verify/sound_reference.c.
#ifndef CT_SOUND_REFERENCE_H
#define CT_SOUND_REFERENCE_H
#include <stdint.h>
#include <stdio.h>

struct Apu;
struct SndMachine;
struct SndTiming;
typedef struct SndRef SndRef;

// `sink` gets every sample made, in order; with lr NULL, how many were lost.
SndRef* SndRefNew(void (*sink)(void* c, const int16_t* lr, int n), void* c);
void     SndRefFree(SndRef* r);
void     SndRefBeside(SndRef* r, struct SndMachine* m);          // CT_AUDIO_SPC=lockstep: run `m` along and compare
int      SndRefRun(SndRef* r, int cycles, int toLoop);           // the cycles run; toLoop: stop at the driver's main loop ($0299)
void     SndRefHand(SndRef* r, struct SndMachine* m);            //   ...where the machine takes over
void     SndRefCompareRam(SndRef* r);
uint32_t SndRefCycles(const SndRef* r);
int      SndRefPc(const SndRef* r);
const uint8_t* SndRefRam(const SndRef* r);
void     SndRefPortWrite(SndRef* r, int k, uint8_t v);
uint8_t  SndRefPortIn(const SndRef* r, int k);
uint8_t  SndRefPortOut(const SndRef* r, int k);
void     SndRefTake(SndRef* r);                                  // the samples made since the last take, to the sink
void     SndRefForget(SndRef* r);                                //   ...or dropped
void     SndRefNewest(SndRef* r, int16_t* lr, int n);
int      SndRefVoices(const SndRef* r);
int      SndRefSeed(SndRef* r, const struct Apu* src);           // the picture's field the state was in, -1 unknown
int      SndRefSave(SndRef* r, FILE* f);
int      SndRefLoad(SndRef* r, const uint8_t* b, long n);
struct Apu* SndRefApu(SndRef* r);
void     SndRefMeasure(FILE* dspLog, const long* frameNo);       // CT_SPC_COVERAGE, CT_MIXER_CAPTURE, and this CT_DSP_LOG
void     SndRefFollow(SndRef* r);                                //   ...the capture follows this one from here
void     SndRefTracePorts(SndRef* r);                            // CT_AUDIO_PORTTRACE: the processor's side
// The cost table (timing.h) of the driver's block `b` at `at`, and of the boot ROM, timed on the SPC700; 0: cannot.
int      SndRefTiming(struct SndTiming* t, const uint8_t* b, uint16_t at, uint16_t size);
long     SndRefTimingExport(const uint8_t* b, uint16_t at, uint16_t size, uint8_t** out);
#endif
