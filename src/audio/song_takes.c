// song_takes.c - one of the game's songs played alone, for who writes it out (song_files.h CtSongTake).
//
// A sound machine of its own plays it from the player's data. A song that goes round comes back to a state it was in: the state is
// compared once a tick of the song (sound/driver.h SndDrvSongPlace), and the first that is an earlier one's again proves that it goes round.
// That may be several passes in one (a track that leaves a loop open takes the next of four places for it each time round): the pass is the
// shortest part of it after which the same is heard all along, and it began as early as the same was heard a pass later.
// The loop starts some seconds after that place, so that the echo of what came before the pass is in it both times.
#include "song_files.h"
#include "assets.h"
#include "audio.h"
#include "sound/machine.h"
#include "sound_port.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SETTLE = 4 * CT_SONG_RATE,        // samples from the state that comes back to the loop's start
       SHORTEST = 4096,                  // ...and a loop's at least (soundpack.c)
       QUIET = 30, RING = 10 * 60,       // frames without a sound: it is over; frames an ended song's echo may take
       FAINT = 2,                        // what the echo leaves for ever
       LIMIT = 15 * 60 * CT_SONG_RATE,   // samples: a song that has not come round by then does not in an hour either (seven, sounds of places:
       ENOUGH = 180 * CT_SONG_RATE,      //   their voices go round each in its own time), and this much of it is taken, to go round from
       LEAD = 10 * CT_SONG_RATE };       //   here

typedef struct Tick { uint64_t key, heard; uint32_t at; } Tick;
struct CtSongTake {
  CtAudio* a; CtAssets dat; int open;
  int16_t* lr; long n, cap, sound;       // the samples since the song began; the last that sounds ends at `sound`
  uint64_t began; int started, failed;
  Tick* tick; uint32_t ticks, tickCap; uint32_t* slot; uint32_t slots;   // each tick's state and place, and where to find a state
  uint8_t acc;
  int found; uint32_t loop, settle;      // the pass's ticks; the tick the state that came back was first seen on
  long end;                              // the samples to play, once the loop is known
  int over, quiet;                       // frames since its tracks ended, and without a sound
  void (*top)(void* ctx); void* topCtx;  // the machine's own look at the main loop's top
  uint8_t ram[0x20000];
};

static void taken(void* c, const int16_t* lr, int n) {
  CtSongTake* t = (CtSongTake*)c;
  if (!t->started) return;
  if (t->n + n > t->cap) {
    const long cap = t->cap ? t->cap * 2 : 1 << 20; int16_t* p = (int16_t*)realloc(t->lr, (size_t)cap * 4);
    if (!p) { t->failed = 1; return; }
    t->lr = p; t->cap = cap;
  }
  memcpy(t->lr + t->n * 2, lr, (size_t)n * 4);
  for (int i = 0; i < n * 2; i++) if (lr[i] > FAINT || lr[i] < -FAINT) t->sound = t->n + i / 2 + 1;
  t->n += n;
}
static void told(void* c, char what) { CtSongTake* t = (CtSongTake*)c; if (what == 'n') { t->started = 1; t->began = CtAudioMachine(t->a)->mixed; } }

static uint32_t* slotOf(const CtSongTake* t, uint64_t key) {
  uint32_t i = (uint32_t)(key ^ key >> 32) & (t->slots - 1);
  while (t->slot[i] && t->tick[t->slot[i] - 1].key != key) i = (i + 1) & (t->slots - 1);
  return t->slot + i;
}
static int room(CtSongTake* t) {                            // for one tick more
  if (t->ticks < t->tickCap) return 1;
  const uint32_t cap = t->tickCap ? t->tickCap * 2 : 1 << 15;
  Tick* k = (Tick*)realloc(t->tick, cap * sizeof *k); uint32_t* s = (uint32_t*)calloc((size_t)cap * 2, sizeof *s);
  if (k) t->tick = k;
  if (!k || !s) { free(s); return 0; }
  free(t->slot); t->slot = s; t->slots = cap * 2; t->tickCap = cap;
  for (uint32_t i = 0; i < t->ticks; i++) { uint32_t* at = slotOf(t, t->tick[i].key); if (!*at) *at = i + 1; }
  return 1;
}
static void loopFound(CtSongTake* t, uint32_t first) {
  const uint32_t now = t->ticks - 1; uint32_t pass = now - first;
  for (uint32_t part = pass / 2; part > 1; part--) {        // (long ones first: then a part of that again)
    if (pass % part) continue;
    uint32_t i = first;
    while (i + part <= now && t->tick[i].heard == t->tick[i + part].heard) i++;
    if (i + part > now) { pass = part; part = pass / 2 + 1; }
  }
  while (first && t->tick[first - 1].heard == t->tick[first - 1 + pass].heard) first--;
  uint32_t from = first;
  while (from < now && t->tick[from].at < t->tick[first].at + SETTLE) from++;
  t->loop = pass; t->settle = from; t->found = 1;
}
static void ticked(void* c) {                               // the program is between two passes of its main loop
  CtSongTake* t = (CtSongTake*)c; SndMachine* m = CtAudioMachine(t->a);
  t->top(t->topCtx);
  if (!t->started || t->failed || t->end) return;
  const SndSongPlace p = SndDrvSongPlace(&m->d); const int wrapped = p.ticks < t->acc;
  t->acc = p.ticks;
  if (!wrapped || !SndDrvSongNow(&m->d).playing) return;
  if (!room(t)) { t->failed = 1; return; }
  const uint32_t i = t->ticks++;
  t->tick[i].key = p.whole; t->tick[i].heard = p.heard; t->tick[i].at = (uint32_t)((m->d.clk.cyc - m->heldFor + 31) / 32 - t->began);
  if (!t->found) {
    uint32_t* at = slotOf(t, p.whole);
    if (*at) loopFound(t, *at - 1); else *at = i + 1;
  }
  if (t->found) {                                           // the loop's two ends, a whole number of passes apart
    uint32_t to = t->settle + t->loop;
    while (to <= i && t->tick[to].at - t->tick[t->settle].at < SHORTEST) to += t->loop;
    if (to <= i) t->end = (long)t->tick[to].at;
  }
}

static void post(CtSongTake* t, uint8_t command, uint8_t a) {
  uint8_t* mailbox = t->ram + CT_SOUND_MAILBOX;
  mailbox[1] = a; mailbox[2] = 0xFF; mailbox[3] = 0; mailbox[0] = command;
  CtAudioService(t->a, t->ram);
}
CtSongTake* CtSongTakeOpen(const char* data, int song) {
  CtSongTake* t = (CtSongTake*)calloc(1, sizeof *t);
  if (!t) return NULL;
  if (!(t->open = CtAssetsOpen(&t->dat, data))) fprintf(stderr, "sound pack: cannot open %s\n", data);
  if (t->open) t->a = CtAudioInitWith(NULL, 0, &t->dat);
  SndMachine* m = t->a ? CtAudioMachine(t->a) : NULL;
  if (!m) { if (t->open) fprintf(stderr, "sound pack: the sound did not start\n"); CtSongTakeClose(t); return NULL; }
  CtAudioSetRuleOff(t->a, 1);
  CtAudioSeedMailboxPage(t->a, t->ram);
  for (int f = 0; f < 30; f++) CtAudioFrame(t->a);         // (the driver waits out its echo after a start)
  SndMachineSetSink(m, taken, t);
  m->music = told; m->musicCtx = t;
  t->top = m->d.clk.loopTop; t->topCtx = m->d.clk.loopTopCtx;
  m->d.clk.loopTop = ticked; m->d.clk.loopTopCtx = t;
  post(t, 0x10, (uint8_t)song);
  return t;
}
int CtSongTakeStep(CtSongTake* t, int frames, CtSongTaken* out) {
  while (frames-- > 0) {
    const long sounded = t->sound;
    CtAudioFrame(t->a);
    if (t->failed) return -1;
    out->lr = t->lr; out->n = t->n; out->from = 0;
    if (!t->end && t->n >= LIMIT) { out->kind = CT_SONG_GOES_ON; out->n = ENOUGH; out->from = LEAD; return 0; }
    if (t->end && t->n >= t->end) { out->kind = CT_SONG_LOOPS; out->n = t->end; out->from = (long)t->tick[t->settle].at; return 0; }
    if (!t->started && ++t->over < RING) continue;          // (it waits for the last one's echo)
    if (t->started && SndDrvSongNow(&CtAudioMachine(t->a)->d).playing) continue;
    t->quiet = t->sound > sounded ? 0 : t->quiet + 1;
    if (t->quiet < QUIET && ++t->over < RING) continue;
    out->n = t->sound; out->kind = t->sound >= SHORTEST ? CT_SONG_ENDS : CT_SONG_SILENT;
    return 0;
  }
  return 1;
}
void CtSongTakeClose(CtSongTake* t) {
  if (!t) return;
  CtAudioFree(t->a);
  if (t->open) CtAssetsClose(&t->dat);
  free(t->lr); free(t->tick); free(t->slot); free(t);
}
