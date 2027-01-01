
#ifndef APU_H
#define APU_H

#include <stdint.h>
#include <stdbool.h>

typedef struct Apu Apu;

#include "snes.h"
#include "spc.h"
#include "dsp.h"
#include "statehandler.h"

typedef struct Timer {
  uint8_t cycles;
  uint8_t divider;
  uint8_t target;
  uint8_t counter;
  bool enabled;
} Timer;

struct Apu {
  Snes* snes;
  Spc* spc;
  Dsp* dsp;
  uint8_t ram[0x10000];
  bool romReadable;
  uint8_t dspAdr;
  uint32_t cycles;
  uint8_t inPorts[6]; // includes 2 bytes of ram
  uint8_t outPorts[4];
  Timer timer[3];
};

Apu* apu_init(Snes* snes);
void apu_free(Apu* apu);
void apu_reset(Apu* apu);
const uint8_t* apu_bootRom(void);   // the 64-byte boot ROM at $FFC0 (src/audio/audio.c: the sound machine's cost table)
void apu_handleState(Apu* apu, StateHandler* sh);
int apu_runCycles(Apu* apu, int wantedCycles);
extern void (*g_apuOpHook)(Apu* apu, uint16_t pc);                       // measuring hooks, NULL by default
extern void (*g_apuDspWriteHook)(Apu* apu, uint8_t adr, uint8_t val);
extern void (*g_apuReadHook)(Apu* apu, uint16_t adr, uint8_t val);       // the SPC700's bus reads / writes
extern void (*g_apuWriteHook)(Apu* apu, uint16_t adr, uint8_t val);
extern void (*g_apuRamWriteHook)(Apu* apu, uint16_t adr, uint8_t val);
extern void (*g_apuDspReadHook)(Apu* apu, uint8_t adr, uint8_t val);
uint8_t apu_read(Apu* apu, uint16_t adr);
void apu_write(Apu* apu, uint16_t adr, uint8_t val);
uint8_t apu_spcRead(void* mem, uint16_t adr);
void apu_spcWrite(void* mem, uint16_t adr, uint8_t val);
void apu_spcIdle(void* mem, bool waiting);

#endif
