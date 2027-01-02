// soundpack.h - a pack's songs and sound effects, a mod: recordings heard in place of the game's own (soundpack.c; docs/ART_PACKS.md).
//
//   packs/<name>/music/<song>.wav         the song's number, three decimal digits; loops whole, or as its `smpl` chunk says
//   packs/<name>/music/<song>.once.wav    the same, played once
//   packs/<name>/music/<song>.ogg         ...or .once.ogg: OGG Vorbis; its loop in the tags LOOPSTART and LOOPLENGTH, or LOOPEND (oggfile.h)
//   packs/<name>/sfx/field/<effect>.wav   the effect's number, three decimal digits, outside the fights; sfx/battle: in them. Played
//                                         once; its `smpl` chunk's loop goes round while the game's effect lasts
//
// A WAV of 8, 16, 24 or 32 bits or of 32-bit floats; either one or two channels, 8 to 192 kHz, a song read from the disk as it plays.
#ifndef CT_SOUNDPACK_H
#define CT_SOUNDPACK_H
#include <stddef.h>
#include "song_files.h"
#ifdef __cplusplus
extern "C" {
#endif
const CtSongFiles* CtSoundPackSongs(int* turn);   // the songs and effects of the pack the options name (artpack.h), or NULL; `turn` changes with the pack
void CtSoundPackNow(int song);                    // the number of the song playing (-1 none), for the line below
void CtSoundPackStatus(char* out, size_t n);      // what the F1 overlay shows
int  CtSoundPackCheck(const char* folder);        // --pack-check: every song's and effect's file looked at, the refused ones named. Returns how many, with the odd names
int  CtEffectsExport(const char* folder, int* kept);   // (effects_export.c) the game's own effects, from the player's data, as a pack's: how many; -1 failed
// The game's own songs as a pack's (songs_export.c), in steps: started, a step while it says there is more, and what each song was.
enum { CT_SONGS = 0x53 };                         // (C7/01A1 takes an id below $53)
typedef struct CtSongSaid { int song, kind; double seconds, loop; } CtSongSaid;   // `song` -1: none ended in this step; `kind`: CT_SONG_... (song_files.h)
int  CtSoundsWhere(const char* folder);          // music/where.txt and sfx/where.txt: where the game plays each (sounds_where.c). 0: they cannot be written
int  CtSongsExport(const char* folder, int from, int to);   // 0: it cannot be written
int  CtSongsExportStep(CtSongSaid* said);         // 1 there is more
void CtSongsExportStop(void);                     // the song under way is dropped, the written ones stay
int  CtSongsExportGoing(void);
int  CtSongsExportSay(char* out, size_t n);       // a line for the window; how many were written, -1 failed
#ifdef __cplusplus
}
#endif
#endif
