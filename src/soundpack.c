// soundpack.c - a pack's songs: WAV files heard in place of the game's own. See soundpack.h, song_files.h.
#include "soundpack.h"
#include "artfile.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SONGS = 0x53,                     // (C7/01A1 takes an id below $53)
       WINDOW = 8192,                    // frames of the file kept in memory
       SIDE = 16, PHASES = 256,          // the converter's kernel: its half in samples of the slower rate, its places between two
       TAPS = 2 * (SIDE * 6 + 2),        // ...at 192 kHz
       LOOP_MIN = 4096 };                // frames: a song, or its loop, is longer than the kernel
typedef struct Wav {
  uint32_t data, frames, rate;           // where its samples are, how many, how many a second
  uint32_t loopFrom, loopTo;             // the loop, in frames (the whole file where it says none)
  int channels, bytes, real;             // bytes a sample; 32-bit floats
} Wav;
typedef struct Song { char name[24]; int once; } Song;   // the file ("" none)

static struct {
  char folder[CT_ART_PATH]; int turn, good, refused, odd; char first[192];
  Song song[SONGS];
  int now;                               // the song playing (-1 none)
  // the one that is open
  FILE* f; Wav w; int once;
  float win[WINDOW * 2]; uint32_t winAt, winN;
  float head[TAPS * 2], tail[TAPS * 2];  // the frames after the loop's start, which follow its end, and the last before that
  float kernel[PHASES + 1][TAPS]; int half; uint32_t kernelRate;
} s_snd = { .now = -1 };

// ---- a WAV file ----
static uint32_t rd(const uint8_t* p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }
static const char* wavHead(FILE* f, Wav* w) {          // NULL, or why it cannot be played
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
  if (w->frames < LOOP_MIN) return "it is shorter than a tenth of a second";
  w->loopFrom = 0; w->loopTo = w->frames;
  if (loop) {
    if (from > to || to >= w->frames || to - from < LOOP_MIN) return "its loop does not fit it, or is shorter than a tenth of a second";
    w->loopFrom = from; w->loopTo = to + 1;            // (the chunk's end is the last sample played)
  }
  return NULL;
}
static int framesRead(uint32_t at, uint32_t n, float* out) {   // n frames from `at`, past the end zeros; 0 = the file cannot be read
  static uint8_t raw[WINDOW * 8]; const Wav* w = &s_snd.w; const int size = w->channels * w->bytes;
  const uint32_t has = at >= w->frames ? 0 : w->frames - at < n ? w->frames - at : n;
  memset(out, 0, (size_t)n * 2 * sizeof *out);
  if (has && (fseek(s_snd.f, (long)(w->data + at * (uint32_t)size), SEEK_SET) || fread(raw, (size_t)size, has, s_snd.f) != has)) return 0;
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
static void kernelMake(uint32_t rate) {
  if (s_snd.kernelRate == rate) return;
  const double PI = 3.14159265358979323846, slow = rate > CT_SONG_RATE ? (double)CT_SONG_RATE / rate : 1.0, cut = slow * 0.95;
  s_snd.half = (int)ceil(SIDE / slow); s_snd.kernelRate = rate;
  for (int p = 0; p <= PHASES; p++) {
    double sum = 0, v[TAPS];
    for (int i = 0; i < 2 * s_snd.half; i++) {
      const double x = i - (s_snd.half - 1) - (double)p / PHASES, a = PI * x * cut, e = x / s_snd.half;
      v[i] = e <= -1 || e >= 1 ? 0 : (fabs(a) < 1e-9 ? 1 : sin(a) / a) * (0.42 + 0.5 * cos(PI * e) + 0.08 * cos(2 * PI * e));
      sum += v[i];
    }
    for (int i = 0; i < 2 * s_snd.half; i++) s_snd.kernel[p][i] = (float)(v[i] / sum);
  }
}
static uint64_t endOf(void) { return s_snd.once ? s_snd.w.frames : s_snd.w.loopTo; }   // (played once: the whole file)

static int songAt(uint32_t pos, int16_t lr[2]) {
  const Wav* w = &s_snd.w; const int half = s_snd.half, taps = half * 2;
  lr[0] = lr[1] = 0;
  if (!s_snd.f) return 0;
  const uint64_t n = (uint64_t)pos * w->rate; uint64_t i = n / CT_SONG_RATE; const uint32_t part = (uint32_t)(n % CT_SONG_RATE);
  const uint64_t end = endOf(), loop = end - w->loopFrom; int again = 0;
  if (i >= end) { if (s_snd.once) return 1; i = w->loopFrom + (i - w->loopFrom) % loop; again = 1; }
  const double ph = (double)part * PHASES / CT_SONG_RATE; const int p = (int)ph; const float q = (float)(ph - p);
  const float* a = s_snd.kernel[p], * b = s_snd.kernel[p + 1]; float sum[2] = { 0, 0 };
  for (int t = 0; t < taps; t++) {
    const int64_t at = (int64_t)i - (half - 1) + t; const float k = a[t] + (b[t] - a[t]) * q; const float* x;
    if (again && at < (int64_t)w->loopFrom) x = s_snd.tail + (at - (int64_t)w->loopFrom + TAPS) * 2;
    else if (at >= (int64_t)end) {
      if (s_snd.once) break;
      x = s_snd.head + (at - (int64_t)end) * 2;
    } else if (at < 0) continue;
    else {
      if (at < s_snd.winAt || at >= (int64_t)s_snd.winAt + s_snd.winN) {
        const uint32_t from = at > taps ? (uint32_t)at - (uint32_t)taps : 0;
        s_snd.winN = 0;
        if (!framesRead(from, WINDOW, s_snd.win)) { fprintf(stderr, "sound pack: a song cannot be read any more: the game's own plays\n"); return 0; }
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
static void songClose(void) { if (s_snd.f) fclose(s_snd.f); s_snd.f = NULL; s_snd.winN = 0; }
static FILE* songFile(const char* folder, const char* name) {
  char path[CT_ART_PATH + 40];
  snprintf(path, sizeof path, "%s/music/%s", folder, name);
  return ctArtOpen(path);
}
static int songOpen(int song) {
  songClose();
  if (song < 0 || song >= SONGS || !s_snd.song[song].name[0]) return 0;
  s_snd.f = songFile(s_snd.folder, s_snd.song[song].name); s_snd.once = s_snd.song[song].once;
  if (s_snd.f && !wavHead(s_snd.f, &s_snd.w) && (s_snd.once || (framesRead(s_snd.w.loopFrom, TAPS, s_snd.head) && framesRead(s_snd.w.loopTo - TAPS, TAPS, s_snd.tail)))) { kernelMake(s_snd.w.rate); return 1; }
  songClose();
  return 0;
}

// ---- the pack ----
static void songRefused(const char* name, const char* why) {
  fprintf(stderr, "sound pack: music/%.60s refused: %s\n", name, why);
  if (!s_snd.refused++) snprintf(s_snd.first, sizeof s_snd.first, "music/%.60s: %s", name, why);
}
static void songSeen(void* to, const char* name) {         // an entry of music/: <song>.wav or <song>.once.wav (any other kind of file passes)
  const size_t n = strlen(name); int id = 0, once; Wav w; char low[24] = "";
  (void)to;
  if (name[0] == '.') return;
  for (size_t i = 0; i < n && n < sizeof low; i++) low[i] = (char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
  const char* dot = strrchr(name, '.'), * e = dot ? dot + 1 : "";
  const int ogg = (e[0] | 32) == 'o' && (e[1] | 32) == 'g' && (e[2] | 32) == 'g', mp3 = (e[0] | 32) == 'm' && (e[1] | 32) == 'p' && e[2] == '3';
  if (ogg || mp3 || ((e[0] | 32) == 'f' && (e[1] | 32) == 'l')) { songRefused(name, "songs are WAV files: save it as one"); return; }
  if ((e[0] | 32) != 'w' || (e[1] | 32) != 'a' || (e[2] | 32) != 'v' || e[3]) return;
  for (int i = 0; i < 3; i++) id = low[i] >= '0' && low[i] <= '9' ? id * 10 + low[i] - '0' : 100000;
  once = id < 100000 && !strcmp(low + 3, ".once.wav");
  if (id >= 100000 || (!once && strcmp(low + 3, ".wav"))) { s_snd.odd++; songRefused(name, "the game never looks for it: a song's file is three digits and .wav, or .once.wav"); return; }
  if (id >= SONGS) { songRefused(name, "the game has songs 000 to 082"); return; }
  if (s_snd.song[id].name[0]) { songRefused(name, "the song has another file"); return; }
  FILE* f = songFile(s_snd.folder, name);
  const char* why = f ? wavHead(f, &w) : "it cannot be opened";
  if (f) fclose(f);
  if (why) { songRefused(name, why); return; }
  snprintf(s_snd.song[id].name, sizeof s_snd.song[id].name, "%s", name); s_snd.song[id].once = once;
  s_snd.good++;
}
static void packLook(const char* folder) {
  char path[CT_ART_PATH + 8];
  songClose();
  memset(s_snd.song, 0, sizeof s_snd.song); s_snd.good = s_snd.refused = s_snd.odd = 0; s_snd.first[0] = 0;
  snprintf(s_snd.folder, sizeof s_snd.folder, "%s", folder);
  snprintf(path, sizeof path, "%s/music", folder);
  if (folder[0] && ctArtPathIs(path, 1)) ctArtFolderEach(path, songSeen, NULL);
}
const CtSongFiles* CtSoundPackSongs(int* turn) {
  static const CtSongFiles FILES = { songOpen, songAt, songPassEnd, songOnce };
  char want[CT_ART_PATH];
  *turn = ctPackPicked(want);
  if (*turn != s_snd.turn) { packLook(want); s_snd.turn = *turn; }
  return s_snd.good ? &FILES : NULL;
}
void CtSoundPackNow(int song) { s_snd.now = song; }
void CtSoundPackStatus(char* out, size_t n) {
  int k = 0;
  if (!n) return;
  out[0] = 0;
  if (s_snd.good || s_snd.refused) k = snprintf(out, n, "%d songs%s. ", s_snd.good, s_snd.refused ? "" : ", none refused");
  if (s_snd.refused && k >= 0 && (size_t)k < n) k += snprintf(out + k, n - (size_t)k, "%d refused, the first: %s. ", s_snd.refused, s_snd.first);
  if (s_snd.now >= 0 && k >= 0 && (size_t)k < n)
    snprintf(out + k, n - (size_t)k, "The song playing is number %03d: %s.", s_snd.now, s_snd.now < SONGS && s_snd.song[s_snd.now].name[0] ? "the pack's" : "the game's own");
}
int CtSoundPackCheck(const char* folder) {
  char path[CT_ART_PATH + 8];
  snprintf(path, sizeof path, "%s/music", folder);
  if (!ctArtPathIs(path, 1)) return 0;
  packLook(folder);
  printf("sound pack: %s: %d songs good, %d refused\n", folder, s_snd.good, s_snd.refused);
  for (int i = 0; i < SONGS; i++) {
    if (!songOpen(i)) continue;
    const Wav* w = &s_snd.w;
    printf("sound pack: song %03d: %.1f seconds, %u Hz, %s\n", i, (double)w->frames / w->rate, (unsigned)w->rate,
           s_snd.once ? "played once" : w->loopFrom || w->loopTo != w->frames ? "its own loop" : "loops whole");
  }
  songClose();
  return s_snd.refused;
}
