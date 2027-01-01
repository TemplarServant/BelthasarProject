// exits.c - a room's exits (exits.h).
#include "exits.h"
#include <stdio.h>
#include <stdlib.h>
#include "rom_tables.h"
#include "romview.h"     // CtRomByte
#include "battle.h"      // CtBattleRom
#include "field_ram.h"

#define FR(o) CtRomByte(rom, rl, (long)(o))   // a byte of the game's tables

// C0/9CF5-9D29: the lead steps onto an exit tile. The ROM stages the destination into $0112..$0116 and sets the
// $0117 bit 7 latch; the generic commit (C0/0C9A, in CtSceneTick) copies it into $0100/$0102/$0104 once $0119
// drains. The bytes come from the ROM's table (@0x250000: 512 u16 pointers, then 7-byte records).
// field_exit_scan_guard.md, "Source notes".
void fieldStageExit(uint8_t* r, int sceneNo, int idx) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || sceneNo < 0 || sceneNo > 511) return;
  const long BASE = ROM_EXIT_PTRS;
  if (BASE + 1024 > rl) return;
  long addr = BASE + (FR(BASE + sceneNo * 2) | (FR(BASE + sceneNo * 2 + 1) << 8));
  long rec = addr + (long)idx * 7;
  if (rec < BASE || rec + 7 > rl) return;
  if (!r) return;
  uint8_t hi = FR(rec + 4);                                    // 9CF5 LDA $E50004,X -> $52
  if (getenv("CT_EXITDBG"))
    fprintf(stderr, "exitstage: scene %d exit %d @%06lX -> $0112=%02X%02X $0114=%02X $0115=%02X $0116=%02X\n",
            sceneNo, idx, rec, hi & 1, FR(rec + 3), FR(rec + 5), FR(rec + 6),
            (unsigned)(((hi >> 1) & 0x0F) | (hi & 0x80)));
  r[FR_DEST_FACING] = (uint8_t)(((hi >> 1) & 0x0F) | (hi & 0x80));      // 9CFB LSR / AND #0F / STA, 9D03 AND #80 / TSB
  r[FR_DEST_LOCATION + 1] = (uint8_t)(hi & 0x01);                             // 9D0A AND #01 / STA $0113 = bit 8 of the dest
  r[FR_DEST_LOCATION] = FR(rec + 3);                                     // 9D0F / 9D13
  r[FR_DEST_TILE_X] = FR(rec + 5);                                     // 9D16 / 9D1A
  r[FR_DEST_TILE_Y] = FR(rec + 6);                                     // 9D1D / 9D21
  r[FR_TRANSFER_REQ] = (uint8_t)(r[FR_TRANSFER_REQ] | 0x80);                      // 9D24-9D29 -- the latch the commit waits on
}

// C0/9CAB-9CF3, the step's cell in the exit plane C0/A66B built ($7E:7080, indexed through the map's masks $1D1E/$1D1F),
// bit 7 = no exit; the record ($E5, seven bytes) is taken when its x is the cell's x and its y within 3F (9CE5-9CF3),
// or else its y is the cell's y (9CDB-9CE1). The compares are against the unmasked cell. field_exit_scan_guard.md.
// (tx, ty): the lead's cell, the high bytes of $1801/$1881 ($67 / $69).
void fieldExitScan(uint8_t* s, int scene, int tx, int ty) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s || !rom || scene < 0 || scene > 511) return;
  int msk = s[FR_MAP_MASK_X] | (s[FR_MAP_MASK_Y] << 8);
  int k = s[FR_EXIT_PLANE + ((((ty & 0xFF) << 8) | (tx & 0xFF)) & msk & 0xFFFF)];          // 9CB7 LDA $7E7080,X
  if (k & 0x80) return;                                                                    // 9CBB BMI ->9D35
  const long BASE = ROM_EXIT_PTRS;
  long rec = BASE + (FR(BASE + scene * 2) | (FR(BASE + scene * 2 + 1) << 8)) + (long)k * 7;
  int rx = FR(rec), ry = FR(rec + 1), take;
  if (rx == (tx & 0xFF)) {                                                                 // 9CD3 CMP $67
    int d = ry - (ty & 0xFF); if (d < 0) d = -d;                                           // 9CE5-9CF0
    take = d < 0x3F;                                                                       // 9CF1 CMP #3F / BCS
  } else take = ry == (ty & 0xFF);                                                         // 9CDB CMP $69
  if (take) fieldStageExit(s, scene, k);
}
