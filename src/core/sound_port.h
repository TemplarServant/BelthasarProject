// sound_port.h -- the sound seam (docs/DECOUPLING_PLAN.md, seam 3): one shape for `JSL C7/0004` as every engine
// issues it.
//
// The ROM already has the seam. No engine writes the APU's ports: each stages a four-byte command in the mailbox
// $7E:1E00-$1E03 and calls the sound driver's entry `JSL C7/0004` (59 sites), and a few poll the driver's answer
// on the out ports ($2141, $2143). The game's code reaches a sound backend only through a CtSoundPort: the field
// VM (ct_vm.h CtSceneSetSoundSink), the battle (battle.h CtBattleSetSoundSink), the title and the sequence stages
// (title_intro.h CtTitleIntroSetSoundSink) and the overworld (world.h CtWorldSetSoundPort). The host wires each of
// them to its backend -- today the SPC driver in C behind audio.c's CtAudioService; another backend takes the same
// commands. An engine with no port stages nothing and its polls read 0, so a headless run never waits on a sound
// processor that is not there.
#ifndef CT_SOUND_PORT_H
#define CT_SOUND_PORT_H
#include <stdint.h>

// The command, as the driver's entry finds it in the mailbox (audio_commands.md): `op` $1E00 (10 / 11 / 14 / 15 a
// song, 18 / 19 an effect, 70 the driver mode, 81.. the fades and volumes; 00 = nothing staged), then its three
// arguments $1E01-$1E03 (a song or effect id, a pan or a time, a volume).
enum { CT_SOUND_MAILBOX = 0x1E00 };         // the mailbox in the $7E page (battle_ram.h names the same byte BR_SOUND_CMD)
typedef struct CtSoundCmd { uint8_t op, p1, p2, p3; } CtSoundCmd;
static inline CtSoundCmd CtSoundCmdStaged(const uint8_t* mem7E) {
  CtSoundCmd c = { mem7E[CT_SOUND_MAILBOX], mem7E[CT_SOUND_MAILBOX + 1], mem7E[CT_SOUND_MAILBOX + 2], mem7E[CT_SOUND_MAILBOX + 3] };
  return c;
}

// Where the caller's JSL begins against the beam, in the caller's own terms (the timing rule, CLAUDE.md: a sound
// handshake costs the SPC time it needs from where the CPU's last wait left the beam). The field VM gives the raster
// line its op runs on; the battle gives the line its NMI service's last raster wait released (0 = none) and whether
// the service ran the pad latch. An engine whose post begins at a fixed point (the overworld's pass, inside its NMI;
// the title's exit) passes NULL.
typedef struct CtSoundAt { int line; int padLatch; } CtSoundAt;

typedef struct CtSoundPort {
  void* ctx;
  // `JSL C7/0004` on the staged mailbox of `mem7E` (the engine's $7E page; NULL from the title, whose stores go
  // through `mail`). Synchronous, as the ROM's is: the driver consumes the command before the JSL returns and clears
  // $1E00. Returns what the JSL cost the caller, in the caller's terms -- the field VM: frames * 1024 + the raster
  // line it returned on; the battle and the overworld: the vblanks it crossed -- or -1 when no clock prices it.
  int     (*post)(void* ctx, uint8_t* mem7E, const CtSoundAt* at);
  // Optional members, NULL when the backend has none:
  uint8_t (*port)(void* ctx, int k);          // the APU's out port $2140+k as the CPU reads it now (NULL reads 0)
  int     (*songBytes)(void* ctx, const uint8_t* mem7E, uint8_t out[2]);   // what a song command's JSL leaves in $1E02 /
                                              // $1E03 (C7/0A39-0A51: the song's record); 0 = the JSL writes neither
  int     (*voices)(void* ctx);               // how many DSP voices sound right now (a check's question)
  void    (*frameSpc)(void* ctx);             // one frame of the sound processor, for a headless fight under the rule
  void    (*mail)(void* ctx, int off, uint8_t v);   // `STA $1E00+off` for an engine that holds no $7E page (the title)
  void    (*wait)(void* ctx);                 // the title's `LDA $2143 / AND #0F / BEQ` ($7E:5AAA): until the driver answers
} CtSoundPort;

#endif
