// world_cost.c - the CPU cost of bank C2's NMI-off stretches (world_cost.h).
#include "world_cost.h"
#include "world_run.h"
#include "romview.h"
#include "lz.h"
#include "battle.h"     // CtBattleRom

// Bank C2's NMI on after an NMI-off stretch (`LDA #81 / STA $4200`, then C2/046E's wait for `$4B`): C cycles cross
// floor(C / F) vblanks, and the NMI comes a frame earlier when the stretch ends inside the vblank it last crossed
// (*early). Returns the frames with no NMI. overworld.md, "Host drawing notes".
int owNmiOffFrames(long cyc, int* early) {
  const long f = 262L * 1324;
  int t = (int)(cyc / f);
  *early = t > 0 && cyc - (long)t * f < 37L * 1324;
  return t - *early;
}

long owRebuildCycles(int world) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  return 7338L + (rom ? ct_lz_world_return_cost(rom, (size_t)rl, world, NULL) : 0) + CT_OW_2C93_REST;
}
// C2/27DE's seven char packets of a world (C6:FD00[world] -> its first seven bytes, C6:FE20 by index, into $7F:9000 + k x 1000),
// priced by the decompressor's model (lz.c).
long owMapLzCycles(const uint8_t* rom, size_t rl, int world) {
  if (!rom || world < 0 || world > 7) return 0;
  size_t hp = ct_lz_hirom_offset(0xC6FD00) + (size_t)world * 2;
  if (hp + 2 > rl) return 0;
  size_t hdr = ct_lz_hirom_offset(0xC60000u | ((unsigned)CtRomByte(rom, 0x400000L, (long)(hp)) | ((unsigned)CtRomByte(rom, 0x400000L, (long)(hp + 1)) << 8)));
  long cyc = 0;
  for (int k = 0; k < 7; k++) {
    if (hdr + (size_t)k >= rl || (CtRomByte(rom, 0x400000L, (long)(hdr + k)) & 0x80)) continue;
    size_t e = ct_lz_hirom_offset(0xC6FE20) + (size_t)CtRomByte(rom, 0x400000L, (long)(hdr + k)) * 3;
    if (e + 3 > rl) continue;
    unsigned src = (unsigned)CtRomByte(rom, 0x400000L, (long)(e)) | ((unsigned)CtRomByte(rom, 0x400000L, (long)(e + 1)) << 8) | ((unsigned)CtRomByte(rom, 0x400000L, (long)(e + 2)) << 16);
    cyc += ct_lz_rom_cycles(rom, rl, ct_lz_hirom_offset(src), 1);
  }
  return cyc;
}

// The way back from a menu (C2/2556 -> C2/2E72 -> C2/03EF -> C2/2C93): menu_shell_timing.md 3.3.
#define CT_OW_RETURN_REST 964078L
long worldReturnCycles(int world) {
  long rl = 0, cyc = 0; const uint8_t* rimg = CtBattleRom(&rl);
  cyc += WORLD_STASH_CYCLES;
  if (rimg) cyc += ct_lz_world_return_cost(rimg, (size_t)rl, world, NULL);
  cyc += CT_OW_RETURN_REST;
  return cyc;
}
