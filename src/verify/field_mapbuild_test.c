// field_mapbuild_test.c -- --mapbuildtest: the map of each location built by the port and by the ROM on the oracle's CPU.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "battle.h"
#include "ct_cpu_infra.h"
#include "ct_vm.h"
#include "field_host.h"
#include "field_lock.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "room_map.h"
#include "rom_tables.h"
#include "rom_verify.h"
#include "romview.h"
#include "snes.h"

// --mapbuildtest: C0/A33B, the location's map into WRAM and its header's decode, run on the oracle's CPU for each of the 512
// locations and compared with fieldMapBuildA33B over the same start: all of the 128 KB from $0700 on (below it are the
// direct page, C3/0002's arguments and scratch, and the stack), but the routine's own scratch in the $1D page: $1D04 (A6A1)
// and $1D50-$1D5D (C0/A521's and A66B's pointers and counts). The object page $0920-$1DFF and $7E:3000-$FFFF start as A5, so
// a cell one side writes and the other does not is a difference, and so is a byte read past the image as if WRAM were clear
// there (nine locations' property streams are). $01BB is what C0/6DCF leaves for the location (1: no BG3 tileset).
int fieldModeMapBuildTest(void) {
  long rl = 0; const uint8_t* dump = CtBattleDumpRom(&rl);
  if (!dump || !CtBattleLoadRom(getenv("CT_ROM") ? getenv("CT_ROM") : CT_ROM_FILE)) { printf("mapbuildtest: no ROM\n"); return 2; }
  uint8_t* rom = (uint8_t*)malloc((size_t)rl);            // the oracle keeps its ROM
  if (!rom) return 2;
  memcpy(rom, dump, (size_t)rl);
  Snes* o = CtOracleCreate(rom, (int)rl, NULL);
  if (!o) { free(rom); printf("mapbuildtest: oracle init failed\n"); return 2; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(o);
  static uint8_t base[CT_WRAM_SIZE];
  memcpy(base, o->ram, sizeof base);
  memset(base + 0x0920, 0xA5, 0x1E00 - 0x0920);
  memset(base + 0x3000, 0xA5, 0x10000 - 0x3000);          // (what a stream that runs past its image reads: C0/A5F0's `LDA $2180`)
  int same = 0, differ = 0, lost = 0, noBg3 = 0, whole = 0, scrolls = 0, math = 0;
  for (int loc = 0; loc < 512; loc++) {
    const long rec = ROM_LOCATION_RECS + (long)loc * 14;
    base[MR_FIELD_LOCATION] = (uint8_t)loc; base[MR_FIELD_LOCATION + 1] = (uint8_t)(loc >> 8);
    base[FR_LOCATION_RECORD] = (uint8_t)(loc * 14); base[FR_LOCATION_RECORD + 1] = (uint8_t)((loc * 14) >> 8);
    base[FR_NO_BG3_TILESET] = CtRomByte(rom, rl, rec + 2) == 0xFF;
    uint8_t* s = CtWramSys(fieldWram());
    memcpy(s, base, sizeof base);
    fieldMapBuildA33B(s, loc);
    memcpy(o->ram, base, sizeof base);
    CtCallSetup in; memset(&in, 0, sizeof in);
    in.addr = 0xC0A33B; in.dp = 0x0100; in.db = 0x00; in.m8 = 1; in.maxOps = 8000000; in.noNmi = 1;
    CtCallResult r; memset(&r, 0, sizeof r);
    if (!CtOracleCallRoutine(o, &in, &r)) { lost++; continue; }
    int bad = 0;
    for (int k = 0x0700; k < 0x20000; k++) if (!(k >= 0x1D50 && k < 0x1D5E) && (k & ~1) != 0x1D04 && s[k] != o->ram[k] && bad++ < 4 && differ < 12)
      printf("  loc %03X $7%c:%04X port %02X ROM %02X\n", loc, k < 0x10000 ? 'E' : 'F', k & 0xFFFF, s[k], o->ram[k]);
    if (bad) differ++; else same++;
    noBg3 += base[FR_NO_BG3_TILESET]; whole += CtRomByte(rom, rl, rec + 10) >> 7;
    const uint8_t* h = o->ram + 0xB500;                    // the map image's header, where the ROM left it
    scrolls += h[2] || h[3]; math += h[5] != 0;
  }
  printf("mapbuildtest: fieldMapBuildA33B vs C0/A33B on the oracle -> %d/512 locations the same (%d differ, %d lost; %d without a "
         "BG3 tileset, %d whole-map bounds, %d with a layer's own scroll, %d with colour math)\n", same, differ, lost, noBg3, whole, scrolls, math);
  CtOracleDestroy(o); free(rom);
  return differ || lost;
}
