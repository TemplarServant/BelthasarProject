// effects_export.c - the game's own sound effects written out as a pack's (soundpack.h), for who makes new ones.
#include "soundpack.h"
#include "artfile.h"
#include "wavfile.h"
#include <stdio.h>
#include <string.h>

enum { LOOP = 4 * CT_SONG_RATE };   // one that goes on: its last four seconds go round

typedef struct Out { const char* folder; FILE* list; int made, kept; } Out;

static int one(void* ctx, int battle, int id, int16_t* lr, long n, int forever) {
  Out* o = (Out*)ctx; char path[CT_ART_PATH + 40]; const char* set = battle ? "battle" : "field";
  if (o->list) fprintf(o->list, n ? "%s/%03d.wav  %02X  %.2f%s\n" : "%s/%03d  %02X  no sound\n", set, id, id, (double)n / CT_SONG_RATE, forever ? "  goes on until the game stops it" : "");
  if (!n) return 1;
  snprintf(path, sizeof path, "%s/sfx/%s/%03d.wav", o->folder, set, id);
  if (ctArtPathIs(path, 0)) { o->kept++; return 1; }       // (it may be someone's work)
  if (!ctWavWrite(path, lr, n, forever ? n - LOOP : -1)) { fprintf(stderr, "sound pack: cannot write %s\n", path); return 0; }
  o->made++;
  return 1;
}
int CtEffectsExport(const char* folder, int* kept) {
  Out o = { folder, NULL, 0, 0 }; char path[CT_ART_PATH + 40]; int ok = 1;
  for (int set = 0; ok && set < 2; set++) {
    snprintf(path, sizeof path, "%s/sfx/%s", folder, set ? "battle" : "field");
    ok = ctArtFolderMake(path);
    if (!ok) fprintf(stderr, "sound pack: cannot write %s\n", path);
  }
  snprintf(path, sizeof path, "%s/sfx/list.txt", folder);
  if (ok && !ctArtPathIs(path, 0) && (o.list = ctArtNew(path)) != NULL)
    fprintf(o.list, "The game's sound effects: the file, its number in the scripts (hexadecimal), its seconds.\n"
                    "field: outside the fights. battle: in them, and there the same number is another sound.\n\n");
  ok = ok && CtEffectTakes(ctArtDataFile(), one, &o);
  if (o.list) fclose(o.list);
  *kept = o.kept;
  return ok ? o.made : -1;
}
