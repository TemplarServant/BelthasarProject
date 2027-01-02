// audio_inside.h - the sound's own state and its processor's ports, for the files that are the sound: audio.c, c7_clock.c and a
// check's replay (verify/apu_tape.c). The rest of the game has audio.h.
#ifndef CT_AUDIO_INSIDE_H
#define CT_AUDIO_INSIDE_H
#include "audio.h"
#include "c7_clock.h"
#include "sound/keep_music.h"
#include "sound/machine.h"
#include "sound/reference.h"

#define C7_NBLOCKS   6          // the blocks the boot uploads: loop terminator CPX #$000C at $C7:00C0
#define CT_AUD_FIFO (1 << 16)   // CtAudio.fifo, in samples (stereo pairs) -- 122 frames, more than the longest load (55.8)
struct CtAudio {
  const uint8_t* rom;                // retained for the song directory below (the IPL upload also
  long  romLen;                      //   reads it; both read, neither writes)
  SndRef* ref;                       // its reference (sound/reference.h), or NULL: the program has none
  SndMachine* mach;                  // the sound machine in C (sound/machine.h): the game's (CT_AUDIO_SPC=machine)
  int spc;                           // SPC_REF / SPC_MACHINE / SPC_BOTH (the lockstep: both, the game hears the reference)
  SndKeep* keep;                     // the mod "the music keeps its voices" (sound/keep_music.h): running beside `mach`, or NULL
  int keepVoices;                    //   ...asked for; it runs for a pack's songs too (CtAudioSetSongs):
  const CtSongFiles* songs; int songsTurn, songsSet;   //   the files, which pack's they are, and `keep` has them
  SndKeepSong songAt; int songAtKnown;   //   where they were in a `keep` that lost its step or came from a state
  int16_t outLast[3 * 2];            // the frame before's last samples (CtAudioSamples, with a pack's songs)
  int machPending;                   // the machine takes over at the vendored core's next $0299 (a seeded or loaded state)
  int   ready;
  double cycleCarry;                 // fractional APU cycles across frames; a clocked JSL's SPC time is DEBITED here
  int evenFrame;                     // the PPU's field this frame of SPC stands for (ppu.c evenFrame: an odd frame is short)
  int engineMode;                    // 0 field, 1 battle: the background block the loader clock charges
  int postLine;                      // raster line a JSL $C7:0004 begins on (default 12: the runner's early queue)
  int lastFrames, lastEndLine;       // the last clocked JSL: NMIs crossed, the line it returned on
  long long lastCode;                // ...and C7's own wall time, from its first instruction (the rule's wait to the post excluded)
  long lastPolls; long long lastMaster;   // ...its $2140 polls and master cycles
  int mutedFrame;                    // CtAudioFrame skipped this frame: a clocked JSL already ran its SPC time
  long rulePostAt, ruleNmiWait;      // the rule (CtAudioSetRulePost): where the CPU posts, master cycles past the vblank,
                                     //   and how long a later NMI's handler waits before the poll goes on
  long lastRuleStart;                // the last rule JSL's start, master cycles past the vblank (traces)
  int ruleNmiOff;                    // the rule: the caller runs with the NMI disabled (CtAudioSetRuleNmiOff) -- the listing's clock
  int ruleOff;                       // the rule does not apply to this instance (CtAudioSetRuleOff): its SPC is not the cartridge's
  int instant;                       // the mod (CtAudioSetInstant): a JSL's SPC time is not owed to the next frames, its output not played
  int ruleIrqLine;                   // the rule: the V-IRQ line whose handler waits for its H-blank (CtAudioSetRuleIrq; -1 none)
  LdClock c7;                        // the time of the call to the driver's code that is running (c7_clock.h)
  const C7Tape* tape;                // a check's replay of the cartridge's stores, or NULL: the game has none
  LdHdma hdma;                       // the HDMA the loader clock walks (CtAudioSetRuleHdma); kept across the JSLs of a chain
  long loadSpc;                      // the sound processor's cycles inside the current CtAudioLoadSong
  long hdmaOver;                     // the mean's HDMA plus this a frame (CtAudioSetRuleHdmaOver)
  // The output is the DSP's own stream, in order. snes/dsp.c keeps only its last 0x400 samples, and a clocked
  // `JSL $C7:0004` can run ~56 frames of SPC inside one host frame, so every sample is moved into this FIFO as it is
  // emitted (apuRun) and each output frame is the next 534 of them (song_load_freeze.md sec. 6).
  int16_t fifo[CT_AUD_FIFO * 2];
  unsigned fifoHead, fifoLen;        // head = the oldest sample
  unsigned seam;                     // instant uploads: samples left of the cut sound's 50 ms under the new one (instantJsl)
  long fifoDropped;                  // samples lost to a full FIFO or to more than 0x400 emitted between two takes
  uint16_t src[C7_NBLOCKS];          // as read from $C7:0010
  uint16_t dst[C7_NBLOCKS];          // as read from $C7:001C
  uint16_t size[C7_NBLOCKS];         // each block's leading size word
  const uint8_t* blk[C7_NBLOCKS];    // each block's bytes (after the size word): the ROM's or the container's
  const CtAssets* snd;               // the asset container the sound's data comes from, or NULL (the ROM)
  int ninst;                         // the instruments the sample table holds
};

// ---- The sound processor ----
// The game's is the sound machine in C (sound/machine.h: the boot ROM, the driver, the timers, the ports and the
// native S-DSP, timed by the listing's cycles). The vendored core (snes/apu.c, spc.c, dsp.c) is the reference:
// CT_AUDIO_SPC=ref runs it instead, CT_AUDIO_SPC=lockstep runs both and compares them (verify/lockstep.h; the game
// hears the reference). Belthasar defaults to the machine (CT_AUDIO_SPC_DEFAULT, CMakeLists.txt), the tools to the
// reference. A run seeded from an oracle state or a reference savestate starts on the vendored core and hands over
// at its next pass over the driver's main loop ($0299).
enum { SPC_REF = 0, SPC_MACHINE = 1, SPC_BOTH = 2 };
static inline int machineRuns(const CtAudio* a) { return a->spc == SPC_MACHINE && !a->machPending; }
static inline unsigned long long spcCycles(const CtAudio* a) { return machineRuns(a) ? (unsigned long long)SndMachineCycles(a->mach) : SndRefCycles(a->ref); }
static inline void W(CtAudio* a, int k, uint8_t v) {
  if (a->keep) SndKeepPort(a->keep, k, v);
  if (!machineRuns(a)) SndRefPortWrite(a->ref, k, v);
  if (a->spc != SPC_REF) SndMachinePortWrite(a->mach, k, v);
}
static inline uint8_t R(CtAudio* a, int k) { return machineRuns(a) ? SndMachinePortRead(a->mach, k) : SndRefPortOut(a->ref, k); }
int apuRun(CtAudio* a, int cycles);   // the sound processor runs; what it ran, an instruction's overshoot included
#endif
