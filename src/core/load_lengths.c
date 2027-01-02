// load_lengths.c - the list of a run's loads (load_lengths.h). CT_LOADLEN_LOG=<file> writes it, CT_LOADLEN_PLAY=<file> gives
// every load the length the list says, in order: two builds that play one list may differ in nothing else. A line:
//   <kind> <id> f<frame it began on> <black frames> <1: the world's first pass at once> <cycles: own sprites scripts sound> <frames>
// The last: how many of the black frames the sounds sent meanwhile added. They add them in the game that plays the list too, so a
// load begins with the others.
// A load the list does not have next stops the run; past the list's end the game's own lengths stand.
#include "load_lengths.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char kind[16]; int id, frame, atOnce, added; long own, sprites, ops, sound; } Stretch;
static Stretch s_now;

static FILE* lengthsFile(const char* env, const char* mode, int* tried) {
  const char* e = *tried ? NULL : getenv(env);
  *tried = 1;
  if (!e || !*e) return NULL;
  FILE* f = fopen(e, mode);
  if (!f) { fprintf(stderr, "%s: %s does not open\n", env, e); exit(2); }
  return f;
}

int loadLengthBegin(const char* kind, int id, int frame, int own, int* atOnce) {
  static FILE* list; static int tried;
  if (!tried) list = lengthsFile("CT_LOADLEN_PLAY", "r", &tried);
  memset(&s_now, 0, sizeof s_now);
  snprintf(s_now.kind, sizeof s_now.kind, "%s", kind); s_now.id = id; s_now.frame = frame;
  char line[256];
  if (list && fgets(line, sizeof line, list)) {
    char k[16]; int i = -1, n = 0, once = 0, added = 0;
    if (sscanf(line, "%15s %x f%*d %d %d %*d %*d %*d %*d %d", k, &i, &n, &once, &added) != 5 || strcmp(k, kind) || i != id) {
      fprintf(stderr, "load-lengths: f%d the game loads %s %03X, the list says: %s\n", frame, kind, id, line); exit(2);
    }
    own = n - added;
    if (atOnce) *atOnce = once;
  }
  s_now.atOnce = atOnce ? *atOnce : 0;
  return own;
}
void loadLengthWork(long own, long sprites, long ops, long sound) { s_now.own = own; s_now.sprites = sprites; s_now.ops = ops; s_now.sound = sound; }
void loadLengthSound(long cycles, int frames) { s_now.sound += cycles; s_now.added += frames; }
void loadLengthEnd(int frames) {
  static FILE* log; static int tried;
  if (!tried) log = lengthsFile("CT_LOADLEN_LOG", "w", &tried);
  if (!log || !s_now.kind[0]) return;
  fprintf(log, "%s %03X f%d %d %d %ld %ld %ld %ld %d\n", s_now.kind, s_now.id, s_now.frame, frames, s_now.atOnce, s_now.own, s_now.sprites, s_now.ops, s_now.sound, s_now.added);
  fflush(log); s_now.kind[0] = 0;
}
int loadLength(const char* kind, int id, int frame, int own, int* atOnce, long cycles) {
  const int frames = loadLengthBegin(kind, id, frame, own, atOnce);
  loadLengthWork(cycles, 0, 0, 0); loadLengthEnd(frames);
  return frames;
}
