// wavfile.c - the exports' WAV files (wavfile.h).
#include "wavfile.h"
#include "artfile.h"
#include "song_files.h"
#include <stdio.h>
#include <string.h>

enum { SEAM = CT_SONG_RATE / 20, BLOCK = 4096 };

static void put(uint8_t** p, uint32_t v, int n) { while (n--) { *(*p)++ = (uint8_t)v; v >>= 8; } }
int ctWavWrite(const char* path, int16_t* lr, long n, long from) {
  uint8_t head[44], tail[68], block[BLOCK * 4], *p = head; const int loop = from >= 0;
  if (loop)                                                // the loop's end runs into what comes before its start
    for (int i = from >= SEAM ? 0 : SEAM * 2; i < SEAM * 2; i++) {
      const int k = i / 2 + 1; const long to = (n - SEAM) * 2 + i;
      lr[to] = (int16_t)(((int64_t)lr[to] * (SEAM - k) + (int64_t)lr[to - (n - from) * 2] * k) / SEAM);
    }
  memcpy(p, "RIFF", 4); p += 4; put(&p, (uint32_t)(36 + n * 4 + (loop ? 68 : 0)), 4);
  memcpy(p, "WAVEfmt ", 8); p += 8; put(&p, 16, 4); put(&p, 1, 2); put(&p, 2, 2); put(&p, CT_SONG_RATE, 4); put(&p, CT_SONG_RATE * 4, 4);
  put(&p, 4, 2); put(&p, 16, 2); memcpy(p, "data", 4); p += 4; put(&p, (uint32_t)(n * 4), 4);
  p = tail; memset(tail, 0, sizeof tail);
  memcpy(p, "smpl", 4); p += 4; put(&p, 60, 4); p += 8; put(&p, 1000000000u / CT_SONG_RATE, 4); put(&p, 60, 4); p += 12; put(&p, 1, 4); p += 4;
  p += 8; put(&p, (uint32_t)(loop ? from : 0), 4); put(&p, (uint32_t)(n - 1), 4);
  FILE* f = ctArtNew(path);
  int ok = f && fwrite(head, 1, sizeof head, f) == sizeof head;
  for (long i = 0; ok && i < n; i += BLOCK) {
    const long k = n - i < BLOCK ? n - i : BLOCK; p = block;
    for (long j = 0; j < k * 2; j++) put(&p, (uint16_t)lr[i * 2 + j], 2);
    ok = fwrite(block, 4, (size_t)k, f) == (size_t)k;
  }
  if (ok && loop) ok = fwrite(tail, 1, sizeof tail, f) == sizeof tail;
  if (f && fclose(f)) ok = 0;
  if (f && !ok) ctArtGone(path);
  return ok;
}
