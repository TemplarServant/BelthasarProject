// soundpack.c - a pack's songs and effects: WAV files, and OGG songs (oggfile.c), heard in place of the game's own. See soundpack.h, song_files.h.
#include "soundpack.h"
#include "artfile.h"
#include "oggfile.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SONGS = CT_SONGS,
       WINDOW = 8192,                    // frames of the file kept in memory
       SIDE = 16, PHASES = 256,          // the converter's kernel: its half in samples of the slower rate, its places between two
       TAPS = 2 * (SIDE * 6 + 2),        // ...at 192 kHz
       LOOP_MIN = 4096,                  // frames: a song, or its loop, is longer than the kernel
       EFFECTS = 256, EFFECT_MIN = 16, EFFECT_MAX = 60 };   // an effect: its frames at least, its seconds at most
typedef struct Wav {
  uint32_t data, frames, rate;           // where its samples are, how many, how many a second
  uint32_t loopFrom, loopTo;             // the loop, in frames (the whole file where it says none)
  int channels, bytes, real;             // bytes a sample; 32-bit floats
  CtOgg* ogg;                            // an OGG song's decoder: its samples come from there
} Wav;
typedef struct Song { char name[24]; int once; } Song;   // the file ("" none)
typedef struct Kernel { float k[PHASES + 1][TAPS]; int half; uint32_t rate; } Kernel;
typedef struct Effect { float* lr; Wav w; int set, id; Kernel kernel; } Effect;   // the one a group plays, whole in memory

static struct {
  char folder[CT_ART_PATH]; int turn, good, refused, odd; char first[192];
  Song song[SONGS];
  int now;                               // the song playing (-1 none)
  // the one that is open
  FILE* f; Wav w; int once;
  float win[WINDOW * 2]; uint32_t winAt, winN;
  float head[TAPS * 2], tail[TAPS * 2];  // the frames after the loop's start, which follow its end, and the last before that
  Kernel kernel;
  uint8_t effect[2][EFFECTS]; int effects, lastSet, lastId;   // the field's and the fights': there; the last one that started
  Effect playing[2];
} s_snd = { .now = -1, .lastId = -1 };

// ---- a WAV file ----
static uint32_t rd(const uint8_t* p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }
static const char* wavHead(FILE* f, Wav* w, int effect) {   // NULL, or why it cannot be played
  uint8_t h[40]; int fmt = 0, data = 0; uint32_t at = 12, size;
  memset(w, 0, sizeof *w);
  if (fseek(f, 0, SEEK_END)) return "it cannot be read";
  const long end = ftell(f);
  if (end < 12 || fseek(f, 0, SEEK_SET) || fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return "not a WAV file";
  uint32_t from = 0, to = 0; int loop = 0;
  for (int k = 0; k < 1000 && at + 8 <= (uint32_t)end; k++) {
    if (fseek(f, (long)at, SEEK_SET) || fread(h, 1, 8, f) != 8) break;
    size = rd(h + 4, 4);
    const uint32_t room = (uint32_t)end - at - 8, in = size < room ? size : room;
    if (!memcmp(h, "fmt ", 4) && in >= 16) {
      const size_t n = fread(h, 1, in < 40 ? in : 40, f);
      if (n < 16) break;
      uint32_t kind = rd(h, 2);
      if (kind == 0xFFFE && n >= 26) kind = rd(h + 24, 2);
      w->channels = (int)rd(h + 2, 2); w->rate = rd(h + 4, 4); w->bytes = (int)rd(h + 14, 2) / 8; w->real = kind == 3;
      if ((kind != 1 && kind != 3) || rd(h + 14, 2) % 8 || (kind == 3 ? w->bytes != 4 : w->bytes < 1 || w->bytes > 4)) return "a compressed or unusual WAV: save it as 16-bit PCM";
      if (w->channels < 1 || w->channels > 2) return "it has more than two channels";
      if (w->rate < 8000 || w->rate > 192000) return "its rate is not between 8 and 192 kHz";
      if (rd(h + 12, 2) != (uint32_t)(w->channels * w->bytes)) return "a damaged WAV";
      fmt = 1;
    } else if (!memcmp(h, "data", 4) && !data) { w->data = at + 8; w->frames = in; data = 1; }   // (bytes, until `fmt ` is known)
    else if (!memcmp(h, "smpl", 4) && in >= 60) {
      uint8_t s[60];
      if (fread(s, 1, 60, f) == 60 && rd(s + 28, 4)) { from = rd(s + 44, 4); to = rd(s + 48, 4); loop = 1; }
    }
    if (size >= room) break;
    at += 8 + size + (size & 1);
  }
  if (!fmt || !data) return "a damaged WAV";
  w->frames /= (uint32_t)(w->channels * w->bytes);
  if (effect && w->frames < EFFECT_MIN) return "it has no sound";
  if (effect && w->frames / w->rate >= EFFECT_MAX) return "it is longer than a minute";
  if (!effect && w->frames < LOOP_MIN) return "it is shorter than a tenth of a second";
  w->loopFrom = 0; w->loopTo = w->frames;
  if (effect) w->loopTo = 0;                           // (none)
  if (loop) {
    if (from > to || to >= w->frames || to - from < (effect ? EFFECT_MIN : LOOP_MIN)) return effect ? "its loop does not fit it" : "its loop does not fit it, or is shorter than a tenth of a second";
    w->loopFrom = from; w->loopTo = to + 1;            // (the chunk's end is the last sample played)
  }
  return NULL;
}
static const char* oggHead(FILE* f, Wav* w, int once) {   // the same of an OGG song; `w->ogg` is the caller's to close
  CtOggHead h; const char* why;
  memset(w, 0, sizeof *w);
  if ((why = CtOggOpen(f, &w->ogg, &h))) return why;
  w->frames = w->loopTo = h.frames; w->rate = h.rate; w->channels = h.channels;
  if (w->frames < LOOP_MIN) return "it is shorter than a tenth of a second";
  if (once) return NULL;
  if (h.loopBad) return h.loopBad;
  if (!h.loop) return NULL;
  if (h.to - h.from < LOOP_MIN) return "its loop is shorter than a tenth of a second";
  w->loopFrom = h.from; w->loopTo = h.to;              // (the tags' end is the frame after the last one played)
  return NULL;
}
static int framesRead(FILE* f, const Wav* w, uint32_t at, uint32_t n, float* out) {   // n frames from `at` (WINDOW at most), past the end zeros; 0 = the file cannot be read
  if (w->ogg) return CtOggRead(w->ogg, at, n, out);
  static uint8_t raw[WINDOW * 8]; const int size = w->channels * w->bytes;
  const uint32_t has = at >= w->frames ? 0 : w->frames - at < n ? w->frames - at : n;
  memset(out, 0, (size_t)n * 2 * sizeof *out);
  if (has && (fseek(f, (long)(w->data + at * (uint32_t)size), SEEK_SET) || fread(raw, (size_t)size, has, f) != has)) return 0;
  for (uint32_t i = 0; i < has; i++)
    for (int c = 0; c < 2; c++) {
      const uint8_t* p = raw + i * (uint32_t)size + (c < w->channels ? c : 0) * w->bytes; float v;
      const uint32_t u = rd(p, w->bytes);
      if (w->real) { memcpy(&v, &u, 4); v = v > -8 && v < 8 ? v * 32768.0f : 0; }   // (no number, or one far too loud: silence)
      else if (w->bytes == 1) v = ((float)u - 128) * 256;
      else v = (float)((double)(int32_t)(u << (32 - w->bytes * 8)) / 65536.0);
      out[i * 2 + c] = v;
    }
  return 1;
}

// ---- its rate to the sound processor's ----
// A windowed sinc: what the slower of the two rates can carry passes, the rest is kept from coming back as noise.
static void kernelMake(Kernel* to, uint32_t rate) {
  if (to->rate == rate) return;
  const double PI = 3.14159265358979323846, slow = rate > CT_SONG_RATE ? (double)CT_SONG_RATE / rate : 1.0, cut = slow * 0.95;
  const int half = (int)ceil(SIDE / slow);
  to->half = half; to->rate = rate;
  for (int p = 0; p <= PHASES; p++) {
    double sum = 0, v[TAPS];
    for (int i = 0; i < 2 * half; i++) {
      const double x = i - (half - 1) - (double)p / PHASES, a = PI * x * cut, e = x / half;
      v[i] = e <= -1 || e >= 1 ? 0 : (fabs(a) < 1e-9 ? 1 : sin(a) / a) * (0.42 + 0.5 * cos(PI * e) + 0.08 * cos(2 * PI * e));
      sum += v[i];
    }
    for (int i = 0; i < 2 * half; i++) to->k[p][i] = (float)(v[i] / sum);
  }
}
static uint64_t endOf(void) { return s_snd.once ? s_snd.w.frames : s_snd.w.loopTo; }   // (played once: the whole file)

static int songAt(uint32_t pos, int16_t lr[2]) {
  const Wav* w = &s_snd.w; const int half = s_snd.kernel.half, taps = half * 2;
  lr[0] = lr[1] = 0;
  if (!s_snd.f) return 0;
  const uint64_t n = (uint64_t)pos * w->rate; uint64_t i = n / CT_SONG_RATE; const uint32_t part = (uint32_t)(n % CT_SONG_RATE);
  const uint64_t end = endOf(), loop = end - w->loopFrom; int again = 0;
  if (i >= end) { if (s_snd.once) return 1; i = w->loopFrom + (i - w->loopFrom) % loop; again = 1; }
  const double ph = (double)part * PHASES / CT_SONG_RATE; const int p = (int)ph; const float q = (float)(ph - p);
  const float* a = s_snd.kernel.k[p], * b = s_snd.kernel.k[p + 1]; float sum[2] = { 0, 0 };
  const int same = w->rate == CT_SONG_RATE;                // (at the sound processor's own rate: the sample itself)
  for (int t = same ? half - 1 : 0; t < (same ? half : taps); t++) {
    const int64_t at = (int64_t)i - (half - 1) + t; const float k = same ? 1 : a[t] + (b[t] - a[t]) * q; const float* x;
    if (again && at < (int64_t)w->loopFrom) x = s_snd.tail + (at - (int64_t)w->loopFrom + TAPS) * 2;
    else if (at >= (int64_t)end) {
      if (s_snd.once) break;
      x = s_snd.head + (at - (int64_t)end) * 2;
    } else if (at < 0) continue;
    else {
      if (at < s_snd.winAt || at >= (int64_t)s_snd.winAt + s_snd.winN) {
        const uint32_t from = at > taps ? (uint32_t)at - (uint32_t)taps : 0, last = s_snd.winAt + s_snd.winN;
        const uint32_t kept = from >= s_snd.winAt && from < last ? last - from : 0;   // what the two windows share is moved: an OGG goes on where it was
        memmove(s_snd.win, s_snd.win + (WINDOW - kept) * 2, (size_t)kept * 2 * sizeof(float));
        s_snd.winN = 0;
        if (!framesRead(s_snd.f, w, from + kept, WINDOW - kept, s_snd.win + kept * 2)) { fprintf(stderr, "sound pack: a song cannot be read any more: the game's own plays\n"); return 0; }
        s_snd.winAt = from; s_snd.winN = WINDOW;
      }
      x = s_snd.win + (at - s_snd.winAt) * 2;
    }
    sum[0] += x[0] * k; sum[1] += x[1] * k;
  }
  for (int c = 0; c < 2; c++) lr[c] = (int16_t)(sum[c] >= 32767 ? 32767 : sum[c] <= -32768 ? -32768 : lrintf(sum[c]));
  return 1;
}
static uint32_t songPassEnd(uint32_t pos) {
  if (!s_snd.f) return pos;
  const Wav* w = &s_snd.w; const uint64_t i = (uint64_t)pos * w->rate / CT_SONG_RATE, end = endOf(), loop = end - w->loopFrom;
  const uint64_t at = i < end || s_snd.once ? end : end + ((i - end) / loop + 1) * loop, out = (at * CT_SONG_RATE + w->rate - 1) / w->rate;
  return out < CT_SONG_NEVER ? (uint32_t)out : CT_SONG_NEVER;
}
static int songOnce(void) { return s_snd.once; }
static void songClose(void) { CtOggClose(s_snd.w.ogg); s_snd.w.ogg = NULL; if (s_snd.f) fclose(s_snd.f); s_snd.f = NULL; s_snd.winN = 0; }
static FILE* songFile(const char* folder, const char* name) {
  char path[CT_ART_PATH + 40];
  snprintf(path, sizeof path, "%s/music/%s", folder, name);
  return ctArtOpen(path);
}
static int isOgg(const char* name) { const size_t n = strlen(name); return n > 4 && name[n - 4] == '.' && (name[n - 3] | 32) == 'o'; }
static const char* songHead(FILE* f, const char* name, Wav* w, int once, float head[TAPS * 2], float tail[TAPS * 2]) {   // NULL, or why; `w->ogg` is the caller's to close. What plays and what is counted as good are the same: the frames a loop needs are read for both
  const char* why = isOgg(name) ? oggHead(f, w, once) : wavHead(f, w, 0);
  return why ? why : framesRead(f, w, w->loopFrom, TAPS, head) && framesRead(f, w, w->loopTo - TAPS, TAPS, tail) ? NULL : "it cannot be read";
}
static int songOpen(int song) {
  songClose();
  if (song < 0 || song >= SONGS || !s_snd.song[song].name[0]) return 0;
  s_snd.f = songFile(s_snd.folder, s_snd.song[song].name); s_snd.once = s_snd.song[song].once;
  if (s_snd.f && !songHead(s_snd.f, s_snd.song[song].name, &s_snd.w, s_snd.once, s_snd.head, s_snd.tail)) { kernelMake(&s_snd.kernel, s_snd.w.rate); return 1; }
  songClose();
  fprintf(stderr, "sound pack: music/%s cannot be read any more: the game's own plays\n", s_snd.song[song].name);
  return 0;
}

// ---- an effect ----
static const char* effectFolder(int set) { return set ? "sfx/battle" : "sfx/field"; }
static FILE* effectFile(const char* folder, int set, const char* name) {
  char path[CT_ART_PATH + 40];
  snprintf(path, sizeof path, "%s/%s/%s", folder, effectFolder(set), name);
  return ctArtOpen(path);
}
static void effectClose(Effect* e) { free(e->lr); e->lr = NULL; }
static int effectOpen(int group, int set, int id) {
  Effect* e = &s_snd.playing[group]; char name[16]; uint32_t at = 0;
  s_snd.lastSet = set; s_snd.lastId = id;
  if (!s_snd.effect[set][id]) return 0;
  if (e->lr && e->set == set && e->id == id) return 1;
  effectClose(e);
  snprintf(name, sizeof name, "%03d.wav", id);
  FILE* f = effectFile(s_snd.folder, set, name);
  if (f && !wavHead(f, &e->w, 1) && (e->lr = (float*)malloc(((size_t)e->w.frames + WINDOW) * 2 * sizeof(float))))
    while (at < e->w.frames && framesRead(f, &e->w, at, WINDOW, e->lr + (size_t)at * 2)) at += WINDOW;
  if (f) fclose(f);
  if (!e->lr || at < e->w.frames) {
    effectClose(e);
    fprintf(stderr, "sound pack: %s/%s cannot be read any more: the game's own plays\n", effectFolder(set), name);
    return 0;
  }
  e->set = set; e->id = id;
  kernelMake(&e->kernel, e->w.rate);
  return 1;
}
static int effectAt(int group, CtEffectAt* at, int16_t lr[2]) {
  const Effect* e = &s_snd.playing[group]; const Wav* w = &e->w; const Kernel* k = &e->kernel; float sum[2] = { 0, 0 };
  lr[0] = lr[1] = 0;
  if (!e->lr) return 0;
  const int loops = at->loop && w->loopTo; const int64_t loop = (int64_t)w->loopTo - w->loopFrom;
  uint64_t n = at->pos * w->rate, one = (uint64_t)CT_SONG_RATE << 16; int64_t i = (int64_t)(n / one);
  while (loops && i >= (int64_t)w->loopTo) {
    at->pos -= (uint64_t)loop * one / w->rate; at->again = 1;
    n = at->pos * w->rate; i = (int64_t)(n / one);
  }
  if (i >= (int64_t)w->frames) return 0;
  const double ph = (double)(n % one) * PHASES / (double)one; const int p = (int)ph; const float q = (float)(ph - p);
  if (w->rate == CT_SONG_RATE && !(n % one)) { sum[0] = e->lr[i * 2]; sum[1] = e->lr[i * 2 + 1]; }   // (the sample itself)
  else for (int t = 0; t < k->half * 2; t++) {
    int64_t x = i - (k->half - 1) + t; const float f = k->k[p][t] + (k->k[p + 1][t] - k->k[p][t]) * q;
    if (loops && x >= (int64_t)w->loopTo) x = w->loopFrom + (x - w->loopFrom) % loop;
    else if (at->again && x < (int64_t)w->loopFrom) x = w->loopTo - 1 - (w->loopFrom - 1 - x) % loop;
    if (x < 0 || x >= (int64_t)w->frames) continue;
    sum[0] += e->lr[x * 2] * f; sum[1] += e->lr[x * 2 + 1] * f;
  }
  for (int c = 0; c < 2; c++) lr[c] = (int16_t)(sum[c] >= 32767 ? 32767 : sum[c] <= -32768 ? -32768 : lrintf(sum[c]));
  return 1;
}

// ---- the pack ----
static void refused(const char* in, const char* name, const char* why) {
  fprintf(stderr, "sound pack: %s/%.60s refused: %s\n", in, name, why);
  if (!s_snd.refused++) snprintf(s_snd.first, sizeof s_snd.first, "%s/%.60s: %s", in, name, why);
}
static int isSound(const char* in, const char* name, int song) {   // a WAV's name, or a song's OGG; another kind of sound is refused, any other file passes
  if (name[0] == '.') return 0;
  const char* dot = strrchr(name, '.'), * e = dot ? dot + 1 : "";
  const int ogg = (e[0] | 32) == 'o' && (e[1] | 32) == 'g' && (e[2] | 32) == 'g', mp3 = (e[0] | 32) == 'm' && (e[1] | 32) == 'p' && e[2] == '3';
  if (song && ogg && !e[3]) return 1;
  if (ogg || mp3 || ((e[0] | 32) == 'f' && (e[1] | 32) == 'l')) refused(in, name, song ? "songs are WAV or OGG files: save it as one" : "effects are WAV files: save it as one");
  return (e[0] | 32) == 'w' && (e[1] | 32) == 'a' && (e[2] | 32) == 'v' && !e[3];
}
static int soundId(const char* name, char low[24]) {       // the three digits it starts with, or -1; its letters small
  const size_t n = strlen(name); int id = 0;
  memset(low, 0, 24);
  for (size_t i = 0; i < n && n < 24; i++) low[i] = (char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
  for (int i = 0; i < 3; i++) id = low[i] >= '0' && low[i] <= '9' ? id * 10 + low[i] - '0' : 100000;
  return id < 100000 ? id : -1;
}
static void effectSeen(void* to, const char* name) {       // an entry of sfx/field or sfx/battle: <effect>.wav
  const int set = *(const int*)to; const char* in = effectFolder(set); char low[24]; Wav w;
  if (!isSound(in, name, 0)) return;
  const int id = soundId(name, low);
  if (id < 0 || strcmp(low + 3, ".wav")) { s_snd.odd++; refused(in, name, "the game never looks for it: an effect's file is three digits and .wav"); return; }
  if (id >= EFFECTS) { refused(in, name, "the game has effects 000 to 255"); return; }
  FILE* f = effectFile(s_snd.folder, set, name);
  const char* why = f ? wavHead(f, &w, 1) : "it cannot be opened";
  if (f) fclose(f);
  if (why) { refused(in, name, why); return; }
  s_snd.effect[set][id] = 1; s_snd.effects++;
}
static void songRefused(const char* name, const char* why) { refused("music", name, why); }
static void songSeen(void* to, const char* name) {         // an entry of music/: <song>.wav, .ogg, or .once before either
  Wav w; char low[24];
  (void)to;
  if (!isSound("music", name, 1)) return;
  const int id = soundId(name, low), once = id >= 0 && !strncmp(low + 3, ".once.", 6);
  if (id < 0 || low[3] != '.' || strlen(low) != (once ? 12 : 7)) { s_snd.odd++; songRefused(name, "the game never looks for it: a song's file is three digits and .wav or .ogg, or .once.wav, .once.ogg"); return; }
  if (id >= SONGS) { songRefused(name, "the game has songs 000 to 082"); return; }
  if (s_snd.song[id].name[0]) { songRefused(name, "the song has another file"); return; }
  FILE* f = songFile(s_snd.folder, name);
  w.ogg = NULL;
  static float head[TAPS * 2], tail[TAPS * 2];
  const char* why = f ? songHead(f, name, &w, once, head, tail) : "it cannot be opened";
  CtOggClose(w.ogg);
  if (f) fclose(f);
  if (why) { songRefused(name, why); return; }
  snprintf(s_snd.song[id].name, sizeof s_snd.song[id].name, "%s", name); s_snd.song[id].once = once;
  s_snd.good++;
}
static void packLook(const char* folder) {
  char path[CT_ART_PATH + 16];
  songClose();
  for (int g = 0; g < 2; g++) effectClose(&s_snd.playing[g]);
  memset(s_snd.song, 0, sizeof s_snd.song); s_snd.good = s_snd.refused = s_snd.odd = 0; s_snd.first[0] = 0;
  memset(s_snd.effect, 0, sizeof s_snd.effect); s_snd.effects = 0; s_snd.lastId = -1;
  snprintf(s_snd.folder, sizeof s_snd.folder, "%s", folder);
  snprintf(path, sizeof path, "%s/music", folder);
  if (folder[0] && ctArtPathIs(path, 1)) ctArtFolderEach(path, songSeen, NULL);
  for (int set = 0; set < 2; set++) {
    snprintf(path, sizeof path, "%s/%s", folder, effectFolder(set));
    if (folder[0] && ctArtPathIs(path, 1)) ctArtFolderEach(path, effectSeen, &set);
  }
}
const CtSongFiles* CtSoundPackSongs(int* turn) {
  static const CtSongFiles SONGS_ALONE = { songOpen, songAt, songPassEnd, songOnce, NULL, NULL },
                           EFFECTS_TOO = { songOpen, songAt, songPassEnd, songOnce, effectOpen, effectAt };
  char want[CT_ART_PATH];
  *turn = ctPackPicked(want);
  if (*turn != s_snd.turn) { packLook(want); s_snd.turn = *turn; }
  return s_snd.effects ? &EFFECTS_TOO : s_snd.good ? &SONGS_ALONE : NULL;
}
void CtSoundPackNow(int song) { s_snd.now = song; }
void CtSoundPackStatus(char* out, size_t n) {
  int k = 0;
  if (!n) return;
  out[0] = 0;
  if (s_snd.good || s_snd.effects || s_snd.refused) k = snprintf(out, n, "%d songs, %d sound effects%s. ", s_snd.good, s_snd.effects, s_snd.refused ? "" : ", none refused");
  if (s_snd.refused && k >= 0 && (size_t)k < n) k += snprintf(out + k, n - (size_t)k, "%d refused, the first: %s. ", s_snd.refused, s_snd.first);
  if (s_snd.now >= 0 && k >= 0 && (size_t)k < n)
    snprintf(out + k, n - (size_t)k, "The song playing is number %03d: %s.", s_snd.now, s_snd.now < SONGS && s_snd.song[s_snd.now].name[0] ? "the pack's" : "the game's own");
  k = (int)strlen(out);
  if (s_snd.lastId >= 0 && (size_t)k < n)
    snprintf(out + k, n - (size_t)k, " The last effect: %s/%03d, %s.", effectFolder(s_snd.lastSet), s_snd.lastId, s_snd.effect[s_snd.lastSet][s_snd.lastId] ? "the pack's" : "the game's own");
}
int CtSoundPackCheck(const char* folder) {
  char path[CT_ART_PATH + 8]; int has;
  snprintf(path, sizeof path, "%s/music", folder); has = ctArtPathIs(path, 1);
  snprintf(path, sizeof path, "%s/sfx", folder);
  if (!has && !ctArtPathIs(path, 1)) return 0;
  packLook(folder);
  printf("sound pack: %s: %d songs and %d effects good, %d refused\n", folder, s_snd.good, s_snd.effects, s_snd.refused);
  for (int i = 0; i < SONGS; i++) {
    if (!songOpen(i)) continue;
    const Wav* w = &s_snd.w;
    printf("sound pack: song %03d: %.1f seconds, %u Hz, %s\n", i, (double)w->frames / w->rate, (unsigned)w->rate,
           s_snd.once ? "played once" : w->loopFrom || w->loopTo != w->frames ? "its own loop" : "loops whole");
  }
  songClose();
  return s_snd.refused;
}
