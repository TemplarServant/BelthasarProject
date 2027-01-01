// song_files.h - a pack's songs and sound effects as the sound takes them (soundpack.c fills it, sound/keep_music.c asks): a mod.
//
// A place in a song is a count of the sound processor's samples (32,040 a second) since the song began, loops not taken out.
#ifndef CT_SONG_FILES_H
#define CT_SONG_FILES_H
#include <stdint.h>

enum { CT_SONG_RATE = 32040, CT_SONG_NEVER = 0xFFFFFFFFu };

// A place in an effect: in samples of the sound processor's, 16 bits of them under one (its speed can change as it plays).
typedef struct CtEffectAt { uint64_t pos; uint8_t loop, again; } CtEffectAt;   // `loop`: it goes back at its loop's end; `again`: it has
typedef struct CtSongFiles {
  int (*open)(int song);                    // the song starts, or goes on: 1 the pack has it, and the two below are of this one
  int (*at)(uint32_t pos, int16_t lr[2]);   // the sample there: 1; 0 = the file cannot be read: the game's own song again
  uint32_t (*passEnd)(uint32_t pos);        // where the pass under way at `pos` ends (the file's end, or its loop's)
  int (*once)(void);                        // it does not loop: nothing after its end
  // The effects, or NULL: the pack has none. `group`: 0 the voices 7-6 (command 18), 1 the voices 5-4 (19); each plays one at a time.
  int (*effect)(int group, int battle, int id);   // one starts, of the field's set or of the fights': 1 the pack has it, and the next is of it
  int (*effectAt)(int group, CtEffectAt* at, int16_t lr[2]);   // the sample there; 0 = the file is over
} CtSongFiles;

// Each of the game's own effects, played alone from the player's data file: its samples (stereo, the caller's to change), n = 0 when it has
// no sound, `forever` when it goes on until it is stopped (then the first 8 seconds). `each` returns 0 to stop. 1 = all done.
typedef int (*CtEffectTake)(void* ctx, int battle, int id, int16_t* lr, long n, int forever);
int CtEffectTakes(const char* data, CtEffectTake each, void* ctx);   // (audio/effect_takes.c)

// One of the game's own songs played alone, as a file would hold it: from the moment a pack's file would start to the end of a pass.
enum { CT_SONG_LOOPS = 1, CT_SONG_ENDS, CT_SONG_SILENT, CT_SONG_GOES_ON };   // (GOES_ON: it never comes round; a part of it that may)
typedef struct CtSongTaken { int kind; int16_t* lr; long n, from; } CtSongTaken;   // stereo, `from`: where its loop starts (the loop's end is the file's)
typedef struct CtSongTake CtSongTake;
CtSongTake* CtSongTakeOpen(const char* data, int song);                  // (audio/song_takes.c) NULL: no sound or no data
int  CtSongTakeStep(CtSongTake* t, int frames, CtSongTaken* out);        // some more of it: 1 there is more, 0 done (`out`), -1 no memory
void CtSongTakeClose(CtSongTake* t);
#endif
