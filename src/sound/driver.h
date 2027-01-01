// sound/driver.h -- the sound processor's program as native C: the boot ROM ($FFC0, the IPL) and the cartridge's
// sound driver (Akao, block 0 of the $C7 upload, ARAM $0200-$1DEE) with its tick, sequencer, events, slides, voices,
// commands and upload session. The map and each routine's reading: disasm/notes/audio_spc_driver.md (listing:
// `python tools/spc700dis.py driver --follow 0200 --table 1554:60,1608:60,1680:16,16A0:16,16C0:32,1544:8`).
// src/verify/lockstep.c compares it against the original on the vendored SPC700, instruction by instruction.
//
// State: SndDrv::m, in the sound processor's own RAM layout (so the lockstep compares it byte for byte); driver.c names
// each field it uses (D_ / T_ / P_). The same 64 KB is the S-DSP's memory, given to the mixer by sound/machine.h.
// Time: each routine marks the driver's address as it runs (SndClockAt) and the walker charges the instructions since
// the last mark from the cost table (sound/timing.h), so every access the outside sees lands on the original's cycle.
// The outside: SndDrvHost (S-DSP registers, ports, timers, control registers, the RAM stores the S-DSP may read). The
// machine runs the program in a coroutine and stops it at an instruction boundary (SndClock.want).
#ifndef CT_SOUND_DRIVER_H
#define CT_SOUND_DRIVER_H

#include <setjmp.h>
#include <stdint.h>

#include "sound/timing.h"

typedef struct SndDrvHost {
  void* ctx;
  void    (*dspWrite)(void* ctx, uint8_t reg, uint8_t val);   // an S-DSP register write ($00-$7F) at SndClock.io
  uint8_t (*dspRead)(void* ctx, uint8_t reg);                  // an S-DSP register read ($00-$7F) at SndClock.io
  uint8_t (*portRead)(void* ctx, int k);                       // the CPU's port k ($F4+k) at SndClock.io
  void    (*portWrite)(void* ctx, int k, uint8_t val);         // the driver's port k at SndClock.io
  uint8_t (*timerRead)(void* ctx, int k);                      // timer k's counter ($FD+k): read, and so cleared
  void    (*control)(void* ctx, uint8_t reg, uint8_t val);     // $F1 (timers, port clears, the boot ROM), $FA-$FC
  void    (*ramWrite)(void* ctx, uint16_t adr, uint8_t val);   // a store the S-DSP may read, before it lands
  void    (*stuck)(void* ctx);                                 // the program cannot go on (an IPL jump elsewhere)
  void    (*music)(void* ctx, char what);                      // NULL, or told of the song ($BC): 'x' it stops, 's' its state is kept
                                                               //   aside, 'n' it starts, 'r' it goes on from the kept state. And of an
                                                               //   effect: 'A' one starts on voices 7-6, 'B' on 5-4, 'a' 'b' it is
                                                               //   stopped. No cycle.
} SndDrvHost;

// The SPC700's time: the cycle the next instruction starts on and its address; the marks walk the code with the cost
// table. The program stops (boundary) before any instruction that starts at or after `want`.
typedef struct SndClock {
  const SndTiming* tim;
  uint64_t cyc;         // the next instruction's start (apu.c's count)
  uint16_t ip;          // ... and its address
  uint64_t want;        // the host's time: no instruction starts at or after it before boundary() returns
  void (*boundary)(void* ctx);   // called with cyc >= want (the machine yields there)
  void* boundaryCtx;
  uint64_t io;          // the cycle of the access being made (apu.c's count at it: the instruction's start + the
                        //   access's index + 1), for the host callbacks
  uint64_t insStart;    // the instruction making it
  uint16_t insPc;
  int err;              // 1 the walk met an address the table does not know or ran away, 2 an access the table does
  uint16_t errAt;       //   not list, 3 the IPL jumped elsewhere than the driver
  uint16_t errTo;
  void (*trace)(void* ctx, uint16_t pc, uint64_t cyc);   // each instruction charged (the lockstep)
  void* traceCtx;
  void (*loopTop)(void* ctx);   // the main loop's top ($0299) about to run: the program is between two passes
  void* loopTopCtx;
} SndClock;

// The program's entries: the boot ROM ($FFC0), the driver's main loop ($0299), the SPC700's reset (its 8 cycles --
// five reads, an idle, the vector's two -- then the boot ROM: power-on).
enum { SND_ENTRY_IPL = 1, SND_ENTRY_LOOP = 2, SND_ENTRY_RESET = 3 };

typedef struct SndDrv {
  uint8_t m[0x10000];   // the sound processor's RAM, in its own layout
  SndDrvHost host;
  SndClock clk;
  int entry;            // where SndDrvProgram starts
  int taking;           // port 0 is not a command now: an upload's tokens, the boot ROM's bytes, the post a refused song waits for
                        //   (the program's own position, not RAM; sound/keep_music.h reads it)
  jmp_buf jb;           // the jumps to the main loop (`MOV SP,#$FF / JMP $0299`) and to the boot ROM (`JMP $FFC0`)
} SndDrv;

// The walker (driver.c): the program is now at `pc` -- the instructions from the last mark charged up to it.
void SndClockAt(SndDrv* d, uint16_t pc);

void     SndDrvInit(SndDrv* d, const SndDrvHost* host);   // m, clk and entry are the caller's
// The program, from d->entry (the IPL at clk.cyc, or the main loop's top at $0299 with the RAM a running driver's).
// Never returns: run it in a coroutine (sound/coro.h) and let SndClock.boundary give the time back.
void     SndDrvProgram(SndDrv* d);

// For the mod "the music keeps its voices" (sound/keep_music.h): the voices the effects own ($86), and the effects taken
// out of a driver that stands at its main loop's top, as if each had ended there.
uint8_t  SndDrvEffectVoices(const SndDrv* d);
void     SndDrvDropEffects(SndDrv* d);
int      SndDrvMeterOn(const SndDrv* d);   // command FF 01: the ports carry the voices' levels, not answers
// The song as the program has it, for the same mod with a pack's songs: its id ($FF none), whether a track of it plays, the
// pause, mono, and the music's fade (0 to $FF00).
typedef struct SndSongNow { uint8_t song, playing, paused, mono; uint16_t fade; } SndSongNow;
SndSongNow SndDrvSongNow(const SndDrv* d);
// Where the song is, as two numbers. `heard`: every track's place, its countdown and the settings its notes take: what sounds. `whole`: that and
// the open loops: two ticks with the same one play the same for ever after. Left out of both: the low bytes of what slides and the phases of
// the vibratos, which drift from one pass to the next and are not heard, and how often an endless loop went round. `ticks`: the music's tick
// counter's fraction; it gets smaller when a tick of the song has passed.
typedef struct SndSongPlace { uint64_t heard, whole; uint8_t ticks; } SndSongPlace;
SndSongPlace SndDrvSongPlace(const SndDrv* d);
// The effects of a group (0 voices 7-6, 1 voices 5-4) as the program has them: the voices it has now, the fade (0 to $FF00), the
// speed (command 89: + speed / 128), the pause, mono; and, when one has just started, its id, its pan and the voices it took.
typedef struct SndEffectNow { uint8_t voices, speed, paused, mono, id, pan, took; uint16_t fade; } SndEffectNow;
SndEffectNow SndDrvEffectNow(const SndDrv* d, int group);

#endif
