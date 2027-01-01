// effect_takes.c - each of the game's sound effects played alone, for who writes them out (song_files.h CtEffectTakes).
//
// A sound machine of its own plays them from the player's data, and each is taken where a pack's file would take its place
// (sound/keep_music.h): a pack of these sounds as the game does, sample for sample.
#include "song_files.h"
#include "assets.h"
#include "audio.h"
#include "sound/keep_music.h"
#include "sound_port.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { QUIET = 30,                       // frames without a sound: it is over (the echo's pauses are shorter)
       LONGEST = 12 * 60,                // frames (the longest that ends takes 8.5 seconds): one that still plays then goes on until the game stops it
       FOREVER = 8 * CT_SONG_RATE };     // ...this much of it

typedef struct Take {
  CtAudio* a; int16_t* lr; long n, cap;  // the effects' part, from sample `from` of the machine's
  uint64_t from, began; int started;
  CtAssets dat;
  uint8_t ram[0x20000];
} Take;
static Take* s_take;

static void taken(void* c, const int16_t* music, const int16_t* sfx, const int16_t* console) {
  Take* t = (Take*)c;
  (void)music; (void)console;
  if (t->n == t->cap) {
    int16_t* p = (int16_t*)realloc(t->lr, (size_t)(t->cap ? t->cap * 2 : 65536) * 4);
    if (!p) return;
    t->lr = p; t->cap = t->cap ? t->cap * 2 : 65536;
  }
  memcpy(t->lr + t->n++ * 2, sfx, 4);
}
static int noSong(int song) { (void)song; return 0; }
static int begins(int group, int battle, int id) {     // (the moment a pack's file would start; there is none: the game's plays)
  (void)group; (void)battle; (void)id;
  s_take->began = CtAudioMachine(s_take->a)->mixed; s_take->started = 1;
  return 0;
}
static void post(Take* t, uint8_t command, uint8_t a, uint8_t b) {
  uint8_t* mailbox = t->ram + CT_SOUND_MAILBOX;
  mailbox[1] = a; mailbox[2] = b; mailbox[3] = 0; mailbox[0] = command;
  CtAudioService(t->a, t->ram);
}
static int voicesBusy(const Take* t) { return SndDrvEffectVoices(&CtAudioMachine(t->a)->d); }

// The effect from its first sample to its last that sounds: its length, 0 none. `forever`: it was still going.
static long play(Take* t, int id, int16_t** at, int* forever) {
  long end = 0;
  t->from += (uint64_t)t->n; t->n = 0; t->started = 0;
  post(t, 0x18, (uint8_t)id, 0x80);
  for (int f = 0, quiet = 0; f < LONGEST && quiet < QUIET; f++) {
    const long was = t->n;
    CtAudioFrame(t->a);
    int sounds = voicesBusy(t) != 0;
    for (long i = was; i < t->n; i++) if (t->lr[i * 2] || t->lr[i * 2 + 1]) end = i + 1, sounds = 1;
    quiet = sounds ? 0 : quiet + 1;
  }
  *forever = voicesBusy(t) != 0;
  post(t, 0xF0, 0, 0);
  const long made = t->n;
  for (int f = 0, quiet = 0; f < 300 && quiet < QUIET; f++) {   // the next one finds silence
    const long was = t->n; int sounds = 0;
    CtAudioFrame(t->a);
    for (long i = was; i < t->n; i++) sounds |= t->lr[i * 2] || t->lr[i * 2 + 1];
    quiet = sounds ? 0 : quiet + 1;
  }
  const long first = t->started ? (long)(t->began - t->from) : 0;
  if (!t->started || first >= end) return 0;
  *at = t->lr + first * 2;
  if (*forever && made - first < FOREVER) *forever = 0;
  return *forever ? FOREVER : end - first;
}

int CtEffectTakes(const char* data, CtEffectTake each, void* ctx) {
  static const CtSongFiles ASKED = { noSong, NULL, NULL, NULL, begins, NULL };
  Take* t = (Take*)calloc(1, sizeof *t); int ok = 0, open;
  if (!t) return 0;
  s_take = t;
  if (!(open = CtAssetsOpen(&t->dat, data))) fprintf(stderr, "sound pack: cannot open %s\n", data);
  if (open) t->a = CtAudioInitWith(NULL, 0, &t->dat);
  if (t->a && CtAudioMachine(t->a)) {
    CtAudioSetRuleOff(t->a, 1);
    CtAudioSeedMailboxPage(t->a, t->ram);
    for (int f = 0; f < 30; f++) CtAudioFrame(t->a);       // (the driver waits out its echo after a start)
    CtAudioSetSongs(t->a, &ASKED, 1);
    ok = CtAudioKeep(t->a) != NULL;
  }
  if (ok) { SndKeepSetTap(CtAudioKeep(t->a), taken, t); t->from = CtAudioMachine(t->a)->mixed; }
  else if (open) fprintf(stderr, "sound pack: the sound did not start\n");
  for (int set = 0; ok && set < 2; set++) {
    post(t, 0x70, (uint8_t)set, 0);                        // the field's effects or the fights' into the sound's memory
    for (int id = 0; ok && id < 256; id++) {
      const uint8_t* entry = CtAudioAram(t->a) + 0x2F00 + id * 4; int16_t* at = NULL; int forever = 0;
      if (!entry[1] && !entry[3]) continue;                // (no such effect)
      const long n = play(t, id, &at, &forever);
      ok = each(ctx, set, id, at, n, forever);
    }
  }
  CtAudioFree(t->a);
  if (open) CtAssetsClose(&t->dat);
  free(t->lr); free(t); s_take = NULL;
  return ok;
}
