// song_files.h - a pack's songs as the sound takes them (soundpack.c fills it, sound/keep_music.c asks): a mod.
//
// A place in a song is a count of the sound processor's samples (32,040 a second) since the song began, loops not taken out.
#ifndef CT_SONG_FILES_H
#define CT_SONG_FILES_H
#include <stdint.h>

enum { CT_SONG_RATE = 32040, CT_SONG_NEVER = 0xFFFFFFFFu };

typedef struct CtSongFiles {
  int (*open)(int song);                    // the song starts, or goes on: 1 the pack has it, and the two below are of this one
  int (*at)(uint32_t pos, int16_t lr[2]);   // the sample there: 1; 0 = the file cannot be read: the game's own song again
  uint32_t (*passEnd)(uint32_t pos);        // where the pass under way at `pos` ends (the file's end, or its loop's)
  int (*once)(void);                        // it does not loop: nothing after its end
} CtSongFiles;
#endif
