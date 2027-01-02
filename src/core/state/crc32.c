// crc32.c - see crc32.h.
#include "crc32.h"

uint32_t ctCrc32(uint32_t c, const uint8_t* p, size_t n) {
  static uint32_t t[256];                                  // (t[255] is none of a made table's zeros: the last one written says it is made)
  for (uint32_t i = 0, v; !t[255] && i < 256; t[i++] = v) { v = i; for (int b = 0; b < 8; b++) v = v >> 1 ^ (v & 1 ? 0xEDB88320u : 0); }
  c = ~c;
  for (size_t i = 0; i < n; i++) c = c >> 8 ^ t[(c ^ p[i]) & 255];
  return ~c;
}
