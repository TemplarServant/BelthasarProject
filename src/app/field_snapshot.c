// field_snapshot.c -- the F5/F9 state file (field_snapshot.h).
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "ct_vm.h"
#include "field_vm.h"
#include "field_host.h"
#include "field_snapshot.h"

// The F5/F9 snapshot (CtSceneSaveState's CTFS file) and the field's VRAM image: a tail after the WRAM image -- "VRAM",
// its length (u32 LE, 0x10000), the 0x8000 words LE. A WRAM image carries no VRAM, and the sprites drawn from OAM
// take their tiles from it, so a state brings it back; a state without the tail (older) loads as before,
// the VRAM image left as it is.
int fieldStateSave(CtScene* vm, const char* path, const double plr[4]) {
  int ok = CtSceneSaveState(vm, path, plr);
  if (!ok) return 0;
  FILE* f = fopen(path, "ab");
  if (!f) return 0;
  static uint8_t vb[0x10000];
  for (int k = 0; k < 0x8000; k++) { vb[2 * k] = (uint8_t)g_fieldVram[k]; vb[2 * k + 1] = (uint8_t)(g_fieldVram[k] >> 8); }
  const uint8_t hdr[8] = { 'V', 'R', 'A', 'M', 0x00, 0x00, 0x01, 0x00 };
  ok = fwrite(hdr, 1, 8, f) == 8 && fwrite(vb, 1, sizeof vb, f) == sizeof vb;
  fclose(f);
  return ok;
}
int fieldStateLoad(CtScene* vm, const char* path, double plr[4]) {
  int r = CtSceneLoadState(vm, path, plr);
  if (r <= 0) return r;
  FILE* f = fopen(path, "rb");
  if (!f) return r;
  static uint8_t vb[0x10000]; uint8_t hdr[8];
  if (fseek(f, -(long)(8 + sizeof vb), SEEK_END) == 0 && fread(hdr, 1, 8, f) == 8 && !memcmp(hdr, "VRAM", 4)
      && (hdr[4] | (hdr[5] << 8) | (hdr[6] << 16) | ((uint32_t)hdr[7] << 24)) == sizeof vb && fread(vb, 1, sizeof vb, f) == sizeof vb)
    { for (int k = 0; k < 0x8000; k++) g_fieldVram[k] = (uint16_t)(vb[2 * k] | (vb[2 * k + 1] << 8));
      fieldCharsKnown(1); }                       // (the port's own image, saved with the state)
  fclose(f);
  return r;
}
