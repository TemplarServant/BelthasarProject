// verify/keep_check.c -- `ct.exe --keepmusic`: the mod "the music keeps its voices" (sound/keep_music.h) against the
// console's machine without it, sample for sample. No game: the game's own song loader and the ports.
//
//   ct.exe --keepmusic song <id> <frames> <from> <fxfrom> [seed=<n>] [save=<n>] [change=<id2>]
//       the song with random effects over it from frame <fxfrom>, the mod on from <from>, beside a second sound system
//       that plays the same song and gets no effect. Effects only after the mod: the mod's music equals it sample for
//       sample. An effect before it, or other commands and song changes (change=): the same notes, the two a few cycles
//       apart. save=: the state saved and loaded back in place every <n> frames.
//   ct.exe --keepmusic effects                            every effect alone, no song: the mod's effects equal the console's?
//   ct.exe --keepmusic over <id> <frames> [seed=<n>] [save=<n>]   the effects while a song plays, with their echo
//   ct.exe --keepmusic instant <id> <id2> <frames> [seed=<n>] [save=<n>]   both sound mods: the uploads that cost no frames
//       (CtAudioSetInstant) and this one, song changes with effects playing: each song's notes are its notes alone, and
//       the console's machine is the one of the same run without this mod
//   ct.exe --keepmusic sets <id> <frames> [save=<n>]   the instant uploads and command $70 (another set of effects under a song
//       that goes on), every 97 frames, without this mod and with it, beside a song nobody interrupts: no sound is lost,
//       none waits, and the song's notes come when they come there
//   ct.exe --keepmusic seam <id> <id2> <frames>       the instant uploads, song <id2> asked for while <id> plays: how loud the
//       output is around the command; the first song goes on for 50 ms under the second
//   ct.exe --keepmusic state                          a savestate whose part of the mod is another build's: the sound loads
//   ct.exe --keepmusic files [save=<n>]              a pack's songs (song_files.h), made here: where in its file each step of a
//       session has the song (a start, a pause, a fight and back, a fade, an end, another pack) and how loud; and the game's
//       machine beside one with no pack
//   ct.exe --keepmusic effectfiles [save=<n>]         a pack's effects, the one CT_ART_PACK names: the game's own, written here as
//       --effects-export does, in the middle of a song that must not notice. Each effect of both sets has to sound as the game's, sample for sample; then the stops, the
//       pauses, the fades, the speed and the pan over a song, and the game's machine beside one with no pack
//   ct.exe --keepmusic songfiles <id>[,<id>...]       the game's songs (hexadecimal), written here as --songs-export does into the folder
//       CT_ART_PACK names, in the middle of another song that must not notice: each played as the pack's beside the game's own, for two
//       passes (two minutes at most) past the file's end: sample for sample up to the seam, then as loud every tenth of a second
//   ct.exe --keepmusic effecttone <effect> <hz>       that effect of the pack CT_ART_PACK names, a tone that loops, read for 3 seconds at
//       the game's speed and at one and a half of it: its loudness, its pitch and what is beside it. Then in the place of the game's, which
//       ends at once: the file ends its round and is over
//   ct.exe --keepmusic oggread <file>                an OGG song (mods/oggfile.h) read from end to end, then from 2,000 places, near its ends
//       and its loop's as well: the same samples, and zeros past its end
//   ct.exe --keepmusic play <id> <frames> <0|1>       nothing compared: to time the mod from outside
// (CT_AUDIO_SPC=machine: the mod runs beside the sound machine in C only.)
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "sound/keep_music.h"
#include "artfile.h"
#include "oggfile.h"
#include "soundpack.h"

typedef struct Side { CtAudio* a; uint8_t* wram; int16_t* pcm; long n, cap; uint64_t from; } Side;
typedef struct Parts { int16_t* v; long n, cap; } Parts;   // music L R, effects L R, console L R

static uint32_t g_rs;
static int rn(int n) { g_rs ^= g_rs << 13; g_rs ^= g_rs >> 17; g_rs ^= g_rs << 5; return (int)(g_rs % (uint32_t)n); }

static int sideOpen(Side* s, const uint8_t* rom, long romLen) {
  memset(s, 0, sizeof *s);
  s->a = CtAudioInit(rom, romLen);
  s->wram = (uint8_t*)calloc(1, 0x20000);
  if (!s->a || !s->wram || !CtAudioMachine(s->a)) return 0;
  CtAudioSetRuleOff(s->a, 1);
  CtAudioSeedMailboxPage(s->a, s->wram);
  return 1;
}
static void sideClose(Side* s) { CtAudioFree(s->a); free(s->wram); free(s->pcm); memset(s, 0, sizeof *s); }
static void sideTake(Side* s) {   // what the console's machine made since the last call
  SndMachine* m = CtAudioMachine(s->a);
  long k = (long)(m->mixed - s->from);
  s->from = m->mixed;
  if (k <= 0) return;
  if (k > 1024) { fprintf(stderr, "keepmusic: %ld samples at once\n", k); exit(3); }
  if (s->n + k > s->cap) { s->cap = (s->n + k) * 2; s->pcm = (int16_t*)realloc(s->pcm, (size_t)s->cap * 4); }
  SndMachineNewest(m, s->pcm + s->n * 2, (int)k);
  s->n += k;
}
static void tap(void* c, const int16_t* music, const int16_t* sfx, const int16_t* con) {
  Parts* p = (Parts*)c;
  if (p->n == p->cap) { p->cap = p->cap ? p->cap * 2 : 65536; p->v = (int16_t*)realloc(p->v, (size_t)p->cap * 12); }
  int16_t* o = p->v + p->n++ * 6;
  o[0] = music[0]; o[1] = music[1]; o[2] = sfx[0]; o[3] = sfx[1]; o[4] = con[0]; o[5] = con[1];
}
static int post(CtAudio* a, uint8_t c, uint8_t p1, uint8_t p2) {   // C7/061C: the operands, the command, its echo
  CtAudioPortWrite(a, 3, 0); CtAudioPortWrite(a, 2, p2); CtAudioPortWrite(a, 1, p1); CtAudioPortWrite(a, 0, c);
  for (int i = 0; i < 4000; i++) { uint8_t out[4]; CtAudioPorts(a, NULL, out); if (out[0] == c) return 1; CtAudioRunCycles(a, 16); }
  return 0;
}
static int validSfx(const CtAudio* a, int id) {
  const uint8_t* t = CtAudioAram(a) + 0x2F00 + id * 4;
  return t[1] || t[3];
}

// The key-ons a machine wrote: which voices, on which cycle.
typedef struct Notes { uint8_t* v; uint64_t* at; long n, cap; } Notes;
static void noteObs(void* c, char kind, uint8_t a, uint8_t v, uint64_t io) {
  Notes* t = (Notes*)c;
  if (kind != 'D' || a != 0x4C || !v) return;
  if (t->n == t->cap) { t->cap = t->cap ? t->cap * 2 : 4096; t->v = (uint8_t*)realloc(t->v, (size_t)t->cap); t->at = (uint64_t*)realloc(t->at, (size_t)t->cap * 8); }
  t->v[t->n] = v; t->at[t->n++] = io;
}
// The commands a game sends over a song that are no effect: fades, tempo, mono, pause, a song change (both sides get them).
static void other(Side* s, int what, int arg, const int* songs) {
  switch (what) {
  case 0: post(s->a, 0x81, (uint8_t)(1 + arg % 60), (uint8_t)(arg * 37)); break;
  case 1: post(s->a, 0x80, 0x10, 0xFF); break;
  case 2: post(s->a, 0xF3, (uint8_t)(arg & 1), 0); break;
  case 3: post(s->a, 0xF5, 1, 0); CtAudioRunCycles(s->a, 17088 * (1 + arg % 20)); post(s->a, 0xF5, 0, 0); break;
  case 4: post(s->a, 0x82, 1, (uint8_t)(arg * 11)); break;
  default: CtAudioLoadSong(s->a, s->wram, songs[arg & 1], 0x10); break;
  }
}

static int checkSong(const uint8_t* rom, long romLen, int argc, char** argv) {
  int songs[2]; songs[0] = (int)strtol(argv[1], NULL, 16); songs[1] = songs[0];
  int frames = atoi(argv[2]), from = atoi(argv[3]), fxFrom = atoi(argv[4]), saves = 0, changes = 0;
  g_rs = 1;
  for (int i = 5; i < argc; i++) {
    if (!strncmp(argv[i], "seed=", 5)) g_rs = (uint32_t)strtoul(argv[i] + 5, NULL, 0);
    else if (!strncmp(argv[i], "save=", 5)) saves = atoi(argv[i] + 5);
    else if (!strncmp(argv[i], "change=", 7)) { changes = 1; songs[1] = (int)strtol(argv[i] + 7, NULL, 16); }
  }
  // The same cycles on both sides, so the same samples, only when no effect came before the mod and no handshake after it
  const int exact = fxFrom >= from && !changes;
  Side s[2]; Parts p = { 0 }; Notes nt[3] = { { 0 } };
  for (int i = 0; i < 2; i++) {
    if (!sideOpen(&s[i], rom, romLen)) { printf("keepmusic: FAIL (no sound machine: CT_AUDIO_SPC=machine)\n"); return 3; }
    for (int f = 0; f < 30; f++) CtAudioFrame(s[i].a);
    if (CtAudioLoadSong(s[i].a, s[i].wram, songs[0], 0x10) != 1) { printf("keepmusic: song %02X did not load\n", songs[0]); return 1; }
  }
  uint32_t base = CtAudioApuCycles(s[0].a);
  s[1].from = CtAudioMachine(s[1].a)->mixed;
  SndMachineSetObserver(CtAudioMachine(s[1].a), noteObs, &nt[1]);
  SndMachineSetObserver(CtAudioMachine(s[0].a), noteObs, &nt[2]);      // (the console's machine: the mod hands it on)
  int effects = 0, started = -1, others = 0, nsaves = 0, lost = 0;
  uint64_t first = 0, firstCyc = 0;
  SndKeep* had = NULL;
  for (int f = 0; f < frames; f++) {
    uint32_t at = base + (uint32_t)(f + 1) * 17088u;
    if (f >= from) {
      if (had && !CtAudioKeep(s[0].a)) lost++;
      CtAudioSetKeepMusic(s[0].a, 1);
      if (started < 0 && CtAudioKeep(s[0].a)) { started = f; first = CtAudioMachine(s[0].a)->mixed; firstCyc = SndMachineCycles(CtAudioMachine(s[0].a)); }
    }
    if (saves && f > from && f % saves == 0) {
      char path[64]; snprintf(path, sizeof path, "build/_keepmusic_%02X_%d.apu", songs[0], saves);
      if (CtAudioSaveState(s[0].a, path) && CtAudioLoadState(s[0].a, path)) nsaves++;
      remove(path);
      if (!CtAudioKeep(s[0].a)) lost++;
      had = NULL;                                      // (a new one, perhaps at the old one's address)
    }
    if (CtAudioKeep(s[0].a) != had) {
      had = CtAudioKeep(s[0].a);
      if (had) { SndKeepSetTap(had, tap, &p); SndKeepSetSongObserver(had, noteObs, &nt[0]); }
    }
    if (f >= fxFrom && rn(6) == 0) {
      int e = rn(3) ? rn(256) : 0;                     // (0: the menu's cursor)
      if (validSfx(s[0].a, e)) {                        // (drawn in order: C leaves the order of a call's arguments open)
        int pan = rn(256), hi = rn(3);
        post(s[0].a, hi ? 0x18 : 0x19, (uint8_t)e, (uint8_t)pan); effects++;
      }
    }
    if (changes && f > from && rn(40) == 0) {
      int w = rn(7), arg = rn(256);
      for (int i = 0; i < 2; i++) other(&s[i], w, arg, songs);
      others++;
      while ((int32_t)(at - CtAudioApuCycles(s[0].a)) < 0 || (int32_t)(at - CtAudioApuCycles(s[1].a)) < 0) { at += 17088u; f++; }
    }
    for (int i = 0; i < 2; i++) CtAudioAdvanceTo(s[i].a, at);
    if (exact) sideTake(&s[1]);
  }
  int on = CtAudioKeep(s[0].a) != NULL && !lost, rc;
  printf("keepmusic: song %02X", songs[0]);
  if (changes) printf(" and %02X", songs[1]);
  printf(", effects from frame %d, the mod from %d: %d effects", fxFrom, started, effects);
  if (changes) printf(", %d other commands", others);
  if (saves) printf(", %d savestates", nsaves);
  if (exact) {
    // the mod's samples are the console's own count from `first`; the plain side's file starts where the loop did
    long off = (long)(first - (s[1].from - (uint64_t)s[1].n)), n = p.n < s[1].n - off ? p.n : s[1].n - off;
    long bad = 0, bat = -1, con = 0; int loud = 0;
    for (long i = 0; i < n; i++) {
      const int16_t* a = p.v + i * 6, *b = s[1].pcm + (off + i) * 2;
      if (a[0] != b[0] || a[1] != b[1]) { if (!bad++) bat = i; }
      if (a[4] != b[0] || a[5] != b[1]) con++;
      if (abs(b[0]) > loud) loud = abs(b[0]);
    }
    printf("; %ld samples, the music is the song's alone but in %ld", n, bad);
    if (bad) printf(" (first at %ld)", bat);
    printf(", the console's sound is not in %ld", con);
    rc = bad || !on || !loud || !effects || !con || n < 534L * (frames - from) * 9 / 10;
  } else {
    // the same notes: every key-on, in order, and how far apart (after the notes the effects had cut are played again)
    uint64_t t0 = firstCyc + 17088u * 120u; long i = 0, j = 0, same = 0, bad = 0; uint64_t far = 0;
    while (i < nt[0].n && nt[0].at[i] < t0) i++;
    while (j < nt[1].n && nt[1].at[j] < t0) j++;
    // (the first pair: a key-on near t0 may fall on either side of it, the copy as late as the console's song was)
    for (long k = j > 4 ? j - 4 : 0, end = j + 4; k <= end; k++) {
      int m = 0;
      while (m < 8 && i + m < nt[0].n && k + m < nt[1].n && nt[0].v[i + m] == nt[1].v[k + m]) m++;
      if (m == 8) { j = k; break; }
    }
    for (; i < nt[0].n && j < nt[1].n; i++, j++) {
      uint64_t d = nt[0].at[i] > nt[1].at[j] ? nt[0].at[i] - nt[1].at[j] : nt[1].at[j] - nt[0].at[i];
      if (nt[0].v[i] != nt[1].v[j]) { bad++; if (bad == 1 && getenv("CT_KEEPMUSIC_TRACE")) fprintf(stderr, "note %ld: %02X at %llu, alone %02X at %llu\n", same, nt[0].v[i], (unsigned long long)nt[0].at[i], nt[1].v[j], (unsigned long long)nt[1].at[j]); }
      else same++;
      if (d > far) far = d;
    }
    printf("; %ld key-ons are the song's alone, %ld are not, at most %.2f ms apart", same, bad, (double)far / 1025.28);
    rc = bad || !on || same < 50 || !effects || far > 17088;
  }
  // How late the effects make the console's own song: its key-ons on voices 0-3, which no effect takes, against the song's
  // alone (a tick whose work outlasts a period of timer 0 is counted once: the song loses the others).
  { long i = 0, j = 0; double late = 0;
    for (;; i++, j++) {
      while (i < nt[2].n && !(nt[2].v[i] & 0x0F)) i++;
      while (j < nt[1].n && !(nt[1].v[j] & 0x0F)) j++;
      if (i >= nt[2].n || j >= nt[1].n || (nt[2].v[i] & 0x0F) != (nt[1].v[j] & 0x0F)) break;
      late = ((double)nt[2].at[i] - (double)nt[1].at[j]) / 1025.28;
    }
    if (!changes) printf("; the console's own song ends %.1f ms late", late); }
  printf("%s\n", on ? "" : "; OUT OF STEP");
  for (int i = 0; i < 2; i++) sideClose(&s[i]);
  for (int i = 0; i < 3; i++) { free(nt[i].v); free(nt[i].at); }
  free(p.v);
  return rc;
}

static int checkEffects(const uint8_t* rom, long romLen) {
  Side s; Parts p = { 0 };
  if (!sideOpen(&s, rom, romLen)) { printf("keepmusic: FAIL (no sound machine: CT_AUDIO_SPC=machine)\n"); return 3; }
  // (the driver waits out its echo buffer after a boot, and a song leaves the volumes an effect is heard with)
  for (int f = 0; f < 30; f++) CtAudioFrame(s.a);
  CtAudioSetKeepMusic(s.a, 1);
  if (!CtAudioKeep(s.a)) { printf("keepmusic: FAIL (the mod did not start)\n"); return 3; }
  SndKeepSetTap(CtAudioKeep(s.a), tap, &p);
  int effects = 0, heard = 0, nsaves = 0; long bad = 0, music = 0, total = 0;
  for (int e = 0; e < 256; e++) if (validSfx(s.a, e)) for (int hi = 0; hi < 2; hi++) {
    p.n = 0;
    post(s.a, hi ? 0x18 : 0x19, (uint8_t)e, 0x80);
    for (int f = 0; f < 90; f++) {
      CtAudioFrame(s.a);
      if (f == e % 90) {                               // (saved and loaded back in place, once an effect)
        const char* path = "build/_keepmusic_fx.apu";
        if (CtAudioSaveState(s.a, path) && CtAudioLoadState(s.a, path)) nsaves++;
        remove(path);
        if (!CtAudioKeep(s.a)) { printf("keepmusic: FAIL (the mod's state did not load)\n"); return 1; }
        SndKeepSetTap(CtAudioKeep(s.a), tap, &p);
      }
    }
    post(s.a, 0xF0, 0, 0);
    for (int f = 0; f < 30; f++) CtAudioFrame(s.a);
    int loud = 0;
    for (long i = 0; i < p.n; i++) {
      const int16_t* a = p.v + i * 6;
      if (a[2] != a[4] || a[3] != a[5]) bad++;
      if (a[0] || a[1]) music++;
      if (a[4] || a[5]) loud = 1;
    }
    total += p.n; effects++; heard += loud;
  }
  int on = CtAudioKeep(s.a) != NULL;
  printf("keepmusic: effects alone: %d starts, %d heard, %d savestates, %ld samples: the effects differ from the console's in %ld, the music is not silent in %ld%s\n",
         effects, heard, nsaves, total, bad, music, on ? "" : "; OUT OF STEP");
  sideClose(&s); free(p.v);
  return bad || music || !heard || !on;
}

// The effects over a song: the console itself plays the reference, the same song at volume 0 (command 81, the music's own
// fade: its voices, its echo setting and every cycle stay, its sound is gone) with the same effects on the same cycles.
static int checkOver(const uint8_t* rom, long romLen, int argc, char** argv) {
  int id = (int)strtol(argv[1], NULL, 16), frames = atoi(argv[2]), saves = 0;
  g_rs = 1;
  for (int i = 3; i < argc; i++) {
    if (!strncmp(argv[i], "seed=", 5)) g_rs = (uint32_t)strtoul(argv[i] + 5, NULL, 0);
    else if (!strncmp(argv[i], "save=", 5)) saves = atoi(argv[i] + 5);
  }
  Side s[2]; Parts p = { 0 };
  for (int i = 0; i < 2; i++) {
    if (!sideOpen(&s[i], rom, romLen)) { printf("keepmusic: FAIL (no sound machine: CT_AUDIO_SPC=machine)\n"); return 3; }
    for (int f = 0; f < 30; f++) CtAudioFrame(s[i].a);
    if (CtAudioLoadSong(s[i].a, s[i].wram, id, 0x10) != 1) { printf("keepmusic: song %02X did not load\n", id); return 1; }
    post(s[i].a, 0x81, 0x00, i ? 0x00 : 0xFF);
  }
  uint32_t base = CtAudioApuCycles(s[0].a);
  int apart = base != CtAudioApuCycles(s[1].a), effects = 0, nsaves = 0, lost = 0;
  CtAudioSetKeepMusic(s[0].a, 1);
  if (!CtAudioKeep(s[0].a)) { printf("keepmusic: FAIL (the mod did not start)\n"); return 3; }
  SndKeepSetTap(CtAudioKeep(s[0].a), tap, &p);
  s[1].from = CtAudioMachine(s[1].a)->mixed;
  uint64_t mixed0 = s[1].from, first = CtAudioMachine(s[0].a)->mixed;
  for (int f = 0; f < frames; f++) {
    uint32_t at = base + (uint32_t)(f + 1) * 17088u;
    if (saves && f && f % saves == 0) {
      char path[64]; snprintf(path, sizeof path, "build/_keepmusic_over%02X_%d.apu", id, saves);
      if (CtAudioSaveState(s[0].a, path) && CtAudioLoadState(s[0].a, path)) nsaves++;
      remove(path);
      if (CtAudioKeep(s[0].a)) SndKeepSetTap(CtAudioKeep(s[0].a), tap, &p); else { lost = 1; break; }
    }
    if (f >= 60 && rn(12) == 0) {                      // (60 frames: the song's first notes out of the echo)
      int e = rn(256), hi = rn(2), pan = rn(256);
      if (validSfx(s[0].a, e)) { for (int i = 0; i < 2; i++) post(s[i].a, hi ? 0x18 : 0x19, (uint8_t)e, (uint8_t)pan); effects++; }
    }
    for (int i = 0; i < 2; i++) CtAudioAdvanceTo(s[i].a, at);
    sideTake(&s[1]);
  }
  long n = p.n < s[1].n ? p.n : s[1].n, bad = 0, bat = -1, music = 0, heard = 0;
  if (first != mixed0) apart = 1;
  for (long i = 0; i < n; i++) {
    const int16_t* a = p.v + i * 6, *b = s[1].pcm + i * 2;
    if (a[2] != b[0] || a[3] != b[1]) { if (!bad++) bat = i; }
    if (a[0] || a[1]) music++;
    if (b[0] || b[1]) heard++;
  }
  printf("keepmusic: effects over song %02X: %d effects, %d savestates, %ld samples, the effects are the console's with the song at volume 0 but in %ld",
         id, effects, nsaves, n, bad);
  if (bad) printf(" (first at %ld)", bat);
  printf("%s%s\n", apart ? "; THE TWO ARE NOT IN STEP" : "", lost ? "; OUT OF STEP" : "");
  int rc = bad || apart || lost || !music || !heard || !effects || n < 534L * frames * 9 / 10;
  sideClose(&s[0]); sideClose(&s[1]); free(p.v);
  return rc;
}

// ---- both sound mods ----
// The game's own way in (the mailbox and CtAudioService) with the instant uploads on: sides 0 and 2 get the effects, side 1
// none; only side 0 has the mod.
static void collect(void* c, const int16_t* lr, int n) {
  Side* s = (Side*)c;
  if (s->n + n > s->cap) { s->cap = (s->n + n) * 2; s->pcm = (int16_t*)realloc(s->pcm, (size_t)s->cap * 4); }
  memcpy(s->pcm + s->n * 2, lr, (size_t)n * 4);
  s->n += n;
}
static void call(Side* s, uint8_t cmd, uint8_t p1, uint8_t p2, uint8_t p3) {
  uint8_t* mb = s->wram + 0x1E00;
  mb[1] = p1; mb[2] = p2; mb[3] = p3; mb[0] = cmd;
  CtAudioService(s->a, s->wram);
}
static int checkInstant(const uint8_t* rom, long romLen, int argc, char** argv) {
  const int songs[2] = { (int)strtol(argv[1], NULL, 16), (int)strtol(argv[2], NULL, 16) }, frames = atoi(argv[3]);
  enum { MARKS = 256 };
  int saves = 0; long mark[2][MARKS] = { { 0 } }; int marks = 0;
  g_rs = 1;
  for (int i = 4; i < argc; i++) {
    if (!strncmp(argv[i], "seed=", 5)) g_rs = (uint32_t)strtoul(argv[i] + 5, NULL, 0);
    else if (!strncmp(argv[i], "save=", 5)) saves = atoi(argv[i] + 5);
  }
  Side s[3]; Parts p = { 0 }; Notes nt[2] = { { 0 } };
  static int16_t out[800 * 2];
  for (int i = 0; i < 3; i++) {
    if (!sideOpen(&s[i], rom, romLen)) { printf("keepmusic: FAIL (no sound machine: CT_AUDIO_SPC=machine)\n"); return 3; }
    for (int f = 0; f < 30; f++) CtAudioFrame(s[i].a);
    CtAudioSetInstant(s[i].a, 1);
    call(&s[i], 0x10, (uint8_t)songs[0], 0xFF, 0xFF);
  }
  CtAudioSetKeepMusic(s[0].a, 1);
  if (!CtAudioKeep(s[0].a)) { printf("keepmusic: FAIL (the mod did not start)\n"); return 3; }
  SndMachineSetSink(CtAudioMachine(s[2].a), collect, &s[2]);
  SndMachineSetObserver(CtAudioMachine(s[1].a), noteObs, &nt[1]);
  int effects = 0, during = 0, nsaves = 0, lost = 0, game = 0, last = -99; SndKeep* had = NULL;
  for (int f = 0; f < frames; f++) {
    CtAudioSetKeepMusic(s[0].a, 1);
    if (!CtAudioKeep(s[0].a)) { lost++; break; }
    if (saves && f && f % saves == 0) {
      char path[64]; snprintf(path, sizeof path, "build/_keepmusic_instant%02X%02X_%d.apu", songs[0], songs[1], frames);
      if (CtAudioSaveState(s[0].a, path) && CtAudioLoadState(s[0].a, path)) nsaves++;
      remove(path); had = NULL;
      if (!CtAudioKeep(s[0].a)) { lost++; break; }
      if (CtAudioSaveState(s[2].a, path)) CtAudioLoadState(s[2].a, path);   // (a load starts the frame's cycles anew: both do it)
      remove(path);
    }
    if (CtAudioKeep(s[0].a) != had) { had = CtAudioKeep(s[0].a); SndKeepSetTap(had, tap, &p); SndKeepSetSongObserver(had, noteObs, &nt[0]); }
    if (rn(6) == 0) {
      int e = rn(3) ? rn(256) : 0, hi = rn(3), pan = rn(256);
      if (validSfx(s[0].a, e)) { call(&s[0], hi ? 0x18 : 0x19, (uint8_t)e, (uint8_t)pan, 0); call(&s[2], hi ? 0x18 : 0x19, (uint8_t)e, (uint8_t)pan, 0); effects++; last = f; }
    }
    if (f % 150 == 149 && marks < MARKS) {             // a song change, as the game asks for one
      for (int i = 0; i < 2; i++) mark[i][marks] = nt[i].n;
      marks++; during += f - last < 20;
      for (int i = 0; i < 3; i++) { call(&s[i], 0x10, (uint8_t)songs[marks & 1], 0xFF, 0xFF); }
      if (!CtAudioKeep(s[0].a)) { lost++; break; }
    }
    for (int i = 0; i < 3; i++) { CtAudioFrame(s[i].a); CtAudioSamples(s[i].a, out, 800); }
    if (CtAudioApuCycles(s[0].a) != CtAudioApuCycles(s[2].a) || memcmp(s[0].wram, s[2].wram, 0x20000)) game++;
  }
  // The console's machine with the mod and without it, every sample
  long n = p.n < s[2].n ? p.n : s[2].n, con = 0;
  long late = s[2].n - p.n;                            // (the mod gives a sample out when both machines have made it)
  for (long i = 0; i < n; i++) if (p.v[i * 6 + 4] != s[2].pcm[i * 2] || p.v[i * 6 + 5] != s[2].pcm[i * 2 + 1]) con++;
  // Each song's key-ons against the song's alone, counted from its first: a load ends on another cycle on each side.
  long same = 0, bad = 0, cut = 0; double far = 0;
  for (int k = 0; k <= marks && !lost; k++) {
    long i = k ? mark[0][k - 1] : 0, j = k ? mark[1][k - 1] : 0, ie = k < marks ? mark[0][k] : nt[0].n, je = k < marks ? mark[1][k] : nt[1].n;
    uint64_t i0 = 0, j0 = 0;
    if (i < ie) i0 = nt[0].at[i];
    if (j < je) j0 = nt[1].at[j];
    for (; i < ie && j < je; i++, j++) {
      if (nt[0].v[i] != nt[1].v[j]) { bad++; continue; }
      double d = ((double)(nt[0].at[i] - i0) - (double)(nt[1].at[j] - j0)) / 1025.28;
      if (d < 0) d = -d;
      if (d > far) far = d;
      same++;
    }
    long left = (ie - i) + (je - j);                   // (a note on the frame of the next change: one side had it already)
    cut += left; if (left > 1) bad += left;
  }
  printf("keepmusic: instant uploads, songs %02X and %02X: %d changes, %d with an effect playing, %d effects, %d savestates; %ld key-ons are the"
         " songs' alone, %ld are not (%ld cut by a change), at most %.2f ms apart; the console's machine is as without the mod but in %ld of %ld samples and %d frames%s\n",
         songs[0], songs[1], marks, during, effects, nsaves, same, bad, cut, far, con, n, game, lost ? "; OUT OF STEP" : "");
  int rc = bad || con || game || lost || !marks || !during || same < 50 || late < 0 || late > 534 || far > 20;
  for (int i = 0; i < 3; i++) sideClose(&s[i]);
  for (int i = 0; i < 2; i++) { free(nt[i].v); free(nt[i].at); }
  free(p.v);
  return rc;
}

// ---- another set of effects under a song ----
typedef struct HeldNotes { Notes n; const SndMachine* m; } HeldNotes;   // each note at the time the song had reached
static void heldObs(void* c, char kind, uint8_t a, uint8_t v, uint64_t io) {
  HeldNotes* h = (HeldNotes*)c;
  noteObs(&h->n, kind, a, v, io - SndMachineHeld(h->m));
}
static int checkSets(const uint8_t* rom, long romLen, int argc, char** argv) {
  const int id = (int)strtol(argv[1], NULL, 16), frames = atoi(argv[2]);
  int saves = 0;
  for (int i = 3; i < argc; i++) if (!strncmp(argv[i], "save=", 5)) saves = atoi(argv[i] + 5);
  enum { N = 3 };                                      // 0 the song alone, 1 with the sets, 2 with them and the mod
  Side s[N]; HeldNotes h[N]; memset(h, 0, sizeof h);
  long made0[N], queued = 0, plain = 0; int sets = 0, nsaves = 0, lost = 0; SndKeep* had = NULL;
  static int16_t out[800 * 2];
  for (int i = 0; i < N; i++) {
    if (!sideOpen(&s[i], rom, romLen)) { printf("keepmusic: FAIL (no sound machine: CT_AUDIO_SPC=machine)\n"); return 3; }
    for (int f = 0; f < 30; f++) CtAudioFrame(s[i].a);
    CtAudioSetInstant(s[i].a, 1);
    call(&s[i], 0x10, (uint8_t)id, 0xFF, 0xFF);
    while (CtAudioQueued(s[i].a) > 0) CtAudioSamples(s[i].a, out, 800);   // (what the start and the song's own load left)
    made0[i] = (long)CtAudioMachine(s[i].a)->mixed;
    h[i].m = CtAudioMachine(s[i].a);
    if (i < 2) SndMachineSetObserver(CtAudioMachine(s[i].a), heldObs, &h[i]);
  }
  for (int f = 0; f < frames; f++) {
    CtAudioSetKeepMusic(s[2].a, 1);
    if (saves && f && f % saves == 0) {
      char path[64]; snprintf(path, sizeof path, "build/_keepmusic_sets%02X_%d.apu", id, frames);
      for (int i = 0; i < N; i++) if (CtAudioSaveState(s[i].a, path) && CtAudioLoadState(s[i].a, path)) nsaves++;
      remove(path); had = NULL;
      SndMachineSetObserver(CtAudioMachine(s[0].a), heldObs, &h[0]); SndMachineSetObserver(CtAudioMachine(s[1].a), heldObs, &h[1]);
    }
    if (!CtAudioKeep(s[2].a)) { lost++; break; }
    if (CtAudioKeep(s[2].a) != had) { had = CtAudioKeep(s[2].a); SndKeepSetSongObserver(had, heldObs, &h[2]); }
    if (f % 97 == 96) { sets++; for (int i = 1; i < N; i++) call(&s[i], 0x70, (uint8_t)(sets & 1), 0, 0); }
    for (int i = 0; i < N; i++) {
      CtAudioFrame(s[i].a);
      long q = CtAudioQueued(s[i].a);
      if (i) { if (q > queued) queued = q; } else if (q > plain) plain = q;
      CtAudioSamples(s[i].a, out, 800);
    }
  }
  long same = 0, bad = 0, more = 0; double far = 0;
  for (int i = 1; i < N; i++) {
    long d = ((long)CtAudioMachine(s[i].a)->mixed - made0[i]) - ((long)CtAudioMachine(s[0].a)->mixed - made0[0]);
    if (labs(d) > labs(more)) more = d;
    long n = h[i].n.n < h[0].n.n ? h[i].n.n : h[0].n.n;
    if (labs(h[i].n.n - h[0].n.n) > 1) bad += labs(h[i].n.n - h[0].n.n);
    for (long k = 0; k < n; k++) {
      if (h[i].n.v[k] != h[0].n.v[k]) { bad++; continue; }
      double t = ((double)h[i].n.at[k] - (double)h[0].n.at[k] - ((double)h[i].n.at[0] - (double)h[0].n.at[0])) / 1025.28;
      if (t < 0) t = -t;
      if (t > far) far = t;
      same++;
    }
  }
  printf("keepmusic: another set of effects under song %02X, %d times, %d savestates: %ld key-ons are the song's, %ld are not, at most %.2f ms apart; "
         "%ld samples more than the song alone; at most %ld wait to be heard, %ld without the sets%s\n",
         id, sets, nsaves, same, bad, far, more, queued, plain, lost ? "; OUT OF STEP" : "");
  int rc = lost || bad || !sets || same < 50 || far > 8 || labs(more) > 64 || queued > plain + 64;
  for (int i = 0; i < N; i++) { sideClose(&s[i]); free(h[i].n.v); free(h[i].n.at); }
  return rc;
}

// ---- a song over another ----
static int loud(const int16_t* p, int n) {
  double e = 0; for (int i = 0; i < n * 2; i++) e += (double)p[i] * p[i];
  int r = 0; while ((double)(r + 1) * (r + 1) * n * 2 <= e) r++;
  return r;
}
static int checkSeam(const uint8_t* rom, long romLen, char** argv) {
  const int a = (int)strtol(argv[1], NULL, 16), b = (int)strtol(argv[2], NULL, 16), frames = atoi(argv[3]);
  enum { AFTER = 8, PART = 160 };                      // 5 ms
  static int16_t out[(AFTER + 2) * 534 * 2]; Side s;
  if (!sideOpen(&s, rom, romLen) || frames < 2) { printf("keepmusic: FAIL (no sound machine: CT_AUDIO_SPC=machine)\n"); return 3; }
  for (int f = 0; f < 30; f++) CtAudioFrame(s.a);
  CtAudioSetInstant(s.a, 1);
  call(&s, 0x10, (uint8_t)a, 0xFF, 0xFF);
  while (CtAudioQueued(s.a) > 0) CtAudioSamples(s.a, out, 534);
  for (int f = 0; f < frames; f++) { CtAudioFrame(s.a); CtAudioSamples(s.a, out, 534); }
  long before = CtAudioQueued(s.a);
  call(&s, 0x10, (uint8_t)b, 0xFF, 0xFF);
  long cut = CtAudioQueued(s.a) - before;              // (nothing of the load is left to be heard)
  for (int f = 1; f <= AFTER; f++) { CtAudioFrame(s.a); CtAudioSamples(s.a, out + f * 534 * 2, 534); }
  const int was = loud(out + (534 - 2 * PART) * 2, 2 * PART), first = loud(out + 534 * 2, PART);
  printf("keepmusic: song %02X over %02X with the instant uploads, %ld samples of the load to be heard: loudness %d before the command, then every 5 ms", b, a, cut, was);
  for (int i = 0; i < 14; i++) printf(" %d", loud(out + (534 + i * PART) * 2, PART));
  printf("\n");
  sideClose(&s);
  return cut || was < 200 || first * 4 < was;
}

// ---- a savestate whose part of the mod does not fit ----
static int checkState(const uint8_t* rom, long romLen) {
  static const struct { const char* name; int at; uint32_t v; } T[] = {   // at: 0 the version, 1 the size, 2 the answer
    { "as saved", -1, 0 }, { "another version", 0, 0xFFFF }, { "another size", 1, 0x10 }, { "answer 256", 2, 256 }, { "answer -2", 2, (uint32_t)-2 } };
  const char* path = "build/_keepmusic_state.apu";
  Side s; int rc = 0; int16_t* ref = NULL; long refN = 0;
  if (!sideOpen(&s, rom, romLen)) { printf("keepmusic: FAIL (no sound machine: CT_AUDIO_SPC=machine)\n"); return 3; }
  for (int f = 0; f < 30; f++) CtAudioFrame(s.a);
  CtAudioLoadSong(s.a, s.wram, 0x3C, 0x10);
  CtAudioSetKeepMusic(s.a, 1);
  for (int f = 0; f < 200; f++) { if (f % 20 == 0) post(s.a, 0x18, 0x00, 0x80); CtAudioFrame(s.a); }
  if (!CtAudioKeep(s.a) || !CtAudioSaveState(s.a, path)) { printf("keepmusic: FAIL (no state saved)\n"); return 3; }
  FILE* f = fopen(path, "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
  uint8_t* b = (uint8_t*)malloc((size_t)n), *c = (uint8_t*)malloc((size_t)n);
  if (fread(b, 1, (size_t)n, f) != (size_t)n) n = 0;
  fclose(f);
  uint32_t part; memcpy(&part, b + n - 8, 4);
  printf("keepmusic: a saved state's part of the mod:");
  for (int k = 0; k < (int)(sizeof T / sizeof T[0]); k++) {
    memcpy(c, b, (size_t)n);
    if (T[k].at >= 0) memcpy(c + n - 8 - part + (T[k].at == 2 ? SndKeepAnswerAt() : T[k].at * 4), &T[k].v, 4);
    f = fopen(path, "wb"); fwrite(c, 1, (size_t)n, f); fclose(f);
    int ok = CtAudioLoadState(s.a, path), taken = CtAudioKeep(s.a) != NULL;
    s.n = 0; s.from = CtAudioMachine(s.a)->mixed;
    int again = -1;
    for (int i = 0; i < 60; i++) { CtAudioSetKeepMusic(s.a, 1); if (again < 0 && CtAudioKeep(s.a)) again = i; CtAudioFrame(s.a); sideTake(&s); }
    if (!k) { refN = s.n; ref = (int16_t*)malloc((size_t)refN * 4); memcpy(ref, s.pcm, (size_t)refN * 4); }
    int sound = ok && s.n == refN && !memcmp(ref, s.pcm, (size_t)refN * 4);
    printf("%s %s: %s, %s", k ? ";" : "", T[k].name, sound ? "the sound loads" : "THE SOUND DOES NOT", taken ? "the mod goes on" : again == 0 ? "the mod starts anew" : "THE MOD IS LOST");
    rc |= !sound || taken != (k == 0) || again != 0;
  }
  printf("\n");
  remove(path); free(b); free(c); free(ref); sideClose(&s);
  return rc;
}

// ---- a pack's songs ----
// Songs 15 (loops), 3A (a jingle of the game's that ends; its file would loop) and 3C (its file is played once) have files;
// 45, the fights', has none. Every place asked for is looked at, and the files' sound is flat, so that
// the loudness is read off it.
enum { FILE_LOOP = 0x15, FILE_JINGLE = 0x3A, FILE_ONCE = 0x3C, FILE_NONE = 0x45, PASS = 40000, ONCE_LEN = 90000 };
static int s_fileSong = -1, s_toneHz;
static struct { long n, breaks; int64_t first, last; int song; } s_asked;   // the places asked for in a step of the check
static int tOpen(int song) { s_fileSong = song; return song == FILE_LOOP || song == FILE_JINGLE || song == FILE_ONCE; }
static int tAt(uint32_t pos, int16_t lr[2]) {
  if (!s_asked.n++) s_asked.first = pos; else s_asked.breaks += pos != s_asked.last + 1 || s_fileSong != s_asked.song;
  s_asked.last = pos; s_asked.song = s_fileSong;
  lr[0] = s_toneHz ? (int16_t)(20000 * sin(2 * 3.14159265358979 * s_toneHz * (pos % CT_SONG_RATE) / CT_SONG_RATE)) : 20000; lr[1] = (int16_t)(s_fileSong * 256);
  return 1;
}
static uint32_t tPassEnd(uint32_t pos) { return s_fileSong == FILE_ONCE ? ONCE_LEN : (pos / PASS + 1) * PASS; }
static int tOnce(void) { return s_fileSong == FILE_ONCE; }
static int checkFiles(const uint8_t* rom, long romLen, int argc, char** argv) {
  static const CtSongFiles FILES = { tOpen, tAt, tPassEnd, tOnce, NULL, NULL };
  static const struct { const char* name; int cmd, p1, p2, p3, frames; } T[] = {
    { "song 15 starts", 0x10, FILE_LOOP, 0xFF, 0xFF, 90 }, { "asked for again", 0x10, FILE_LOOP, 0xFF, 0xFF, 60 },
    { "paused", 0xF5, 1, 0, 0, 30 }, { "goes on", 0xF5, 0, 0, 0, 60 },
    { "a fight, no file", 0x14, FILE_NONE, 0xFF, 0xFF, 120 }, { "back", 0x11, FILE_LOOP, 0xFF, 0xFF, 120 },
    { "half as loud", 0x81, 0x01, 0x80, 0, 60 }, { "loud again", 0x81, 0x01, 0xFF, 0, 60 },
    { "another pack", 0, 0, 0, 0, 60 },
    { "stopped", 0xF1, 0, 0, 0, 30 },
    { "song 3A, which ends", 0x10, FILE_JINGLE, 0xFF, 0xFF, 600 },
    { "song 3C once", 0x10, FILE_ONCE, 0xFF, 0xFF, 240 } };
  int saves = 0, rc = 0, turn = 1, effects = 0, nsaves = 0, lost = 0; static int16_t out[534 * 2]; Side s[2]; Parts p = { 0 }; SndKeep* had = NULL;
  for (int i = 1; i < argc; i++) if (!strncmp(argv[i], "save=", 5)) saves = atoi(argv[i] + 5);
  g_rs = 1;
  for (int i = 0; i < 2; i++) {
    if (!sideOpen(&s[i], rom, romLen)) { printf("keepmusic: FAIL (no sound machine: CT_AUDIO_SPC=machine)\n"); return 3; }
    for (int f = 0; f < 30; f++) CtAudioFrame(s[i].a);
  }
  long frame = 0, apart = 0; int64_t before = -2;
  for (int k = 0; k < (int)(sizeof T / sizeof T[0]); k++) {
    long same = 0, all = 0;
    memset(&s_asked, 0, sizeof s_asked); p.n = 0;
    if (!T[k].cmd) turn++;
    for (int f = 0; f < T[k].frames; f++, frame++) {
      CtAudioSetKeepMusic(s[0].a, 0); CtAudioSetSongs(s[0].a, &FILES, turn);
      if (saves && frame % saves == saves - 1) {       // (a load starts the frame's cycles anew: both do it)
        for (int i = 0; i < 2; i++) if (CtAudioSaveState(s[i].a, "build/_keepmusic_files.apu")) nsaves += CtAudioLoadState(s[i].a, "build/_keepmusic_files.apu");
        remove("build/_keepmusic_files.apu"); had = NULL;
        CtAudioSetSongs(s[0].a, &FILES, turn);
      }
      if (CtAudioKeep(s[0].a) != had) { had = CtAudioKeep(s[0].a); if (had) SndKeepSetTap(had, tap, &p); }
      if (!f && T[k].cmd) for (int i = 0; i < 2; i++) call(&s[i], (uint8_t)T[k].cmd, (uint8_t)T[k].p1, (uint8_t)T[k].p2, (uint8_t)T[k].p3);
      if (f && T[k].cmd != 0xF5 && rn(12) == 0) { const int e = rn(256), pan = rn(256); if (validSfx(s[0].a, e)) { effects++; for (int i = 0; i < 2; i++) post(s[i].a, 0x18, (uint8_t)e, (uint8_t)pan); } }
      for (int i = 0; i < 2; i++) CtAudioFrame(s[i].a);
      uint8_t o[2][4]; for (int i = 0; i < 2; i++) CtAudioPorts(s[i].a, NULL, o[i]);
      apart += CtAudioApuCycles(s[0].a) != CtAudioApuCycles(s[1].a) || memcmp(o[0], o[1], 4) || memcmp(CtAudioAram(s[0].a), CtAudioAram(s[1].a), 0x10000);
      if (had && !CtAudioKeep(s[0].a)) { lost++; had = NULL; }
      if (had) { int16_t a[500 * 2], b[500 * 2]; SndKeepNewest(had, a, 500); SndMachineNewest(CtAudioMachine(s[1].a), b, 500); same += !memcmp(a, b, sizeof a); all++; }
      for (int i = 0; i < 2; i++) CtAudioSamples(s[i].a, out, 534);
    }
    printf("keepmusic: files: %s: ", T[k].name);
    if (T[k].p1 == FILE_NONE && T[k].cmd == 0x14) { printf("the console's own sound in %ld of %ld frames\n", same, all); rc |= same + 10 < all; continue; }
    printf("song %02X, %ld samples from %lld%s to %lld, %ld breaks; at the end %d%% loud\n", s_asked.n ? s_asked.song : 0xFF, s_asked.n, (long long)s_asked.first,
           s_asked.first == before + 1 ? " (right after the last)" : "", (long long)s_asked.last, s_asked.breaks, p.n ? p.v[(p.n - 1) * 6] / 200 : -1);
    rc |= s_asked.breaks != 0;
    if (s_asked.n) before = s_asked.last;
  }
  // The curve between the samples (CtAudioSamples): a tone of a file as the speakers get it, 800 samples a frame, each frame against
  // the tone's sine and cosine.
  { static int16_t big[800 * 2]; double worst = 0, was = 0; s_toneHz = 4000;
    for (int i = 0; i < 2; i++) call(&s[i], 0x10, FILE_LOOP, 0xFF, 0xFF);
    for (int f = 0; f < 200; f++) {
      const long q = CtAudioQueued(s[0].a); CtAudioSetSongs(s[0].a, &FILES, turn); CtAudioFrame(s[0].a);
      const long had2 = CtAudioQueued(s[0].a); CtAudioSamples(s[0].a, big, 800);
      const long take = had2 - CtAudioQueued(s[0].a);
      if (f < 150 || take < 534 || q < 0) continue;
      double a = 0, b = 0, e = 0, n = 0; const double w = 2 * 3.14159265358979 * s_toneHz * take / 800 / CT_SONG_RATE;
      for (int i = 0; i < 800; i++) { a += big[i * 2] * sin(w * i); b += big[i * 2] * cos(w * i); }
      a /= 400; b /= 400;
      for (int i = 0; i < 800; i++) { const double d = big[i * 2] - a * sin(w * i) - b * cos(w * i); e += d * d; n += (double)big[i * 2] * big[i * 2]; }
      was++; if (n > 0 && e / n > worst) worst = e / n;
    }
    const int ok = was > 20 && worst > 0 && worst < 0.001;
    printf("keepmusic: files: a tone of %d Hz at the speakers' rate: noise %s\n", s_toneHz, ok ? "under -30 dB" : "TOO LOUD");
    if (!ok) fprintf(stderr, "keepmusic: files: worst %g in %g frames\n", worst, was);
    rc |= !ok; }
  printf("keepmusic: files: %d effects, %d savestates, the game's sound machine %s\n", effects, nsaves, apart ? "DIFFERS" : "identical");
  sideClose(&s[0]); sideClose(&s[1]); free(p.v);
  return rc || apart || !effects;
}

// ---- a pack's effects ----
int ctPackPicked(char folder[CT_ART_PATH]) {           // (the game's is artpack.c's, by the options)
  const char* e = getenv("CT_ART_PACK");
  snprintf(folder, CT_ART_PATH, "%s", e ? e : "");
  return 1;
}
const char* ctArtDataFile(void) { return "ct_assets.dat"; }
static double loudness(const Parts* p, long from, long to, int c) { double e = 0; for (long i = from; i < to && i < p->n; i++) e += (double)p->v[i * 6 + 2 + c] * p->v[i * 6 + 2 + c]; return sqrt(e / (double)(to - from)); }
static int sidesApart(Side s[2]) {
  uint8_t o[2][4]; for (int i = 0; i < 2; i++) CtAudioPorts(s[i].a, NULL, o[i]);
  return CtAudioApuCycles(s[0].a) != CtAudioApuCycles(s[1].a) || memcmp(o[0], o[1], 4) || memcmp(CtAudioAram(s[0].a), CtAudioAram(s[1].a), 0x10000);
}
// The effects' part is the file from some sample on, to its end (or to the part's), and silence before and after it.
static int isItsFile(const Parts* p, const CtSongFiles* files, int group) {
  long from = 0, j; CtEffectAt at = { 0, 1, 0 }; int16_t lr[2], lead = 0;
  while (from < p->n && !p->v[from * 6 + 2] && !p->v[from * 6 + 3]) from++;
  while (files->effectAt(group, &at, lr) && !lr[0] && !lr[1]) { at.pos += 0x10000; lead++; }
  if (from == p->n || from < lead) return 0;
  for (j = from; j < p->n; j++, at.pos += 0x10000) {
    const int there = files->effectAt(group, &at, lr);
    if (!there) break;
    if (p->v[j * 6 + 2] != lr[0] || p->v[j * 6 + 3] != lr[1]) return 0;
  }
  for (; j < p->n; j++) if (p->v[j * 6 + 2] || p->v[j * 6 + 3]) return 0;
  return 1;
}
// How far the pack's sound is from the game's own, which starts on the driver's next tick and has a noise of its own: the loudness,
// fiftieth of a second by fiftieth, the two laid on each other where they fit best. 0 the same, 1 nothing alike.
static double offFrom(const Parts* a, const Parts* b) {
  enum { B = CT_SONG_RATE / 50, STEP = B / 8 }; double best = 1;
  for (int shift = -2 * B; shift <= 2 * B; shift += STEP) {
    double d = 0, all = 0;
    for (long at = 2 * B; at + 3 * B < a->n && at + 3 * B < b->n && at < 4 * CT_SONG_RATE - 3 * B; at += B) {
      const double x = loudness(a, at, at + B, 0), y = loudness(b, at + shift, at + shift + B, 0);
      d += (x - y) * (x - y); all += x * x + y * y;
    }
    if (all > 0 && d / all < best) best = d / all;
  }
  return best;
}
static int checkEffectTone(const uint8_t* rom, long romLen, int id, double hz) {
  int turn, rc = 0; const CtSongFiles* files = CtSoundPackSongs(&turn);
  if (!files || !files->effect || !files->effect(0, 0, id)) { printf("keepmusic: effect tone: FAIL (CT_ART_PACK names no pack with effect %03d)\n", id); return 3; }
  for (int fast = 0; fast < 2; fast++) {
    enum { N = CT_SONG_RATE * 3 }; static int16_t v[N][2]; CtEffectAt at = { 0, 1, 0 }; int there = 1;
    for (int i = 0; i < N; i++, at.pos += fast ? 0x18000 : 0x10000) there &= files->effectAt(0, &at, v[i]);
    const double w = 2 * 3.14159265358979 * hz * (fast ? 1.5 : 1) / CT_SONG_RATE; double a = 0, b = 0, e = 0;
    const int from = CT_SONG_RATE / 2, n = N - from;       // (in the loop, been round)
    for (int i = from; i < N; i++) { a += v[i][0] * sin(w * i); b += v[i][0] * cos(w * i); }
    a = a * 2 / n; b = b * 2 / n;
    for (int i = from; i < N; i++) { const double d = v[i][0] - a * sin(w * i) - b * cos(w * i); e += d * d / n; }
    const double size = sqrt(a * a + b * b), noise = 10 * log10((e + 1e-9) / (size * size / 2 + 1e-9));
    printf("keepmusic: effect tone: %s: %.0f%% loud, noise %s, %s\n", fast ? "half as fast again" : "at its speed", size / 163.84, noise < -70 ? "under -70 dB" : "TOO LOUD", there ? "goes round" : "ENDS");
    fprintf(stderr, "keepmusic: effect tone: %.1f dB\n", noise);
    rc |= noise >= -70 || !there;
  }
  Side s; Parts p = { 0 }; long last = 0;
  if (!sideOpen(&s, rom, romLen)) { printf("keepmusic: FAIL (no sound machine: CT_AUDIO_SPC=machine)\n"); return 3; }
  for (int f = 0; f < 30; f++) CtAudioFrame(s.a);
  CtAudioSetSongs(s.a, files, turn);
  if (!CtAudioKeep(s.a)) { printf("keepmusic: FAIL (the mod did not start)\n"); return 3; }
  SndKeepSetTap(CtAudioKeep(s.a), tap, &p);
  post(s.a, 0x18, (uint8_t)id, 0x80);
  for (int f = 0; f < 240; f++) CtAudioFrame(s.a);
  for (long i = 0; i < p.n; i++) if (abs(p.v[i * 6 + 2]) > 100) last = i;
  printf("keepmusic: effect tone: after the game's effect: %s\n", last < CT_SONG_RATE * 11 / 20 && last > CT_SONG_RATE * 9 / 20 ? "the file to its end" : "NOT THE FILE TO ITS END");
  rc |= last >= CT_SONG_RATE * 11 / 20 || last <= CT_SONG_RATE * 9 / 20;
  sideClose(&s); free(p.v);
  return rc;
}
static int checkEffectFiles(const uint8_t* rom, long romLen, int argc, char** argv) {
  Side s[2]; Parts p[2] = { { 0 } }; int turn, saves = 0, rc = 0, nsaves = 0; long apart = 0;
  const CtSongFiles* files;
  for (int i = 1; i < argc; i++) if (!strncmp(argv[i], "save=", 5)) saves = atoi(argv[i] + 5);
  for (int i = 0; i < 2; i++) {
    if (!sideOpen(&s[i], rom, romLen)) { printf("keepmusic: FAIL (no sound machine: CT_AUDIO_SPC=machine)\n"); return 3; }
    for (int f = 0; f < 30; f++) CtAudioFrame(s[i].a);
  }
  #define BOTH(x) for (int i = 0; i < 2; i++) { x; }
  { char folder[CT_ART_PATH]; int kept = 0, made;          // the export, on one side only
    ctPackPicked(folder);
    BOTH(call(&s[i], 0x10, 0x15, 0xFF, 0xFF); s[i].from = CtAudioMachine(s[i].a)->mixed)
    for (int f = 0; f < 60; f++) BOTH(CtAudioFrame(s[i].a); sideTake(&s[i]))
    made = folder[0] ? CtEffectsExport(folder, &kept) : -1;
    for (int f = 0; f < 60; f++) { BOTH(CtAudioFrame(s[i].a); sideTake(&s[i])) apart += sidesApart(s); }
    printf("keepmusic: effect files: %d written%s, the song under way %s\n", made, kept ? ", OVER OTHERS" : "",
           apart || s[0].n != s[1].n || memcmp(s[0].pcm, s[1].pcm, (size_t)s[0].n * 4) ? "DIFFERS" : "the same");
    files = CtSoundPackSongs(&turn);
    if (made <= 0 || !files || !files->effect) { printf("keepmusic: effect files: FAIL (CT_ART_PACK names no folder for them)\n"); return 3; }
    for (int i = 0; i < 2; i++) {                          // (anew: a song leaves a last bit in the echo)
      sideClose(&s[i]);
      if (!sideOpen(&s[i], rom, romLen)) return 3;
      for (int f = 0; f < 30; f++) CtAudioFrame(s[i].a);
    } }
  CtAudioSetSongs(s[0].a, files, turn); CtAudioSetKeepMusic(s[1].a, 1);
  for (int i = 0; i < 2; i++) { if (!CtAudioKeep(s[i].a)) { printf("keepmusic: FAIL (the mod did not start)\n"); return 3; } SndKeepSetTap(CtAudioKeep(s[i].a), tap, &p[i]); }
  // Each effect as the game has it, and as the pack does
  for (int set = 0; set < 2; set++) {
    int starts = 0, same = 0, like = 0, none = 0; double worst = 0;
    BOTH(call(&s[i], 0x70, (uint8_t)set, 0, 0))
    for (int e = 0; e < 256; e++) if (validSfx(s[0].a, e)) {
      BOTH(p[i].n = 0; post(s[i].a, e & 1 ? 0x18 : 0x19, (uint8_t)e, 0x80))
      for (int f = 0; f < 150; f++) {
        BOTH(CtAudioFrame(s[i].a))
        if (saves && f == e % saves) {
          BOTH(nsaves += CtAudioSaveState(s[i].a, "build/_keepmusic_ef.apu") && CtAudioLoadState(s[i].a, "build/_keepmusic_ef.apu"))
          remove("build/_keepmusic_ef.apu");
          CtAudioSetSongs(s[0].a, files, turn);
          BOTH(if (!CtAudioKeep(s[i].a)) { printf("keepmusic: FAIL (the mod's state did not load)\n"); return 1; } SndKeepSetTap(CtAudioKeep(s[i].a), tap, &p[i]))
        }
      }
      apart += sidesApart(s);
      if (!files->effect(e & 1, set, e)) { none++; BOTH(post(s[i].a, 0xF0, 0, 0)) continue; }   // (no sound: it has no file)
      const int verdict = isItsFile(&p[0], files, e & 1);
      const double off = offFrom(&p[0], &p[1]);
      starts++; same += verdict; like += off < 0.1; if (off > worst) worst = off;
      BOTH(post(s[i].a, 0xF0, 0, 0))
      for (int f = 0; f < 60; f++) BOTH(CtAudioFrame(s[i].a))
    }
    printf("keepmusic: effect files: %s: %d effects, %d their files sample for sample, %d the game's own, %d without a sound\n", set ? "the fights'" : "the field's", starts, same, like, none);
    fprintf(stderr, "keepmusic: effect files: the furthest from the game's: %g\n", worst);
    rc |= same != starts || like != starts || !starts;
  }
  // What the game does to an effect that goes on by itself, the pack's beside the game's own
  { int id = -1;
    for (int e = 0; e < 256 && id < 0; e++) if (validSfx(s[1].a, e)) {
      post(s[1].a, 0x18, (uint8_t)e, 0x80); post(s[0].a, 0x18, (uint8_t)e, 0x80);
      for (int f = 0; f < 600; f++) BOTH(CtAudioFrame(s[i].a))
      p[1].n = 0; for (int f = 0; f < 30; f++) BOTH(CtAudioFrame(s[i].a))
      if (SndDrvEffectVoices(&CtAudioMachine(s[1].a)->d) && loudness(&p[1], 0, p[1].n, 0) > 300) id = e;
      BOTH(post(s[i].a, 0xF0, 0, 0)) for (int f = 0; f < 60; f++) BOTH(CtAudioFrame(s[i].a))
    }
    static const struct { const char* name; int cmd, p1, p2; } T[] = {
      { "starts at the left", 0x18, -1, 0x20 }, { "another group stops", 0xF2, 1, 0 }, { "paused", 0xF5, 1, 0 }, { "goes on", 0xF5, 0, 0 },
      { "half as loud", 0x82, 1, 0x80 }, { "loud again", 0x82, 1, 0xFF }, { "stopped", 0xF2, 0, 0 },
      { "again", 0x18, -1, 0x80 }, { "an effect that is none", 0x18, 0xFF, 0x80 }, { "on the other voices", 0x19, -1, 0x80 }, { "a song starts", 0x10, 0x15, 0xFF } };
    for (int k = 0; id >= 0 && k < (int)(sizeof T / sizeof T[0]); k++) {
      BOTH(p[i].n = 0; if (T[k].cmd == 0x10) call(&s[i], 0x10, (uint8_t)T[k].p1, (uint8_t)T[k].p2, 0xFF); else post(s[i].a, (uint8_t)T[k].cmd, (uint8_t)(T[k].p1 < 0 ? id : T[k].p1), (uint8_t)T[k].p2))
      for (int f = 0; f < 60; f++) BOTH(CtAudioFrame(s[i].a))
      apart += sidesApart(s);
      const long n = p[0].n < p[1].n ? p[0].n : p[1].n; double r[2][2]; int ok = 1;
      for (int i = 0; i < 2; i++) for (int c = 0; c < 2; c++) r[i][c] = loudness(&p[i], n / 3, n, c);
      for (int c = 0; c < 2; c++) ok = ok && fabs(r[0][c] - r[1][c]) <= 12 + 0.15 * r[1][c];
      fprintf(stderr, "keepmusic: effect files: %03d %s: %.0f %.0f beside %.0f %.0f\n", id, T[k].name, r[0][0], r[0][1], r[1][0], r[1][1]);
      printf("keepmusic: effect files: %s: %s, %s\n", T[k].name, r[0][0] + r[0][1] > 30 ? "heard" : "silent", ok ? "as the game's" : "NOT AS THE GAME'S");
      rc |= !ok;
    }
    rc |= id < 0; }
  // Random effects, stops, pans and speeds over a song: the game's machine has to be the one beside it
  { int starts = 0; g_rs = 7;
    for (int f = 0; f < 1800; f++) {
      const int what = rn(8), a = rn(256), b = rn(256);
      if (what < 2 && validSfx(s[0].a, a)) { starts++; BOTH(post(s[i].a, (uint8_t)(0x18 + what), (uint8_t)a, (uint8_t)b)) }
      else if (what == 2 && a < 60) BOTH(post(s[i].a, 0x89, (uint8_t)b, 0))
      BOTH(CtAudioFrame(s[i].a))
      apart += sidesApart(s);
    }
    const int on = CtAudioKeep(s[0].a) != NULL;
    printf("keepmusic: effect files: %d effects over a song, %d savestates, the game's sound machine %s%s\n", starts, nsaves, apart ? "DIFFERS" : "identical", on ? "" : "; OUT OF STEP");
    rc |= apart || !on; }
  #undef BOTH
  sideClose(&s[0]); sideClose(&s[1]); free(p[0].v); free(p[1].v);
  return rc;
}

// One song's file beside the game's own song: 0 it is the same.
static int songFileBeside(const uint8_t* rom, long romLen, int id, const CtSongSaid* said) {
  enum { SEAM = CT_SONG_RATE / 20, PART = CT_SONG_RATE / 10 };
  Side s[2]; Parts p[2] = { { 0 } }; int turn, rc = 0;
  const CtSongFiles* files = CtSoundPackSongs(&turn);
  for (int i = 0; i < 2; i++) {
    if (!sideOpen(&s[i], rom, romLen)) return 1;
    for (int f = 0; f < 30; f++) CtAudioFrame(s[i].a);
  }
  CtAudioSetSongs(s[0].a, files, turn); CtAudioSetKeepMusic(s[1].a, 1);
  const long n = lrint(said->seconds * CT_SONG_RATE), pass = lrint(said->loop * CT_SONG_RATE), exact = pass ? n - SEAM : n, all = n + (pass * 2 < 120 * CT_SONG_RATE ? pass * 2 : 120 * CT_SONG_RATE) + CT_SONG_RATE;
  for (int i = 0; i < 2; i++) SndKeepSetTap(CtAudioKeep(s[i].a), tap, &p[i]);
  for (int i = 0; i < 2; i++) call(&s[i], 0x10, (uint8_t)id, 0xFF, 0xFF);
  const int has = files && files->open(id);
  struct { Notes n; uint64_t at0; } nt = { { 0 }, 0 };     // (the game's: cycles, 32 a sample)
  nt.at0 = SndMachineCycles(CtAudioMachine(s[1].a)); SndMachineSetObserver(CtAudioMachine(s[1].a), noteObs, &nt.n);
  long first[2] = { 0, 0 }, same = 0, parts = 0, off = 0; double whole = 0, worst = 0;
  while (p[0].n < all + CT_SONG_RATE * 2) for (int i = 0; i < 2; i++) CtAudioFrame(s[i].a);
  for (int i = 0; i < 2; i++) while (first[i] < p[i].n && !p[i].v[first[i] * 6 + i * 4] && !p[i].v[first[i] * 6 + i * 4 + 1]) first[i]++;   // (the game's: what its own sound machine gives)
  // (from the first sample of the file that sounds: where the game's own starts to)
  long lead = 0; int16_t lr[2] = { 0, 0 };
  while (has && lead < n && files->at((uint32_t)lead, lr) && !lr[0] && !lr[1]) lead++;
  const int16_t* a = p[0].v + first[0] * 6, * b = p[1].v + first[1] * 6 + 4;
  const long end = p[0].n - first[0] < p[1].n - first[1] ? p[0].n - first[0] : p[1].n - first[1];
  while (same < exact - lead && same < end && a[same * 6] == b[same * 6] && a[same * 6 + 1] == b[same * 6 + 1]) same++;
  for (long i = 0; i < exact - lead && i < end; i++) whole += (double)b[i * 6] * b[i * 6] + (double)b[i * 6 + 1] * b[i * 6 + 1];
  whole = sqrt(whole / (double)(exact - lead));
  const int goesOn = said->kind == CT_SONG_GOES_ON;         // (after its end it is another part of the song: nothing to compare)
  // After its end: one that ends stays as quiet as the game's; one that goes round plays its pass again, and the game's own notes come again
  // when it does, each of them (how loud they are is the game's affair: voices that beat against each other do not do it the same way twice).
  for (long i = exact - lead + 2 * SEAM; !pass && i + PART <= end && i + PART <= all - lead; i += PART, parts++) {
    double e[2] = { 0, 0 };
    for (long k = i; k < i + PART; k++) for (int c = 0; c < 2; c++) { e[0] += (double)a[k * 6 + c] * a[k * 6 + c]; e[1] += (double)b[k * 6 + c] * b[k * 6 + c]; }
    const double d = fabs(sqrt(e[0] / PART) - sqrt(e[1] / PART)) / (whole + 1);
    off += d > 0.35; if (d > worst) worst = d;
  }
  long again = 0, turns = 0, wrong = 0, late = 0, drift = 0; const long over = n - lead + (pass < 120 * CT_SONG_RATE ? pass : 120 * CT_SONG_RATE) - SEAM;
  for (long i = n - lead; pass && i < over && i < end; i++) again += a[i * 6] != a[(i - pass) * 6] || a[i * 6 + 1] != a[(i - pass) * 6 + 1];
  if (pass && !goesOn) {
    const uint64_t zero = nt.at0; long j = 0, c = 0;
    while (j < nt.n.n && (long)((nt.n.at[j] - zero) / 32) < first[1] - lead + n) j++;      // (the first note after the end, and its like a pass before)
    while (j - c > 0 && (long)((nt.n.at[j - c - 1] - zero) / 32) >= first[1] - lead + n - pass) c++;
    for (long k = j; c && k < nt.n.n; k++, turns++) {
      const long by = (long)(nt.n.at[k] - nt.n.at[k - c]) / 32 - pass;
      wrong += nt.n.v[k] != nt.n.v[k - c]; drift += by; if (labs(by) > late) late = labs(by);
    }
  }
  fprintf(stderr, "keepmusic: song files: %02X: first %ld %ld lead %ld, the same %ld of %ld, after it %ld parts, %ld apart, the worst %.3f; the pass %ld samples off, %ld notes, %ld other ones, at most %ld samples away, %ld all in all\n",
          id, first[0], first[1], lead, same, exact - lead, parts, off, worst, again, turns, wrong, late, turns ? drift / turns : 0);
  free(nt.n.v); free(nt.n.at);
  rc = !has || labs(first[0] - first[1]) > 256 || same != exact - lead || off * 50 > parts || again || wrong || late > CT_SONG_RATE / 40 || (turns && labs(drift / turns) > CT_SONG_RATE / 80);   // (the driver looks at its clock 200 times a second)
  printf("keepmusic: song files: %02X: %.2f seconds, %s: %s\n", id, said->seconds, goesOn ? "a part that goes round" : pass ? "goes round" : "ends",
         rc ? "NOT THE GAME'S SONG" : goesOn ? "the game's song sample for sample" : pass ? "the game's song sample for sample, whose notes come again when the file does" : "the game's song sample for sample, and as quiet after its end");
  for (int i = 0; i < 2; i++) { sideClose(&s[i]); free(p[i].v); }
  return rc;
}
static int checkSongFiles(const uint8_t* rom, long romLen, const char* list) {
  Side s[2]; CtSongSaid said[CT_SONGS]; int ids[CT_SONGS], n = 0, rc = 0; char folder[CT_ART_PATH]; long apart = 0;
  for (const char* c = list; n < CT_SONGS; c++) { char* e; ids[n++] = (int)strtol(c, &e, 16); if (*(c = e) != ',') break; }
  ctPackPicked(folder);
  for (int i = 0; i < 2; i++) {
    if (!sideOpen(&s[i], rom, romLen)) { printf("keepmusic: FAIL (no sound machine: CT_AUDIO_SPC=machine)\n"); return 3; }
    for (int f = 0; f < 30; f++) CtAudioFrame(s[i].a);
    call(&s[i], 0x10, 0x15, 0xFF, 0xFF); s[i].from = CtAudioMachine(s[i].a)->mixed;
  }
  for (int k = 0; k < n; k++) {
    int more = CtSongsExport(folder, ids[k], ids[k]);
    said[k].song = -1;
    for (int step = 0; more; step++) {
      CtSongSaid one; more = CtSongsExportStep(&one);
      if (one.song >= 0) said[k] = one;
      if (step % 50) continue;
      for (int i = 0; i < 2; i++) { CtAudioFrame(s[i].a); sideTake(&s[i]); }
      apart += sidesApart(s);
    }
  }
  printf("keepmusic: song files: the song under way %s\n", apart || !s[0].n || s[0].n != s[1].n || memcmp(s[0].pcm, s[1].pcm, (size_t)s[0].n * 4) ? "DIFFERS" : "the same");
  rc |= apart != 0;
  sideClose(&s[0]); sideClose(&s[1]);
  for (int k = 0; k < n; k++) { if (said[k].song < 0) { printf("keepmusic: song files: %02X: NOT WRITTEN\n", ids[k]); rc = 1; } else rc |= songFileBeside(rom, romLen, ids[k], &said[k]); }
  // (the files there are left as they are)
  CtSongSaid one; int more = CtSongsExport(folder, ids[0], ids[0]), again = 0; char line[120];
  while (more) { more = CtSongsExportStep(&one); again |= one.song >= 0; }
  CtSongsExportSay(line, sizeof line);
  printf("keepmusic: song files: a second time: %s\n", again ? "WRITTEN OVER" : line);
  return rc | again;
}

// The song with the cursor's sound every 20 frames, for a clock outside (`time`): off, then on; the difference is the mod's.
static int checkOggRead(const char* path) {
  enum { SOME = 8192, PLACES = 2000 }; static float one[SOME * 2]; CtOgg* o = NULL; CtOggHead h; int differ = 0, bad = 0;
  FILE* f = ctArtOpen(path);
  const char* why = f ? CtOggOpen(f, &o, &h) : "it cannot be opened";
  if (why) { printf("oggread: refused: %s\n", why); if (f) fclose(f); return 1; }
  float* all = (float*)calloc((size_t)h.frames + SOME, 2 * sizeof(float));
  for (uint32_t at = 0; all && at < h.frames; at += SOME) bad |= !CtOggRead(o, at, SOME, all + (size_t)at * 2);
  g_rs = 1;
  for (int i = 0; all && !bad && i < PLACES; i++) {
    const uint32_t ends[4] = { 0, h.frames, h.from, h.to }, n = (uint32_t)rn(1200) + 1;
    uint32_t at = i % 2 ? (uint32_t)rn((int)h.frames) : ends[i / 2 % 4] + (uint32_t)rn(3000) - 1500;
    if (at > h.frames) at = (uint32_t)i % h.frames;
    if (!CtOggRead(o, at, n, one)) bad = 1;
    else if (memcmp(one, all + (size_t)at * 2, (size_t)n * 2 * sizeof(float))) { if (!differ++) printf("oggread: %u frames from %u differ\n", (unsigned)n, (unsigned)at); }
  }
  if (bad || !all) printf("oggread: IT CANNOT BE READ\n");
  printf("oggread: %u frames, %u Hz, %d channels, loop %d from %u to %u; %d places, %d differ\n", (unsigned)h.frames, (unsigned)h.rate, h.channels, h.loop,
         (unsigned)h.from, (unsigned)h.to, (int)PLACES, bad || !all ? -1 : differ);
  free(all); CtOggClose(o); fclose(f);
  return bad || differ;
}
static int playFor(const uint8_t* rom, long romLen, int id, int frames, int on) {
  Side s;
  if (!sideOpen(&s, rom, romLen)) { printf("keepmusic: FAIL (no sound machine: CT_AUDIO_SPC=machine)\n"); return 3; }
  for (int f = 0; f < 30; f++) CtAudioFrame(s.a);
  CtAudioLoadSong(s.a, s.wram, id, 0x10);
  CtAudioSetKeepMusic(s.a, on);
  for (int f = 0; f < frames; f++) { if (f % 20 == 0) post(s.a, 0x18, 0x00, 0x80); CtAudioFrame(s.a); }
  printf("keepmusic: song %02X played %d frames, the mod %s\n", id, frames, CtAudioKeep(s.a) ? "on" : "off");
  sideClose(&s);
  return 0;
}

int CtKeepMusicCheck(const uint8_t* rom, long romLen, int argc, char** argv) {
  const char* what = argc > 0 ? argv[0] : "";
  if (!strcmp(what, "song") && argc >= 5) return checkSong(rom, romLen, argc, argv);
  if (!strcmp(what, "effects")) return checkEffects(rom, romLen);
  if (!strcmp(what, "over") && argc >= 3) return checkOver(rom, romLen, argc, argv);
  if (!strcmp(what, "instant") && argc >= 4) return checkInstant(rom, romLen, argc, argv);
  if (!strcmp(what, "sets") && argc >= 3) return checkSets(rom, romLen, argc, argv);
  if (!strcmp(what, "seam") && argc >= 4) return checkSeam(rom, romLen, argv);
  if (!strcmp(what, "state")) return checkState(rom, romLen);
  if (!strcmp(what, "files")) return checkFiles(rom, romLen, argc, argv);
  if (!strcmp(what, "effecttone") && argc >= 3) return checkEffectTone(rom, romLen, atoi(argv[1]) & 255, atof(argv[2]));
  if (!strcmp(what, "effectfiles")) return checkEffectFiles(rom, romLen, argc, argv);
  if (!strcmp(what, "songfiles") && argc >= 2) return checkSongFiles(rom, romLen, argv[1]);
  if (!strcmp(what, "oggread") && argc >= 2) return checkOggRead(argv[1]);
  if (!strcmp(what, "play") && argc >= 4) return playFor(rom, romLen, (int)strtol(argv[1], NULL, 16), atoi(argv[2]), atoi(argv[3]));
  fprintf(stderr, "usage: ct.exe --keepmusic song <id> <frames> <from> <fxfrom> [seed=] [save=] [change=] | effects | over <id> <frames> [seed=] [save=] | instant <id> <id2> <frames> [seed=] [save=] | sets <id> <frames> [save=] | seam <id> <id2> <frames> | state | files [save=] | effectfiles [save=] | effecttone <effect> <hz> [save=] | songfiles <id>[,<id>] | oggread <file> | play <id> <frames> <0|1>\n");
  return 2;
}
