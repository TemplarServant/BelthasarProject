// sound/keep_music.h -- a mod: the music keeps its voices while sound effects play.
//
// The console has eight voices and the songs use up to all of them, so an effect takes two of the music's: commands 18 /
// 19 ($0D45 / $0D51) end what voices 7-6 or 5-4 played, the music's notes there are skipped until the effect ends, and
// while any effect plays the music has no vibrato and no tremolo ($0312: `$86` nonzero).
//
// With the mod a second sound machine plays the song. It is given everything the CPU gives the first one but the two
// commands that start an effect, so the whole song plays there. From the first machine only the voices the effects own are
// taken, with an echo of their own; the sound is the sum, clamped. The first machine is still the only one the game talks
// to: its ports, its waits and the song's marker do not change, so no frame of the game does. Off, none of this exists.
//
// A pack's songs (SndKeepSetFiles) are heard in place of that second machine's sound: it goes on playing the song unheard, and
// says when the song starts, stops, is kept aside for a fight and goes on, how far it has faded, and the pause.
//
// A pack's effects are heard in place of the first machine's voices that play them, which go on unheard. The file starts on
// the sample the effect does, goes on to its end, and is cut where the game cuts: another effect on those voices, a stop, a song.
// A file with a loop goes round while the effect has its voices. It takes the effect's pan, fade, speed and pause.
#ifndef CT_SOUND_KEEP_MUSIC_H
#define CT_SOUND_KEEP_MUSIC_H

#include <stdint.h>

#include "song_files.h"
#include "sound/machine.h"

typedef struct SndKeep SndKeep;

// Start beside `m`, wherever it is in a song; `out` receives the sound in place of m's sink. NULL when m cannot be copied
// now (inside an upload, before the driver): ask again a frame later. m's sink and observer are taken over until the free.
SndKeep* SndKeepNew(SndMachine* m, void (*out)(void* ctx, const int16_t* lr, int n), void* ctx);
void SndKeepFree(SndKeep* k);                         // m has its sink and observer back
void SndKeepPort(SndKeep* k, int port, uint8_t v);    // the CPU's store to $2140+port: before it is given to m
void SndKeepHold(SndKeep* k, int on);                 // m is about to hold an upload (SndMachineHold), or has: the song's
                                                      //   machine holds its own copy of it, and as long as m did
int  SndKeepRun(SndKeep* k);                          // after m ran: the song caught up and the sound given out. 0: it fell
                                                      //   out of step (free it and start again)
void SndKeepNewest(const SndKeep* k, int16_t* out, int n);   // the newest n samples given out (SndMachineNewest's twin)
// Which of the two sets of effects the sound RAM holds: 1 the fights'. Asked when an effect of a pack's may start.
void SndKeepSetWhich(SndKeep* k, int (*battle)(void* ctx, const uint8_t* aram), void* ctx);
// The files of a pack's songs, or NULL. `voices`: 0 = the mod is on for the files alone, and a song with no file is heard as
// the console has it. `was`: where the songs were in a mod that ended (SndKeepSongs), or NULL: a song under way begins anew.
typedef struct SndKeepSong {
  uint8_t song, heard;                 // $FF none; 0 the song's machine is heard, 1 the file, 2 the file's song stopped: silence
  uint8_t kept;                        // the song kept aside ($FF none), and its place
  uint32_t pos, keptPos, end;          // the place in the song; where it ends (CT_SONG_NEVER: it loops)
  int32_t gain;                        // 0 to 0x10000: it goes to where the fade and the pause have it in 8 ms
} SndKeepSong;
void SndKeepSetFiles(SndKeep* k, const CtSongFiles* files, int voices, const SndKeepSong* was);
SndKeepSong SndKeepSongs(const SndKeep* k);
// The state beside m's own (SndMachineSave): `buf` is the caller's to free. Load starts from an m already loaded.
int  SndKeepSave(SndKeep* k, uint8_t** buf, long* len);
SndKeep* SndKeepLoad(SndMachine* m, const uint8_t* buf, long len, void (*out)(void* ctx, const int16_t* lr, int n), void* ctx);
long SndKeepAnswerAt(void);                            // (the checks: where the kept answer, an int, is in the saved part)

// The parts, for the checks: every sample's music, effects and (as the console has it) first machine.
void SndKeepSetTap(SndKeep* k, void (*tap)(void* ctx, const int16_t* music, const int16_t* sfx, const int16_t* console), void* ctx);
void SndKeepSetSongObserver(SndKeep* k, void (*obs)(void* ctx, char kind, uint8_t a, uint8_t v, uint64_t io), void* ctx);   // the song's machine

#endif
