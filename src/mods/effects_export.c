// effects_export.c - the game's own sound effects written out as a pack's (soundpack.h), for who makes new ones.
#include "soundpack.h"
#include "artfile.h"
#include <stdio.h>
#include <string.h>

enum { LOOP = 4 * CT_SONG_RATE, SEAM = CT_SONG_RATE / 20 };   // one that goes on: its last four seconds go round

typedef struct Out { const char* folder; FILE* list; int made, kept; } Out;

static void put(uint8_t** p, uint32_t v, int n) { while (n--) { *(*p)++ = (uint8_t)v; v >>= 8; } }
static int wavWrite(const char* path, int16_t* lr, long n, int loop) {
  uint8_t head[44], tail[68], *p = head;
  if (loop)                                                // the loop's end runs into what comes before its start
    for (int i = 0; i < SEAM * 2; i++) {
      const int k = i / 2 + 1, to = (int)(n - SEAM) * 2 + i;
      lr[to] = (int16_t)(((int64_t)lr[to] * (SEAM - k) + (int64_t)lr[to - LOOP * 2] * k) / SEAM);
    }
  memcpy(p, "RIFF", 4); p += 4; put(&p, (uint32_t)(36 + n * 4 + (loop ? 68 : 0)), 4);
  memcpy(p, "WAVEfmt ", 8); p += 8; put(&p, 16, 4); put(&p, 1, 2); put(&p, 2, 2); put(&p, CT_SONG_RATE, 4); put(&p, CT_SONG_RATE * 4, 4);
  put(&p, 4, 2); put(&p, 16, 2); memcpy(p, "data", 4); p += 4; put(&p, (uint32_t)(n * 4), 4);
  p = tail; memset(tail, 0, sizeof tail);
  memcpy(p, "smpl", 4); p += 4; put(&p, 60, 4); p += 8; put(&p, 1000000000u / CT_SONG_RATE, 4); put(&p, 60, 4); p += 12; put(&p, 1, 4); p += 4;
  p += 8; put(&p, (uint32_t)(n - LOOP), 4); put(&p, (uint32_t)(n - 1), 4);
  FILE* f = ctArtNew(path);
  int ok = f && fwrite(head, 1, sizeof head, f) == sizeof head;
  for (long i = 0; ok && i < n * 2; i++) { uint8_t b[2], *q = b; put(&q, (uint16_t)lr[i], 2); ok = fwrite(b, 1, 2, f) == 2; }
  if (ok && loop) ok = fwrite(tail, 1, sizeof tail, f) == sizeof tail;
  if (f && fclose(f)) ok = 0;
  if (f && !ok) ctArtGone(path);
  return ok;
}

static int one(void* ctx, int battle, int id, int16_t* lr, long n, int forever) {
  Out* o = (Out*)ctx; char path[CT_ART_PATH + 40]; const char* set = battle ? "battle" : "field";
  if (o->list) fprintf(o->list, n ? "%s/%03d.wav  %02X  %.2f%s\n" : "%s/%03d  %02X  no sound\n", set, id, id, (double)n / CT_SONG_RATE, forever ? "  goes on until the game stops it" : "");
  if (!n) return 1;
  snprintf(path, sizeof path, "%s/sfx/%s/%03d.wav", o->folder, set, id);
  if (ctArtPathIs(path, 0)) { o->kept++; return 1; }       // (it may be someone's work)
  if (!wavWrite(path, lr, n, forever)) { fprintf(stderr, "sound pack: cannot write %s\n", path); return 0; }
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
