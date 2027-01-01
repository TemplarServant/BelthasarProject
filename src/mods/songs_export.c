// songs_export.c - the game's own songs written out as a pack's (soundpack.h), for who makes new ones. A song takes a while, so the work
// is done in steps: the window goes on between them, and nothing in a file depends on how long a step took.
#include "soundpack.h"
#include "artfile.h"
#include "wavfile.h"
#include <stdio.h>
#include <string.h>

static struct { int going, song, to, made, kept, silent, failed; char folder[CT_ART_PATH]; CtSongTake* take; } s_out;

static void fileOf(char* path, size_t n, int song, int once) { snprintf(path, n, "%s/music/%03d%s.wav", s_out.folder, song, once ? ".once" : ""); }
static int there(int song) {
  char path[CT_ART_PATH + 40];
  for (int once = 0; once < 2; once++) { fileOf(path, sizeof path, song, once); if (ctArtPathIs(path, 0)) return 1; }
  return 0;
}
static int failed(const char* what) { fprintf(stderr, "sound pack: %s\n", what); s_out.failed = 1; CtSongsExportStop(); return 0; }

int CtSongsExport(const char* folder, int from, int to) {
  char path[CT_ART_PATH + 40];
  CtSongsExportStop();
  memset(&s_out, 0, sizeof s_out);
  snprintf(s_out.folder, sizeof s_out.folder, "%s", folder);
  s_out.song = from; s_out.to = to < CT_SONGS - 1 ? to : CT_SONGS - 1; s_out.going = 1;
  snprintf(path, sizeof path, "%s/music", folder);
  if (!ctArtFolderMake(path)) return failed("the music folder cannot be made");
  return 1;
}
int CtSongsExportStep(CtSongSaid* said) {
  CtSongTaken got;
  said->song = -1;
  if (!s_out.going) return 0;
  if (s_out.song > s_out.to) { CtSongsExportStop(); return 0; }
  if (!s_out.take) {
    if (there(s_out.song)) { s_out.kept++; s_out.song++; return 1; }   // (it may be someone's work)
    if (!(s_out.take = CtSongTakeOpen(ctArtDataFile(), s_out.song))) return failed("the songs cannot be played");
    return 1;
  }
  const int more = CtSongTakeStep(s_out.take, 10, &got);
  if (more > 0) return 1;
  if (more < 0) return failed("no memory for a song");
  const long n = got.n, from = got.from;
  if (got.kind != CT_SONG_SILENT) {
    char path[CT_ART_PATH + 40];
    fileOf(path, sizeof path, s_out.song, got.kind == CT_SONG_ENDS);
    if (!ctWavWrite(path, got.lr, n, got.kind == CT_SONG_ENDS ? -1 : from)) { fprintf(stderr, "sound pack: cannot write %s\n", path); return failed("the export stopped"); }
    s_out.made++;
  } else s_out.silent++;
  said->song = s_out.song; said->kind = got.kind; said->seconds = (double)n / CT_SONG_RATE; said->loop = got.kind != CT_SONG_ENDS ? (double)(n - from) / CT_SONG_RATE : 0;
  CtSongTakeClose(s_out.take); s_out.take = NULL; s_out.song++;
  return 1;
}
void CtSongsExportStop(void) { CtSongTakeClose(s_out.take); s_out.take = NULL; s_out.going = 0; }
int CtSongsExportGoing(void) { return s_out.going; }
int CtSongsExportSay(char* out, size_t n) {
  if (s_out.failed) snprintf(out, n, "The songs could not be written: is there room on the disk?");
  else if (s_out.going) snprintf(out, n, "Song %d of %d.", s_out.song + 1, s_out.to + 1);
  else snprintf(out, n, "%d songs written, %d already there, %d without a sound of their own.", s_out.made, s_out.kept, s_out.silent);
  return s_out.failed ? -1 : s_out.made;
}
