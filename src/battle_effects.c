// battle_effects.c - the battle's effect layer: the effect program (bank CD) and its ops, the effect's sprites, the
// screen shake, the per-line scroll records, the palette fades, the windows and the colour math.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "romview.h"
#include "battle.h"
#include "rom_verify.h"
#include "rom_census.h"
#include "lz.h"          // ct_lz_decompress: the effect sheets and the swapped backgrounds
#include "battle_internal.h"
#include "battle_effects.h"

// ---- The effect's sprites: the OBJ sheets (CD/1323, CD/1314 -> CD/1368) and the frame table $7E:4500 (C1/486A) ----
// (disasm/notes/battle_fx_sprites.md.) C1/45BB (PC tech, CD/45A6[$AE93*7]), C1/4693 (enemy tech, CD/5526[$AE93*7]) and
// C1/476F (item, CD/5C26[($AE93-BC)*7]) stage the same seven bytes ($9877 $987A $987B $987E $9881 $9884 $987C) and the
// three words they index ($987F = D1:0060[$987E*2], $9882 = CD:692C / CD:6A2C / CD:6C2C [$9881*2], $9885 = CD:656E /
// CD:666E / CD:656E [$9884*2]), then JMP C1/4833. $9877 and the script word are battleActionSpan's and battleAscArm's.
void battleFxStageCfg(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || !s || h->actAttacker < 0 || h->actAttacker >= 11) return;
  long cfg; unsigned long t2, t3;
  if (!battleIsPc(h->actAttacker)) {
    if (!h->actIsTech) {
      // An enemy physical: C1/4497-452D. X = the enemy's id ($9853[($AE91 - 3) * 2], CC/EC03) * 6, and the six bytes of
      // CD/4926 ($AE93 = 0) or CD/4F26: $9877 (battleActionSpan's) then $987A $987B $987E $9881 $9884; then $987F =
      // D1:0060[$987E*2], $9882 = CD:6A2C[$9881*2], $9885 = CD:666E[$9884*2] (the enemy tech's own three tables).
      // $987C stays the dispatcher's FF. Unstaged, the effect load's C1/48EC would walk a stale animation set.
      int slot = h->actAttacker - 3;
      long id = s[0x9853 + slot * 2] | (s[0x9854 + slot * 2] << 8);
      long x = (id * 6) & 0xFFFF;
      long base = s[0xAE93] ? (long)ROM_ENEMY_ATK_ANIM_B : (long)ROM_ENEMY_ATK_ANIM_A;
      if (base + x + 6 > rl) return;
      s[0x987A] = CtRomByte(rom, 0x400000L, (long)(base + x + 1)); s[0x987B] = CtRomByte(rom, 0x400000L, (long)(base + x + 2)); s[0x987E] = CtRomByte(rom, 0x400000L, (long)(base + x + 3));
      s[0x9881] = CtRomByte(rom, 0x400000L, (long)(base + x + 4)); s[0x9884] = CtRomByte(rom, 0x400000L, (long)(base + x + 5));
      long a = (long)ROM_D1_ANIM_WORD_TBL + s[0x987E] * 2;     s[0x987F] = CtRomByte(rom, 0x400000L, (long)(a)); s[0x9880] = CtRomByte(rom, 0x400000L, (long)(a + 1));   // C1/450A-4515
      a = (long)ROM_ENEMY_TEC_WORD_TBL2 + s[0x9881] * 2;      s[0x9882] = CtRomByte(rom, 0x400000L, (long)(a)); s[0x9883] = CtRomByte(rom, 0x400000L, (long)(a + 1));   // C1/4518-4521
      a = (long)ROM_ENEMY_TEC_WORD_TBL3 + s[0x9884] * 2;      s[0x9885] = CtRomByte(rom, 0x400000L, (long)(a)); s[0x9886] = CtRomByte(rom, 0x400000L, (long)(a + 1));   // C1/4524-452D
      if (getenv("CT_BATTLE_ASCTRACE"))
        fprintf(stderr, "fxstage f%d enemy-phys atk=%d AE91=%02X %02X %02X 9884=%02X 9885=%02X%02X\n", h->frames, h->actAttacker,
                s[0xAE91], s[0xAE92], s[0xAE93], s[0x9884], s[0x9886], s[0x9885]);
      return;
    }
    cfg = (long)ROM_ENEMY_ACT_CFG + (long)s[0xAE93] * 7; t2 = ROM_ENEMY_TEC_WORD_TBL2; t3 = ROM_ENEMY_TEC_WORD_TBL3;
  } else if (h->actItemId > 0) {
    cfg = (long)ROM_ITEM_ANIM_CFG + (long)((h->actItemId - 0xBC) & 0xFF) * 7; t2 = ROM_ITEM_WORD_TBL2; t3 = ROM_CD_ANIM_WORD_TBL3;
  } else if (h->actTechId > 0) {
    cfg = (long)ROM_PC_TEC_ANIM_CFG + (long)h->actTechId * 7; t2 = ROM_CD_ANIM_WORD_TBL2; t3 = ROM_CD_ANIM_WORD_TBL3;
  } else {
    // A PC physical: the weapon's record (C1/432C-4401). X = $A4E7 * 15 (the weapon C1/4349 staged), and the five bytes
    // $987A/$987B/$987E/$9881/$9884 come from one of three variants: the crit's CD/401F (`$AE9B` bit 7), the close
    // CD/401A (`$9930 != 0`) or the far CD/4015. Then C1/4401-4424: $987F from D1:0000 (not the D1:0060 of the
    // tech/item path), $9882 from CD/686E, $9885 from CD/64B0. $987C stays C1/4319's FF (no third stage).
    long x = (long)s[0xA4E7] * 15;
    long base = h->actCrit ? 0x0D401FL : s[0x9930] ? 0x0D401AL : 0x0D4015L;
    if (base + x + 5 > rl) return;
    s[0x987A] = CtRomByte(rom, 0x400000L, (long)(base + x)); s[0x987B] = CtRomByte(rom, 0x400000L, (long)(base + x + 1)); s[0x987E] = CtRomByte(rom, 0x400000L, (long)(base + x + 2));
    s[0x9881] = CtRomByte(rom, 0x400000L, (long)(base + x + 3)); s[0x9884] = CtRomByte(rom, 0x400000L, (long)(base + x + 4));
    long a = 0x110000L + s[0x987E] * 2;  s[0x987F] = CtRomByte(rom, 0x400000L, (long)(a)); s[0x9880] = CtRomByte(rom, 0x400000L, (long)(a + 1));   // C1/4401-440C
    a = 0x0D686EL + s[0x9881] * 2;       s[0x9882] = CtRomByte(rom, 0x400000L, (long)(a)); s[0x9883] = CtRomByte(rom, 0x400000L, (long)(a + 1));   // C1/440F-4418
    a = 0x0D64B0L + s[0x9884] * 2;       s[0x9885] = CtRomByte(rom, 0x400000L, (long)(a)); s[0x9886] = CtRomByte(rom, 0x400000L, (long)(a + 1));   // C1/441B-4424
    return;
  }
  if (cfg + 7 > rl) return;
  s[0x987A] = CtRomByte(rom, 0x400000L, (long)(cfg + 1)); s[0x987B] = CtRomByte(rom, 0x400000L, (long)(cfg + 2)); s[0x987E] = CtRomByte(rom, 0x400000L, (long)(cfg + 3));
  s[0x9881] = CtRomByte(rom, 0x400000L, (long)(cfg + 4)); s[0x9884] = CtRomByte(rom, 0x400000L, (long)(cfg + 5)); s[0x987C] = CtRomByte(rom, 0x400000L, (long)(cfg + 6));
  long a = (long)ROM_D1_ANIM_WORD_TBL + s[0x987E] * 2;  s[0x987F] = CtRomByte(rom, 0x400000L, (long)(a)); s[0x9880] = CtRomByte(rom, 0x400000L, (long)(a + 1));
  a = (long)t2 + s[0x9881] * 2;                         s[0x9882] = CtRomByte(rom, 0x400000L, (long)(a)); s[0x9883] = CtRomByte(rom, 0x400000L, (long)(a + 1));
  a = (long)t3 + s[0x9884] * 2;                         s[0x9885] = CtRomByte(rom, 0x400000L, (long)(a)); s[0x9886] = CtRomByte(rom, 0x400000L, (long)(a + 1));
}
// CD/1368 with X = sheet: 32 OBJ tiles (32 bytes each) into $7E:2D00..$30FF from the words at CF:A000 + X*64. The
// palette-quadrant word CF:E000[X*2] picks, per tile pair, the plane mask CD:1300[q]. Each word w names a pool tile
// D0:0000 + ((w & 1FFF) << 3) (CD/1488: planes 0/1, then the masked planes 2/3); w bit 13 clear adds a third plane
// (CD/1525); bits 15-14 pick plain, H-flip (C0:FD00), V-flip of both halves, or both (CD:13E6).
// disasm/notes/battle_fx_sprites.md sec. 2.
static void battleFxObjSheetBuild(CtBattleHost* h, int X) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  #define OSW(a) ((long)((a) + 1) < rl ? (CtRomByte(rom, 0x400000L, (long)((a))) | (CtRomByte(rom, 0x400000L, (long)((a) + 1)) << 8)) : 0)
  X &= 0xFF;
  int e = OSW(ROM_OBJSHEET_PALQ + (long)X * 2);                    // CD/1381-138A
  s[0xCC9D] = s[0xCC9F] = (uint8_t)e; s[0xCC9E] = s[0xCCA0] = (uint8_t)(e >> 8);
  int y = 0;                                                       // CD/138D
  for (int t = 0; t < 32; t++) {                                   // CD/138F $5B = 0 .. CD/13C4 DEC $67
    int w = OSW(ROM_OBJSHEET_WORDS + (long)X * 64 + t * 2);        // CD/13AD LDA [$53]
    int pb = s[0xCC9D + ((t & 0x18) >> 3)];                        // CD/1394-139F
    int q = (pb >> (t & 6)) & 3;                                   // CD/13CA: LSR x (t & 6), AND #3
    int m = OSW(ROM_OBJSHEET_MASK + q * 2), mlo = m & 0xFF, mhi = m >> 8;   // CD/13A7 -> $5F
    long src = (long)ROM_OBJSHEET_POOL + (((w & 0x1FFF) << 3) & 0xFFFF);    // CD/1509-1513
    int d = 0x2D00 + y;
    for (int r = 0; r < 8; r++) {                                  // CD/1488
      int b0 = src + 2 * r + 1 < rl ? CtRomByte(rom, 0x400000L, (long)(src + 2 * r)) : 0, b1 = src + 2 * r + 1 < rl ? CtRomByte(rom, 0x400000L, (long)(src + 2 * r + 1)) : 0;
      s[d + 2 * r] = (uint8_t)b0; s[d + 2 * r + 1] = (uint8_t)b1;
      s[d + 16 + 2 * r] = (uint8_t)((b0 | b1) & mlo); s[d + 17 + 2 * r] = (uint8_t)((b1 | b0) & mhi);
    }
    if (!(w & 0x2000))                                             // CD/1519 BEQ -> CD/1525
      for (int r = 0; r < 8; r++) {                                // CD/152E-15CB
        int p = src + 16 + r < rl ? CtRomByte(rom, 0x400000L, (long)(src + 16 + r)) : 0;
        int a = ((s[d + 16 + 2 * r] | (s[d + 17 + 2 * r] << 8)) | p) & m;
        a = (((a >> 8) | (a << 8)) & 0xFFFF) | p;
        s[d + 16 + 2 * r] = (uint8_t)a; s[d + 17 + 2 * r] = (uint8_t)(a >> 8);
      }
    int kind = (w >> 13) & 6;                                      // CD/13AF-13B8 XBA / LSR x5 / AND #0006
    if (kind == 4 || kind == 6)                                    // CD/13F6: CD/13FE on each half
      for (int half = 0; half < 32; half += 16)
        for (int r = 0; r < 4; r++) {
          int lo = d + half + 2 * r, hi = d + half + 14 - 2 * r;
          uint8_t t0 = s[lo], t1 = s[lo + 1];
          s[lo] = s[hi]; s[lo + 1] = s[hi + 1]; s[hi] = t0; s[hi + 1] = t1;
        }
    if (kind == 2 || kind == 6)                                    // CD/1445 / CD/13EE -> CD/144A
      for (int k = 0; k < 32; k++) s[d + k] = CtRomByte(rom, 0x400000L, (long)(0x00FD00 + s[d + k]));
    y += 32;
  }
  #undef OSW
}
// C1/4833 `LDA $987A / JSL CD0015` (CD/1323: $CACE = A, $CACF = 0, $CAD0 = 4) and C1/483A `LDA $987B / JSL CD002A`
// (CD/1314: $CACF = 4, $CAD0 = 6): per sheet CD/1368, then the $400-byte packet $7E:2D00 -> VRAM CD:1308[$CACF*2]
// (CD/3ED2, one frame each), `INC $CACE / INC $CACF` until $CACF == $CAD0.
// One frame of it, t = 0..8 from the action's $A013 rise (each frame one CD/3E75 wait): CD/1323 at t 0, a sheet on
// each of t 1-4, CD/1314 on t 5, sheets 4 and 5 on t 6 and 7, the last INC pair and C1/4841's wait on t 8.
static void battleFxObjSheetPack(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  battleFxObjSheetBuild(h, s[0xCACE]);                             // CD/1331-133A
  int va = CtRomByte(rom, 0x400000L, (long)(ROM_OBJSHEET_VRAM + s[0xCACF] * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_OBJSHEET_VRAM + s[0xCACF] * 2 + 1)) << 8);
  long vb = (long)va * 2 - 0x1800;                                 // VRAM byte address, relative to fxObjChr
  if (vb >= 0 && vb + 0x400 <= (long)sizeof h->fxObjChr) {
    memcpy(h->fxObjChr + vb, s + 0x2D00, 0x400);                   // CD/3ED2
    if (g_ctBattleObjUploadHook) g_ctBattleObjUploadHook(s, -3, va);   // (the host's VRAM image: group -3 = a sheet at word va)
  }
}
static void battleFxObjSheetsFrame(CtBattleHost* h, int t) {
  uint8_t* s = h->mem;
  if (t < 0 || t > 8) return;
  if (t != 0 && t != 1 && t != 6) { s[0xCACE]++; s[0xCACF]++; }   // CD/1359-135C (then CD/135F `CMP $CAD0 / BNE`)
  if (t == 0) { s[0xCACE] = s[0x987A]; s[0xCACF] = 0; s[0xCAD0] = 4; }                 // CD/1323-132B
  else if (t == 5) { s[0xCACE] = s[0x987B]; s[0xCACF] = 4; s[0xCAD0] = 6; }            // C1/483A -> CD/1314-1321
  else if (t != 8) battleFxObjSheetPack(h);                        // t 1-4, 6, 7
}
static void battleFxObjSheets(CtBattleHost* h) {                   // the nine frames in one step (the run-off's path)
  for (int t = 0; t <= 8; t++) battleFxObjSheetsFrame(h, t);
}
// C1/486A: the effect's LZ packet D1:$987F -> $7E:2D00 (JSL C3/0002; C3/08A6 leaves the length in $0306), two zero bytes
// after it, `$A650 = $A652 = 0`, and eight JSR C1/4943 (one frame each), each building up to four frames of the table
// $4500 from the stream's row masks and cells; C1/48B3 then fills the sixteen one-cell records $5D00 + i*8
// (disasm/notes/battle_fx_sprites.md sec. 3). Each piece runs on its own frame of the staging
// (battleFxActionLoadFrame); battleFxFramesBuild runs them in one step for the run-off's path.
static void battleFxFramesLz(CtBattleHost* h) {                    // C1/486A-488A
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int src = s[0x987F] | (s[0x9880] << 8);
  size_t n = ct_lz_decompress_bounded(rom, (size_t)rl, s + 0x2D00, 0x10000 - 0x2D00 - 2, (size_t)ROM_BANK_D1 + (size_t)src);
  s[0x0306] = (uint8_t)n; s[0x0307] = (uint8_t)(n >> 8);            // C3/08A6-08AA
  s[0x2D00 + n] = 0; s[0x2D01 + n] = 0;                            // C1/4884-488A
}
static void battleFxFramesStart(CtBattleHost* h) {                 // C1/4893-4898 `TDC / TAX / STX $A650 / STX $A652`
  h->mem[0xA650] = h->mem[0xA651] = h->mem[0xA652] = h->mem[0xA653] = 0;
}
static void battleFxFramesCall(CtBattleHost* h) {                  // C1/4949-49FE: one call, up to four frames
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int a650 = s[0xA650] | (s[0xA651] << 8), a652 = s[0xA652] | (s[0xA653] << 8);
  for (int k = 0; k < 4; k++) {                                    // C1/494B .. C1/49F9 ($8C)
    int y = CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_BASE + a650 * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_BASE + a650 * 2 + 1)) << 8);
    s[0xA05B + a650] = 0;                                          // C1/495E
    int hdr = s[(0x2D00 + a652) & 0xFFFF];
    if (!hdr) break;                                               // C1/4967 BNE / JMP C1/49FE
    int rows = hdr & 0x0F;
    a652++;
    for (int r = 0; r < rows; r++) s[0xA2D3 + r] = s[(0x2D00 + a652++) & 0xFFFF];   // C1/497E-4988
    for (int r = 0; r < rows; r++)
      for (int c = 0; c < 8; c++) {
        int m = s[0xA2D3 + r];
        s[0xA2D3 + r] = (uint8_t)(m << 1);                         // C1/4997-499B
        if (!(m & 0x80)) continue;
        if (0x4503 + y < 0x10000) {
          s[0x4502 + y] = s[(0x2D00 + a652) & 0xFFFF];
          s[0x4503 + y] = (uint8_t)(s[(0x2D01 + a652) & 0xFFFF] | s[0xA5E3]);
          s[0x4501 + y] = CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_GRID + r));
          s[0x4500 + y] = CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_GRID + c));
        }
        a652 += 2; y += 4;                                         // C1/49C6-49D2
        s[0xA05B + a650]++;                                        // C1/49D7
      }
    a652 += 2; a650++;                                             // C1/49E8-49F0
  }
  s[0xA650] = (uint8_t)a650; s[0xA651] = (uint8_t)(a650 >> 8);
  s[0xA652] = (uint8_t)a652; s[0xA653] = (uint8_t)(a652 >> 8);
}
static void battleFxOneCells(CtBattleHost* h) {                    // C1/48B3-48E9
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  for (int i = 0; i < 16; i++) {
    int y = i * 8;                                                 // C1/0112: ASL x3
    s[0x5D00 + y] = 0; s[0x5D01 + y] = 0;
    s[0x5D02 + y] = CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_ONECELL + i * 6));
    s[0x5D03 + y] = (uint8_t)(CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_ONECELL + i * 6 + 1)) | s[0xA5E3]);
    s[0xA07B + i] = 1;
  }
}
static void battleFxFramesBuild(CtBattleHost* h) {
  battleFxFramesLz(h);
  battleFxFramesStart(h);
  for (int call = 0; call < 8; call++) battleFxFramesCall(h);      // C1/489B-48B0
  battleFxOneCells(h);
}

void battleFxActionLoad(CtBattleHost* h, int fx) {
  battleFxObjSheets(h);
  if (fx != 0xFF) battleFxProgramArm(h, fx);
  battleFxAnimTableLoad(h);                                        // C1/4861 JSR C1/48EC
  battleFxFramesBuild(h);
}
// ---- The screen shake (a `80 4n` / `80 5n` request, D1/F67A's handlers 4 and 5, and the NMI's CD/0B51) ----
// disasm/notes/battle_effect_orbit.md sec. 8.2. D1/F692 stops it (`STZ $CCB0 / STZ $CCB8 / STZ $CCC0`); D1/F6B4 stops
// it and re-arms both axes from $54..$57: per axis the re-roll period, the amplitude step period, the amplitude and its
// target, and on/off; $CCC0 (D1:F6AC | D1:F6B0) says which layers take them (bits 7..2 = BG1 X, BG1 Y, BG2 X, BG2 Y,
// BG3 X, BG3 Y). Every counter ($CCB2 $CCB4 $CCBA $CCBC) is zeroed.
#define ROM_SHAKE_PERIOD_TBL 0x11F69Cu   /* D1:F69C  01 02 03 04 08 10 20 40 */
#define ROM_SHAKE_STEP_TBL   0x11F6A4u   /* D1:F6A4  01 02 04 08 10 20 40 80 */
#define ROM_SHAKE_XMASK_TBL  0x11F6ACu   /* D1:F6AC  00 28 A0 A8 */
#define ROM_SHAKE_YMASK_TBL  0x11F6B0u   /* D1:F6B0  00 14 50 54 */
#define ROM_FX_RNG_TBL       0x00FE00u   /* C0:FE00, the effect side's random table (CD/0B16) */
static void battleShakeStop(uint8_t* s) { s[0xCCB0] = 0; s[0xCCB8] = 0; s[0xCCC0] = 0; }   // D1/F692-F69B
static void battleShakeArm(uint8_t* s, const uint8_t* rom) {
  int a54 = s[0x54], a55 = s[0x55], a56 = s[0x56], a57 = s[0x57];
  s[0xCCB3] = CtRomByte(rom, 0x400000L, (long)(ROM_SHAKE_PERIOD_TBL + ((a54 & 0x1C) >> 2))); s[0xCCB2] = 0;   // D1/F6B7-F6C5
  s[0xCCB5] = CtRomByte(rom, 0x400000L, (long)(ROM_SHAKE_STEP_TBL + ((a54 & 0xE0) >> 5)));   s[0xCCB4] = 0;   // D1/F6C8-F6D9
  s[0xCCB7] = (uint8_t)(a55 & 0x0F); s[0xCCB6] = (uint8_t)(a55 >> 4);           // D1/F6DC-F6EB
  s[0xCCBB] = CtRomByte(rom, 0x400000L, (long)(ROM_SHAKE_PERIOD_TBL + ((a56 & 0x1C) >> 2))); s[0xCCBA] = 0;   // D1/F6EE-F6FC
  s[0xCCBD] = CtRomByte(rom, 0x400000L, (long)(ROM_SHAKE_STEP_TBL + ((a56 & 0xE0) >> 5)));   s[0xCCBC] = 0;   // D1/F6FF-F710
  s[0xCCBF] = (uint8_t)(a57 & 0x0F); s[0xCCBE] = (uint8_t)(a57 >> 4);           // D1/F713-F722
  s[0xCCC0] = (uint8_t)(CtRomByte(rom, 0x400000L, (long)(ROM_SHAKE_YMASK_TBL + (a56 & 3))) | CtRomByte(rom, 0x400000L, (long)(ROM_SHAKE_XMASK_TBL + (a54 & 3))));   // D1/F725-F73B
  s[0xCCB0] = (uint8_t)(a54 & 3); s[0xCCB8] = (uint8_t)(a56 & 3);               // D1/F73E-F749
}
// One axis of CD/0B64-0BB2 (X: $CCB0..$CCB7) / CD/0BC7-0C17 (Y: $CCB8..$CCBF), `o` = the axis base:
//   INC o+2; o+2 >= o+3 -> o+2 = 0 and o+1 = C0:FE00[A + $7C + 1] (CD/0B16; the carry is the CMP's, set; A = o+2 before
//   its STZ for X, #40 for Y, CD/0BD5)
//   $4202 = o+1; INC o+4; o+4 >= o+5 -> o+4 = 0 and o+6 steps toward o+7 (a DEC that reaches 0 turns the axis off)
//   $4203 = o+6; the offset = the product's high byte ($4217)
static int battleShakeAxis(uint8_t* s, const uint8_t* rom, int o, int seed) {
  s[o + 2]++;
  if (s[o + 2] >= s[o + 3]) {
    int a = (seed < 0) ? s[o + 2] : seed;
    s[o + 2] = 0;
    s[o + 1] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_RNG_TBL + ((a + s[0x7C] + 1) & 0xFF)));
  }
  s[o + 4]++;
  if (s[o + 4] >= s[o + 5]) {
    s[o + 4] = 0;
    if (s[o + 6] > s[o + 7]) { if (--s[o + 6] == 0) s[o] = 0; }
    else if (s[o + 6] < s[o + 7]) s[o + 6]++;
  }
  return (s[o + 1] * s[o + 6]) >> 8;
}
// CD/0B51-0C47: the two axes, then $CCC0 hands each offset to its layers' pairs (16-bit STY / STX: the high byte is B, 0).
// An axis that is off zeroes its three layers' pairs itself (CD/0B56-0B5D, CD/0BB9-0BC0) and gives 0.
static void battleShakeFrame(CtBattleHost* h) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  uint8_t* s = h->mem;
  if (!rom) return;
  int x = 0, y = 0;
  if (!s[0xCCB0]) { for (int k = 0; k < 3; k++) { s[0xCCA4 + k * 4] = 0; s[0xCCA5 + k * 4] = 0; } }
  else x = battleShakeAxis(s, rom, 0xCCB0, -1);
  if (!s[0xCCB8]) { for (int k = 0; k < 3; k++) { s[0xCCA6 + k * 4] = 0; s[0xCCA7 + k * 4] = 0; } }
  else y = battleShakeAxis(s, rom, 0xCCB8, 0x40);
  int c0 = s[0xCCC0];
  for (int k = 0; k < 6; k++)                                      // CD/0C1F-0C45: ASL, one bit per pair
    if (c0 & (0x80 >> k)) { s[0xCCA4 + k * 2] = (uint8_t)((k & 1) ? y : x); s[0xCCA5 + k * 2] = 0; }
}
// ---- CD/06B4 (the NMI, CD/0929): the three BG layers' per-line scroll records the HDMA channels read ----
// Refilled every frame through `LDA $CA92 / ASL / TAX / JMP ($06BC,X)` (A 16-bit, X 8-bit); battle_effect_orbit.md
// sec. 8.3. Variant 0: the arena's scroll ($2C70..) plus the shake (BG1 also + $BB01/$BB03); 1: BG3 from program slot
// 0's anchor + offset ($CA5A + $CA5E / $CA5C + $CA60) plus the shake; then 32 records per layer ($BC89 BG1, $BD09 BG2,
// $BD89 BG3). 2: as 1, plus a per-record line wave $0A00,X on the H scroll of each layer whose $CC91/$CC93/$CC95 is set;
// 3: as 2, then BG3's records 32..63 too. $CA92 is the runner's (CD/161A, 0 or 1) or a program op's (CD/1880, 25BC, 262D).
// The arena's scroll words as the records were last filled from them. The layers' own drift (the field's C0/2C41, still
// running under the battle: D1/E7E3 `JSL CD/0C89`) steps `$7F:346B..` and stores them in `$2C74..$2C7A` AFTER this fill
// in the same NMI, so the records -- what HDMA shows -- hold the counters of the frame before: a drifting layer stands
// one step behind its live counter. MEASURED on the rule's cartridge, playthrough leg 92 (Flea's fight, loc 0AD's
// starfield on BG2): `$2C74` 0DE4 / 0DE6 / 0DE8 on rows f37196-98 (C0:2C88) and the record `$BD09` 0DE2 / 0DE4 / 0DE6
// on the same rows. The port's rows are the same; its picture took the layers' places from the live counters -- the
// starfield one step (2,1) ahead of the sprites, 4362 px on every picture of that fight at the fight's lag.
// CtBattleArenaFillWords hands the fill's words to the picture (field.c: the tilemap ring's scroll and the map's
// offsets) and to CtBattleArenaScrollDelta's base (the step is not a shake).
static uint8_t gArenaFillWords[12];
static const uint8_t* gArenaFillMem;
const uint8_t* CtBattleArenaFillWords(const uint8_t* mem) { return (mem && mem == gArenaFillMem) ? gArenaFillWords : NULL; }
void battleScrollFill(CtBattleHost* h) {
  uint8_t* s = h->mem;
  memcpy(gArenaFillWords, s + 0x2C70, sizeof gArenaFillWords); gArenaFillMem = s;
  #define W(a) ((unsigned)(s[a] | (s[(a) + 1] << 8)))
  int var = s[0xCA92] & 3;
  unsigned v45 = (W(0x2C70) + W(0xCCA4) + W(0xBB01)) & 0xFFFF, v47 = (W(0x2C72) + W(0xCCA6) + W(0xBB03)) & 0xFFFF;
  unsigned v49 = (W(0x2C74) + W(0xCCA8)) & 0xFFFF, v4B = (W(0x2C76) + W(0xCCAA)) & 0xFFFF;
  unsigned v4D, v4F;
  if (var == 0) { v4D = (W(0x2C78) + W(0xCCAC)) & 0xFFFF; v4F = (W(0x2C7A) + W(0xCCAE)) & 0xFFFF; }   // CD/06F4-0704
  else { v4D = (W(0xCA5A) + W(0xCA5E) + W(0xCCAC)) & 0xFFFF; v4F = (W(0xCA5C) + W(0xCA60) + W(0xCCAE)) & 0xFFFF; }   // CD/079C-07B4
  #define PUT(a, v) do { s[a] = (uint8_t)(v); s[(a) + 1] = (uint8_t)((v) >> 8); } while (0)
  // Note: every variant leaves the six words in the direct page ($45..$4F, 16-bit), and they outlive the NMI (D1/E7A9
  // saves and restores only $00-$2A): the program runner, later in the same service, meets $46 as the high byte of op
  // D7's 16-bit step.
  PUT(0x45, v45); PUT(0x47, v47); PUT(0x49, v49); PUT(0x4B, v4B); PUT(0x4D, v4D); PUT(0x4F, v4F);
  if (var < 2) {
    for (int X = 0; X < 0x80; X += 4) {                             // CD/0706-0764
      PUT(0xBC89 + X, v45); PUT(0xBC8B + X, v47); PUT(0xBD09 + X, v49); PUT(0xBD0B + X, v4B); PUT(0xBD89 + X, v4D); PUT(0xBD8B + X, v4F);
    }
  } else {
    unsigned f1 = W(0xCC91), f2 = W(0xCC93), f3 = W(0xCC95);       // CD/082C-0839 -> $1A $1C $1E
    for (int X = 0; X < 0x80; X += 4) {                             // CD/083B-0885
      unsigned wv = W(0x0A00 + X);
      PUT(0xBC89 + X, f1 ? (wv + v45) & 0xFFFF : v45); PUT(0xBD09 + X, f2 ? (wv + v49) & 0xFFFF : v49);
      PUT(0xBD89 + X, f3 ? (wv + v4D) & 0xFFFF : v4D);
      PUT(0xBC8B + X, v47); PUT(0xBD0B + X, v4B); PUT(0xBD8B + X, v4F);
    }
    if (var == 3)
      for (int X = 0x80; X < 0x100; X += 4) {                       // CD/07C0-07DA
        unsigned wv = W(0x0A00 + X);
        PUT(0xBD89 + X, f3 ? (wv + v4D) & 0xFFFF : v4D); PUT(0xBD8B + X, v4F);
      }
  }
  #undef PUT
  #undef W
}
// CT_BATTLE_SHAKETRACE=1: the shake machine and the scroll records as the frame leaves them (to compare with the
// oracle's --monitor 7ECCA4:12,7ECCB0:17,7EBC89:4,7EBD09:4,7EBD89:4,7ECA5A:8,7ECA92:1,7E007C:1).
// CT_BATTLE_FXOBJTRACE: one `fxobj f<N> A1A8=.. ... A3DF=<k:v,...>` line per battle tick while any effect object is
// armed or shown, the port's side of tools/fxobj_cmp.py.
void battleFxObjTrace(CtBattleHost* h) {
  static int on = -1; if (on < 0) { const char* e = getenv("CT_BATTLE_FXOBJTRACE"); on = (e && *e) ? 1 : 0; }
  if (!on) return;
  const uint8_t* s = h->mem; int any = 0;
  for (int o = 0; o < 8; o++) if (s[0xA1A8 + o] || s[0xA1D8 + o] || s[0xA1B0 + o]) any = 1;
  if (!any) return;
  char b[1400]; int n = 0;
  #define FXH(name, a, len) do { n += sprintf(b + n, " " name "="); for (int i = 0; i < (len); i++) n += sprintf(b + n, "%02X", s[(a) + i]); } while (0)
  FXH("A1A8", 0xA1A8, 8); FXH("A1B0", 0xA1B0, 8); FXH("A1B8", 0xA1B8, 8); FXH("A2C0", 0xA2C0, 8); FXH("A1D8", 0xA1D8, 8);
  FXH("AB5F", 0xAB5F, 8); FXH("A230", 0xA230, 8); FXH("A260", 0xA260, 16); FXH("A270", 0xA270, 16);
  FXH("A240", 0xA240, 16); FXH("A250", 0xA250, 16);
  #undef FXH
  n += sprintf(b + n, " A3DF=");
  for (int k = 0; k < 0x58 && n < 1300; k++) if (s[0xA3DF + k]) n += sprintf(b + n, "%02X:%02X,", k, s[0xA3DF + k]);
  fprintf(stderr, "fxobj f%d%s\n", h->frames, b);
}
void battleShakeTrace(CtBattleHost* h) {
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_SHAKETRACE"); tr = (e && *e) ? 1 : 0; }
  if (!tr) return;
  const uint8_t* s = h->mem; char b[512]; int n = 0;
  n += sprintf(b + n, "shake f%d CCA4=", h->frames); for (int i = 0; i < 12; i++) n += sprintf(b + n, "%02X", s[0xCCA4 + i]);
  n += sprintf(b + n, " CCB0="); for (int i = 0; i < 17; i++) n += sprintf(b + n, "%02X", s[0xCCB0 + i]);
  n += sprintf(b + n, " BC89=%02X%02X%02X%02X BD09=%02X%02X%02X%02X BD89=%02X%02X%02X%02X", s[0xBC89], s[0xBC8A], s[0xBC8B], s[0xBC8C],
               s[0xBD09], s[0xBD0A], s[0xBD0B], s[0xBD0C], s[0xBD89], s[0xBD8A], s[0xBD8B], s[0xBD8C]);
  n += sprintf(b + n, " CA5A="); for (int i = 0; i < 8; i++) n += sprintf(b + n, "%02X", s[0xCA5A + i]);
  n += sprintf(b + n, " CA92=%02X 007C=%02X CA32=%02X CA35=%02X%02X", s[0xCA92], s[0x7C], s[0xCA32], s[0xCA35], s[0xCA36]);
  n += sprintf(b + n, " 0580="); for (int i = 0; i < 0x30; i++) n += sprintf(b + n, "%02X", s[0x0580 + i]);
  n += sprintf(b + n, " CD3C=%02X", s[0xCD3C]);
  n += sprintf(b + n, " CA42=%02X CA45=%02X%02X CA6A=", s[0xCA42], s[0xCA45], s[0xCA46]);
  for (int i = 0; i < 8; i++) n += sprintf(b + n, "%02X", s[0xCA6A + i]);
  n += sprintf(b + n, " BB05="); for (int i = 0; i < 16; i++) n += sprintf(b + n, "%02X", s[0xBB05 + i]);
  n += sprintf(b + n, " BD8B=%02X%02X", s[0xBD8B], s[0xBD8C]);
  fprintf(stderr, "%s\n", b);
}
// ---- The palette-fade request: script op `80 nn ..` (C1/621B) ----
// It copies nn (the first operand's low nibble) operand bytes to $53.. and calls CD/001B -> CD/003E -> D1/F67A, which
// dispatches on $53's high nibble through D1:F686 (0-3 F74D, 4 F6B4 the shake arm, 5 F692 the shake stop). D1/F74D
// stages two objslot records in $CCC1 / $CCCD from CE:F0E6[$53&F0] / CE:F0EE, shapes them from $54 (mode 40, | 10 with
// bit 6; sub-mode, tick/period, step; bit 7 normalises acc/limit, bit 6 swaps them) and does `INC $CCE5`. The NMI's
// CD/0C48 copies the pair into records 8/9 ($0580) and FD/E39C fades them (battle_effect_orbit.md sec. 8.1).
void battleFxPalStage(CtBattleHost* h, const uint8_t* arg, int n) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  (void)arg;
  if (!rom || n < 1) return;                                       // n = 0 would copy 256 bytes (C1/622C's DEC/BNE): not reached
  int a53 = s[0x53], a54 = s[0x54];                                // the handlers read the request from $53.. -- a one-byte `80 51`
                                                                   // (the Zombor's shake stop) leaves $54.. as the last request did
  int hn = (a53 >> 4) & 0x0F;
  if (hn == 4 || hn == 5) {                                        // D1/F686[4] = D1/F6B4 (arm), [5] = D1/F692 (stop)
    battleShakeStop(s);
    if (hn == 4) battleShakeArm(s, rom);
    if (battleFleeProgTraceOn())
      fprintf(stderr, "fxshake f%d op80 %02X %02X %02X %02X %02X -> B0=%02X B3=%02X B5=%02X B6=%02X B7=%02X B8=%02X BB=%02X BD=%02X BE=%02X BF=%02X C0=%02X\n",
              h->frames, s[0x53], s[0x54], s[0x55], s[0x56], s[0x57], s[0xCCB0], s[0xCCB3], s[0xCCB5], s[0xCCB6], s[0xCCB7],
              s[0xCCB8], s[0xCCBB], s[0xCCBD], s[0xCCBE], s[0xCCBF], s[0xCCC0]);
    return;
  }
  if (hn > 5) {                                                    // D1/F686 holds six handlers; past them the words are code
    if (battleFleeProgTraceOn()) fprintf(stderr, "fxpal f%d op80 $53=%02X past D1/F686's six handlers\n", h->frames, a53);
    return;
  }
  int X = a53 & 0xF0;                                              // D1/F74D
  for (int y = 0; y < 8; y++) { s[0xCCC2 + y] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALREC_A + X + y)); s[0xCCCE + y] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALREC_B + X + y)); }
  s[0xCCC1] = s[0xCCCD] = (uint8_t)(((a54 & 0x40) ? 0x10 : 0x00) | 0x40);   // D1/F769-F776
  s[0xCCC7] = s[0xCCD3] = (uint8_t)(a54 & 0x07);                   // D1/F779-F780
  { int x = (a54 & 0x38) >> 1;                                     // D1/F783-F7A2
    s[0xCCC5] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALTICK_TBL + x)); s[0xCCC6] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALTICK_TBL + x + 1));
    s[0xCCD1] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALTICK_TBL + x + 2)); s[0xCCD2] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALTICK_TBL + x + 3)); }
  { int x = (a54 & 0x38) >> 2;                                     // D1/F7A5-F7B7
    s[0xCCC4] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALSTEP_TBL + x)); s[0xCCD0] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALSTEP_TBL + x + 1)); }
  static const uint16_t al[4] = { 0xCCC8, 0xCCC9, 0xCCD4, 0xCCD5 };
  if (a54 & 0x80) {                                                // D1/F7BA BPL
    if (a54 & 0x40) { for (int i = 0; i < 4; i++) if (s[al[i]] == 0) s[al[i]] = 0x80; }   // D1/F7EF-F814
    else { for (int i = 0; i < 4; i++) s[al[i]] = s[al[i]] ? 0x80 : 0x00; s[0xCCE5]++; goto staged; }   // D1/F7C4-F7EC
  }
  if (a54 & 0x40) {                                                // D1/F817-F836: swap acc and limit
    uint8_t t = s[0xCCC8]; s[0xCCC8] = s[0xCCC9]; s[0xCCC9] = t;
    t = s[0xCCD4]; s[0xCCD4] = s[0xCCD5]; s[0xCCD5] = t;
  }
  s[0xCCE5]++;                                                     // D1/F839
staged:
  if (battleFleeProgTraceOn())
    fprintf(stderr, "fxpal f%d op80 %02X %02X -> A %02X %02X %02X %02X %02X %02X %02X %02X %02X  B %02X %02X %02X %02X %02X %02X %02X %02X %02X\n",
            h->frames, a53, a54, s[0xCCC1], s[0xCCC2], s[0xCCC3], s[0xCCC4], s[0xCCC5], s[0xCCC6], s[0xCCC7], s[0xCCC8], s[0xCCC9],
            s[0xCCCD], s[0xCCCE], s[0xCCCF], s[0xCCD0], s[0xCCD1], s[0xCCD2], s[0xCCD3], s[0xCCD4], s[0xCCD5]);
}
// CD/0B51 (NMI, D092C): the shake's two axes and $CCC0 (battleShakeFrame), then CD/0C48: `LDA $CCE5 / BEQ rts / BPL`
// -> bit 0: MVN $CCC1 x18 -> $0580 (records 8/9), `$CCE5 &= FE`; bit 7: MVN $CCD9 x12 -> $0598 (records 10/11),
// `$CCE5 &= 7F`.
// Note: a record the main loop's CD/0009 arms (CD/0453's t 4, CD/0E61) is staged after the frame's NMI (C1/10A0 calls
// CD/0009 once C1/109D's wait has returned), so the NMI that publishes it is the next frame's. The port's tick runs
// that CD/0009 (battleFxTeardown) ahead of its NMI section, so the record it arms waits for the next tick's commit.
int g_fxTeardownPreNmi, g_fxPalArmedPreNmi;
int g_fxShadowStageDue;                                    // CD/048F's stage, owed after this tick's NMI head
int g_fxTdTailDue;                                         // CD/0497-04A1, owed after this tick's NMI (its tail)
void battleFxPalCommit(CtBattleHost* h) {
  uint8_t* s = h->mem;
  battleShakeFrame(h);                                             // CD/0B51-0C47 (the shake's two axes and $CCC0)
  int e = s[0xCCE5];
  if (!e) return;                                                  // CD/0C4B
  int held = g_fxPalArmedPreNmi ? (e & 0x80) : 0;                 // armed this frame by the main loop's CD/0453: this
  g_fxPalArmedPreNmi = 0;                                          //   NMI ran before it, so it sees $CCE5 without bit 7
  e &= ~held;
  if (!e) return;
  if (e & 0x80) { memmove(s + 0x0598, s + 0xCCD9, 0x0C); s[0xCCE5] = (uint8_t)(e & 0x7F); }   // CD/0C4F-0C65 (`LDA #000B`: 12 bytes)
  else          { memmove(s + 0x0580, s + 0xCCC1, 0x18); s[0xCCE5] = (uint8_t)((e & 0xFE) | held); }   // CD/0C69-0C7F
  if (battleFleeProgTraceOn()) fprintf(stderr, "fxpal f%d commit CCE5=%02X -> %02X\n", h->frames, e, s[0xCCE5]);
}
// CD/092F-0972 (the NMI, after CD/092C): the battle windows' side. On even $7C, with no layout open ($CA1E == 0): a side
// byte $EC that differs from the layout's $CA21 takes the next layout (CD/093A-094A); then the held remapped pad $00F8
// bit 0 (Y on the default config) toggles $CA21 and $EC between 0 and 1, once per press ($CA23 latches it until the
// button is let go or $CD27 bit 5 is set). D1/FE4C installs the changed $CA21 (battleHdmaPreset) into $CA22.
// The pad is the previous frame's latch: the battle NMI's own `JSL C2/8002` (C2/84D2) comes after, at CD/09C6, while the
// port's latch (field.c fieldPadNmi) runs before the tick -- so the tick keeps each frame's $00F8 for the next (padF8Prev).
void battleWindowSideFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if ((s[0x007C] & 1) || s[0xCA1E]) return;                       // CD/092F-0938
  if (s[0x00EC] != s[0xCA21]) {                                    // CD/093A-094A
    s[0xCA21] = (uint8_t)((s[0xCA21] + 1) & 1); s[0x00EC] = s[0xCA21];
  }
  if ((s[0xCD27] & 0x20) || !(h->padF8Prev & 0x01)) { s[0xCA23] = 0; return; }   // CD/094C-0957 -> CD/0970
  if (s[0xCA23]) return;                                           // CD/0959-095C
  s[0xCA21] = (uint8_t)((s[0xCA21] + 1) & 1); s[0x00EC] = s[0xCA21];   // CD/095E-0967
  s[0xCA23] = 1;                                                   // CD/0969-096B
}
// CD/0B1E (after the runner, CD/09B8): while $99D2 is 01..7F, a live record 8..11 whose range runs past $99D3 is cut to it.
void battleFxPalClamp(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if ((s[0x99D2] & 0x80) || !s[0x99D2]) return;                    // CD/0B21-0B23
  for (int X = 0; X < 0x30; X += 0x0C) {
    if (!s[0x0580 + X] || (s[0x0581 + X] & 0x80)) continue;        // CD/0B27-0B2F
    int end = s[0x0581 + X] + s[0x0582 + X];
    if ((end & 0xFF) > s[0x99D3])                                  // CD/0B31-0B3A (8-bit ADC; CMP / BEQ / BCC)
      s[0x0582 + X] = (uint8_t)(s[0x99D3] - s[0x0581 + X]);        // CD/0B3C-0B43
  }
}
// CD/0E9D: carry clear (0) for the effects that load no graphics -- $CCA2 in {86, 7B..7F} -- set (1) for the rest.
int battleFxHasGraphics(int fx) { return !(fx == 0x86 || (fx >= 0x7B && fx <= 0x7F)); }
// CD/107D: the effect's BG3 tile blocks, 16 x $CA01 tiles each, built into $7E:D000 + 0x200 per block. Each block's
// layout (D1:A575[$C9FE]) is a stride byte ($CAAB), $CA01*2 presence-mask bytes and a tile stream; a present tile takes
// the stream byte t at $53 (then $53 += stride, or with stride bit 7 one byte per tile cycling every 32 tiles), and
// writes the word  lo = ((t & 38) << 2) + ((t & 7) << 1),  hi = (t & C0) | 38 | (CF:E200[$73 + lo>>4] & CE:F03E[lo>>1 & 7]
// ? 04 : 00)  at row*32 + CE:F046[col] of the block. $73 = X on entry (the sheet base of CD/0F75); only its low byte
// reaches CD/1169's 8-bit ADC.
static void battleFxBlocksBuild(CtBattleHost* h, int x73) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  s[0xCAAD] = 0;                                                   // CD/107F
  const int v70 = 0x00, v71 = 0x38, v6F = 0x00;                    // CD/1082-1088
  long dst = 0xD000;                                               // CD/108E [$57] = 7E:D000
  s[0xC9FC] &= 0x3F;                                               // CD/1097
  for (int blk = 0; blk < 256 && dst + 0x200 <= 0x10000; blk++) {
    int rows = s[0xCA01];                                          // CD/109F $6D
    int li = s[0xC9FE] | (s[0xC9FF] << 8);
    long pa = (long)ROM_FX_LAYOUT_PTR + ((li * 2) & 0xFFFF);
    if (pa + 1 >= rl) return;
    int lp = CtRomByte(rom, 0x400000L, (long)(pa)) | (CtRomByte(rom, 0x400000L, (long)(pa + 1)) << 8);                         // CD/10AB $53 (bank $55 = D1)
    s[0xCAAB] = CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + lp)); s[0xCAAC] = 0;              // CD/10B1 `AND #00FF / STA $CAAB`
    for (int y = 1; y < 0x21; y++) s[0xCAAD + y] = CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + ((lp + y) & 0xFFFF)));   // CD/10BC: $CAAE..$CACD
    lp = (lp + ((s[0xCA01] * 2) + 1)) & 0xFFFF;                    // CD/10C8-10D3
    int col = 0, row = 0, mi = 0, n5F = 1, m63 = 0;                // CD/10D5 16-bit STZ $65 (+$66), STZ $61; $5F = 1
    for (;;) {
      if (--n5F == 0) { n5F = 8; m63 = s[0xCAAE + mi++]; }         // CD/10E0-10EF
      int bit = m63 & 0x80; m63 = (m63 << 1) & 0xFF;               // CD/10F1 ASL $63
      if (bit) {
        int y = row * 32 + CtRomByte(rom, 0x400000L, (long)(ROM_FX_COL_TBL + ((col + v6F) & 0xFF)));   // CD/10F8-1111
        int t = CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + lp));                             // CD/1115 LDA [$53]
        if (s[0xCAAB] & 0x80) {                                    // CD/111E: one byte per tile, cycling
          s[0xCAAD]++; lp = (lp + 1) & 0xFFFF;
          if (!(s[0xCAAD] & 0x1F)) lp = (lp - 0x20) & 0xFFFF;
        } else lp = (lp + s[0xCAAB]) & 0xFFFF;                     // CD/113A $53 += stride
        int lo = (((t & 0x38) << 2) + ((t & 0x07) << 1)) & 0xFF;   // CD/1147-1157
        int half = lo >> 1;
        int m75 = CtRomByte(rom, 0x400000L, (long)(ROM_FX_BIT_TBL + (half & 7)));                // CD/115E
        int ai = ((half >> 3) + (x73 & 0xFF)) & 0xFF;              // CD/1165-116B (8-bit ADC $73)
        int v75 = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TILEATTR_TBL + ai)) & m75) ? 0x04 : 0x00;   // CD/116C-117A
        if (dst + y + 1 < 0x10000) { s[dst + y] = (uint8_t)lo; s[dst + y + 1] = (uint8_t)(((t & 0xC0) ^ v70) | v71 | v75); }
      }
      if (++col == 16) { col = 0; row++; if (--rows <= 0) break; } // CD/1189-119A
    }
    dst += 0x200;                                                  // CD/11A1
    li = (li + 1) & 0xFFFF; s[0xC9FE] = (uint8_t)li; s[0xC9FF] = (uint8_t)(li >> 8);   // CD/11A9 16-bit INC
    if (--s[0xC9FC] == 0) break;                                   // CD/11AF DEC $C9FC / BEQ
  }
}
// The effect load: JSL CD/0018 -> CD/0D28 `STZ $5D9B / JSR CD/0EBD / JSR CD/0D33` (fx, the BG regs, D1:6240's program
// and palette ids, D1:A233's layout row, four sheets CD/11E4 -> VRAM 5000..5600, CD/1052's fill, CD/107D's blocks, the
// palettes). The frames it spreads over are battleFxActionLoadFrame's (disasm/notes/battle_fx_program_census.md
// sec. 8.1).
// CD/1004-1051 (battleFxPalReload): three words of D1:6002[id*8] for $CA95 into $2032,Y and $2232,Y (the base page and
// the live one), the same for $CA96 at $203A / $223A; FF skips. The load falls into it (CD/1001 -> CD/1004); program
// ops D2 (CD/1AB2-1ABB, `$CA95 = $CA96 := $5D8A`) and B9 (CD/1F3C, `:= b`) JMP to it mid-program.
static void battleFxPalReload(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  for (int k = 0; k < 2; k++) {
    int id = s[0xCA95 + k]; if (id == 0xFF) continue;              // CD/1009 / CD/1030 BEQ
    int base = k ? 0x203A : 0x2032;
    for (int w = 0; w < 3; w++) {                                  // CD/1013-1024 / CD/103B-104C (Y = 0, 2, 4)
      long a = (long)ROM_FX_PAL_TBL + id * 8 + w * 2;
      s[base + w * 2] = s[base + 0x200 + w * 2] = CtRomByte(rom, 0x400000L, (long)(a));
      s[base + w * 2 + 1] = s[base + 0x200 + w * 2 + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));
    }
  }
}
// The load on its frames (the rule's machine: every CD/3E75 wait is one frame). f = frames from the load's start (the
// frame C1/4841's wait returns in), w = the palette wait (battleActLoadWait: 0, 15 or 31; the palette arm itself is
// battleFxLoadPalArm on f 0):
//   f 0      CD/0D28 `STZ $5D9B`, CD/0EBD-0EF5 (battleFxLoadBegin); with no graphics (CD/0E9D clear) the whole load
//   f w      CD/0F0C / CD/0F28 $BE89, CD/0F2D $BE8B := 0000, then CD/0F33's wait (battleFxLoadRegs)
//   f w+1    CD/0F36-0F3C $BE93 := $BE91 := 0000, then CD/0F3F's wait (battleFxLoadRegs2)
//   f w+2    CD/0F42-0FA4 (battleFxLoadHead), then sheet 0 and its packet's wait (battleFxLoadSheet)
//   f w+3..5 CD/0FDD-0FE3 (`INC $CD0C / INC $CACE`), sheets 1..3 and their packets
//   f w+6    the fourth INC pair, CD/1052's fill, the map's first $400 packet (battleFxLoadFill)
//   f w+7    the map's second packet (battleFxLoadMap2)
//   f w+8    CD/1000-1051: the blocks and the palette (battleFxLoadEnd), then CD/0D33's arm (battleFxArmSlots)
// Not ported: the frames the CPU work of CD/107D (f w+8) and CD/1052 (f w+6) can spill over
// (battle_fx_program_census.md sec. 8.2).
int battleFxLoadRemap(const uint8_t* s, int fx) {           // CD/0EBD-0EDA: effect 88 is one of three
  if (fx != 0x88) return fx;
  if (s[0xA018] == 7) return 0x88;                                 // CD/0EC2-0EC7
  if (s[0xA017] == 7) return 0x89;                                 // CD/0EC9-0ECE
  return 0x8A;                                                     // CD/0ED0
}
void battleFxLoadBegin(CtBattleHost* h, int fx) {           // f 0
  uint8_t* s = h->mem;
  s[0x5D9B] = 0;                                                   // CD/0D28
  fx = battleFxLoadRemap(s, fx);
  s[0xCCA2] = (uint8_t)fx; s[0xCD28] = 0; s[0xCD3C] = 0;           // CD/0EDE-0EE4
  s[0xCC91] = s[0xCC92] = s[0xCC93] = s[0xCC94] = s[0xCC95] = s[0xCC96] = 0;   // CD/0EE9-0EEF
  s[0xCD38] = s[0xCD39] = s[0xCD3A] = s[0xCD3B] = 0;               // CD/0EF2-0EF5
}
void battleFxLoadRegs(CtBattleHost* h) {                    // f w (graphics only)
  uint8_t* s = h->mem;
  if (s[0x2A21] & 1) s[0xBE89] &= 0xFD; else s[0xBE89] = 0x13;     // CD/0F0C-0F11 / CD/0F28-0F2A
  s[0xBE8B] = s[0xBE8C] = 0;                                       // CD/0F2D-0F30
}
void battleFxLoadRegs2(CtBattleHost* h) {                   // f w+1 (graphics only)
  uint8_t* s = h->mem;
  s[0xBE93] = s[0xBE94] = 0; s[0xBE91] = s[0xBE92] = 0;            // CD/0F36-0F3C
}
static int battleFxLoadSheetBase(const uint8_t* s) {               // CD/0F75-0F82: the X CD/0FA2 keeps on the stack
  return s[0xC9FD] | (((s[0xC9FC] >> 6) & 1) << 8);
}
void battleFxLoadHead(CtBattleHost* h, int fx) {            // f w+2 (graphics), f 0 (none)
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  fx = battleFxLoadRemap(s, fx);
  s[0xCCA2] = (uint8_t)fx;                                         // CD/0F43
  for (int k = 0; k < 4; k++) s[0xCA93 + k] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PROGRAM_TBL + fx * 4 + k));   // CD/0F4F-0F5C
  s[0xCD1F] = s[0xCD20] = s[0xCD21] = s[0xCD22] = 0xFF;            // CD/0F62-0F68
  for (int k = 0; k < 6; k++) s[0xC9FC + k] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + fx * 6 + k));    // CD/11B8
  s[0xCA33] = s[0xCA00]; s[0xCA34] = s[0xCA01];                    // CD/11DA
  s[0xCA1B] = s[0xCA00]; s[0xCA1C] = s[0xCA01];                    // CD/0F6F
  s[0xCD04] = 0x1F;                                                // CD/0F84
  if (!battleFxHasGraphics(fx)) return;                            // CD/0F8C BCS
  s[0xBC87] = 0x7C; s[0xBE99] = 0x49; s[0xBE8B] = 0x17; s[0xBE8C] = 0x17;   // CD/0F8F-0F9C
  s[0xCACE] = 0;                                                   // CD/0F9F
}
void battleFxLoadSheet(CtBattleHost* h, int i) {            // f w+2+i, i = 0..3
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || i < 0 || i > 3) return;
  if (i) { s[0xCD0C]++; s[0xCACE]++; }                             // CD/0FDD / CD/0FE3 (the sheet before's)
  battleFxSheetBuild(h, battleFxLoadSheetBase(s) + 2 * i);         // CD/0FA6 JSR CD/11E4 (X = $53 + 2i, CD/0FE0-0FE2)
  if (i == 3) for (int x = 0; x < 0x20; x++) { s[0x2FE0 + x] = 0; s[0x30E0 + x] = 0; }   // CD/0FB3-0FC3
  int va = CtRomByte(rom, 0x400000L, (long)(ROM_FX_SHEET_VRAM + i * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_FX_SHEET_VRAM + i * 2 + 1)) << 8);   // CD/0FC8
  long vb = (long)va * 2 - 0xA000;                                 // VRAM byte address, relative to fxBg3Chr
  if (vb >= 0 && vb + 0x400 <= (long)sizeof h->fxBg3Chr) memcpy(h->fxBg3Chr + vb, s + 0x2D00, 0x400);   // CD/0FDA
}
void battleFxLoadFill(CtBattleHost* h) {                    // f w+6
  uint8_t* s = h->mem;
  s[0xCD0C]++; s[0xCACE]++;                                        // CD/0FDD / CD/0FE3 (sheet 3's), CD/0FE9 = 4
  for (long x = 0xD000; x < 0x10000; x += 2) { s[x] = 0xEE; s[x + 1] = 0x00; }   // CD/1052-107C
  memcpy(h->fxBg3Map, s + 0xD000, 0x400);                          // CD/0FF0-0FFD: the first packet, $7E:D000 -> VRAM $7C00
}
void battleFxLoadMap2(CtBattleHost* h) {                    // f w+7: the second, $7E:D400 -> VRAM $7E00
  memcpy(h->fxBg3Map + 0x400, h->mem + 0xD400, 0x400);
}
void battleFxLoadEnd(CtBattleHost* h) {                     // f w+8 (graphics only)
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int fx = s[0xCCA2];
  battleFxBlocksBuild(h, battleFxLoadSheetBase(s));                // CD/1000 PLX, CD/1001 JSR CD/107D
  battleFxPalReload(h);                                            // CD/1004-1051
  if (battleFleeProgTraceOn())
    fprintf(stderr, "fxload f%d fx=%02X layout=%02X%02X%02X%02X%02X%02X pal=%02X/%02X map0=%02X%02X\n", h->frames, fx,
            CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + fx * 6)), CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + fx * 6 + 1)), CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + fx * 6 + 2)),
            CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + fx * 6 + 3)), CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + fx * 6 + 4)), CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + fx * 6 + 5)),
            s[0xCA95], s[0xCA96], s[0xD000], s[0xD001]);
}
static void battleFxLoad(CtBattleHost* h, int fx) {                // every frame of it in one step (the run-off's path)
  battleFxLoadBegin(h, fx);
  if (!battleFxHasGraphics(battleFxLoadRemap(h->mem, fx))) { battleFxLoadHead(h, fx); return; }   // CD/0EF8 BCC
  battleFxLoadRegs(h); battleFxLoadRegs2(h); battleFxLoadHead(h, fx);
  for (int i = 0; i < 4; i++) battleFxLoadSheet(h, i);
  battleFxLoadFill(h); battleFxLoadMap2(h); battleFxLoadEnd(h);
}

void battleFxProgramArm(CtBattleHost* h, int fx) {
  if (fx == 0xFF) return;
  h->mem[0x987C] = (uint8_t)fx;                                    // the config's own store (C1/45E5 / C1/47E3 / C1/4523)
  battleFxLoad(h, fx);
  battleFxArmSlots(h, fx);
}
void battleFxArmSlots(CtBattleHost* h, int fx) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || fx == 0xFF) return;
  memset(s + 0xCA32, 0, 0x60);                                     // CD/0D33-0D46
  for (int slot = 0; slot < 2; slot++) {
    int id = s[0xCA93 + slot]; if (id == 0xFF) continue;           // CD/0D53
    int X = slot * 0x10;
    int ptr = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PROGRAM_PTR + id * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_FX_PROGRAM_PTR + id * 2 + 1)) << 8);   // D15DC
    s[0xCA37 + X] = 0xD1;                                          // D15EB
    s[0xCA38 + X] = CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + ptr)) & 0x0F;                 // D15EE-15F2: the per-frame divider
    s[0xCA39 + X]++;                                               // D15F5
    s[0xCA35 + X] = (uint8_t)(ptr + 1); s[0xCA36 + X] = (uint8_t)((ptr + 1) >> 8);   // D15FA-15FD
    s[0xCA32 + X]++;                                               // D1603
    if (battleFleeProgTraceOn())
      fprintf(stderr, "fleeprog f%d slot%d arm id=%02X ptr=D1/%04X div=%d fx=%02X\n", h->frames, slot, id, ptr + 1, s[0xCA38 + X], fx);
  }
}
// The action's staging, frame by frame: C1/4833-48EB on the rule's machine, one wait per frame, anchored where the
// port's pre-roll puts the arm (A = pr - CT_FX_LOAD_TO_FIRST_OP). The caster's sheets on rel 0-8 from the $A013 rise,
// the effect load from rel 9 (A = its f w+8), the animation table at A+1, the frame LZ at A+2, `$A650 = $A652 = 0` at
// A+3, C1/4943's eight calls at A+4..A+11 (C1/48B3 with the eighth), the script's first op at A+12
// (battle_fx_program_census.md sec. 8.1). A no-graphics effect (86, 7B..7F) is the one-step load on A = rel 9, the
// frame C1/4857 makes the JSL in (CD/0EFB BCC: no wait).
void battleFxActionLoadFrame(CtBattleHost* h, int rel) {
  int pr = battleActPreroll(h), A = pr - CT_FX_LOAD_TO_FIRST_OP, fx = battleActStage3(h);
  int gfx = fx != 0xFF && battleFxHasGraphics(battleFxLoadRemap(h->mem, fx));
  if (fx != 0xFF && !gfx) { if (rel == A) battleFxActionLoad(h, fx); return; }
  int w = gfx ? battleActLoadWait(h) : 0;
  int L = A - (gfx ? 8 + w : 0), S = L - 9;
  if (rel >= S && rel <= S + 8) battleFxObjSheetsFrame(h, rel - S);
  if (gfx) {
    int f = rel - L;
    if (f == 0) battleFxLoadBegin(h, fx);                           // C1/4857 JSL CD/0018 (A = $987C)
    if (f == w) battleFxLoadRegs(h);
    if (f == w + 1) battleFxLoadRegs2(h);
    if (f == w + 2) battleFxLoadHead(h, fx);
    if (f >= w + 2 && f <= w + 5) battleFxLoadSheet(h, f - w - 2);
    if (f == w + 6) battleFxLoadFill(h);
    if (f == w + 7) battleFxLoadMap2(h);
    if (f == w + 8) { battleFxLoadEnd(h); battleFxArmSlots(h, fx); }
  }
  if (rel == A + 1) battleFxAnimTableLoad(h);                       // C1/4861 JSR C1/48EC
  if (rel == A + 2) battleFxFramesLz(h);                            // C1/486A-488A
  if (rel == A + 3) battleFxFramesStart(h);                         // C1/4893-4898
  if (rel >= A + 4 && rel <= A + 11) battleFxFramesCall(h);         // C1/489B-48B0, one C1/4943 a frame
  if (rel == A + 11) battleFxOneCells(h);                           // C1/48B3-48E9
}
// ---- The window rasterizer (program op D9, CD/19B1) ----
// The effect draws its shapes with the two PPU windows: HDMA channel 7 writes $2126-$2129 on every line from a
// 4-byte-per-line buffer, and the program fills the buffer the display is not reading (`$7C & 1` picks the pair,
// CD/0AEE / CD/38B6) so the flip at the next NMI shows it whole. Buffer A = $7E:C161.. (shown while $7C is odd),
// buffer B = $7E:C4E1.. (while $7C is even); line record = [W1L W1R W2L W2R]; `D9 n k` writes window W1 for n even,
// W2 for n odd.
// CD/3C00 (CD/3BFD = the same after `CLC / ADC #40`): the signed product of CE:F48E[a] and w = $5D8E: the high byte
// of the 8x8 product of the magnitudes, negated when exactly one of a >= 80 and w < 0 holds.
static int battleFxTrig(const uint8_t* rom, int a, int w) {
  int t = CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + (a & 0xFF)));
  int wm = (w & 0x80) ? ((-w) & 0xFF) : (w & 0xFF);                // D3C0E-3C10 / D3C37-3C39 `EOR #FF / INC A`
  int p = (t * wm) >> 8;                                           // $4217
  int neg = ((a & 0x80) != 0) != ((w & 0x80) != 0);
  return (neg ? -p : p) & 0xFF;
}
// CE/E7CF: the direction of the segment ($23,$24) -> ($25,$26), in 256ths of a turn.
static int battleFxAngle(const uint8_t* rom, int x1, int y1, int x2, int y2) {
  int a = x1 & 7; x1 = (x1 - a) & 0xFF; x2 = (x2 - a) & 0xFF;      // EE7CF-EE7E1
  a = y1 & 7; y1 = (y1 - a) & 0xFF; y2 = (y2 - a) & 0xFF;          // EE7E3-EE7F5
  int d27 = (x1 - x2) & 0xFF, s28 = (x1 < x2) ? 0xFF : 0x00;       // EE7F7-EE802
  int d29 = (y1 - y2) & 0xFF, s2A = (y1 < y2) ? 0xFF : 0x00;       // EE804-EE80F
  int m48 = ((d27 ^ s28) - s28) & 0xFF, m4A = ((d29 ^ s2A) - s2A) & 0xFF;   // EE811-EE825 (|dx|, |dy|)
  if (m48 & 4) m48 += 8;                                           // EE829-EE834 (16-bit)
  if (m4A & 4) m4A += 8;                                           // EE836-EE841
  int idx = ((m4A & 0xFFF8) << 2) + (m48 >> 3);                    // EE843-EE854
  int t = CtRomByte(rom, 0x400000L, (long)(ROM_FX_ATAN_TBL + idx));                              // EE85B
  if (!(s28 & 0x80)) return ((s2A & 0x80) ? (0x80 - t) : (0x80 + t)) & 0xFF;   // EE863-EE876
  return ((s2A & 0x80) ? t : (0 - t)) & 0xFF;                      // EE879-EE882
}
// D1/F972: an edge's 8.8 x-step, (xend - xstart) << 8 / dy through the hardware divider ($4204/$4206; x/0 = FFFF),
// negated on the borrow path.
static int battleFxSlope(int xend, int xstart, int dy) {
  int d = (xend - xstart) & 0xFF;
  if (xend >= xstart) return dy ? ((d << 8) / dy) & 0xFFFF : 0xFFFF;                 // D1/F979-F98D
  d = (xstart - xend) & 0xFF;                                                          // D1/F98E `EOR #FF / INC A`
  return (-(dy ? ((d << 8) / dy) : 0xFFFF)) & 0xFFFF;                                  // D1/F9A1-F9AB
}
// D1/F9AF: fill quad n's window pair from the eight corner bytes at $CD0D+n.. ($CD0D x0 $CD0F y0 $CD11 x1 $CD13 y1
// $CD15 x2 $CD17 y2 $CD19 x3 $CD1B y3), through the WRAM port $2180 (the high byte of each 16-bit `STA $217F`; the low
// byte goes to APU port 3, and two `LDA $217F` reads step the port over the other window's pair).
static void battleFxRaster(CtBattleHost* h, int n) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  s[0xCC64] = (uint8_t)n;                                          // D1/F9B0
  int px[4], py[4];
  for (int k = 0; k < 4; k++) { px[k] = s[0xCD0D + n + k * 4]; py[k] = s[0xCD0F + n + k * 4]; }   // D1/F9B3-F9D9
  #define SWAP(i, j) do { int t_ = px[i]; px[i] = px[j]; px[j] = t_; t_ = py[i]; py[i] = py[j]; py[j] = t_; } while (0)
  for (int pass = 0; pass < 4; pass++)                             // D1/F8EB: four passes, `CMP / BCC` = swap on >=
    for (int k = 0; k < 3; k++) if (py[k] >= py[k + 1]) SWAP(k, k + 1);
  int mode;
  if (py[0] == py[1]) {                                            // D1/F9E7 flat top
    if (px[0] >= px[1]) SWAP(0, 1);
    if (px[2] >= px[3]) SWAP(2, 3);
    mode = 0;                                                      // -> D1/FA29
  } else if (px[2] < px[1]) mode = 1;                              // D1/FA0C BCC -> FA1D -> D1/FA68
  else { SWAP(1, 2); mode = 2; }                                   // D1/FA12 -> FA23 -> D1/FAE8
  #undef SWAP
  int s03 = battleFxSlope(px[2], px[0], (py[2] - py[0]) & 0xFF);   // D1/F91D: edge 0-2
  int s05 = battleFxSlope(px[3], px[2], (py[3] - py[2]) & 0xFF);   //           edge 2-3
  int s07 = battleFxSlope(px[1], px[0], (py[1] - py[0]) & 0xFF);   //           edge 0-1
  int s09 = battleFxSlope(px[3], px[1], (py[3] - py[1]) & 0xFF);   //           edge 1-3
  static const int16_t none = 0;
  (void)none;
  long port = (long)(CtRomByte(rom, 0x400000L, (long)(ROM_FX_WINPORT_TBL + (((s[0x7C] & 1) * 2 + (n & 1)) * 2)))
                   | (CtRomByte(rom, 0x400000L, (long)(ROM_FX_WINPORT_TBL + (((s[0x7C] & 1) * 2 + (n & 1)) * 2) + 1)) << 8)) + py[0] * 4;   // CD/38B6
  int cnt[3], sa[3], sb[3], X, Y;
  if (mode == 0) {
    cnt[0] = (py[2] - py[1]) & 0xFF; sa[0] = s03; sb[0] = s09; cnt[1] = cnt[2] = 0;   // D1/FA32-FA54
    X = px[0] << 8; Y = px[1] << 8;
  } else if (mode == 1) {
    cnt[0] = (py[1] - py[0]) & 0xFF; sa[0] = s03; sb[0] = s07;     // D1/FA6E-FA9A
    cnt[1] = (py[2] - py[1]) & 0xFF; sa[1] = s03; sb[1] = s09;     // D1/FAAA-FAB7
    cnt[2] = (py[3] - py[2]) & 0xFF; sa[2] = s05; sb[2] = s09;     // D1/FAC7-FAD4
    X = Y = px[0] << 8;
  } else {
    cnt[0] = (py[2] - py[0]) & 0xFF; sa[0] = s03; sb[0] = s07;     // D1/FAEE-FB1A
    cnt[1] = (py[1] - py[2]) & 0xFF; sa[1] = s05; sb[1] = s07;     // D1/FB2A-FB37
    cnt[2] = (py[3] - py[1]) & 0xFF; sa[2] = s05; sb[2] = s09;     // D1/FB47-FB54
    X = Y = px[0] << 8;
  }
  for (int sec = 0; sec < 3; sec++) {
    int c = 0;                                                     // the section's one CLC; the carry chains after it
    for (int l = 0; l < cnt[sec]; l++) {
      int v = X + sa[sec] + c; c = v >> 16; X = v & 0xFFFF;
      if (port >= 0 && port < 0x10000) s[port] = (uint8_t)(X >> 8);
      v = Y + sb[sec] + c; c = v >> 16; Y = v & 0xFFFF;
      if (port + 1 >= 0 && port + 1 < 0x10000) s[port + 1] = (uint8_t)(Y >> 8);
      port += 4;
    }
  }
  // The direct-page locals it leaves above the NMI's $00-$2A restore: CD/38B6 stores $45 := y0 * 4 and
  // $47 := ($7C & 1) * 2 (16-bit); the section counters then take them and count them down to 0. The flat top
  // (D1/FA38) uses $45 only, the other two modes (D1/FA74-FA84, FAF4-FB04) all three.
  s[0x45] = s[0x46] = 0;
  if (mode == 0) { s[0x47] = (uint8_t)((s[0x7C] & 1) * 2); s[0x48] = 0; }
  else s[0x47] = s[0x48] = s[0x49] = s[0x4A] = 0;
}
// CD/2466-2493, the shared arms: `LDA $5D8E / TAY` (the half-width w), `$45 = $CD08 - 40`, `$47 = $45 + 80`, and with
// SEP #10 the four signed products of CD/3BFD / CD/3C00: c[0] = $49 = 3BFD($45) (+40: the cosine), c[1] = $4B = 3C00($45),
// c[2] = $45 = 3BFD($47), c[3] = $47 = 3C00($47). Ops D9 and AC reach it through CD/2466, op DA has its own copy
// (CD/193D-196A, the same instructions).
static void battleFxQuadArms(const uint8_t* rom, const uint8_t* s, int c[4]) {
  int w = s[0x5D8E];
  int a45 = (s[0xCD08] - 0x40) & 0xFF, a47 = (a45 + 0x80) & 0xFF;  // CD/246A-2475
  c[0] = battleFxTrig(rom, a45 + 0x40, w); c[1] = battleFxTrig(rom, a45, w);   // CD/2479-2485
  c[2] = battleFxTrig(rom, a47 + 0x40, w); c[3] = battleFxTrig(rom, a47, w);   // CD/2487-2493
}
// CD/2466-24EC: the quad of the segment at $5DA0+Y (bound points Y/2 and Y/2+1) at half-width $5D8E across the angle
// already in $CD08: corners into quad n's slots $CD0D+n.. (CD/249F-24E4, 8-bit adds), rasterized as window n by
// D1/F9AF (CD/24E9). Op D9 (CD/19BF `JMP CD/2466`) takes its angle from the same segment, op AC from pair 1.
static void battleFxQuadTail(CtBattleHost* h, int n, int Y) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int c[4]; battleFxQuadArms(rom, s, c);
  int x1 = s[0x5DA0 + Y], y1 = s[0x5DA1 + Y], x2 = s[0x5DA2 + Y], y2 = s[0x5DA3 + Y];
  s[0xCD0D + n] = (uint8_t)(x1 + c[0]); s[0xCD0F + n] = (uint8_t)(y1 + c[1]);   // CD/249F-24E4
  s[0xCD11 + n] = (uint8_t)(x1 + c[2]); s[0xCD13 + n] = (uint8_t)(y1 + c[3]);
  s[0xCD15 + n] = (uint8_t)(x2 + c[0]); s[0xCD17 + n] = (uint8_t)(y2 + c[1]);
  s[0xCD19 + n] = (uint8_t)(x2 + c[2]); s[0xCD1B + n] = (uint8_t)(y2 + c[3]);
  battleFxRaster(h, n);                                            // CD/24E9 JSL D1/F9AF
}
// Program op D9 n k (CD/19B1): the segment $5DA0+4k -> $5DA2+4k, clamped to x 08..F8, y 08..D4 in place (CD/2433),
// its angle to $CD08 (CD/1B22), the four corners at half-width w = $5D8E across it (CD/2466), rasterized as window n.
static void battleFxLine(CtBattleHost* h, int n, int k) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int X = (k * 4) & 0xFF;
  for (int j = 0; j < 4; j++) {                                    // CD/2433: CD/1B42 (x) / CD/1B50 (y)
    int v = s[0x5DA0 + X + j], hi = (j & 1) ? 0xD4 : 0xF8;
    if (v < 0x08) v = 0x08; else if (v >= hi) v = hi;
    s[0x5DA0 + X + j] = (uint8_t)v;
  }
  int x1 = s[0x5DA0 + X], y1 = s[0x5DA1 + X], x2 = s[0x5DA2 + X], y2 = s[0x5DA3 + X];
  int th = battleFxAngle(rom, x1, y1, x2, y2);
  s[0xCD08] = (uint8_t)th;                                         // CD/1B3D
  battleFxQuadTail(h, n, X);                                       // CD/19BF JMP CD/2466
}
// ---- The battle effect layer: BG3 through the two windows, and colour math, per scanline ----
// (disasm/notes/battle_effect_orbit.md sec. 8.4, 9, 10.) Evaluated from the ROM's own HDMA tables (battleNmiHead and the
// program runner keep them) with the oracle's HDMA rules (snes/dma.c): line L renders with the transfers of lines
// 0..L-1, so fb row y takes transfers 0..y. Channels: 0 $C867 BGxSC, 3 $C8EE BG3 scroll, 4 $C91B TM TS TMW TSW,
// 5 $C948 CGWSEL CGADSUB COLDATA SETINI, 6 $C975 BGMODE MOSAIC, 7 = h->fxWinTbl W1L W1R W2L W2R; $2123-$212B are
// CD/08B8's latch (h->fxWinSel), the palette is this frame's CF/E3C0 page (h->fxCgram), BG3's character base is VRAM
// word $5000. The pixel rule mirrors ppu_handlePixel / ppu_getPixel / ppu_getPixelForBgLayer.
// `cov` is the arena composite's main-screen layer per pixel (scene.c: L1 1, L2 2, L3 4, 0 = backdrop). A line whose
// sub screen carries BG1/BG2/OBJ, or direct colour, is not modelled (the port has no separate sub-screen arena) and
// gBattleFxRowModelled[] says so, except when the sub screen is the main screen less BG3 (`subRest`, the Ice sword's
// crystal, sec. 10): such a pixel is marked 2 in gBattleFxFront with its colour and math (gBattleFxFrontMath), and
// CtBattleFxFrontApply finishes it once the sprites are drawn.
typedef struct { const uint8_t* mem; uint16_t tbl; int unit; uint16_t ind, base; uint8_t rep; int doT, term; } BtHdmaCh;
static int battleFxBg3PixelP(const CtBattleHost* h, int x, int line, int bg3sc, int hs, int vs, int big, int* pri);
static int battleFxBg3Pixel(const CtBattleHost* h, int x, int line, int bg3sc, int hs, int vs, int big) {
  return battleFxBg3PixelP(h, x, line, bg3sc, hs, vs, big, NULL);
}
// ...and the tile's priority bit (map word bit 13) into *pri when asked.
static int battleFxBg3PixelP(const CtBattleHost* h, int x, int line, int bg3sc, int hs, int vs, int big, int* pri) {
  int lx = (x + hs) & 0x3FF, ly = (line + vs) & 0x3FF;
  int tb = big ? 4 : 3, hb = big ? 0x200 : 0x100;
  int wider = bg3sc & 1, higher = (bg3sc >> 1) & 1;
  int adr = ((bg3sc & 0xFC) << 8) + ((((ly >> tb) & 0x1F) << 5) | ((lx >> tb) & 0x1F));
  if ((lx & hb) && wider) adr += 0x400;
  if ((ly & hb) && higher) adr += wider ? 0x800 : 0x400;
  adr &= 0x7FFF;
  if (adr < 0x7C00) return 0;                                      // outside the effect's VRAM window: not modelled
  int o = (adr - 0x7C00) * 2;
  int tile = h->fxBg3Map[o] | (h->fxBg3Map[o + 1] << 8);
  int row = (tile & 0x8000) ? 7 - (ly & 7) : (ly & 7);
  int col = (tile & 0x4000) ? (lx & 7) : 7 - (lx & 7);
  int tn = tile & 0x3FF;
  if (big) { if (((lx & 8) != 0) ^ ((tile & 0x4000) != 0)) tn += 1;
             if (((ly & 8) != 0) ^ ((tile & 0x8000) != 0)) tn += 0x10; }
  long ba = (0x5000 + (long)(tn & 0x3FF) * 8 + row) * 2 - 0xA000;  // 2bpp: tileNum * 4 * bitDepth words
  if (ba < 0 || ba + 1 >= (long)sizeof h->fxBg3Chr) return 0;
  int plane = h->fxBg3Chr[ba] | (h->fxBg3Chr[ba + 1] << 8);
  int px = ((plane >> col) & 1) | (((plane >> (8 + col)) & 1) << 1);
  if (pri) *pri = (tile & 0x2000) != 0;
  return px ? 4 * ((tile & 0x1C00) >> 10) + px : 0;
}
static int battleFxWinState(int en1, int inv1, int en2, int inv2, int logic, int x, int w1l, int w1r, int w2l, int w2r) {
  if (!en1 && !en2) return 0;                                      // ppu_getWindowState
  int t1 = x >= w1l && x <= w1r, t2 = x >= w2l && x <= w2r;
  if (en1 && !en2) return inv1 ? !t1 : t1;
  if (!en1 && en2) return inv2 ? !t2 : t2;
  if (inv1) t1 = !t1;
  if (inv2) t2 = !t2;
  switch (logic & 3) { case 0: return t1 || t2; case 1: return t1 && t2; case 2: return t1 != t2; default: return t1 == t2; }
}
uint8_t gBattleFxRowModelled[256];                                 // per row: 1 = this compositor's model covers it
uint8_t gBattleFxArenaRows[256];                                   // (a mod's: the band rows the view shows as arena, battle.h)
// The line cuts (see docs/DECISIONS.md, 2026-09-30): every raster wait of the NMI's service (CD/3B82: the line-64 wait
// CD/09AA and the background program's op C1, CD/1D93) ends at a line, and the service's writes after it land on that
// line. Cut k keeps WRAM as it stood at its wait's exit: the HDMA runs above cut 0 and those between cut k-1 and cut k
// read copy k, the runs from the last cut on read the live WRAM (the port's copies, battleLineCut, or the oracle's own
// for --sweepfxcompose). gBattleFxCutN = 0: no cut.
#define BT_LINE_CUTS 4
static uint8_t gBattleLineCutRam[BT_LINE_CUTS][0x10000];
const uint8_t* gBattleFxCutSnap[BT_LINE_CUTS];
int gBattleFxCutLine[BT_LINE_CUTS], gBattleFxCutN = 0;
// A preset is on the screen a frame after its install: D1/FE4C is the V-IRQ's, at the bottom of the picture
// (battleIrqFrame). Both of its arms -- a pending `$CA24` (the band animator's, a system box's) and the layout's other
// side, `LDA $CA21 / CMP $CA22 / BEQ` (the windows moved by the player's Y or by the target hand, C1/1A53): measured,
// `$CA22` of row r and the strip on the other side from picture r + 2, one picture after the mosaic of the same row.
// The picture of the install's own frame is drawn from the nine tables and the `$CA22` the install replaced:
// battlePresetKeepOld saves them, and CtBattlePictureTables swaps them into the page and into that frame's line-cut
// copies around the compose (the tick's entry swaps back whatever a compose left).
static uint8_t gPresetOld[0xC9ED - 0xC867], gPresetOldSide;
static uint8_t gPresetNew[1 + BT_LINE_CUTS][0xC9ED - 0xC867], gPresetNewSide[1 + BT_LINE_CUTS];
static const CtBattleHost* gPresetOldH; static int gPresetOldF = -1, gPresetSwapped, gPresetSwapN;
void battlePresetKeepOld(CtBattleHost* h) {
  memcpy(gPresetOld, h->mem + 0xC867, sizeof gPresetOld); gPresetOldSide = h->mem[0xCA22];
  gPresetOldH = h; gPresetOldF = h->frames;
}
void CtBattlePictureTables(CtBattleHost* h, int begin) {
  if (!h || !h->mem || gPresetOldH != h) return;
  if (begin) {
    if (gPresetSwapped || gPresetOldF != h->frames) return;
    gPresetSwapN = 1 + gBattleFxCutN;
    for (int k = 0; k < gPresetSwapN; k++) {                       // the page, then each line cut's copy of it
      uint8_t* m = k ? gBattleLineCutRam[k - 1] : h->mem;
      memcpy(gPresetNew[k], m + 0xC867, sizeof gPresetOld); gPresetNewSide[k] = m[0xCA22];
      memcpy(m + 0xC867, gPresetOld, sizeof gPresetOld); m[0xCA22] = gPresetOldSide;
    }
    gPresetSwapped = 1;
  } else {
    if (!gPresetSwapped) return;
    for (int k = 0; k < gPresetSwapN; k++) {
      uint8_t* m = k ? gBattleLineCutRam[k - 1] : h->mem;
      memcpy(m + 0xC867, gPresetNew[k], sizeof gPresetOld); m[0xCA22] = gPresetNewSide[k];
    }
    gPresetSwapped = 0;
  }
}
// The fixed colour carries over. COLDATA ($2132) is written only through channel 3's HDMA tables (no CPU store in the
// battle code), and an entry writes only the components its bits 5-7 name, so a frame's top lines keep the others from
// the previous frame's last run (HDMA runs on lines 0..224). The compose walks channel 3 to line 224 and leaves its
// components here for the next compose (--sweepfxcompose sets them from the oracle's PPU). R | G << 5 | B << 10.
int gBattleFxFixCarry = 0;
// The MOSAIC register row by row. $2106 has no CPU store in the battle code: HDMA channel 6 feeds it (CD/0A91-0A9B: `$4360
// = 41`, mode 1 indirect -> $2105 / $2106, table $7E:C975 -- battle_flee.md, "The MOSAIC"). The installed table is `50
// [BE99] / 50 [BE99] / 30 [C14F] / 04 [BE99] / 00`: the arena's lines take the shadow `$BE9A` on the runs of lines 0, 80
// and 208, the band's lines `$C150`. A run on line L sets the register for the lines after it, and the oracle's PPU
// anchors the blocks' rows on that line (snes/ppu.c:953 `mosaicStartLine = vPos`, :425 `ly -= (ly - mosaicStartLine) %
// mosaicSize`): the first row of blocks after a run is the BG line the run was made on -- one line short on the screen
// for the run of line 0, whose BG line is the one above the picture. The runs above a line cut read that cut's copy: the
// service's op 90 (CD/2EF7) writes `$BE9A` on line 64, so the run of line 0 reads the size the frame began with and the
// run of line 80 the new one (the forest flee, cartridge picture f1000: 9-line blocks down to row 79, 10-line blocks
// from row 80).
// size[r]: the block size on fb row r (PPU line r + 1), 1 = no mosaic; src[r]: the fb row its BG pixels are taken from
// (-1 = the line above the picture). Returns the number of rows with a mosaic.
int CtBattleMosaicRows(const uint8_t* mem, int H, uint8_t* size, int16_t* src) {
  int n = 0, val = 0, start = 0, term = 0, doT = 1;
  for (int r = 0; r < H; r++) { size[r] = 1; src[r] = (int16_t)r; }
  if (!mem) return 0;
  const uint8_t* mrd = gBattleFxCutN ? gBattleFxCutSnap[0] : mem; // dma_initHdma (line 0: before the cut)
  uint16_t tbl = 0xC975, ind = 0;
  uint8_t rep = mrd[tbl++];
  if (!rep) return 0;                                              // no table: nothing feeds the register
  ind = (uint16_t)(mrd[tbl] | (mrd[(uint16_t)(tbl + 1)] << 8)); tbl += 2;
  for (int line = 0; line < H; line++) {
    mrd = mem;                                                     // this run is line `line`'s (h 1104): the cuts
    for (int k = 0; k < gBattleFxCutN; k++) if (line < gBattleFxCutLine[k]) { mrd = gBattleFxCutSnap[k]; break; }
    if (!term) {
      if (doT) { val = mrd[(uint16_t)(ind + 1)]; ind += 2; start = line; }   // dma_doHdma: $2105, $2106
      rep--; doT = (rep & 0x80) != 0;
      if ((rep & 0x7F) == 0) {
        rep = mrd[tbl++];
        if (!rep) term = 1;                                        // the table's end: the register holds
        else { ind = (uint16_t)(mrd[tbl] | (mrd[(uint16_t)(tbl + 1)] << 8)); tbl += 2; }
        doT = 1;
      }
    }
    int sz = (val >> 4) + 1;                                       // row `line` of the fb = PPU line line + 1
    if (sz > 1 && (val & 0x0F)) { size[line] = (uint8_t)sz; src[line] = (int16_t)(line + 1 - (line + 1 - start) % sz - 1); n++; }
  }
  return n;
}
// gBattleFxFront[y * 256 + x] = 1 where the pixel this compositor wrote is BG3 in front of the sprites: mode 1 with $2105
// bit 3 (ppu.c's actMode 8: BG3's priority tiles ahead of OBJ priority 3). field.c puts those pixels back after drawing
// the combatants (the attract 07D's Frog Squash frog covers the enemies that way).
uint8_t gBattleFxFront[256 * 256];
// gBattleFxArenaOff[y * 256 + x] = 1 where the row's windows take BG1 and BG2 off the main screen (btFxRowPixels): the
// arena's priority tiles are not put back over the fighters there.
uint8_t gBattleFxArenaOff[256 * 256];
// For a pixel marked 2: BG3's colour (5 bits each, bits 0-14, after the colour window's clip), subtract (15), half (16) and
// the line's fixed colour (17-21 R, 22-26 G, 27-31 B) -- what ppu_handlePixel needs once the sub-screen pixel is known.
uint32_t gBattleFxFrontMath[256 * 256];
// What the compositor evaluated for each fb row, kept for the sprites' pass after it (CtBattleFxObjMath): the row's
// colour registers, window positions and BG3's scroll/map. `on` = the row is the compositor's; every compose rewrites
// all rows.
typedef struct {
  uint8_t on, cgwsel, cgadsub, ts, tsw, bg3sc, big3, fix[3], w[4];
  uint16_t hs3, vs3;
} BtFxRow;
static BtFxRow gBattleFxRow[256];
// `x0` > 0 / `wide`: the widescreen mod's arena (settings.h widescreen): `fb` is the wider picture with the view's
// column 0 at x0. A column outside the view takes its windows from the view's nearest column and samples BG3 at its own
// place; the frame's state (rows, front marks, the fixed colour's carry) stays the view's compose's, and BG3's front
// pixels are finished here, since no sprite stands in the sides.
static void btFxCompose(uint8_t* fb, int W, int H, const uint8_t* cov, const uint8_t* mem, const CtBattleHost* h, int x0, int wide);
void CtBattleFxLayerCompose(uint8_t* fb, int W, int H, const uint8_t* cov, const uint8_t* mem, const CtBattleHost* h) {
  btFxCompose(fb, W, H, cov, mem, h, 0, 0);
}
void CtBattleFxLayerComposeWide(uint8_t* fb, int W, int H, const uint8_t* cov, const uint8_t* mem, const CtBattleHost* h, int x0) {
  static uint8_t keepModelled[256]; static BtFxRow keepRow[256]; int keepCarry = gBattleFxFixCarry;
  memcpy(keepModelled, gBattleFxRowModelled, sizeof keepModelled); memcpy(keepRow, gBattleFxRow, sizeof keepRow);
  btFxCompose(fb, W, H, cov, mem, h, x0, 1);
  memcpy(gBattleFxRowModelled, keepModelled, sizeof keepModelled); memcpy(gBattleFxRow, keepRow, sizeof keepRow);
  gBattleFxFixCarry = keepCarry;
}
// A line whose colour math adds a sub screen of the sprites alone (TS = OBJ, CGWSEL bit 1) to BG3 and nothing else
// (CGADSUB bits 0-1, 3-5 clear), with no OBJ window on that sub screen. ppu_getPixel(sub) is then the sprite under the
// pixel, or the backdrop -- the fixed colour, unhalved (ppu_handlePixel). MEASURED on the rule's cartridge, playthrough
// leg 137 (the summit's fight), action `$9877` 84: lines 65-153 run TM 17 TS 10 CGWSEL 02 CGADSUB 04 BGMODE 49 with
// W34SEL 0F on op 8B's circle, and the cartridge shows BG3's purple disc over the party, each sprite added into it
// (f4585-f4715); the port left such lines out of the compose and drew no disc (up to 6353 px a picture).
// The sub screen is the main screen less BG3 (the Ice sword's crystal, battle_effect_orbit.md sec. 10): the same layers
// on both (`TS & 1B` = `TM & 1B`, BG3 on the main one only), BG3's math alone (CGADSUB bits 0-1, 3-5 clear) adding the sub
// screen -- and the two screens windowed alike. A layer's TMW / TSW bit masks it only where one of its windows is on
// (ppu_getWindowState: W12SEL's enables for BG1 / BG2, W34SEL's for BG4, WOBJSEL's for OBJ; none -> never inside), so the
// bits compared are those layers' alone. MEASURED on the rule's cartridge, playthrough leg 95 (Magus's fire, f17340-f17406):
// lines 0-160 run TM 17 TS 13 TMW 17 TSW 00 CGWSEL 02 CGADSUB 04 with W12SEL / W34SEL / WOBJSEL all 00, and BG3's bursts
// are added over the hall and the party; comparing the raw masks, the port left those lines out (up to 11171 px a
// picture, 34 pictures).
static int battleFxSubRest(int TM, int TS, int TMW, int TSW, int cgwsel, int cgadsub, const uint8_t* ws) {
  const int won = ((ws[0] & 0x0A) ? 0x01 : 0) | ((ws[0] & 0xA0) ? 0x02 : 0) | ((ws[1] & 0xA0) ? 0x08 : 0)
                | ((ws[2] & 0x0A) ? 0x10 : 0);                    // (THE LAYERS A WINDOW IS ON)
  return (cgwsel & 0x02) && (TS & 0x1B) && !(TS & 0x04) && (TS & 0x1B) == (TM & 0x1B) && !((TSW ^ TMW) & 0x1B & won)
         && !(cgadsub & 0x3B);
}
// The sub screen is the arena alone: BG1 / BG2 as the main screen has them and no sprite (`TS & 1F` = `TM & 03`), BG3's
// math alone adding it, the two screens windowed alike for those layers. A BG3 pixel on top of the main screen then takes
// the arena's pixel under it -- whatever sprite stands there, the sprites are not on the sub screen -- or the fixed
// colour, unhalved, over the backdrop. MEASURED on the rule's cartridge, the ending route's e17 f1199 (Lavos's Dark
// Plasma, effect 72): lines 57-184 run TM 17 TS 03 TMW 17 TSW 17 CGWSEL 02 CGADSUB 04, no window enabled, and the bolts
// on BG3 are added over the sea; the port left those lines out and drew no bolt (583 px a picture).
// The sub screen is the main screen less BG3 and with one more BG layer: BG1 or BG2 on the sub screen alone (`TS & 3 &
// ~TM`), the other layers and the sprites on both, BG3's math alone adding the sub screen, the screens windowed alike for
// the shared layers and no window on the extra one. A BG3 pixel then takes the sub screen's pixel under it: the sprite
// there, or the arena's -- the extra layer's where it beats what the main screen shows (mode 1: BG1.1 BG2.1 BG1.0 BG2.0,
// the sprites by their priority among them). The extra layer's pixels are the field's to hand in (CtBattleFxLayerAlone:
// per pixel of the 256-wide view R G B and bit 0 = it has a pixel, 1 = a priority tile's, 2 = the main screen has a
// BG pixel there, 3 = that one a priority tile's, 4 = the extra layer is BG1); without them the lines stay unmodelled.
// MEASURED on the rule's cartridge, the end's fight (the Lavos Core's speed-line attack, effect 75, the end's route
// f67200): lines 1-160 run TM 15 TS 13 TMW 17 TSW 17 CGADSUB 04 with no window enabled and BG3's scroll a record a line
// (`$2111` 137..982, `$2112` 41-47): BG3's streaks added over the vortex and the party; the port left the lines out
// and drew no streak (7382 px a picture).
static const uint8_t* gBattleFxAlone[2]; static const uint8_t* gBattleFxSubEObjPrio;   // BG1's, BG2's own picture
void CtBattleFxLayerAlone(int layer, const uint8_t* rgbf) { if (layer == 1 || layer == 2) gBattleFxAlone[layer - 1] = rgbf; }
void CtBattleFxObjPrio(const uint8_t* objPrio) { gBattleFxSubEObjPrio = objPrio; }
static int battleFxSubMore(int TM, int TS, int TMW, int TSW, int cgwsel, int cgadsub, const uint8_t* ws) {
  const int won = ((ws[0] & 0x0A) ? 0x01 : 0) | ((ws[0] & 0xA0) ? 0x02 : 0) | ((ws[1] & 0xA0) ? 0x08 : 0)
                | ((ws[2] & 0x0A) ? 0x10 : 0);
  const int ex = TS & 0x03 & ~TM;
  return (ex == 1 || ex == 2) && gBattleFxAlone[ex - 1] && (cgwsel & 0x02) && !(TS & 0x04) && (TS & 0x1B & ~ex) == (TM & 0x1B)
         && !((TSW ^ TMW) & 0x1B & ~ex & won) && !(TSW & ex & won) && !(cgadsub & 0x3B);
}
static int battleFxSubArena(int TM, int TS, int TMW, int TSW, int cgwsel, int cgadsub, const uint8_t* ws) {
  const int won = ((ws[0] & 0x0A) ? 0x01 : 0) | ((ws[0] & 0xA0) ? 0x02 : 0);
  return (cgwsel & 0x02) && (TS & 0x03) && (TS & 0x1F) == (TM & 0x03) && !((TSW ^ TMW) & 0x03 & won) && !(cgadsub & 0x3B);
}
static int battleFxSubObjOnly(int TS, int TSW, int cgwsel, int cgadsub, const uint8_t* ws) {
  return (cgwsel & 0x02) && (TS & 0x1F) == 0x10 && !(cgadsub & 0x3B) && !((TSW & 0x10) && (ws[2] & 0x0A));
}
// One row's pixels under the row's registers (btFxCompose; R = what its HDMA left for the line).
typedef struct { int TM, TS, TMW, TSW, cgwsel, cgadsub, fixR, fixG, fixB, hs3, vs3; uint8_t reg[0x40]; } BtFxRegs;
static void btFxRowPixels(uint8_t* fb, int W, const uint8_t* cov, const CtBattleHost* h, int x0, int wide, int line,
                          const BtFxRegs* R) {
    const uint8_t* ws = h->fxWinSel;
    const int TM = R->TM, TS = R->TS, TMW = R->TMW, TSW = R->TSW, cgwsel = R->cgwsel, cgadsub = R->cgadsub;
    const int fixR = R->fixR, fixG = R->fixG, fixB = R->fixB, hs3 = R->hs3, vs3 = R->vs3; const uint8_t* reg = R->reg;
    int bg3Main = (TM & 0x04) != 0, addSub = (cgwsel & 0x02) != 0;
    int subRest = battleFxSubRest(TM, TS, TMW, TSW, cgwsel, cgadsub, ws);
    int subObj = battleFxSubObjOnly(TS, TSW, cgwsel, cgadsub, ws);   // the sub screen is the sprites alone (below)
    int subArena = battleFxSubArena(TM, TS, TMW, TSW, cgwsel, cgadsub, ws);   // ...or the arena alone
    int subMore = battleFxSubMore(TM, TS, TMW, TSW, cgwsel, cgadsub, ws);     // ...or the main screen's and one more BG
    // ...the arena's layers the main screen carries (`TM & 3`), every one of them behind a window (its TMW bit and an
    // enable in W12SEL): where they are all inside, the pixel is the backdrop's. BG1 and BG2 both, or the one of them
    // the main screen has. MEASURED on the rule's cartridge, the end's fight (the Core's bits called back, the end's
    // route f85200): lines 43-150 run TM 15 TS 10 TMW 17 with W12SEL's two windows on BG1 alone -- BG2 is not on the
    // main screen -- and two discs open on the backdrop and BG3's stars; the port, asking for both layers' windows, kept
    // the vortex there (8234 px a picture).
    const int tmA = TM & 0x03;
    const int arenaWin = tmA && (!(tmA & 1) || ((TMW & 1) && (ws[0] & 0x0A))) && (!(tmA & 2) || ((TMW & 2) && (ws[0] & 0xA0)));
    const int oneWin = tmA == 3 && !arenaWin && (((TMW & 1) && (ws[0] & 0x0A)) || ((TMW & 2) && (ws[0] & 0xA0)))
                       && gBattleFxAlone[((TMW & 1) && (ws[0] & 0x0A)) ? 1 : 0];
    if (!(cgadsub & 0x3F) && !bg3Main && !arenaWin && !oneWin) return;   // no math, no BG3, no window on this line: the arena stands
    int sub3 = (TS & 0x04) != 0, win3M = (TMW & 0x04) != 0, win3S = (TSW & 0x04) != 0;
    int half = (cgadsub & 0x40) != 0, subtract = (cgadsub & 0x80) != 0;
    int clip = (cgwsel >> 6) & 3, prevent = (cgwsel >> 4) & 3;
    int big3 = (reg[0x05] & 0x40) != 0;
    int bg3Top = (reg[0x05] & 0x07) == 1 && (reg[0x05] & 0x08);    // ppu.c actMode 8: BG3's priority tiles ahead of everything
    int w1l = reg[0x26], w1r = reg[0x27], w2l = reg[0x28], w2r = reg[0x29];
    int e31 = (ws[1] >> 1) & 1, i31 = ws[1] & 1, e32 = (ws[1] >> 3) & 1, i32 = (ws[1] >> 2) & 1, l3 = (ws[3] >> 4) & 3;
    int e51 = (ws[2] >> 5) & 1, i51 = (ws[2] >> 4) & 1, e52 = (ws[2] >> 7) & 1, i52 = (ws[2] >> 6) & 1, l5 = (ws[4] >> 2) & 3;
    uint8_t* d = fb + (size_t)line * W * 3;
    const uint8_t* cv = cov + (size_t)line * W;
    for (int x = 0; x < W; x++, d += 3) {
      const int xs = x - x0, xw = xs < 0 ? 0 : xs > 255 ? 255 : xs;   // (the view's column; its nearest, for a window)
      int layer = (cv[x] & 1) ? 0 : (cv[x] & 2) ? 1 : (cv[x] & 4) ? 2 : 5;   // ppu_getPixel's returned layer
      int r = d[0] >> 3, g = d[1] >> 3, b = d[2] >> 3;
      const int ar = r, ag = g, ab = b;                            // (the arena's own pixel: the sides' sub screen below)
      int w3 = -1, px3 = -1, front = 0, low3 = 0, r3 = 0, g3 = 0, b3 = 0;
      // The arena's own layers through the windows (ppu_getPixel: a layer whose TMW bit is set is off the main screen
      // where its windows are on): W12SEL enables them for BG1 (bits 0-3) and BG2 (bits 4-7), WBGLOG combines the two.
      // With both taken away the pixel is the backdrop's (BG3, below, shows over it); one of them alone would uncover
      // the other's pixel, which the arena's composite does not keep -- left as it is. MEASURED on the rule's cartridge,
      // the ending route's e11 f4199 (Spekkio's practice fight): TM 17 TMW 17 with W12SEL's windows on BG1 and BG2 and a
      // disc growing on lines 57-169 -- black inside it but for BG3's streaks, where the port kept the room's floor
      // (8212 px a picture).
      // ...and one of the two alone: inside its window the pixel is the other layer's own (the field's to hand in,
      // CtBattleFxLayerAlone), or the backdrop's. MEASURED on the rule's cartridge, the end's fight (the Core's collapse,
      // the end's route f105000): TM 13 TS 02 TMW 17, CGADSUB 00, W12SEL's window 1 on BG1 alone, a disc that grows from
      // the middle -- BG2's green vortex inside it, BG1 around it; the port kept BG1 everywhere (18347 px a picture).
      if (layer < 2 && oneWin && !wide && xs >= 0 && xs < 256 && line < 256) {
        const int wl = ((TMW & 1) && (ws[0] & 0x0A)) ? 1 : 2;      // the layer its window takes away
        const int in = wl == 1 ? battleFxWinState((ws[0] >> 1) & 1, ws[0] & 1, (ws[0] >> 3) & 1, (ws[0] >> 2) & 1, ws[3] & 3, xw, w1l, w1r, w2l, w2r)
                               : battleFxWinState((ws[0] >> 5) & 1, (ws[0] >> 4) & 1, (ws[0] >> 7) & 1, (ws[0] >> 6) & 1, (ws[3] >> 2) & 3, xw, w1l, w1r, w2l, w2r);
        if (in) {
          const uint8_t* e = gBattleFxAlone[2 - wl] + ((size_t)line * 256 + xs) * 4;
          if (e[3] & 1) { r = e[0] >> 3; g = e[1] >> 3; b = e[2] >> 3; layer = 2 - wl; }
          else { int wv = h->fxCgram[0] | (h->fxCgram[1] << 8); r = wv & 0x1F; g = (wv >> 5) & 0x1F; b = (wv >> 10) & 0x1F; layer = 5; }
          if (W <= 256) gBattleFxArenaOff[line * 256 + x] = 1;     // (the layer's priority tiles are gone with it)
        }
      }
      if (layer < 2 && arenaWin) {
        int in1 = !(tmA & 1) || battleFxWinState((ws[0] >> 1) & 1, ws[0] & 1, (ws[0] >> 3) & 1, (ws[0] >> 2) & 1, ws[3] & 3, xw, w1l, w1r, w2l, w2r);
        int in2 = !(tmA & 2) || battleFxWinState((ws[0] >> 5) & 1, (ws[0] >> 4) & 1, (ws[0] >> 7) & 1, (ws[0] >> 6) & 1, (ws[3] >> 2) & 3, xw, w1l, w1r, w2l, w2r);
        if (in1 && in2) {
          int wv = h->fxCgram[0] | (h->fxCgram[1] << 8);
          r = wv & 0x1F; g = (wv >> 5) & 0x1F; b = (wv >> 10) & 0x1F; layer = 5;
          if (!wide && W <= 256 && line < 256) gBattleFxArenaOff[line * 256 + x] = 1;
        }
      }
      if ((layer == 5 || bg3Top) && bg3Main) {                     // the backdrop: BG3 shows through on the main screen --
        w3 = battleFxWinState(e31, i31, e32, i32, l3, xw, w1l, w1r, w2l, w2r);   // or, in actMode 8, its priority tiles
        if (!(win3M && w3)) {                                      //   in front of the arena's BG1/BG2
          int pri3 = 0;
          px3 = battleFxBg3PixelP(h, xs, line + 1, reg[0x09], hs3, vs3, big3, &pri3);
          if (px3 && (layer == 5 || pri3)) {
            int wv = h->fxCgram[px3 * 2] | (h->fxCgram[px3 * 2 + 1] << 8);
            r = wv & 0x1F; g = (wv >> 5) & 0x1F; b = (wv >> 10) & 0x1F; layer = 2;
            if (bg3Top && pri3 && W <= 256 && line < 256 && !wide) { gBattleFxFront[line * W + x] = 1; front = 1; }
            else if (!bg3Top && pri3 && W <= 256 && line < 256 && !wide) { low3 = 1; r3 = r; g3 = g; b3 = b; }
            else if (bg3Top && pri3 && wide) front = 1;
          }
        }
      }
      int cw = battleFxWinState(e51, i51, e52, i52, l5, xw, w1l, w1r, w2l, w2r);
      if (clip == 3 || (clip == 2 && cw) || (clip == 1 && !cw)) r = g = b = 0;
      int math = ((cgadsub >> layer) & 1) && !(prevent == 3 || (prevent == 2 && cw) || (prevent == 1 && !cw));
      if (math && layer == 2 && px3 > 0 && subArena) {             // the arena under BG3, sprite or not (the pixel in the
        int back = !(cv[x] & 3);                                   //  fb is the arena's: the sprites come after)
        int sr = back ? fixR : ar, sg = back ? fixG : ag, sb = back ? fixB : ab;
        if (subtract) { r -= sr; g -= sg; b -= sb; } else { r += sr; g += sg; b += sb; }
        if (half && !back) { r >>= 1; g >>= 1; b >>= 1; }
        if (r > 31) r = 31; if (g > 31) g = 31; if (b > 31) b = 31;
        if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
        d[0] = (uint8_t)((r << 3) | (r >> 2)); d[1] = (uint8_t)((g << 3) | (g >> 2)); d[2] = (uint8_t)((b << 3) | (b >> 2));
        continue;
      }
      if (math && layer == 2 && px3 > 0 && subMore && !front && !wide && xs >= 0 && xs < 256 && line < 256) {
        const uint8_t* e = gBattleFxAlone[(TS & 0x03 & ~TM) - 1] + ((size_t)line * 256 + xs) * 4;   // BG3 over the backdrop: the extra
        int back = !(e[3] & 1);                                    //  layer's pixel is the sub screen's there, or nothing
        int sr = back ? fixR : e[0] >> 3, sg = back ? fixG : e[1] >> 3, sb = back ? fixB : e[2] >> 3;
        if (subtract) { r -= sr; g -= sg; b -= sb; } else { r += sr; g += sg; b += sb; }
        if (half && !back) { r >>= 1; g >>= 1; b >>= 1; }
        if (r > 31) r = 31; if (g > 31) g = 31; if (b > 31) b = 31;
        if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
        d[0] = (uint8_t)((r << 3) | (r >> 2)); d[1] = (uint8_t)((g << 3) | (g >> 2)); d[2] = (uint8_t)((b << 3) | (b >> 2));
        continue;
      }
      if (math && front && subMore && !wide && W <= 256 && line < 256) {   // in front of the sprites: finished once they
        gBattleFxFront[line * W + x] = (uint8_t)(3 + (TS & 0x03 & ~TM));   //   are drawn (CtBattleFxFrontApply): 4 BG1, 5 BG2
        gBattleFxFrontMath[line * W + x] = (uint32_t)r | (uint32_t)g << 5 | (uint32_t)b << 10 | (uint32_t)subtract << 15
                                           | (uint32_t)half << 16 | (uint32_t)fixR << 17 | (uint32_t)fixG << 22
                                           | (uint32_t)fixB << 27;
        continue;
      }
      if (math && front && (subRest || subMore) && wide) {         // (the sides: no sprite here -- CtBattleFxFrontApply's
        int back = !(cv[x] & 3);                                   //  math against the arena's pixel, now)
        int sr = back ? fixR : ar, sg = back ? fixG : ag, sb = back ? fixB : ab;
        if (subtract) { r -= sr; g -= sg; b -= sb; } else { r += sr; g += sg; b += sb; }
        if (half && !back) { r >>= 1; g >>= 1; b >>= 1; }
        if (r > 31) r = 31; if (g > 31) g = 31; if (b > 31) b = 31;
        if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
        d[0] = (uint8_t)((r << 3) | (r >> 2)); d[1] = (uint8_t)((g << 3) | (g >> 2)); d[2] = (uint8_t)((b << 3) | (b >> 2));
        continue;
      }
      if (math && front && subRest && !wide) {                     // in front of the sprites, over the sprites: finished
        gBattleFxFront[line * W + x] = 2;                          //   by CtBattleFxFrontApply once they are drawn
        gBattleFxFrontMath[line * W + x] = (uint32_t)r | (uint32_t)g << 5 | (uint32_t)b << 10 | (uint32_t)subtract << 15
                                           | (uint32_t)half << 16 | (uint32_t)fixR << 17 | (uint32_t)fixG << 22
                                           | (uint32_t)fixB << 27;
        continue;                                                  // the fb keeps the arena's pixel for now
      }
      if (math && front && subObj) {                               // the sub screen is the sprites alone: the sprite under
        if (wide) {                                                //   this pixel, or the fixed colour (no halving) where
          if (subtract) { r -= fixR; g -= fixG; b -= fixB; } else { r += fixR; g += fixG; b += fixB; }   // there is none --
          if (r > 31) r = 31; if (g > 31) g = 31; if (b > 31) b = 31;   //   the sides have no sprite
          if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
          d[0] = (uint8_t)((r << 3) | (r >> 2)); d[1] = (uint8_t)((g << 3) | (g >> 2)); d[2] = (uint8_t)((b << 3) | (b >> 2));
          continue;
        }
        gBattleFxFront[line * W + x] = 3;                          // finished by CtBattleFxFrontApply once the sprites
        gBattleFxFrontMath[line * W + x] = (uint32_t)r | (uint32_t)g << 5 | (uint32_t)b << 10 | (uint32_t)subtract << 15
                                           | (uint32_t)half << 16 | (uint32_t)fixR << 17 | (uint32_t)fixG << 22
                                           | (uint32_t)fixB << 27;   //   are drawn (the fb keeps the arena's pixel)
        continue;
      }
      if (math) {
        int sr = fixR, sg = fixG, sb = fixB, subLayer = 5;
        if (addSub && sub3) {
          if (w3 < 0) w3 = battleFxWinState(e31, i31, e32, i32, l3, xw, w1l, w1r, w2l, w2r);
          if (!(win3S && w3)) {
            int p = battleFxBg3Pixel(h, xs, line + 1, reg[0x09], hs3, vs3, big3);
            if (p) { int wv = h->fxCgram[p * 2] | (h->fxCgram[p * 2 + 1] << 8);
                     sr = wv & 0x1F; sg = (wv >> 5) & 0x1F; sb = (wv >> 10) & 0x1F; subLayer = 2; }
          }
        }
        if (subtract) { r -= (addSub && subLayer != 5) ? sr : fixR; g -= (addSub && subLayer != 5) ? sg : fixG; b -= (addSub && subLayer != 5) ? sb : fixB; }
        else          { r += (addSub && subLayer != 5) ? sr : fixR; g += (addSub && subLayer != 5) ? sg : fixG; b += (addSub && subLayer != 5) ? sb : fixB; }
        if (half && (subLayer != 5 || !addSub)) { r >>= 1; g >>= 1; b >>= 1; }
        if (r > 31) r = 31; if (g > 31) g = 31; if (b > 31) b = 31;
        if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
      }
      // Mode 1 without BGMODE bit 3 puts BG3's priority tiles between the sprites of OBJ priority 1 and 0: a sprite of
      // priority 0 drawn later is BEHIND this pixel, and BG3's math takes it as the sub pixel when the sub screen is the
      // sprites (CtBattleFxFrontApply marks 6-8: no math, the fixed colour, the sprite). MEASURED on the rule's
      // cartridge, the end's fight (the Core's bits called back, the end's route f85200): the two enemies' cells carry
      // attribute 08 -- `$993C` 08 over `$99B5` 00, OBJ priority 0 -- under BG3's haze (TM 15 TS 10 CGADSUB 04, BGMODE
      // 09 without bit 3): every pixel of theirs is the fading row's colour plus the haze's (0,0,3); the port drew the
      // sprites over the haze (1822 px a picture).
      if (low3 && layer == 2 && (!math || !addSub || !(TS & 0x1B) || subObj)) {
        const int toObj = math && addSub && subObj;
        gBattleFxFront[line * W + x] = (uint8_t)(!math ? 6 : toObj ? 8 : 7);
        gBattleFxFrontMath[line * W + x] = (uint32_t)r3 | (uint32_t)g3 << 5 | (uint32_t)b3 << 10 | (uint32_t)subtract << 15
                                           | (uint32_t)(half && (toObj || !addSub)) << 16 | (uint32_t)fixR << 17
                                           | (uint32_t)fixG << 22 | (uint32_t)fixB << 27;
      }
      d[0] = (uint8_t)((r << 3) | (r >> 2)); d[1] = (uint8_t)((g << 3) | (g >> 2)); d[2] = (uint8_t)((b << 3) | (b >> 2));
    }
}
static void btFxCompose(uint8_t* fb, int W, int H, const uint8_t* cov, const uint8_t* mem, const CtBattleHost* h, int x0, int wide) {
  static BtFxRegs wideRegs[256]; static uint8_t wideOk[256], wideHud[256];
  static uint8_t widePre[256 * 1024 * 3];                       // (the wide rows before their math: a band's edge line's undone)
  int arenaRows = 0;                                               // (the view's band rows shown as arena: the same rule)
  if (!wide) for (int l = 0; l < 256 && l < H; l++) arenaRows |= gBattleFxArenaRows[l];
  if (wide || arenaRows) { memset(wideOk, 0, sizeof wideOk); memset(wideHud, 0, sizeof wideHud); }
  if (!wide && W > 0 && H > 0 && W <= 256 && H <= 256) memset(gBattleFxFront, 0, (size_t)W * H);
  if (!wide) memset(gBattleFxArenaOff, 0, sizeof gBattleFxArenaOff);
  if (!wide) memset(gBattleFxRow, 0, sizeof gBattleFxRow);
  if (!fb || !cov || !mem || !h || !h->mvInited || W <= 0 || H <= 0) return;
  static const uint16_t tbl[6] = { 0xC867, 0xC8EE, 0xC91B, 0xC948, 0xC975, 0 };
  static const int unit[6] = { 4, 4, 4, 4, 2, 4 };
  BtHdmaCh ch[6];
  const uint8_t* early = gBattleFxCutN ? gBattleFxCutSnap[0] : mem;  // the tables the runs below the first cut read
  for (int i = 0; i < 6; i++) {                                    // dma_initHdma (line 0: before the cut)
    BtHdmaCh* c = &ch[i];
    c->mem = mem; c->unit = unit[i]; c->tbl = i == 5 ? h->fxWinTbl : tbl[i];
    c->rep = early[c->tbl++]; c->term = c->rep == 0;
    c->ind = c->base = (uint16_t)(early[c->tbl] | (early[(uint16_t)(c->tbl + 1)] << 8)); c->tbl += 2;
    c->doT = 1;
  }
  uint8_t reg[0x40]; memset(reg, 0, sizeof reg);
  // The entry each channel's registers came from (its base, at the last transfer): the table steps to its NEXT entry in
  // the update of an entry's last line, a line before that entry's first transfer, so `ch[i].base` on the last row of a
  // band is already the next band's. MEASURED on the rule's cartridge, the attract's fight in Magus's castle (cartridge
  // f4828, the top HUD up, an effect's BG3 and a shake): channel 4 is `08->BE8D 30->C02B ..`, channel 5 `88->BB05
  // B0->C02F ..`; row 7, the last above the HUD, is rendered with the transfers of lines 0-7 -- the arena's TM and the
  // eighth colour record -- and shows the effect's layer like rows 0-6 (the green of BG3 + the ramp: (0,14,0) on row 6,
  // (0,16,0) on row 7 at x 38). The port took row 7 for the HUD's and left it out of the compose: 112-134 px of that row.
  uint16_t from[6]; for (int i = 0; i < 6; i++) from[i] = ch[i].base;
  int hs3 = 0, vs3 = 0, sp = 0, sp2 = 0;
  const uint8_t* ws = h->fxWinSel;                                 // $2123 $2124 $2125 $212A $212B
  int fixR = gBattleFxFixCarry & 0x1F, fixG = (gBattleFxFixCarry >> 5) & 0x1F, fixB = (gBattleFxFixCarry >> 10) & 0x1F;
  static int dbgF = -2; if (dbgF == -2) { const char* e = getenv("CT_BATTLE_FXLINES"); dbgF = e ? atoi(e) : -1; }
  for (int line = 0; line < H; line++) {
    const uint8_t* rd = mem;                                       // this run is line `line`'s (h 1104): the cuts
    for (int k = 0; k < gBattleFxCutN; k++) if (line < gBattleFxCutLine[k]) { rd = gBattleFxCutSnap[k]; break; }
    for (int i = 0; i < 6; i++) {                                  // dma_doHdma: transfers
      BtHdmaCh* c = &ch[i];
      if (c->term || !c->doT) continue;
      from[i] = c->base;
      for (int j = 0; j < c->unit; j++) {
        uint8_t v = rd[c->ind++];
        switch (i) {
          case 0: reg[0x07 + j] = v; break;
          case 1: if (j < 2) { hs3 = ((v << 8) | (sp & 0xF8) | (sp2 & 7)) & 0x3FF; sp = sp2 = v; }   // ppu.c $2111
                  else { vs3 = ((v << 8) | sp) & 0x3FF; sp = v; } break;                              //       $2112
          case 2: reg[0x2C + j] = v; break;
          case 3: reg[0x30 + j] = v;
                  if (j == 2) { if (v & 0x80) fixB = v & 0x1F; if (v & 0x40) fixG = v & 0x1F; if (v & 0x20) fixR = v & 0x1F; }
                  break;
          case 4: reg[0x05 + j] = v; break;
          case 5: reg[0x26 + j] = v; break;
        }
      }
    }
    for (int i = 0; i < 6; i++) {                                  // dma_doHdma: updates
      BtHdmaCh* c = &ch[i];
      if (c->term) continue;
      c->rep--; c->doT = (c->rep & 0x80) != 0;
      uint8_t nr = rd[c->tbl];
      if ((c->rep & 0x7F) == 0) {
        c->rep = nr; c->tbl++;
        if (c->rep == 0) c->term = 1;                              // the table's end: the registers (and the block they came
        else { c->ind = c->base = (uint16_t)(rd[c->tbl] | (rd[(uint16_t)(c->tbl + 1)] << 8)); c->tbl += 2; }   //   from) hold
        c->doT = 1;
      }
    }
    // row `line` of the fb = PPU line line+1, rendered with the transfers of lines 0..line
    int TM = reg[0x2C], TS = reg[0x2D], TMW = reg[0x2E], TSW = reg[0x2F];
    int cgwsel = reg[0x30], cgadsub = reg[0x31];
    if (dbgF == h->frames)                                         // CT_BATTLE_FXLINES=<frame>: the evaluated registers
      printf("fxline f%d line %3d TM=%02X TS=%02X TMW=%02X TSW=%02X CGWSEL=%02X CGADSUB=%02X fix=(%d,%d,%d) W1=%d..%d W2=%d..%d "
             "BG3SC=%02X bg3=(%d,%d) mode=%02X sel=%02X/%02X/%02X log=%02X/%02X\n", h->frames, line + 1, TM, TS, TMW, TSW,
             cgwsel, cgadsub, fixR, fixG, fixB, reg[0x26], reg[0x27], reg[0x28], reg[0x29], reg[0x09], hs3, vs3, reg[0x05],
             ws[0], ws[1], ws[2], ws[3], ws[4]);
    int bg3Main = (TM & 0x04) != 0, addSub = (cgwsel & 0x02) != 0;
    int subRest = battleFxSubRest(TM, TS, TMW, TSW, cgwsel, cgadsub, ws);   // the sub screen = the main screen less BG3
    // Whose line this is: the effect's own registers reach a line only through the shadow blocks the programs write:
    // channel 4's entry at $BE8D (D1/E7AF's TM TS TMW TSW) and channel 5's at $BE95 (CGWSEL CGADSUB COLDATA SETINI), or
    // for a per-line colour ramp the records a program's `80 00` / `80 10` writes at $BB05..$BC84 (four bytes a line,
    // cleared by CD/0CF7; the 07D Frog Squash tints the frog through them). The HUD band's lines point at its own
    // blocks ($C02B / $C02F) and are drawn by CtBattleHudRender.
    gBattleFxRowModelled[line] = from[2] == 0xBE8D && (from[3] == 0xBE95 || (from[3] >= 0xBB05 && from[3] < 0xBB05 + 0x180))
                                 && !(cgwsel & 0x01) && (!(addSub && (TS & 0x1B) && (cgadsub & 0x3F)) || subRest
                                                         || battleFxSubObjOnly(TS, TSW, cgwsel, cgadsub, ws)
                                                         || battleFxSubArena(TM, TS, TMW, TSW, cgwsel, cgadsub, ws)
                                                         || battleFxSubMore(TM, TS, TMW, TSW, cgwsel, cgadsub, ws));
    if ((wide || arenaRows) && line < 256) {                       // (the widescreen: each arena row's registers, for the
      BtFxRegs* R = &wideRegs[line]; wideOk[line] = gBattleFxRowModelled[line];   //  HUD's band rows below)
      wideHud[line] = from[2] == 0xC02B || from[2] == 0xC02F || from[3] == 0xC02B || from[3] == 0xC02F;
      R->TM = TM; R->TS = TS; R->TMW = TMW; R->TSW = TSW; R->cgwsel = cgwsel; R->cgadsub = cgadsub;
      R->fixR = fixR; R->fixG = fixG; R->fixB = fixB; R->hs3 = hs3; R->vs3 = vs3; memcpy(R->reg, reg, sizeof R->reg);
    }
    if (!gBattleFxRowModelled[line]) continue;
    if (line < 256 && !wide) {                                     // the row, for the sprites' pass
      BtFxRow* rw = &gBattleFxRow[line];
      rw->on = 1; rw->cgwsel = (uint8_t)cgwsel; rw->cgadsub = (uint8_t)cgadsub; rw->ts = (uint8_t)TS; rw->tsw = (uint8_t)TSW;
      rw->bg3sc = reg[0x09]; rw->big3 = (reg[0x05] & 0x40) != 0; rw->hs3 = (uint16_t)hs3; rw->vs3 = (uint16_t)vs3;
      rw->fix[0] = (uint8_t)fixR; rw->fix[1] = (uint8_t)fixG; rw->fix[2] = (uint8_t)fixB;
      rw->w[0] = reg[0x26]; rw->w[1] = reg[0x27]; rw->w[2] = reg[0x28]; rw->w[3] = reg[0x29];
    }
    {
      BtFxRegs R; R.TM = TM; R.TS = TS; R.TMW = TMW; R.TSW = TSW; R.cgwsel = cgwsel; R.cgadsub = cgadsub;
      R.fixR = fixR; R.fixG = fixG; R.fixB = fixB; R.hs3 = hs3; R.vs3 = vs3; memcpy(R.reg, reg, sizeof R.reg);
      if (wide && line < 256 && W <= 1024) memcpy(widePre + (size_t)line * W * 3, fb + (size_t)line * W * 3, (size_t)W * 3);
      btFxRowPixels(fb, W, cov, h, x0, wide, line, &R);
    }
  }
  // The widescreen's sides of the HUD band: the middle is the HUD's own (CtBattleHudRender), but the sides show the
  // arena, with the arena's effect as the nearest arena row has it (a tech's flash covers the whole screen). The
  // arena's setup is the TM, CGWSEL and CGADSUB most arena rows carry, so a band's edge line with its own setup (the
  // HUD's border) is not taken for the arena.
  int tmBulk = -1, sigBulk = -1;
  #define BT_FX_SIG(R) (((R).TM & 0xFF) | (((R).cgwsel & 0xFF) << 8) | (((R).cgadsub & 0xFF) << 16))
  if (wide || arenaRows) { static int sigs[256], cnts[256]; int ns = 0, bestN = 0;
    for (int l = 0; l < H && l < 256; l++) {
      if (!wideOk[l]) continue;
      int s = BT_FX_SIG(wideRegs[l]), k = 0;
      while (k < ns && sigs[k] != s) k++;
      if (k == ns) { sigs[ns] = s; cnts[ns++] = 0; }
      if (++cnts[k] > bestN) { bestN = cnts[k]; sigBulk = s; tmBulk = wideRegs[l].TM; }
    } }
  if (wide)
    for (int line = 0; line < H && line < 256; line++) {
      // (the band's rows, and its border lines: an arena row touching the band whose layer set is not the arena's -- the
      //  HUD's edge line under the top HUD, TM 05 without math)
      int band = !wideOk[line] && wideHud[line];
      if (!band && wideOk[line] && BT_FX_SIG(wideRegs[line]) != sigBulk)
        for (int e = -1; e <= 1; e += 2) { int n = line + e;
          if (n >= 0 && n < H && n < 256 && !wideOk[n] && wideHud[n]) band = 1; }
      if (!band) continue;
      int best = -1, dir = line < H / 2 ? 1 : -1;            // (towards the screen's middle first: the arena the band
      for (int d = 1; d < 256 && best < 0; d++) {             //  borders, not the margin rows past it)
        int a = line + dir * d, b = line - dir * d;
        if (a >= 0 && a < H && a < 256 && wideOk[a] && BT_FX_SIG(wideRegs[a]) == sigBulk) best = a;
        else if (b >= 0 && b < H && b < 256 && wideOk[b] && BT_FX_SIG(wideRegs[b]) == sigBulk && d > 64) best = b;
      }
      if (best < 0) continue;
      if (wideOk[line] && W <= 1024)                          // (an edge line the pass above drew with its own math -- the
        memcpy(fb + (size_t)line * W * 3, widePre + (size_t)line * W * 3, (size_t)W * 3);   //  shading under the opening HUD: undone)
      btFxRowPixels(fb, W, cov, h, x0, wide, line, &wideRegs[best]);
    }
  // The band rows the view shows as arena (a mod: a lowered HUD or message window leaves the top of its band to the
  // arena, host_text.c fillBoxArenaRows): the same rule as the widescreen's sides of the band, and the sprites there take
  // that row's math too.
  if (!wide && arenaRows)
    for (int line = 0; line < H && line < 256; line++) {
      if (!gBattleFxArenaRows[line] || wideOk[line]) continue;
      int best = -1, dir = line < H / 2 ? 1 : -1;
      for (int d = 1; d < 256 && best < 0; d++) {
        int a = line + dir * d, b = line - dir * d;
        if (a >= 0 && a < H && a < 256 && wideOk[a] && BT_FX_SIG(wideRegs[a]) == sigBulk) best = a;
        else if (b >= 0 && b < H && b < 256 && wideOk[b] && BT_FX_SIG(wideRegs[b]) == sigBulk && d > 64) best = b;
      }
      if (best < 0) continue;
      gBattleFxRow[line] = gBattleFxRow[best];
      btFxRowPixels(fb, W, cov, h, x0, wide, line, &wideRegs[best]);
    }
  for (int line = H; line <= 224; line++) {                        // the runs below the picture: channel 3, for the carry
    const uint8_t* rd = mem;
    for (int k = 0; k < gBattleFxCutN; k++) if (line < gBattleFxCutLine[k]) { rd = gBattleFxCutSnap[k]; break; }
    BtHdmaCh* c = &ch[3];
    if (c->term) break;
    if (c->doT)
      for (int j = 0; j < c->unit; j++) {
        uint8_t v = rd[c->ind++];
        if (j == 2) { if (v & 0x80) fixB = v & 0x1F; if (v & 0x40) fixG = v & 0x1F; if (v & 0x20) fixR = v & 0x1F; }
      }
    c->rep--; c->doT = (c->rep & 0x80) != 0;
    uint8_t nr = rd[c->tbl];
    if ((c->rep & 0x7F) == 0) {
      c->rep = nr; c->tbl++;
      if (c->rep == 0) c->term = 1;
      else { c->ind = c->base = (uint16_t)(rd[c->tbl] | (rd[(uint16_t)(c->tbl + 1)] << 8)); c->tbl += 2; }
      c->doT = 1;
    }
  }
  if (!wide) gBattleFxFixCarry = fixR | (fixG << 5) | (fixB << 10);
}
// BG3's front pixels, once the sprites are in `fb`. Marked 1: the compositor's pixel comes back (`atCompose`), in front
// of every OBJ and BG1/BG2 priority tile. Marked 2: ppu_handlePixel's math against the sub screen, now the pixel under
// it. A sub-screen pixel that is the backdrop (no BG1/BG2 there in `cov`, and nothing drawn over it since the
// compositor) is layer 5: the fixed colour is added instead, without halving.
void CtBattleFxFrontApply(uint8_t* fb, int W, int H, const uint8_t* atCompose, const uint8_t* cov, const uint8_t* objPal) {
  if (!fb || !atCompose || W <= 0 || H <= 0 || W > 256 || H > 256) return;
  for (int i = 0; i < W * H; i++) {
    uint8_t* d = fb + (size_t)i * 3;
    const uint8_t* c = atCompose + (size_t)i * 3;
    if (gBattleFxFront[i] == 1) { memcpy(d, c, 3); continue; }
    if (gBattleFxFront[i] >= 6 && gBattleFxFront[i] <= 8) {         // BG3's priority tile over a sprite of OBJ priority 0
      const int mk = gBattleFxFront[i];
      gBattleFxFront[i] = 0;                                       // (any other sprite is in front of it: its own pixel)
      if (!objPal || objPal[i] == 0xFF || !gBattleFxSubEObjPrio || (gBattleFxSubEObjPrio[i] & 3) != 0) continue;
      uint32_t m6 = gBattleFxFrontMath[i];
      int r = m6 & 0x1F, g = (m6 >> 5) & 0x1F, b = (m6 >> 10) & 0x1F;
      if (mk != 6) {
        const int sb6 = (m6 >> 15) & 1, hf6 = (m6 >> 16) & 1;
        int sr = mk == 8 ? d[0] >> 3 : (int)((m6 >> 17) & 0x1F), sg = mk == 8 ? d[1] >> 3 : (int)((m6 >> 22) & 0x1F),
            sbl = mk == 8 ? d[2] >> 3 : (int)((m6 >> 27) & 0x1F);
        if (sb6) { r -= sr; g -= sg; b -= sbl; } else { r += sr; g += sg; b += sbl; }
        if (hf6) { r >>= 1; g >>= 1; b >>= 1; }
        if (r > 31) r = 31; if (g > 31) g = 31; if (b > 31) b = 31;
        if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
      }
      d[0] = (uint8_t)((r << 3) | (r >> 2)); d[1] = (uint8_t)((g << 3) | (g >> 2)); d[2] = (uint8_t)((b << 3) | (b >> 2));
      gBattleFxFront[i] = 1;                                       // (BG3's pixel now: not the sprite's for its own math)
      continue;
    }
    if (gBattleFxFront[i] < 2 || gBattleFxFront[i] > 5) continue;
    uint32_t m = gBattleFxFrontMath[i];
    int r = m & 0x1F, g = (m >> 5) & 0x1F, b = (m >> 10) & 0x1F, sub = (m >> 15) & 1, half = (m >> 16) & 1;
    if (gBattleFxFront[i] >= 4) {                                  // the sub screen has one BG layer more (battleFxSubMore)
      const uint8_t* al = gBattleFxAlone[gBattleFxFront[i] - 4];
      const uint8_t* e = (al && W == 256) ? al + (size_t)i * 4 : NULL;
      const int ec = e && (e[3] & 1), ep = e ? (e[3] >> 1) & 1 : 0, mb = e ? (e[3] >> 2) & 1 : (cov && (cov[i] & 3)),
                mp = e ? (e[3] >> 3) & 1 : 0, e1 = e ? (e[3] >> 4) & 1 : 0;
      int useE, back = 0;
      if (objPal && objPal[i] != 0xFF) {                           // a sprite on the main screen: on the sub screen too,
        const int op = gBattleFxSubEObjPrio ? gBattleFxSubEObjPrio[i] & 3 : 3;   // unless the extra layer is in front of it
        useE = ec && (ep ? op <= 2 : op <= 1);
      } else {
        useE = ec && (!mb || ep > mp || (ep == mp && e1));
        if (!useE && !mb) back = 1;                                // neither: the sub screen's backdrop, the fixed colour
      }
      int sr = back ? (int)((m >> 17) & 0x1F) : useE ? e[0] >> 3 : d[0] >> 3,
          sg = back ? (int)((m >> 22) & 0x1F) : useE ? e[1] >> 3 : d[1] >> 3,
          sb = back ? (int)((m >> 27) & 0x1F) : useE ? e[2] >> 3 : d[2] >> 3;
      if (sub) { r -= sr; g -= sg; b -= sb; } else { r += sr; g += sg; b += sb; }
      if (half && !back) { r >>= 1; g >>= 1; b >>= 1; }
      if (r > 31) r = 31; if (g > 31) g = 31; if (b > 31) b = 31;
      if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
      d[0] = (uint8_t)((r << 3) | (r >> 2)); d[1] = (uint8_t)((g << 3) | (g >> 2)); d[2] = (uint8_t)((b << 3) | (b >> 2));
      continue;
    }
    int back = gBattleFxFront[i] == 3 ? !(objPal && objPal[i] != 0xFF)   // (3: the sub screen is the sprites alone)
             : cov && !(cov[i] & 3) && d[0] == c[0] && d[1] == c[1] && d[2] == c[2];
    int sr = back ? (int)((m >> 17) & 0x1F) : d[0] >> 3, sg = back ? (int)((m >> 22) & 0x1F) : d[1] >> 3,
        sb = back ? (int)((m >> 27) & 0x1F) : d[2] >> 3;
    if (sub) { r -= sr; g -= sg; b -= sb; } else { r += sr; g += sg; b += sb; }
    if (half && !back) { r >>= 1; g >>= 1; b >>= 1; }
    if (r > 31) r = 31; if (g > 31) g = 31; if (b > 31) b = 31;
    if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
    d[0] = (uint8_t)((r << 3) | (r >> 2)); d[1] = (uint8_t)((g << 3) | (g >> 2)); d[2] = (uint8_t)((b << 3) | (b >> 2));
  }
}
// ---- The sprites under the colour math (disasm/notes/battle_effect_orbit.md sec. 11) ----
// ppu_handlePixel runs on whatever the main screen shows, OBJ included, but the port draws the sprites after the
// compositor. The PPU's rule for an OBJ pixel: the clip (CGWSEL bits 6-7 against the colour window) blacks it like any
// main pixel; the math applies to an OBJ pixel of palette 4-7 (palettes 0-3 are layer 6, which has no CGADSUB bit) when
// CGADSUB bit 4 is set and CGWSEL bits 4-5 do not prevent it, adding (bit 7: subtracting) the sub-screen pixel when
// CGWSEL bit 1 is set and the sub screen is not the backdrop there, else the fixed colour (then no halving); bit 6
// halves. On a compositor row the sub screen is BG3 alone or nothing, so the sub-screen pixel is BG3's through its TSW
// window, else the fixed colour.
// `objPal` = per pixel the OBJ palette (0-7) of the sprite the port drew on top (field.c's sprite pass), 0xFF = none;
// pixels BG3 took back in front (gBattleFxFront) are not the sprite's. Returns the pixels it changed.
long CtBattleFxObjMath(uint8_t* fb, int W, int H, const uint8_t* objPal, const CtBattleHost* h) {
  if (!fb || !objPal || !h || W <= 0 || H <= 0 || W > 256 || H > 256) return 0;
  const uint8_t* ws = h->fxWinSel;                                 // $2123 $2124 $2125 $212A $212B
  int e31 = (ws[1] >> 1) & 1, i31 = ws[1] & 1, e32 = (ws[1] >> 3) & 1, i32 = (ws[1] >> 2) & 1, l3 = (ws[3] >> 4) & 3;
  int e51 = (ws[2] >> 5) & 1, i51 = (ws[2] >> 4) & 1, e52 = (ws[2] >> 7) & 1, i52 = (ws[2] >> 6) & 1, l5 = (ws[4] >> 2) & 3;
  long changed = 0;
  for (int y = 0; y < H; y++) {
    const BtFxRow* rw = &gBattleFxRow[y];
    if (!rw->on) continue;
    int cgwsel = rw->cgwsel, cgadsub = rw->cgadsub;
    int clip = (cgwsel >> 6) & 3, prevent = (cgwsel >> 4) & 3, addSub = (cgwsel & 0x02) != 0;
    int half = (cgadsub & 0x40) != 0, subtract = (cgadsub & 0x80) != 0, objMath = (cgadsub & 0x10) != 0;
    if (!clip && !objMath) continue;                               // nothing an OBJ pixel of this row takes
    int sub3 = (rw->ts & 0x04) != 0, win3S = (rw->tsw & 0x04) != 0;
    for (int x = 0; x < W; x++) {
      int i = y * W + x, pal = objPal[i];
      if (pal == 0xFF || gBattleFxFront[i]) continue;
      uint8_t* d = fb + (size_t)i * 3;
      int r = d[0] >> 3, g = d[1] >> 3, b = d[2] >> 3;             // the 5-bit colour the drawer put there
      int cw = battleFxWinState(e51, i51, e52, i52, l5, x, rw->w[0], rw->w[1], rw->w[2], rw->w[3]);
      int r0 = r, g0 = g, b0 = b;
      if (clip == 3 || (clip == 2 && cw) || (clip == 1 && !cw)) r = g = b = 0;
      if (objMath && (pal & 7) >= 4 && !(prevent == 3 || (prevent == 2 && cw) || (prevent == 1 && !cw))) {
        int sr = rw->fix[0], sg = rw->fix[1], sb = rw->fix[2], back = 1;
        if (addSub && sub3) {
          int w3 = battleFxWinState(e31, i31, e32, i32, l3, x, rw->w[0], rw->w[1], rw->w[2], rw->w[3]);
          if (!(win3S && w3)) {
            int p = battleFxBg3Pixel(h, x, y + 1, rw->bg3sc, rw->hs3, rw->vs3, rw->big3);
            if (p) { int wv = h->fxCgram[p * 2] | (h->fxCgram[p * 2 + 1] << 8);
                     sr = wv & 0x1F; sg = (wv >> 5) & 0x1F; sb = (wv >> 10) & 0x1F; back = 0; }
          }
        }
        if (subtract) { r -= sr; g -= sg; b -= sb; } else { r += sr; g += sg; b += sb; }
        if (half && (!back || !addSub)) { r >>= 1; g >>= 1; b >>= 1; }
        if (r > 31) r = 31; if (g > 31) g = 31; if (b > 31) b = 31;
        if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
      }
      if (r == r0 && g == g0 && b == b0) continue;
      d[0] = (uint8_t)((r << 3) | (r >> 2)); d[1] = (uint8_t)((g << 3) | (g >> 2)); d[2] = (uint8_t)((b << 3) | (b >> 2));
      changed++;
    }
  }
  return changed;
}
// The colour registers the last compose evaluated for fb row y (1 = the row is the compositor's): ct --sweepfxcompose
// sets them beside the PPU's own per-line fields.
int CtBattleFxRowRegs(int y, uint8_t* cgwsel, uint8_t* cgadsub, uint16_t* fix) {
  if (y < 0 || y >= 256 || !gBattleFxRow[y].on) return 0;
  const BtFxRow* rw = &gBattleFxRow[y];
  if (cgwsel) *cgwsel = rw->cgwsel;
  if (cgadsub) *cgadsub = rw->cgadsub;
  if (fix) *fix = (uint16_t)(rw->fix[0] | (rw->fix[1] << 5) | (rw->fix[2] << 10));
  return 1;
}
// ct --sweepfxline: battleFxLine on a bare $7E page (it reads nothing of the host but `mem` and the ROM).
// The arena's BG1/BG2 scroll, line by line. The NMI's CD/09F1 points HDMA channel 1 at $210D (table $7E:C894) and
// channel 2 at $210F ($C8C1): indirect, four bytes a line, each scroll register written twice, so after a transfer the
// register holds the record's 10-bit word. The port draws the arena at the values it was staged with ($2C70..$2C76,
// what CD/0CC2 writes into every record); this gives, for each fb row, each layer's (H, V) minus those: the shake and
// a line wave, if any. Row `y` renders with the transfers of lines 0..y.
// `arena` (optional): per row, bit 0 = BG1's last transfer came from the records CD/06B4 fills ($BC89..$BD08), bit 1 =
// BG2's ($BD09..$BD88), i.e. the rows that are the arena's.
void CtBattleArenaScrollDelta(const uint8_t* mem, int H, int16_t* d, uint8_t* arena) {
  static const uint16_t tbl[2] = { 0xC894, 0xC8C1 };
  #define W16(a) ((int)(mem[(uint16_t)(a)] | (mem[(uint16_t)((a) + 1)] << 8)))
  int base[4] = { W16(0x2C70) & 0x3FF, W16(0x2C72) & 0x3FF, W16(0x2C74) & 0x3FF, W16(0x2C76) & 0x3FF };
  { const uint8_t* fw = CtBattleArenaFillWords(mem);                 // (the words the records were filled from: a
    if (fw) for (int k = 0; k < 4; k++) base[k] = (fw[k * 2] | (fw[k * 2 + 1] << 8)) & 0x3FF; }   //   drifting layer's step is not a shake)
  int cur[4] = { base[0], base[1], base[2], base[3] };
  int from[2] = { -1, -1 };
  static const int lo[2] = { 0xBC89, 0xBD09 };
  BtHdmaCh ch[2];
  for (int i = 0; i < 2; i++) {                                    // dma_initHdma
    BtHdmaCh* c = &ch[i];
    c->mem = mem; c->unit = 4; c->tbl = tbl[i];
    c->rep = mem[c->tbl++]; c->term = c->rep == 0;
    c->ind = c->base = (uint16_t)(mem[c->tbl] | (mem[(uint16_t)(c->tbl + 1)] << 8)); c->tbl += 2;
    c->doT = 1;
  }
  for (int line = 0; line < H; line++) {
    for (int i = 0; i < 2; i++) {                                  // dma_doHdma: transfers
      BtHdmaCh* c = &ch[i];
      if (c->term || !c->doT) continue;
      int b0 = mem[c->ind], b1 = mem[(uint16_t)(c->ind + 1)], b2 = mem[(uint16_t)(c->ind + 2)], b3 = mem[(uint16_t)(c->ind + 3)];
      from[i] = c->ind;
      c->ind = (uint16_t)(c->ind + 4);
      cur[i * 2] = ((b1 << 8) | b0) & 0x3FF; cur[i * 2 + 1] = ((b3 << 8) | b2) & 0x3FF;
    }
    for (int i = 0; i < 2; i++) {                                  // dma_doHdma: updates
      BtHdmaCh* c = &ch[i];
      if (c->term) continue;
      c->rep--; c->doT = (c->rep & 0x80) != 0;
      uint8_t nr = mem[c->tbl];
      if ((c->rep & 0x7F) == 0) {
        c->rep = nr; c->tbl++;
        if (c->rep == 0) c->term = 1;
        else { c->ind = c->base = (uint16_t)(mem[c->tbl] | (mem[(uint16_t)(c->tbl + 1)] << 8)); c->tbl += 2; }
        c->doT = 1;
      }
    }
    for (int k = 0; k < 4; k++) d[line * 4 + k] = (int16_t)((((cur[k] - base[k]) + 0x200) & 0x3FF) - 0x200);
    if (arena) arena[line] = (uint8_t)(((from[0] >= lo[0] && from[0] < lo[0] + 0x80) ? 1 : 0) | ((from[1] >= lo[1] && from[1] < lo[1] + 0x80) ? 2 : 0));
  }
  #undef W16
}
// ct --sweepshake: the battle NMI's CD/0929-092C pair (CD/06B4, then CD/0B51 -> CD/0C48) on a bare $7E page.
void CtBattleShakeNmiMem(uint8_t* mem) {
  static CtBattleHost scratch;
  memset(&scratch, 0, sizeof scratch);
  scratch.mem = mem;
  battleScrollFill(&scratch);
  battleFxPalCommit(&scratch);
}
void CtBattleFxLineMem(uint8_t* mem, int n, int k) {
  static CtBattleHost scratch;
  memset(&scratch, 0, sizeof scratch);
  scratch.mem = mem;
  battleFxLine(&scratch, n, k);
}
// Program op 88 00 (CD/29DA -> D1/FBD2[0] = D1/FCF4): the buffer being drawn is emptied, every line `FF 00` (W?L > W?R).
static void battleFxWinClear(uint8_t* s) {
  long b = (s[0x7C] & 1) ? 0xC4E1 : 0xC161;
  for (long x = 0; x < 0x380; x += 2) { s[b + x] = 0xFF; s[b + x + 1] = 0x00; }
}
// Program op B2 k (CD/20D3 -> CE/E000): window k's pair of the first 216 lines (8 x 27) carried from the buffer on
// screen into the one being drawn, so a frame that rasterizes only the other window keeps this one.
static void battleFxWinCarry(uint8_t* s, int k) {
  static const uint16_t segA[8] = { 0xC161, 0xC1CD, 0xC239, 0xC2A5, 0xC311, 0xC37D, 0xC3E9, 0xC455 };
  int odd = s[0x7C] & 1;
  for (int g = 0; g < 8; g++)
    for (int X = (k * 2) & 0xFF; X != (((k * 2) & 0xFF) + 0x6C); X += 4) {
      long a = segA[g] + X, b = a + 0x380;
      if (odd) { s[b] = s[a]; s[b + 1] = s[a + 1]; } else { s[a] = s[b]; s[a + 1] = s[b + 1]; }
    }
}
// ---- The shape window: program ops 8A (set), 89 (step), AB (centre on a bound point) and 8B (draw) ----
// Two shape records k = 0 / 1 (centre $CAA6+k / $CAA8+k, radius $CAA4+k, shape $CAD1+k, 0..5); op 8B k draws record k's
// shape into window k&1's pair of the buffer not on screen, the same double buffer op D9's quads land in. Handlers run
// with M = 8, X = 16 and B = 0, so `LDA [$40] / TAX` is the whole operand byte. Routine by routine:
// disasm/notes/battle_fx_program_census.md, "The window-shape routines in detail".
// Op 8A b0 b1 b2 b3 (CD/2FED): X = b0 & 1, the shape b0 >> 4, then x, y and the radius; five bytes with the runner's INY.
static void battleFxShapeSet(uint8_t* s, int b0, int b1, int b2, int b3) {
  int X = b0 & 1;                                                  // D2FED-2FF1
  s[0xCAD1 + X] = (uint8_t)(b0 >> 4);                              // D2FF2-2FF8: the shape
  s[0xCAA6 + X] = (uint8_t)b1;                                     // D2FFB-3000: x
  s[0xCAA8 + X] = (uint8_t)b2;                                     // D3003-3006: y
  s[0xCAA4 + X] = (uint8_t)b3;                                     // D3009-300C: the radius
}
// Op 89 b0 b1 b2 b3 (CD/2FBC): X = the whole b0 (no mask), then three 8-bit adds: x += b1; y += b2, the wrapped sum
// capped at D3; radius += b3. Five bytes, as 8A.
static void battleFxShapeStep(uint8_t* s, int b0, int b1, int b2, int b3) {
  int X = b0 & 0xFF;                                               // D2FBC-2FBE
  s[0xCAA6 + X] = (uint8_t)(s[0xCAA6 + X] + b1);                   // D2FC2-2FC8
  int y = (s[0xCAA8 + X] + b2) & 0xFF;                             // D2FCC-2FD0
  if (y >= 0xD3) y = 0xD3;                                         // D2FD2-2FD6
  s[0xCAA8 + X] = (uint8_t)y;                                      // D2FD8
  s[0xCAA4 + X] = (uint8_t)(s[0xCAA4 + X] + b3);                   // D2FDC-2FE2
}
// Op AB b (CD/24F3): `JSR CD/2436` clamps bound points 0 and 1 in place (x to 08..F8, y to 08..D4), then record 0's
// centre := point b & 7F (bit 7: record 1's). The operand is not consumed here: two bytes.
static void battleFxShapeAt(uint8_t* s, int b) {
  for (int j = 0; j < 4; j++) {                                    // D2436-245F
    int v = s[0x5DA0 + j], hi = (j & 1) ? 0xD4 : 0xF8;
    if (v < 0x08) v = 0x08; else if (v >= hi) v = hi;
    s[0x5DA0 + j] = (uint8_t)v;
  }
  int y = (b << 1) & 0xFF;                                         // D24F6-24F9
  if (b & 0x80) { s[0xCAA7] = s[0x5DA0 + y]; s[0xCAA9] = s[0x5DA1 + y]; }   // D250B-2514
  else          { s[0xCAA6] = s[0x5DA0 + y]; s[0xCAA8] = s[0x5DA1 + y]; }   // D24FE-2507
}
// The two-byte stores of the shape code: `STA $xxxx,X` with M = 16 lands at DB:xxxx + X, 24-bit (a carry walks into
// bank $7F, s + 0x10000 in the port's flat image).
static void battleFxShapePut16(uint8_t* s, long a, int w) { s[a & 0x1FFFF] = (uint8_t)w; s[(a + 1) & 0x1FFFF] = (uint8_t)(w >> 8); }
static int battleFxShapeGet16(const uint8_t* s, long a) { return s[a & 0x1FFFF] | (s[(a + 1) & 0x1FFFF] << 8); }
// CD/3616, the placers' copy through the unrolled CE/E1C7..E7C7 block: word k of the table to line k of the window,
// k = d/2 - 1 .. 0. Returns 1 when the entry falls outside the block (d above 512, or "negative"): the ROM would run
// code that is not the copy, so it is reported as a stop and nothing is guessed.
static int battleFxShapeCopy(uint8_t* s, int y, int e, int x) {   // CD/3640 JSL CE/E7C8 -> CE/E7CC JMP ($004B)
  int d = (e - y) & 0xFFFF;                                        // D3616-361D `STY $45 / LDA $4B / SEC / SBC $45`
  if ((d & 1) || d > 512) return 1;
  long base = (s[0x7C] & 1) ? 0xC4E1 : 0xC161;                     // D362D-3632 / D3636-3651
  long src = (0xB900 + y) & 0xFFFF, dst = (base + x) & 0xFFFF;     // `TYA / CLC / ADC #B900 / TAY`: 16-bit registers (the
                                                                   //   pairs' `$2k,Y` / `$4k,X` then carry into bank $7F)
  for (int k = d / 2 - 1; k >= 0; k--)                             // CE/E7C7 - 6(k+1): `LDA $2k,Y / STA $4k,X`
    battleFxShapePut16(s, dst + 4 * k, battleFxShapeGet16(s, src + 2 * k));
  return 0;
}
// Op 8B k (CD/2FB7 `LDA [$40] / JMP CD/3189`): `STA $CAAA`, CD/31AA's half-chords (nothing drawn when `$CAA4,k & 7F` is
// 0), then one of six shapes through CD:319E, each a table builder and a placer. Returns 1 when the ROM would leave
// the six (a shape number above 5, or a placer's copy entered outside its block): a stop.
static int battleFxShapeDraw(CtBattleHost* h, int k) {
  uint8_t* s = h->mem;
  s[0xCAAA] = (uint8_t)k;                                          // D3189
  // CD/31AA (X 8-bit): the midpoint circle of radius r = $CAA4,k & 7F over one octant, in 8 bits.
  int r = s[0xCAA4 + k] & 0x7F;                                    // D31AA-31B3
  if (!r) return 0;                                                // D31B5 CLC / RTS -> D318F BCC -> D319D RTS
  int a49 = r, x = r, a51 = 0, y = 0, a = 0xFF, a47;
  for (;;) {
    a47 = a;                                                       // D31C1
    if (x < a51) break;                                            // D31C3-31C6
    s[0xB800 + y] = (uint8_t)x; y = (y + 1) & 0xFF;                // D31C8-31CB
    a = ((((a51 << 1) & 0xFF) ^ 0xFF) + a49) & 0xFF; a49 = a;      // D31CC-31D4
    a51 = (a51 + 1) & 0xFF;                                        // D31D6
    if (a < a47) continue;                                         // D31D8-31DA
    x = (x - 1) & 0xFF;                                            // D31DC
    a = (((x << 1) & 0xFF) + a49) & 0xFF; a49 = a;                 // D31DD-31E2
  }
  int n = y;                                                       // D31E6 STY $47: the rows of the octant
  long wm = 0xBA00;                                                // D31E8-31F6: WMADD := $7E:BA00 (the $2180 stream)
  int shape = s[0xCAD1 + k] & 0x7F;                                // D3191-319A: `ASL A` (8-bit) drops bit 7 before the
  if (shape > 5) return 1;                                         //   16-bit TAX; 6..7F index code bytes past the table
  // The table builders (X 8-bit): rows [cx - h, cx + h] (floored at 0, capped at FF) at $B900+X / $B901+X with X from FE
  // down by two (the upper half) and, on the rows that go through `STA $2180`, streamed from $BA00 up (the lower half).
  // CD/31FE (shapes 0 3): every row both ways; CD/3273 (1 2): the odd rows skip the stream; 3337 (4 5): h doubled.
  int cx = s[0xCAA6 + k], xi = 0xFE, a4F = 0xFF;
  int wide = (shape == 4 || shape == 5), alt = (shape == 1 || shape == 2);
  #define SHAPE_ROW(hw) do {                                                                     \
      int l_ = cx - (hw); if (l_ < 0) l_ = 0;                                                     \
      int r_ = (hw) + cx; if (r_ > 0xFF) r_ = 0xFF;                                               \
      int both_ = 1;                                                                              \
      if (alt) { a4F = (a4F + 1) & 0xFF; both_ = !(a4F & 1); }     /* D3288-328E / D32ED-32F3 */  \
      s[0xB900 + xi] = (uint8_t)l_; if (both_) { s[wm & 0x1FFFF] = (uint8_t)l_; wm++; }          \
      s[0xB901 + xi] = (uint8_t)r_; if (both_) { s[wm & 0x1FFFF] = (uint8_t)r_; wm++; }          \
      xi = (xi - 2) & 0xFF;                                                                       \
    } while (0)
  y = 0;
  do {                                                             // D320F-3235 / D3288-32D8 / D3348-3372
    int hw = s[0xB800 + y]; if (wide) hw = (hw << 1) & 0xFF;
    SHAPE_ROW(hw);
    y = (y + 1) & 0xFF;
  } while (y != n);
  s[0xB800 + y] = 0;                                               // D3237 / D32DA / D3374 `TDC / STA $B800,Y`
  y = (y - 1) & 0xFF;
  int h47 = (s[0xB800 + y] - 1) & 0xFF;                            // D323B-3240 / D32DE-32E3 / D3378-337D
  do {                                                             // D3242-326E / D32E5-3332 / D337F-33B0
    if (s[0xB800 + y] != s[0xB7FF + y]) {
      int hw = wide ? ((h47 << 1) & 0xFF) : h47;
      SHAPE_ROW(hw);
    }
    h47 = (h47 - 1) & 0xFF; y = (y - 1) & 0xFF;
  } while (y != 0);
  #undef SHAPE_ROW
  // The placers (`REP #10`, then M = 16): the table's rows around its centre $BA00 into the window lines from the shape's
  // top, clipped at line 0 and at line DE. r and cy are the whole bytes $CAA4,k / $CAA8,k (bit 7 of the radius stays).
  int R = s[0xCAA4 + k], cy = s[0xCAA8 + k];
  int w2 = (k & 1) * 2;                                            // `LDA $CAAA / AND #0001 / ASL A`: window k&1's pair
  long buf = (s[0x7C] & 1) ? 0xC4E1 : 0xC161;
  unsigned a49u, a4Bu, a4Fu, a45u, A;
  if (shape == 0 || shape == 4) {                                  // CD/35A5: the whole circle, rows 80-r .. 80+r
    a49u = (0x80 - R) & 0xFFFF; a4Bu = (0x80 + R) & 0xFFFF;        // D35B7-35C5
    a4Fu = (cy - R) & 0xFFFF;                                      // D35C7-35CC
    if (a4Fu & 0x8000) { a49u = (a49u + ((0u - a4Fu) & 0xFFFF)) & 0xFFFF; a4Fu = 0; }   // D35CE-35DD
    a45u = (R << 1) & 0xFFFF;                                      // D35DF ASL $45
    A = (a45u + a4Fu) & 0xFFFF;                                    // D35E1-35E4
    if (A >= 0xDE) { a45u = A - 0xDE; a4Bu = (a4Bu - a45u) & 0xFFFF; }   // D35E6-35F6
    int Y = (a49u << 1) & 0xFFFF; a4Bu = (a4Bu << 1) & 0xFFFF;     // D35F8-35FC
    int X = ((a4Fu << 2) + w2) & 0xFFFF;                           // D35FE-360E
    return battleFxShapeCopy(s, Y, a4Bu, X);                       // D360F JSR CD/3616 (always: d = 0 is the RTS)
  }
  if (shape == 1 || shape == 2) {                                  // CD/352D / CD/347D: the lower half at half height,
    a49u = (0x80 - R) & 0xFFFF; a4Bu = ((R >> 1) + 0x80) & 0xFFFF; //   rows 80-r .. 80+r/2   (D353F-354E / D348F-349E)
    a4Fu = (cy - R) & 0xFFFF;                                      // D3550-3555 / D34A0-34A5
    if (a4Fu & 0x8000) { a49u = (a49u + ((0u - a4Fu) & 0xFFFF)) & 0xFFFF; a4Fu = 0; }   // D3557-3566 / D34A7-34B6
    A = ((R >> 1) + R + a4Fu) & 0xFFFF;                            // D3568-356F / D34B8-34BF
    if (A >= 0xDE) { a45u = A - 0xDE; a4Bu = (a4Bu - a45u) & 0xFFFF; }   // D3571-3581 / D34C1-34D1
    int Y = (a49u << 1) & 0xFFFF; a4Bu = (a4Bu << 1) & 0xFFFF;     // D3583-3587 / D34D3-34D7
    int X = ((a4Fu << 2) + w2) & 0xFFFF;                           // D3589-3599 / D34D9-34E9
    if (Y != (int)a4Bu && battleFxShapeCopy(s, Y, a4Bu, X)) return 1;   // D359A-359E / D34EA-34EE `CPY $4B / BEQ`
    if (shape == 1) return 0;                                      // D35A1 RTS
    // CD/34F1 (shape 2): lines 0 .. cy-1 take the equator row, the word at $BA00. A do-while to X = cy*4 + w2 (with
    // cy = 0 the 16-bit X goes all the way round, as the ROM's does).
    int end = ((cy << 2) + w2) & 0xFFFF, X2 = w2, w = battleFxShapeGet16(s, 0xBA00);   // D34F1-3502, D350B / D351B
    do { battleFxShapePut16(s, buf + X2, w); X2 = (X2 + 4) & 0xFFFF; } while (X2 != end);   // D350E-3517 / D351E-3527
    return 0;
  }
  // CD/33D9 (shapes 3 5): every table row onto two lines, rows 80-r .. 80+r from line cy - 2r.
  a49u = (0x80 - R) & 0xFFFF; a4Bu = (0x80 + R) & 0xFFFF;          // D33EB-33F9
  a45u = (R << 1) & 0xFFFF;                                        // D33FB ASL $45
  a4Fu = (cy - a45u) & 0xFFFF;                                     // D33FD-3402
  if (a4Fu & 0x8000) { a49u = (a49u + (((0u - a4Fu) & 0xFFFF) >> 1)) & 0xFFFF; a4Fu = 0; }   // D3404-3414 (`LSR A`)
  A = (a45u + cy) & 0xFFFF;                                        // D3416-3419
  if (A >= 0xDE) { a45u = (A - 0xDE) >> 1; a4Bu = (a4Bu - a45u) & 0xFFFF; }   // D341B-342D (`LSR $45`)
  int Y = (a49u << 1) & 0xFFFF; a4Bu = (a4Bu << 1) & 0xFFFF;       // D342F-3433
  int X = ((a4Fu << 2) + w2) & 0xFFFF;                             // D3435-3445
  do {                                                             // D344D-3460 / D3464-3477 (a do-while: Y = $4B at the
                                                                   //   start runs the 16-bit Y all the way round, as the ROM)
    int w = battleFxShapeGet16(s, 0xB900 + (long)Y);
    battleFxShapePut16(s, buf + X, w); battleFxShapePut16(s, buf + 4 + X, w);
    Y = (Y + 2) & 0xFFFF; X = (X + 8) & 0xFFFF;
  } while (Y != (int)a4Bu);
  return 0;
}
// ct --sweepfxshape: the four ops on a bare image (they read nothing of the host but `mem`).
int CtBattleFxShapeOpMem(uint8_t* mem, int op, const uint8_t* b, int* adv) {
  static CtBattleHost scratch;
  memset(&scratch, 0, sizeof scratch);
  scratch.mem = mem;
  if (adv) *adv = 0;
  switch (op) {
    case 0x8A: battleFxShapeSet(mem, b[0], b[1], b[2], b[3]); if (adv) *adv = 3; return 0;
    case 0x89: battleFxShapeStep(mem, b[0], b[1], b[2], b[3]); if (adv) *adv = 3; return 0;
    case 0xAB: battleFxShapeAt(mem, b[0]); return 0;
    case 0x8B: return battleFxShapeDraw(&scratch, b[0]);
  }
  return 1;
}

// DE b (CD/1918 `LDA [$40] / STA $CD29`): the effect's freeze byte. The frame service copies it every frame right after
// the runner (CD/09B2 `LDA $CD29 / STA $A028`), and $A028 gates the combatants' OAM compose (CF/E764), the pose
// engine's publish (C1/4269) and CD/098E's OAM clear (JSL CE/F066). Lightning 2 (program 02) brackets its bolts with
// DE 01 / DE 00.
static uint32_t battleFxOpDE(CtBattleHost* h, const uint8_t* rom, uint32_t p) {
  h->mem[0xCD29] = FXPB(0);
  return p;
}
// B7 b (CD/1F4D `LDA [$40] / STA $CA16`): the quadrant of the next block request's upload. CD/0607
// (battleFxTilemapUpload) sends the 16x16 block to CD:05FF[$CA16*2] = VRAM 7C00 / 7C10 / 7E00 / 7E10 and zeroes $CA16.
static uint32_t battleFxOpB7(CtBattleHost* h, const uint8_t* rom, uint32_t p) {
  h->mem[0xCA16] = FXPB(0);
  return p;
}
// 8F b0 b1 b2 (CD/253B): the line wave. $45 = b1 (the amplitude), $47 = b0 & 1F (the rate mask). The phase $CC90 steps
// when ($7C & $47) == 0, by b2 & 7F (b2 bit 7) or by b2. Then from X = $CC90 one record per line group: CE:F48E[X] *
// amplitude >> 8, negated when X >= 80, stored sign-extended at $0A00,Y. b2 bit 7: 64 records (Y 0..FC by 4), X += 4,
// $CA92 := 3; else 32 records, X += 8, $CA92 := 2. $CA92 picks CD/06B4's variant the next frame (battleScrollFill); the
// runner puts it back every frame (CD/161A), so a wave lasts while its op keeps running. CD/2630-2648: the layers the
// wave moves from b0 (bit 7 BG3, bit 6 BG2, bit 5 BG1) into $CC95 / $CC93 / $CC91; `$99D2 & 7F == 1` takes BG1's back
// (CD/2651-265C). `$40 += 2`.
static uint32_t battleFxOp8F(CtBattleHost* h, const uint8_t* rom, uint32_t p) {
  uint8_t* s = h->mem;
  int b0 = FXPB(0), amp = FXPB(1), b2 = FXPB(2), mask = b0 & 0x1F;
  int big = (b2 & 0x80) != 0;
  if (!(s[0x7C] & mask)) s[0xCC90] = (uint8_t)(s[0xCC90] + (big ? (b2 & 0x7F) : b2));
  int x = s[0xCC90];
  for (int y = 0; y < (big ? 0x100 : 0x80); y += 4) {
    int v = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL) + (long)(x)) * amp) >> 8;                                  // $4217
    if (x & 0x80) v = (-v) & 0xFF;                                 // CD/2580 / CD/25F2 `EOR #FF / INC A`
    s[0x0A00 + y] = (uint8_t)v; s[0x0A01 + y] = (v & 0x80) ? 0xFF : 0x00;
    x = (x + (big ? 4 : 8)) & 0xFF;                                // CD/25AF-25B3 / CD/2622-2626
  }
  s[0xCA92] = big ? 3 : 2;                                         // CD/25BA / CD/262B
  for (int k = 0; k < 6; k++) s[0xCC91 + k] = 0;                   // CD/2630-263A
  s[0xCC95] = (uint8_t)((b0 >> 7) & 1); s[0xCC93] = (uint8_t)((b0 >> 6) & 1); s[0xCC91] = (uint8_t)((b0 >> 5) & 1);
  if ((s[0x99D2] & 0x7F) == 1) { s[0xCC91] = 0; s[0xCC92] = 0; }   // CD/2651-265C
  return p + 2;                                                    // CD/264B-264F
}
// CE/EA7E, JSL'd by op 97 with A = b2 & 7F and the segment's top point in $4F/$51: window w's half-plane, the side of
// the segment ($CA9B,$CA9C)-($CA9D,$CA9E) the angle $CAA3 faces, into the buffer being drawn. `a & 2` picks W2.
// Step by step: battle_fx_program_census.md, "The half-plane (op 97, CD/30BE -> CE/EA7E)".
static void battleFxHalfPlane(uint8_t* s, int a, int x4f, int y51) {
  long base = (s[0x7C] & 1) ? 0xC4E1 : 0xC161;
  #define HP(o, v) do { long a_ = base + (long)(o); if (a_ >= 0 && a_ < 0x10000) s[a_] = (uint8_t)(v); } while (0)
  #define HR(o) (((base + (long)(o)) >= 0 && (base + (long)(o)) < 0x10000) ? s[base + (long)(o)] : 0)
  int ang = s[0xCAA3], v45 = a & 0xFF, sel = a & 2;
  if (!(ang & 0x80)) { for (int l = 0; l < 224; l++) HP(l * 4 + (sel ? 3 : 1), 0xFF); }        // CE/E89B / E8D4 / E992 / E9CB
  else { for (int l = 0; l < 224; l++) HP(l * 4 + (sel ? 2 : 0), 0x00); v45 = (v45 + 1) & 0xFF; }   // E913 / E94D / EA0A / EA44
  int v47 = (y51 * 4 + v45) & 0xFFFF, Y;                           // CE/EA8D-EA96
  if ((ang & 0x80) && v45 != v47) {                                // CE/EAA4-EAAD / EC89-EC92
    Y = v45;
    if (x4f == 0xFF) { int X = 0x37C + v45; do { HP(Y, 0xFF); HP(X - 1, 0xFF); X -= 4; Y = (Y + 4) & 0xFFFF; } while (Y != v47); }
    else if (x4f == 0) { do { HP(Y - 1, 0xFF); HP(Y, 0x00); Y = (Y + 4) & 0xFFFF; } while (Y != v47); }   // 16-bit `00FF`
    else { do { HP(Y, x4f); Y = (Y + 4) & 0xFFFF; } while (Y != v47); }
  }
  Y = v47;                                                         // CE/EAF9
  int dx = s[0xCAA1], dy = s[0xCAA2], X = dy;                      // EAFB-EB09: X = dy until EB0F
  if (dy) {
    int e = dx, n = dy, neg = (s[0xCA9F] & 0x80) != 0;
    X = x4f;                                                       // CE/EB0F
    do {
      int A = e;
      while (A >= dy) { A -= dy; X = (X + (neg ? -1 : 1)) & 0xFFFF; }   // EB19-EB20 / EB36-EB3D
      e = (A + dx) & 0xFF;                                         // EB22 / EB3F ADC $47 (carry clear)
      HP(Y, X); Y = (Y + 4) & 0xFFFF;                              // EB26-EB2D TXA / STA $C161,Y
    } while (--n > 0);                                             // EB2E DEC $4B / BNE
  }
  if (ang & 0x80) {                                                // CE/EBD5 / EC6E
    for (int xo = 0, yo = 0x37C; xo != 0x1C0; xo += 4, yo -= 4) HP(yo + 1 + sel, HR(xo + 1 + sel) ^ 0xFF);
  } else if (ang == 0) {                                           // CE/EB5E / EBF7
    for (int yo = 0; yo != 0x1C0; yo += 4) { HP(0x1C0 + sel + yo, 0xFF); HP(0x1C1 + sel + yo, 0x00); }
  } else {
    int lim = 0x380 + sel;                                         // CE/EB75 `CPY #0380` / EC0E `CPY #0382`
    if (Y != lim) {
      int A = X & 0xFF;
      if (A == 0xFF) { do { HP(Y, 0xFF); HP(Y + 1, 0x00); Y = (Y + 4) & 0xFFFF; } while (Y < lim); }
      else if (A == 0) { do { HP(Y, 0x00); HP(1 + sel + X, 0x00); X = (X + 4) & 0xFFFF; Y = (Y + 4) & 0xFFFF; } while (Y < lim); }
      else { do { HP(Y, A); Y = (Y + 4) & 0xFFFF; } while (Y < lim); }
    }
    for (int xo = 0x37C, yo = 0; yo != 0x1C0; xo -= 4, yo += 4) HP(yo + sel, HR(xo + sel) ^ 0xFF);   // CE/EBBA / EC53
  }
  #undef HR
  #undef HP
}
// 97 b0 b1 b2 (CD/30BE): the rotating half-plane. X = the slot, +1 with b2 bit 1. b2 bit 7: the angle `$CA77,X := b0`
// and nothing else. Else the angle += b1 into $CA77,X and $CAA3; the segment is CE:F28E[angle] -> the screen's centre
// (80, 70), top point first; CD/3134 stores the deltas and JSL CE/EA7E fills the half-plane. Either arm ends
// `LDY $40 / INY / INY / STY $40`.
#define ROM_FX_VEC_TBL         0x0EF28Eu   /* CE:F28E[angle*2]: the rim point (x, y) of CD/30EF */
static uint32_t battleFxOp97(CtBattleHost* h, const uint8_t* rom, int X, uint32_t p) {
  uint8_t* s = h->mem;
  int b0 = FXPB(0), b1 = FXPB(1), b2 = FXPB(2);
  int x = X + ((b2 & 0x02) ? 1 : 0);                               // CD/30C2-30CB
  if (b2 & 0x80) { s[0xCA77 + x] = (uint8_t)b0; return p + 2; }    // CD/30D8-30DD -> 312D
  int ang = (s[0xCA77 + x] + b1) & 0xFF;                           // CD/30D3 / 30DF-30E3
  s[0xCA77 + x] = (uint8_t)ang; s[0xCAA3] = (uint8_t)ang;          // CD/30E5-30E8
  s[0xCA9B] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_VEC_TBL + ang * 2)); s[0xCA9C] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_VEC_TBL + ang * 2 + 1));   // CD/30EB-30F3
  s[0xCA9D] = 0x80; s[0xCA9E] = 0x70;                              // CD/30F6-30F9
  if (s[0xCA9E] < s[0xCA9C]) {                                     // CD/30FF-3105 `CMP / BCS`
    uint8_t t0 = s[0xCA9B], t1 = s[0xCA9C];
    s[0xCA9B] = s[0xCA9D]; s[0xCA9C] = s[0xCA9E]; s[0xCA9D] = t0; s[0xCA9E] = t1;
  }
  s[0xCA9F] = s[0xCAA0] = s[0xCAA1] = s[0xCAA2] = 0;               // CD/3134-3139
  if (s[0xCA9B] > s[0xCA9D])      { s[0xCA9F] = 0xFF; s[0xCAA1] = (uint8_t)(s[0xCA9B] - s[0xCA9D]); }   // CD/3146-3150
  else if (s[0xCA9B] < s[0xCA9D]) { s[0xCA9F] = 0x01; s[0xCAA1] = (uint8_t)(s[0xCA9D] - s[0xCA9B]); }   // CD/3155-315F
  if (s[0xCA9C] > s[0xCA9E])      { s[0xCAA0] = 0xFF; s[0xCAA2] = (uint8_t)(s[0xCA9C] - s[0xCA9E]); }   // CD/316C-3176
  else if (s[0xCA9C] < s[0xCA9E]) { s[0xCAA0] = 0x01; s[0xCAA2] = (uint8_t)(s[0xCA9E] - s[0xCA9C]); }   // CD/317B-3185
  battleFxHalfPlane(s, b2 & 0x7F, s[0xCA9B], s[0xCA9C]);           // CD/3118-3129
  return p + 2;                                                    // CD/312D-3131
}
// C9 (CD/1B78, no operand: `REP #20 / DEC $40`): `INC $A101`, EOR #08 on the eleven combatants' OBJ palette bytes
// $993C..$9946 and on the bracket's $9F46: palette n <-> n^4, so the combatants swap between the colour-math half (OBJ
// palettes 4-7) and the other one. All three are WRAM (BT_OBJPAL); $9F46 and $A101 are read by the bracket's
// attribute (battleBracketOam) and CF/E5AA's grey (battlePulseFrame).
static uint32_t battleFxOpC9(CtBattleHost* h, uint32_t p) {
  uint8_t* s = h->mem;
  s[0xA101]++;                                                     // CD/1B78
  for (int k = 0; k < 11; k++) BT_OBJPAL(h, k) ^= 0x08;               // CD/1B7B-1B89
  s[0x9F46] ^= 0x08;                                               // CD/1B8B-1B90
  return p - 1;                                                    // CD/1B93-1B97
}
// E1 (CD/1B9A `JSL D1/E70A`, no operand; D1/E776 `DEC $40`): `STZ $A101`; with `$2A21` bit 1, `$0575 ^= 40` (objslot
// record 2's destination); then both pages swap OBJ palettes 1-3 with 5-7 word by word ($2120-217F <-> $21A0-21FF,
// $2320-237F <-> $23A0-23FF), so after C9 the combatants' colours follow them to their new rows.
static uint32_t battleFxOpE1(CtBattleHost* h, uint32_t p) {
  uint8_t* s = h->mem;
  s[0xA101] = 0;                                                   // D1/E70A
  if (s[0x2A21] & 0x02) s[0x0575] ^= 0x40;                         // D1/E70D-E719
  for (int page = 0x2100; page <= 0x2300; page += 0x200)
    for (int k = 0x20; k < 0x80; k++) { uint8_t t = s[page + k]; s[page + k] = s[page + 0x80 + k]; s[page + 0x80 + k] = t; }
  return p - 1;                                                    // D1/E776
}

// ---- Program ops 85 86 A1 A3 A4 AC BD C3 D2 DA E0 (battleFxOpsQuadTri) ----
// Each takes its operand bytes `b` (the bytes at $40 on entry) and moves *pp as the handler moves $40; ct --sweepfxquad
// grades them against the ROM's handlers.
// CD/1B1F with X = 4 (ops AC and DA): `JSR CD/2436` clamps bound points 0 and 1 in place (x 08..F8, y 08..D4) whatever
// the op's operands, then CD/1B22 on X = 4: the angle CE/E7CF of pair 1 ($5DA4,$5DA5 -> $5DA6,$5DA7), unclamped,
// into $CD08.
static void battleFxAnglePair1(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  for (int j = 0; j < 4; j++) {                                    // CD/2436-245F
    int v = s[0x5DA0 + j], hi = (j & 1) ? 0xD4 : 0xF8;
    if (v < 0x08) v = 0x08; else if (v >= hi) v = hi;
    s[0x5DA0 + j] = (uint8_t)v;
  }
  s[0xCD08] = (uint8_t)battleFxAngle(rom, s[0x5DA4], s[0x5DA5], s[0x5DA6], s[0x5DA7]);   // CD/1B22-1B3D
}
// CD/38E5: an edge's 8.8 x-step through the divider (battleFxSlope), and the flag it returns in A: 0 on the add path,
// `LDA #01` (CD/3921) on the negated one.
static int battleFxTriSlope(int xend, int xstart, int dy, int* neg) {
  *neg = (xend & 0xFF) < (xstart & 0xFF);
  return battleFxSlope(xend & 0xFF, xstart & 0xFF, dy & 0xFF);
}
// CD/3685 (JSR from CD/367C): fill the window pair `$CC64 & 1` of the buffer being drawn with the triangle v = $12..$17
// = x0 y0 x1 y1 x2 y2: sort the points by y, then one or two sections of lines, each walking two 8.8 edges X and Y
// with the carry chained through the ADCs after one CLC. `wedge` = CD/3952 (op B8's fill): point 2 replaced by the
// corner of points 0 and 1, no y2 < y1 arm, and the band above the apex filled from line 0. The case analysis and the
// direct-page words it leaves ($45, $47): battle_fx_program_census.md, "The triangle fill".
static void battleFxTriRasterV(CtBattleHost* h, uint8_t v[6], int wedge) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  #define TSW(i, j) do { uint8_t t0_ = v[2 * (i)], t1_ = v[2 * (i) + 1]; v[2 * (i)] = v[2 * (j)]; v[2 * (i) + 1] = v[2 * (j) + 1]; \
                         v[2 * (j)] = t0_; v[2 * (j) + 1] = t1_; } while (0)
  if (wedge) {                                                     // CD/3952-3969
    if (v[1] < v[3]) { v[5] = v[1]; v[4] = v[2]; }                 //   y0 < y1: $17 := y0, $16 := x1
    else             { v[5] = v[3]; v[4] = v[0]; }                 //   else:    $17 := y1, $16 := x0
  }
  if (v[1] >= v[3]) TSW(0, 1);                                     // CD/3685-3691
  if (v[3] >= v[5]) TSW(1, 2);                                     // CD/3693-369F
  if (v[1] >= v[3]) TSW(0, 1);                                     // CD/36A1-36AD
  int n0, n1, sa[2], sb[2], X, Y, g0, g1;
  if (v[1] == v[3]) {                                              // CD/36AF: flat top
    if (v[0] >= v[2]) TSW(0, 1);                                   // CD/36B5-36C1
    int s03 = battleFxTriSlope(v[4], v[0], v[5] - v[1], &g0);      // CD/3777-3789
    int s05 = battleFxTriSlope(v[4], v[2], v[5] - v[3], &g1);      // CD/378B-379D
    n0 = (v[5] - v[1]) & 0xFF; n1 = 0;                             // $0F = y0, $11 = $10 = y2
    sa[0] = s03; sb[0] = s05; sa[1] = sb[1] = 0;
    X = v[0] << 8; Y = v[2] << 8;                                  // CD/37A9-37B8
  } else {
    if (v[2] >= v[4]) TSW(1, 2);                                   // CD/36C6-36D2
    if (v[3] == v[5]) {                                            // CD/36D4 -> CD/37BF: flat bottom
      int s03 = battleFxTriSlope(v[2], v[0], v[3] - v[1], &g0);    // CD/37BF-37D1
      int s05 = battleFxTriSlope(v[4], v[0], v[5] - v[1], &g1);    // CD/37D3-37E5
      n0 = (v[5] - v[1]) & 0xFF; n1 = 0;                           // $0F = y0, $10 = $11 = y2
      sa[0] = s03; sb[0] = s05; sa[1] = sb[1] = 0;
    } else {                                                       // CD/36DD
      int s03 = battleFxTriSlope(v[2], v[0], v[3] - v[1], &g0);    // CD/36DD-36F5 ($00 = the flag, $03)
      int s05 = battleFxTriSlope(v[4], v[0], v[5] - v[1], &g1);    // CD/36F7-3709 ($05)
      if (g1 == g0 && s03 >= s05) {                                // CD/370B-3713 `CMP $00 / BNE`, `CPY $05 / BCC`
        TSW(1, 2); int t = s03; s03 = s05; s05 = t;                // CD/3715-3723
      }
      if (wedge || v[5] >= v[3]) {                                 // CD/3725 `SBC $15 / BCC` not taken (CD/3A0A: no BCC)
        int s07 = battleFxTriSlope(v[4], v[2], v[5] - v[3], &g1);  // CD/372C-3739
        n0 = (v[3] - v[1]) & 0xFF; n1 = (v[5] - v[3]) & 0xFF;      // $11 = y1, $10 = y2 -> CD/37FE
        sa[0] = s03; sb[0] = s05; sa[1] = s07; sb[1] = s05;
      } else {                                                     // CD/3750
        int s07 = battleFxTriSlope(v[2], v[4], v[3] - v[5], &g1);  // CD/3750-3760
        n0 = (v[5] - v[1]) & 0xFF; n1 = (v[3] - v[5]) & 0xFF;      // $11 = y2, $10 = y1 -> CD/3854
        sa[0] = s03; sb[0] = s05; sa[1] = s03; sb[1] = s07;
      }
    }
    X = Y = v[0] << 8;                                             // CD/3743-3749 / 376A-3770 / 37F1-37F7
  }
  #undef TSW
  int sel = ((s[0x7C] & 1) * 2 + (s[0xCC64] & 1)) * 2;             // CD/38BD-38D0 (CD/3B15-3B28)
  long port = (long)(CtRomByte(rom, 0x400000L, (long)(ROM_FX_WINPORT_TBL + sel)) | (CtRomByte(rom, 0x400000L, (long)(ROM_FX_WINPORT_TBL + sel + 1)) << 8));   // CD/38D1 (CD/3B29)
  // CD/38B6 works in the direct page above the NMI's saved $00-$2A, so these outlive the op: `STA $45` = the top line
  // * 4 (B = 0) and `LDA $7C / AND #0001 / ASL / STA $47`.
  s[0x47] = (uint8_t)((s[0x7C] & 1) * 2); s[0x48] = 0;             // CD/38C3 (CD/3B1B) STA $47, 16-bit
  if (!wedge) {
    s[0x45] = (uint8_t)(v[1] * 4); s[0x46] = (uint8_t)((v[1] * 4) >> 8);   // CD/38B9-38BB `ASL / ASL / STA $45`
    port += v[1] * 4;                                              // CD/38D5 ADC $45
  } else {
    s[0x45] = v[1];                                                // CD/3B11 STA $45 (8-bit)
    if (v[1]) {                                                    // CD/3B39 `LDA $45 / BEQ`
      s[0x47] = (uint8_t)X; s[0x48] = (uint8_t)(X >> 8); s[0x49] = (uint8_t)Y; s[0x4A] = (uint8_t)(Y >> 8);   // CD/3B3D-3B3F
      for (int l = 0; l < v[1]; l++, port += 4) {                  // CD/3B49-3B57
        if (port >= 0 && port < 0x10000) s[port] = (uint8_t)(X >> 8);
        if (port + 1 >= 0 && port + 1 < 0x10000) s[port + 1] = (uint8_t)(Y >> 8);
      }
      s[0x45] = 0;                                                 // DEC $45 down to 0
    }
  }
  int cnt[2] = { n0, n1 };
  for (int sec = 0; sec < 2; sec++) {
    int c = 0;                                                     // REP #21
    for (int l = 0; l < cnt[sec]; l++) {
      int t = X + sa[sec] + c; c = t >> 16; X = t & 0xFFFF;
      if (port >= 0 && port < 0x10000) s[port] = (uint8_t)(X >> 8);
      t = Y + sb[sec] + c; c = t >> 16; Y = t & 0xFFFF;
      if (port + 1 >= 0 && port + 1 < 0x10000) s[port + 1] = (uint8_t)(Y >> 8);
      port += 4;
    }
  }
}
static void battleFxTriRaster(CtBattleHost* h, uint8_t v[6]) { battleFxTriRasterV(h, v, 0); }   // CD/3685
// CD/3DC3: A = angle a, $45 = scale angle r, $47 = radius z -- `$49 = CE:F48E[r]`, then `CE:F48E[a] LSR` times z (the
// $4217 byte) times $49 (the $4217 byte again), negated (`EOR #FF / INC A`, CD/3DF6) when a >= 80 (`TYX / BPL`).
static int battleFxProj(const uint8_t* rom, int a, int r, int z) {
  int m = ((CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + (a & 0xFF))) >> 1) * (z & 0xFF)) >> 8;
  int v = (m * CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + (r & 0xFF)))) >> 8;
  return ((a & 0x80) ? -v : v) & 0xFF;
}
// CD/28D2 (X = the object, 0/1 -- its bytes interleave): the three vertices of object X's triangle, in the ROM's order --
//   y_i = proj($CAE4/6/8 + 40, $CAE2, $CADA/C/E) + $CAD6 -> $CAEC / $CAF0 / $CAF4
//   x_i = proj($CAE4/6/8,      $CAE0, $CADA/C/E) + $CAD4 -> $CAEA / $CAEE / $CAF2        (all ,X; 8-bit adds)
static void battleFxProject(const uint8_t* rom, uint8_t* s, int X) {
  static const int yo[3] = { 0xCAEC, 0xCAF0, 0xCAF4 }, xo[3] = { 0xCAEA, 0xCAEE, 0xCAF2 };
  for (int i = 0; i < 3; i++)                                      // CD/28D2-2913
    s[yo[i] + X] = (uint8_t)(battleFxProj(rom, s[0xCAE4 + 2 * i + X] + 0x40, s[0xCAE2 + X], s[0xCADA + 2 * i + X]) + s[0xCAD6 + X]);
  for (int i = 0; i < 3; i++)                                      // CD/2916-294E
    s[xo[i] + X] = (uint8_t)(battleFxProj(rom, s[0xCAE4 + 2 * i + X], s[0xCAE0 + X], s[0xCADA + 2 * i + X]) + s[0xCAD4 + X]);
}
static int battleFxOpsQuadTri(CtBattleHost* h, int X, int op, const uint8_t* b, int* pp) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int p = *pp;
  switch (op) {
    case 0x85:                                                     // CD/2EC8: op 83's loop head, and `STZ $CA3A,X` --
      s[0xCA74 + X] = (uint8_t)(b[0] + 1);                         //   the block offset the positive ops add (CD/1675)
      s[0xCA72 + X] = (uint8_t)p; s[0xCA73 + X] = (uint8_t)(p >> 8);   // CD/2ED0-2ED4: the count byte's address
      s[0xCA3A + X] = 0;                                           // CD/2EDA
      return 0;
    case 0x86:                                                     // CD/2EDE: op 84's tail, and the offset --
      if (--s[0xCA74 + X]) {                                       //   `DEC $CA74,X / BEQ`
        *pp = s[0xCA72 + X] | (s[0xCA73 + X] << 8);                //   CD/2EE5-2EE8 back to the count byte
        s[0xCA3A + X]++;                                           //   CD/2EEA INC $CA3A,X: the next pass's blocks +1
      } else {
        s[0xCA3A + X] = 0;                                         //   CD/2EEE STZ $CA3A,X
        *pp = p - 1;                                               //   CD/2EF1-2EF4 DEY: no operand
      }
      return 0;
    case 0xC3: s[0x5D8F]++; *pp = p - 1; return 0;                 // CD/1D4D INC $5D8F; CD/1D50 DEY (no operand)
    case 0xE0: s[0xCD2D] = b[0]; return 0;                         // CD/190D -- CD/0989 skips CE/F066 (the OAM clear) while set
    case 0xBD: s[0xCAD1 + (b[0] & 1)] = (uint8_t)(b[0] >> 4); return 0;   // CD/1E36: op 8B's shape for object b&1
    case 0xD2:                                                     // CD/1AB2 `LDA $5D8A / STA $CA95 / STA $CA96 / JMP CD/1004`
      s[0xCA95] = s[0xCA96] = s[0x5D8A];
      battleFxPalReload(h);
      return 0;
    case 0xA4: {                                                   // CD/26E0 (X = b0, 16-bit): the three vertex angles and
      int o = b[0];                                                //   the three radii set; `$40 += 6`
      s[0xCAE4 + o] = b[1]; s[0xCAE6 + o] = b[2]; s[0xCAE8 + o] = b[3];
      s[0xCADA + o] = b[4]; s[0xCADC + o] = b[5]; s[0xCADE + o] = b[6];
      *pp = p + 6;
      return 0; }
    case 0xA3: {                                                   // CD/2717 (SEP #10, X = b0): object X stepped, 8-bit
      int o = b[0];                                                //   `CLC / ADC [$40],Y` each
      if (!rom) return 1;
      s[0xCAD4 + o] += b[1]; s[0xCAD6 + o] += b[2];                // Y = 1, 2
      s[0xCADA + o] += b[3]; s[0xCADC + o] += b[3]; s[0xCADE + o] += b[3];   // Y = 3: the three radii
      s[0xCAE0 + o] += b[4]; s[0xCAE2 + o] += b[5];                // Y = 4, 5: the two scale angles
      s[0xCAE4 + o] += b[6]; s[0xCAE6 + o] += b[6]; s[0xCAE8 + o] += b[6];   // Y = 6: the three vertex angles
      battleFxProject(rom, s, o);                                  // CD/277D JSR CD/28D2
      *pp = p + 6;                                                 // CD/2780-2788
      return 0; }
    case 0xA1: {                                                   // CD/2952 -> CD/3657 `TAX / STA $CC64`: object b's
      int o = b[0];                                                //   triangle ($CAEA,X ..$CAF4,X) filled as window b
      s[0xCC64] = b[0];
      uint8_t v[6] = { s[0xCAEA + o], s[0xCAEC + o], s[0xCAEE + o], s[0xCAF0 + o], s[0xCAF2 + o], s[0xCAF4 + o] };
      battleFxTriRaster(h, v);                                     // CD/367C
      return 0; }
    case 0xAC:                                                     // CD/2460: pair 0 clamped, the angle of pair 1, then
      battleFxAnglePair1(h);                                       //   CD/2466 on the segment of pair b1 into window b0
      battleFxQuadTail(h, b[0], (b[1] * 4) & 0xFF);                //   (CD/2495-249E: Y = b1*4, X = b0); `$40 += 1`
      *pp = p + 1;
      return 0;
    case 0xDA: {                                                   // CD/1937: the same head (LDX #0004 / JSR CD/1B1F) and
      if (!rom) return 1;                                          //   arms (CD/193D-196A); then a triangle -- base across
      battleFxAnglePair1(h);                                       //   point 2k+1 at +/-w, apex point 2k (CD/1976-199E) --
      int c[4]; battleFxQuadArms(rom, s, c);                       //   into window 0 always (`STZ $CC64`, CD/19A2: b0 goes
      int y = (b[1] * 4) & 0xFF;                                   //   to X at CD/1975 and is never read again)
      uint8_t v[6] = { (uint8_t)(s[0x5DA2 + y] + c[0]), (uint8_t)(s[0x5DA3 + y] + c[1]),
                       (uint8_t)(s[0x5DA2 + y] + c[2]), (uint8_t)(s[0x5DA3 + y] + c[3]), s[0x5DA0 + y], s[0x5DA1 + y] };
      s[0xCC64] = 0;                                               // CD/19A2 (and STZ $0020: DP, the NMI restores it)
      battleFxTriRaster(h, v);                                     // CD/19A8 JSR CD/367C
      *pp = p + 1;                                                 // CD/19AB-19AE
      return 0; }
  }
  return 1;
}
// ct --sweepfxquad: one op of the block above on a bare $7E page, its operand bytes `b` as if $40 = 0300; returns the $40
// the handler leaves.
int CtBattleFxOpMem(uint8_t* mem, int X, int op, const uint8_t* b) {
  static CtBattleHost scratch;
  memset(&scratch, 0, sizeof scratch);
  scratch.mem = mem;
  int p = 0x0300;
  if (battleFxOpsQuadTri(&scratch, X, op, b, &p)) return -1;
  return p & 0xFFFF;
}
// ---- Ops 88.01 / 88.02, 80.13, C4 / C5, A2 A5 A6 A7 B1 B9, D7, EA (the helpers the switch below calls) ----
// Every handler is entered as CD/16AF's `JSR ($16B5,X)` leaves it: M 8-bit, X/Y 16-bit, DB = $7E, DP = 0, B = 0,
// $43 = the slot (0 / $10), $40-$42 = the long pointer at the first operand, and the carry = 1 (the runner's `ASL A`
// of the opcode, CD/16A8; every negative op has bit 7 set).
// Program op 88 01 / 88 02 (CD/29DA -> D1/FBD2[1] = D1/FC38, [2] = D1/FC96): one window's pair of the buffer being drawn
// emptied, `FF 00` on lines 0-223 (W?L > W?R: nothing inside); pair 0 = W1, pair 1 = W2.
static void battleFxWinPairOff(uint8_t* s, int pair) {
  long b = ((s[0x7C] & 1) ? 0xC4E1 : 0xC161) + pair * 2;
  for (long x = 0; x < 0x380; x += 4) { s[b + x] = 0xFF; s[b + x + 1] = 0x00; }
}
// Program op 88 03 (CD/29DA -> D1/FBD2[3] = D1/FBDA): FC38's twin with `LDA #FF00`, the W1 pair of the buffer being
// drawn set to `00 FF` on lines 0-223 (window 1 covering the whole line). No PC action's program reaches it; ct
// --sweepfxops grades it against the ROM routine on seeded WRAM.
static void battleFxWinPairFull(uint8_t* s) {
  long b = (s[0x7C] & 1) ? 0xC4E1 : 0xC161;
  for (long x = 0; x < 0x380; x += 4) { s[b + x] = 0x00; s[b + x + 1] = 0xFF; }
}
// D1/FBCE's sub-op `sub` (0-3: FCF4 FC38 FC96 FBDA) on a bare $7E page, as CD/29DA reaches it; 0 = done, -1 = past the
// table's four entries (the ROM would jump through the code that follows it). ct --sweepfxops.
int CtBattleFxOp88Mem(uint8_t* mem, int sub) {
  switch (sub) {
    case 0: battleFxWinClear(mem); return 0;
    case 1: case 2: battleFxWinPairOff(mem, sub - 1); return 0;
    case 3: battleFxWinPairFull(mem); return 0;
    default: return -1;
  }
}
// CD/2D51-2DCA, the per-line COLDATA ramp shared by 80.00 ($45 = 4, `STZ $CD04` first), 80.0E ($45 = 4) and 80.13
// ($45 = 14): $CD04 counts down, and sixteen records up then sixteen down get CGADSUB = $45 and the B / G / R
// intensity X - $CD04 (0 on a borrow). The records are HDMA channel 5's units, so $45 = 04 is BG3's colour math, 14
// BG3's and the sprites'. Details and a disassembly pitfall: battle_fx_program_census.md, "The per-line COLDATA ramp".
static void battleFxColRamp(uint8_t* s, int a45) {
  s[0x45] = (uint8_t)a45;                                          // the caller's `LDA #nn / STA $45`
  if (s[0xCD04]) s[0xCD04]--;                                      // CD/2D51-2D56
  int a47 = s[0xCD04], x = 0, y = 0;                               // CD/2D59-2D62
  s[0x47] = (uint8_t)a47;
  for (int half = 0; half < 2; half++) {
    for (int k = 0; k < 16; k++, y += 4) {
      s[0xBB06 + y] = s[0xBB86 + y] = s[0xBC06 + y] = (uint8_t)a45;                 // CD/2D63-2D6B / 2D96-2D9E
      int v = (x >= a47) ? ((x - a47) & 0xFF) : 0;                                   // CD/2D6E-2D75 / 2DA1-2DA8
      s[0x49] = (uint8_t)v;
      s[0xBB07 + y] = (uint8_t)(v | 0x80); s[0xBB87 + y] = (uint8_t)(v | 0x40); s[0xBC07 + y] = (uint8_t)(v | 0x20);
      x = (x + (half ? -2 : 2)) & 0xFF;                            // CD/2D8A INX x2 / CD/2DBE DEX x2
    }
    if (!half) x = (x - 2) & 0xFF;                                 // CD/2D94 DEX / DEX
  }
}
// CD/1CD5-1D4C, the anchor wobble's body (C4 / C5): three angles of the slot step (`$CA81,X += 6`, `$CA80,X += 5`,
// `$CA7F,X += 2`, 8-bit), then CD/3BFD / CD/3C00 (battleFxTrig) with the amplitudes $49 $4A $4B $4C:
//   $45 = trig($CA7F + 40, $49)   $47 = trig($CA7F, $4A)
//   $CA5A,X = -((trig($CA81 + 40, $4B) + $4D + $45) & FF)   16-bit negate of B:A with B = 0 (CD/1CF2's TDC)
//   $CA5C,X = -((trig($CA80,      $4C) + $4E + $47) & FF)
// The anchor is what CD/06B4 scrolls BG3 by (battleScrollFill).
static void battleFxWobbleBody(uint8_t* s, const uint8_t* rom, int X, int a49, int a4A, int a4B, int a4C, int a4D, int a4E) {
  s[0xCA81 + X] = (uint8_t)(s[0xCA81 + X] + 6);                    // CD/1CD7-1CDD
  s[0xCA80 + X] = (uint8_t)(s[0xCA80 + X] + 5);                    // CD/1CE0-1CE6
  s[0xCA7F + X] = (uint8_t)(s[0xCA7F + X] + 2);                    // CD/1CE9-1CEF
  int a45 = battleFxTrig(rom, s[0xCA7F + X] + 0x40, a49);          // CD/1CF8-1D00 JSR CD/3BFD
  int a47 = battleFxTrig(rom, s[0xCA7F + X], a4A);                 // CD/1D04-1D0C JSR CD/3C00
  int a = (battleFxTrig(rom, s[0xCA81 + X] + 0x40, a4B) + a4D + a45) & 0xFF;   // CD/1D10-1D1E
  unsigned w = (0x10000u - (unsigned)a) & 0xFFFF;                  // CD/1D20-1D25
  s[0xCA5A + X] = (uint8_t)w; s[0xCA5B + X] = (uint8_t)(w >> 8);   // CD/1D26
  a = (battleFxTrig(rom, s[0xCA80 + X], a4C) + a4E + a47) & 0xFF;  // CD/1D2C-1D3C
  w = (0x10000u - (unsigned)a) & 0xFFFF;                           // CD/1D3E-1D43
  s[0xCA5C + X] = (uint8_t)w; s[0xCA5D + X] = (uint8_t)(w >> 8);   // CD/1D44
  s[0x45] = (uint8_t)a45; s[0x47] = (uint8_t)a47;                  // the DP locals the ROM leaves (CD/1D00, CD/1D0C)
}
// Program op C4 b (CD/1C7B): the anchor wobble around (80, 87). Every fourth frame `INC $CD28`; `$49 = $4A = $4C :=
// $CD28`, `$4B := $CD28 << 1`; b = 0 -> CD/1CBF (row 0 overrides all four), else CD/1CD5 with them. Then on an odd
// frame the low bytes of $CA5C,X and $CA5A,X are negated (M 8-bit: the high bytes stay). Two bytes long.
static void battleFxOpC4(CtBattleHost* h, int X, int b) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  s[0x4D] = 0x80; s[0x4E] = 0x87;                                  // CD/1C7B-1C81
  if (!(s[0x7C] & 3)) s[0xCD28]++;                                 // CD/1C83-1C89
  int c = s[0xCD28];                                               // CD/1C8C-1C96
  s[0x49] = s[0x4A] = s[0x4C] = (uint8_t)c; s[0x4B] = (uint8_t)(c << 1);
  if (b == 0) {                                                    // CD/1C98 LDA [$40] / BNE
    int t = 0x0D1C5B;                                              // CD/1C9C JSR CD/1CBF (row 0)
    s[0x49] = CtRomByte(rom, 0x400000L, (long)(t)); s[0x4A] = CtRomByte(rom, 0x400000L, (long)(t + 1)); s[0x4B] = CtRomByte(rom, 0x400000L, (long)(t + 2)); s[0x4C] = CtRomByte(rom, 0x400000L, (long)(t + 3));
  }
  battleFxWobbleBody(s, rom, X, s[0x49], s[0x4A], s[0x4B], s[0x4C], 0x80, 0x87);   // CD/1CA1 JSR CD/1CD5
  if (s[0x7C] & 1) {                                               // CD/1CA4-1CBB
    s[0xCA5C + X] = (uint8_t)(0 - s[0xCA5C + X]);
    s[0xCA5A + X] = (uint8_t)(0 - s[0xCA5A + X]);
  }
}
// Program op C5 b (CD/1C63): `TDC / JSR CD/1C34` = op AA's body on point 0 (CD/2436 clamps points 0-1 in place, and
// $CA5A,X / $CA5C,X := -$5DA0 / -$5DA1, 16-bit), `$4D := -$CA5A,X` and `$4E := -$CA5C,X` (8-bit: the clamped point
// back), then `BRA CD/1CBF`: row b of CD:1C5B and the wobble body, no odd-frame negation. Two bytes.
static void battleFxOpC5(CtBattleHost* h, int X, int b) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  for (int j = 0; j < 4; j++) {                                    // CD/2436 (CD/1B42 x, CD/1B50 y)
    int v = s[0x5DA0 + j], hi = (j & 1) ? 0xD4 : 0xF8;
    if (v < 0x08) v = 0x08; else if (v >= hi) v = hi;
    s[0x5DA0 + j] = (uint8_t)v;
  }
  unsigned ax = (0u - s[0x5DA0]) & 0xFFFF, ay = (0u - s[0x5DA1]) & 0xFFFF;   // CD/1C3B-1C54
  s[0xCA5A + X] = (uint8_t)ax; s[0xCA5B + X] = (uint8_t)(ax >> 8);
  s[0xCA5C + X] = (uint8_t)ay; s[0xCA5D + X] = (uint8_t)(ay >> 8);
  s[0x4D] = (uint8_t)(0 - s[0xCA5A + X]);                          // CD/1C69-1C6F
  s[0x4E] = (uint8_t)(0 - s[0xCA5C + X]);                          // CD/1C71-1C77
  int t = 0x0D1C5B + ((b << 2) & 0xFF);                            // CD/1C79 BRA CD/1CBF
  s[0x49] = CtRomByte(rom, 0x400000L, (long)(t)); s[0x4A] = CtRomByte(rom, 0x400000L, (long)(t + 1)); s[0x4B] = CtRomByte(rom, 0x400000L, (long)(t + 2)); s[0x4C] = CtRomByte(rom, 0x400000L, (long)(t + 3));
  battleFxWobbleBody(s, rom, X, s[0x49], s[0x4A], s[0x4B], s[0x4C], s[0x4D], s[0x4E]);
}
// Program op A2 o x y z (CD/278E): 3-D object o's init: $CAD4,X := x, $CAD6,X := y, the three radii := z, and the
// constants $CAE4/$CAE6/$CAE8,X := C0/15/6A, $CAE0,X = $CAE2,X := 40. Five bytes.
static void battleFxOpA2(uint8_t* s, int o, int x, int y, int z) {
  s[0xCAD4 + o] = (uint8_t)x; s[0xCAD6 + o] = (uint8_t)y;         // CD/2794-279C
  s[0xCADA + o] = s[0xCADC + o] = s[0xCADE + o] = (uint8_t)z;      // CD/27A0-27A8
  s[0xCAE4 + o] = 0xC0; s[0xCAE6 + o] = 0x15; s[0xCAE8 + o] = 0x6A;   // CD/27AB-27B7
  s[0xCAE0 + o] = s[0xCAE2 + o] = 0x40;                            // CD/27BA-27BF
}
// Program ops A5 k / A6 k (CD/2690 / CD/26C0): the 3-D object block $CAD4..$CAFD (42 bytes) saved to / restored from
// $CB0E + CD:26B0[k] (0000 002A 0054 007E 00A8 00D2 00FC 0126). Two bytes each.
static void battleFxObjBlock(uint8_t* s, const uint8_t* rom, int k, int restore) {
  int ix = (k << 1) & 0xFF;
  int off = CtRomByte(rom, 0x400000L, (long)(0x0D26B0 + ix)) | (CtRomByte(rom, 0x400000L, (long)(0x0D26B0 + ix + 1)) << 8);
  for (int y = 0; y < 0x2A; y++) {
    long a = 0xCAD4 + y, b = (0xCB0E + off + y) & 0xFFFF;
    if (restore) s[a] = s[b]; else s[b] = s[a];
  }
}
// Program op A7 o a b c (CD/2660): object o's rotation $CAF6/$CAF8/$CAFA,X := a/b/c, `STZ $CAD8,X`, $CAFC,X := FF.
// Five bytes.
static void battleFxOpA7(uint8_t* s, int o, int a, int b, int c) {
  s[0xCAF6 + o] = (uint8_t)a; s[0xCAF8 + o] = (uint8_t)b; s[0xCAFA + o] = (uint8_t)c;   // CD/2666-2674
  s[0xCAD8 + o] = 0;                                               // CD/2677
  s[0xCAFC + o] = 0xFF;                                            // CD/267A-267C
}
// Program op D7 b (CD/19E5): the slot's point stepped by its own random steps.
//   b bit 7: six random bytes (CD/0B16 `ADC $7C / TAX / LDA $C0FE00,X`, AND #1F) into $CA7A..$CA7F,X. The ADC takes the
//     A and carry the previous one left: first A = b and C = 1 (the runner's ASL), then the byte just stored.
//   else: i = (b & 0B) + $43, `$45 := $CA7A,i`, and b bit 6: `$CA60,X += $45`, `$45 := $CA7D,i`, `$CA5E,X += $45`
//     (X = $43, 16-bit); else the same with subtracts.
//   Note: the 16-bit reads of $45 take $46 as their high byte; D7 stores only $45, so $46 is whatever the last writer
//   of the direct page left there (read here from the WRAM image). Two bytes.
static void battleFxOpD7(CtBattleHost* h, int X, int b) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  if (b & 0x80) {                                                  // CD/19E7 BMI -> CD/1A14
    int a = b, c = 1;
    for (int i = 0; i < 6; i++) {                                  // CD/1A14-1A4F
      int t = a + s[0x7C] + c; c = t >> 8;                         // CD/0B16 ADC $7C
      a = CtRomByte(rom, 0x400000L, (long)(ROM_FX_RNG_TBL + (t & 0xFF))) & 0x1F;                 // CD/0B19 LDA $C0FE00,X / AND #1F
      s[0xCA7A + X + i] = (uint8_t)a;
    }
    return;
  }
  int i = ((b & 0x0B) + X) & 0xFF;                                 // CD/19E9-19EE
  int y = s[0xCA60 + X] | (s[0xCA61 + X] << 8), x = s[0xCA5E + X] | (s[0xCA5F + X] << 8);
  s[0x45] = s[0xCA7A + i];                                         // CD/19EF-19F2
  int d = s[0x45] | (s[0x46] << 8);
  y = (b & 0x40) ? y + d : y - d;                                  // CD/2E13 ADC / CD/2E78 SBC
  s[0x45] = s[0xCA7D + i];                                         // CD/19FF-1A02 / CD/1A0C-1A0F
  d = s[0x45] | (s[0x46] << 8);
  x = (b & 0x40) ? x + d : x - d;                                  // CD/2E4D ADC / CD/2E3C SBC
  s[0xCA60 + X] = (uint8_t)y; s[0xCA61 + X] = (uint8_t)(y >> 8);
  s[0xCA5E + X] = (uint8_t)x; s[0xCA5F + X] = (uint8_t)(x >> 8);
}
// ---- Ops A8 BA BC BE: the 3-D objects rotated in space ----
// (disasm/notes/battle_fx_program_census.md, "The 3-D objects".) The object block $CAD4.. that A2/A7/A3/A5/A6/B1 keep
// interleaves its bytes (object 0 at the even address, object 1 at the odd one). DP $00-$2A is the battle NMI's
// scratch, so of the direct page only $45-$51 outlive a handler; they are written below as the ROM leaves them.
#define ROM_FX_MODEL_TBL       0x11EC5Fu   /* D1:EC5F[$4F + i*4]: a spin model's vertex i (x, y, z) (CD/1EFE) */
// CD/3D90 (A = angle a, $47 = radius r; `PHX / TAX / BPL`): `CE:F48E[a] LSR` times r, the $4217 byte, negated
// (`EOR #FF / INC A`) when a >= 80.
static int battleFxRadial(const uint8_t* rom, int a, int r) {
  int v = ((CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + (a & 0xFF))) >> 1) * (r & 0xFF)) >> 8;
  return ((a & 0x80) ? -v : v) & 0xFF;
}
// CD/3C58 (A = angle a, Y = value y, X and Y 8-bit) and its callers' `LDA $4217 / BCC / EOR #FF / INC A`: CE:F48E[a]
// times |y|, the product's high byte negated when exactly one of a >= 80 and y < 0 holds. CD/3C55 is the same after
// `CLC / ADC #40`.
static int battleFxRotMul(const uint8_t* rom, int a, int y) {
  a &= 0xFF; y &= 0xFF;
  int m = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + a)) * ((y & 0x80) ? ((y ^ 0xFF) + 1) & 0xFF : y)) >> 8;
  return (((a & 0x80) != 0) != ((y & 0x80) != 0)) ? (-m) & 0xFF : m;
}
// CD/3C8F (X/Y 8-bit): the point ($CB06, $CB08, $CB0A) = (x, y, z) turned by the angle $4B about y, then $49 about x,
// then $4D about z, all 8-bit; the formulas are in the dossier. $47 is left as the last product, S(c, y').
static void battleFxRotate(const uint8_t* rom, uint8_t* s) {
  int a = s[0x49], b = s[0x4B], c = s[0x4D], x = s[0xCB06], y = s[0xCB08], z = s[0xCB0A], t;
  t = battleFxRotMul(rom, b + 0x40, x);                            // CD/3C8F-3CA0
  s[0xCAFE] = (uint8_t)(battleFxRotMul(rom, b, z) + t);            // CD/3CA2-3CB6
  s[0xCB00] = (uint8_t)y;                                          // CD/3CB9-3CBC
  t = battleFxRotMul(rom, b, (-x) & 0xFF);                         // CD/3CBF-3CD4
  s[0xCB02] = (uint8_t)(battleFxRotMul(rom, b + 0x40, z) + t);     // CD/3CD6-3CEA
  t = battleFxRotMul(rom, a, s[0xCB02]);                           // CD/3CED-3CFE
  s[0xCB00] = (uint8_t)(battleFxRotMul(rom, a + 0x40, y) - t);     // CD/3D00-3D14 (Y = the old $CB00 = y)
  t = battleFxRotMul(rom, a, y);                                   // CD/3D17-3D25
  s[0xCB02] = (uint8_t)(battleFxRotMul(rom, a + 0x40, s[0xCB02]) + t);   // CD/3D27-3D3B
  int y1 = s[0xCB00];
  t = battleFxRotMul(rom, c, s[0xCAFE]);                           // CD/3D3E-3D4F
  s[0xCB00] = (uint8_t)(battleFxRotMul(rom, c + 0x40, y1) + t);    // CD/3D51-3D65 (Y = y1)
  t = battleFxRotMul(rom, c, y1);                                  // CD/3D68-3D76
  s[0x47] = (uint8_t)t;
  s[0xCAFE] = (uint8_t)(battleFxRotMul(rom, c + 0x40, s[0xCAFE]) - t);   // CD/3D78-3D8C
}
// Program op A8 o dx dy dz dr da db dc ds (CD/27CA, X = o, 8-bit): object o stepped (position, the three radii, the
// rotation, the scale; `CLC / ADC [$40],Y` each), then CD/2843 and `$40 += 8`: ten bytes. CD/2843 projects each
// vertex i (radius $CADA+2i, angle $CAE4+2i) through CD/28A1 and CD/3C8F into $CAEA+4i / $CAEC+4i (8-bit stores:
// $CB07/$CB09/$CB0B keep their high bytes). Op A1 draws what this leaves.
static void battleFxOpA8(CtBattleHost* h, const uint8_t* b) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  int o = b[0];
  s[0xCAD4 + o] += b[1]; s[0xCAD6 + o] += b[2]; s[0xCAD8 + o] += b[3];   // CD/27D1-27ED (Y = 1, 2, 3)
  s[0xCADA + o] += b[4]; s[0xCADC + o] += b[4]; s[0xCADE + o] += b[4];   // CD/27EF-2807 (Y = 4)
  s[0xCAF6 + o] += b[5]; s[0xCAF8 + o] += b[6]; s[0xCAFA + o] += b[7];   // CD/280B-2825 (Y = 5, 6, 7)
  s[0xCAFC + o] += b[8];                                                  // CD/2829-282F (Y = 8)
  for (int i = 0; i < 3; i++) {                                    // CD/2843-28A0
    s[0x47] = s[0xCADA + 2 * i + o];
    int ang = s[0xCAE4 + 2 * i + o];
    s[0xCB08] = (uint8_t)battleFxRadial(rom, ang + 0x40, s[0x47]); // CD/28A3-28A9
    s[0xCB06] = (uint8_t)battleFxRadial(rom, ang, s[0x47]);        // CD/28AC-28B0
    s[0xCB0A] = s[0xCAD8 + o];                                     // CD/28B3-28B6
    s[0x49] = s[0xCAF6 + o]; s[0x4B] = s[0xCAF8 + o]; s[0x4D] = s[0xCAFA + o];   // CD/28B9-28C6
    battleFxRotate(rom, s);                                        // CD/28CD JSR CD/3C8F
    s[0xCAEA + 4 * i + o] = (uint8_t)(s[0xCAFE] + s[0xCAD4 + o]);  // CD/284E-2855 / 286D-2874 / 288C-2893
    s[0xCAEC + 4 * i + o] = (uint8_t)(s[0xCB00] + s[0xCAD6 + o]);  // CD/2858-285F / 2877-287E / 2896-289D
  }
}
// Program op BC o da db dc dz (CD/1E45, X = o): the rotation and $CAD8 stepped (8-bit adds). Six bytes. No projection:
// BE/BA draw with them.
static void battleFxOpBC(uint8_t* s, const uint8_t* b) {
  int o = b[0];
  s[0xCAF6 + o] += b[1]; s[0xCAF8 + o] += b[2]; s[0xCAFA + o] += b[3]; s[0xCAD8 + o] += b[4];   // CD/1E4B-1E6F
}
// CD/211B (A = a coordinate v, $47 = the centre c, $21 = the scale): v pulled toward c by $21/256. d = v - c into $49;
// d >= 0: c + (d * $21 >> 8), else c - (|d| * $21 >> 8), 16-bit into $4B, the low byte returned.
static int battleFxScale(uint8_t* s, int v, int scale) {
  int c = s[0x47], d = v - c;
  s[0x45] = (uint8_t)v; s[0x46] = 0; s[0x48] = 0;                  // CD/211B-2120
  s[0x49] = (uint8_t)d; s[0x4A] = (uint8_t)((unsigned)(d & 0xFFFF) >> 8);   // CD/2122-2127 (16-bit)
  int m = ((d < 0 ? -d : d) * (scale & 0xFF)) >> 8;                // CD/2131-2140 / CD/2155-2162 ($4217)
  int r = (d < 0 ? c - m : c + m) & 0xFFFF;                        // CD/2144-214B / CD/2166-216B
  s[0x4B] = (uint8_t)r; s[0x4C] = (uint8_t)(r >> 8);
  return r & 0xFF;
}
// Program ops BA o / BE o (CD/1E91 / CD/1E27): the spin of object o around a model. BE: $4F := 20, $51 := $CAD8,X. BA:
// $4F := o << 4, `STZ $51`, then the rotation stepped. Both then project the model D1:EC5F's three vertices through
// CD/3C8F into $CAEA+4i / $CAEC+4i and `JMP CD/2173` (op AE's body): the vertices pulled toward the centre by the scale
// $CAFC (CD/211B) and the triangle filled into window o & 1 of the buffer being drawn (CD/367C). Two bytes each.
static void battleFxSpin(CtBattleHost* h, int o, int b) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  for (int i = 0; i < 3; i++) {                                    // CD/1EAA-1EF1
    int t = ROM_FX_MODEL_TBL + ((i * 4 + s[0x4F]) & 0xFF);         // CD/1EF8-1EFD
    s[0xCB06] = CtRomByte(rom, 0x400000L, (long)(t)); s[0xCB07] = 0;                             // CD/1EFE-1F03
    s[0xCB08] = CtRomByte(rom, 0x400000L, (long)(t + 1)); s[0xCB09] = 0;                         // CD/1F06-1F0B
    s[0xCB0A] = (uint8_t)(CtRomByte(rom, 0x400000L, (long)(t + 2)) + s[0x51]); s[0xCB0B] = 0;    // CD/1F0E-1F16
    s[0x49] = s[0xCAF6 + o]; s[0x4A] = 0;                          // CD/1F1B-1F1F
    s[0x4B] = s[0xCAF8 + o]; s[0x4C] = 0;                          // CD/1F21-1F25
    s[0x4D] = s[0xCAFA + o]; s[0x4E] = 0;                          // CD/1F27-1F2B
    battleFxRotate(rom, s);                                        // CD/1F35 JSR CD/3C8F
    s[0xCAEA + 4 * i + o] = (uint8_t)(s[0xCAFE] + s[0xCAD4 + o]);  // CD/1EAE-1EB5 / 1EC7-1ECE / 1EE0-1EE7
    s[0xCAEC + 4 * i + o] = (uint8_t)(s[0xCB00] + s[0xCAD6 + o]);  // CD/1EB8-1EBF / 1ED1-1ED8 / 1EEA-1EF1
  }
  int w = b & 1, sc = s[0xCAFC + w];                               // CD/2173-217E
  s[0xCC64] = (uint8_t)w;
  uint8_t v[6];
  s[0x47] = s[0xCAD4 + w];                                         // CD/2180-2183
  v[0] = (uint8_t)battleFxScale(s, s[0xCAEA + w], sc);             // CD/2185-218B
  v[2] = (uint8_t)battleFxScale(s, s[0xCAEE + w], sc);             // CD/218D-2193
  v[4] = (uint8_t)battleFxScale(s, s[0xCAF2 + w], sc);             // CD/2195-219B
  s[0x47] = s[0xCAD6 + w];                                         // CD/219D-21A0
  v[1] = (uint8_t)battleFxScale(s, s[0xCAEC + w], sc);             // CD/21A2-21A8
  v[3] = (uint8_t)battleFxScale(s, s[0xCAF0 + w], sc);             // CD/21AA-21B0
  v[5] = (uint8_t)battleFxScale(s, s[0xCAF4 + w], sc);             // CD/21B2-21B8
  battleFxTriRaster(h, v);                                         // CD/21BD JMP CD/367C
}
static void battleFxOpBA(CtBattleHost* h, int b) {
  uint8_t* s = h->mem;
  s[0x4F] = (uint8_t)(b << 4); s[0x51] = 0;                        // CD/1E94-1E9C
  s[0xCAF8 + b]++; s[0xCAF6 + b] += 2; s[0xCAFA + b]++;            // CD/1E9E-1EA7
  battleFxSpin(h, b, b);
}
static void battleFxOpBE(CtBattleHost* h, int b) {
  uint8_t* s = h->mem;
  s[0x4F] = 0x20; s[0x51] = s[0xCAD8 + b];                         // CD/1E2A-1E31
  battleFxSpin(h, b, b);
}
// ---- Program ops D0 D1 D3 D4 D5 D6 DF E7 E8 E9 EE F0 F4 ----
// (romdis.py 0D1A51-0D1AE0, 0D1805-0D18C1, 0D1913 + 11F474-11F4BF, 11FB68-11FBCD, 11EDCD-11EE98, 11EBFF-11EC5E.) Entered as
// CD/16A6 leaves them (M 8-bit, X/Y 16-bit, B = 0, DB = $7E, carry = 1 from CD/16A8's ASL); `p` = $40 = the first
// operand. ct --sweepfxmisc grades them against the ROM's handlers at every site the 148 programs hold. The
// direct-page locals $45-$4A they leave are written too: the NMI restores only $00-$2A, so these outlive the frame, and
// op D7's 16-bit step reads $46.
// CD/1A51, the branch back of D5 / D6 (op A9's CD/2520 is the same code): `$45 := d`, `$46 := 0` (16-bit), then
// `$40 -= $45`: the post-INY lands on op + 2 - d.
static uint32_t battleFxBranchBack(uint8_t* s, int d, uint32_t p) {
  s[0x45] = (uint8_t)d; s[0x46] = 0;
  return (p - (uint32_t)d) & 0xFFFFu;
}
static int battleFxOpsMisc(CtBattleHost* h, int X, int op, int* pp) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return 1;
  uint32_t p = (uint32_t)*pp;
  #define MB(i) CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + ((p + (uint32_t)(i)) & 0xFFFFu)))
  switch (op) {
    case 0xD0: case 0xD1: {
      // Computed jump. D0 (CD/1ACB): the flag $5D80,b's low nibble times 2; D1 (CD/1ABE): its high nibble times 2.
      // CD/1AD4: entry k of the word table right after the index byte, minus 1 (the post-INY lands on it). Nothing
      // bounds the nibble: the table is whatever follows (the anim script writes the flags, e.g. program 4E's $5D8B / $5D8D).
      int v = s[0x5D80 + MB(0)];
      int y = ((op == 0xD0) ? ((v & 0x0F) << 1) : ((v & 0xF0) >> 3)) + 1;
      *pp = (int)(((MB(y) | (MB(y + 1) << 8)) - 1) & 0xFFFF);
      return 0; }
    case 0xD3: {                                                   // CD/1A9C: X = b; `$CAA4,X + $5D8C` (8-bit, the carry
      int o = MB(0);                                               //   dropped), `CMP $5D8E / BCC` keeps it, else := $5D8E
      int a = (s[0xCAA4 + o] + s[0x5D8C]) & 0xFF;
      if (a >= s[0x5D8E]) a = s[0x5D8E];
      s[0xCAA4 + o] = (uint8_t)a;
      return 0; }
    case 0xD4: {                                                   // CD/1A8B: X = b; `$CAA4,X - $5D89`, a borrow -> TDC (0)
      int o = MB(0), a = s[0xCAA4 + o] - s[0x5D89];
      s[0xCAA4 + o] = (uint8_t)(a < 0 ? 0 : a);
      return 0; }
    case 0xD5:                                                     // CD/1A7A: X = b0; $CAA4,X == 0 -> `LDY $40 / INY / STY
      if (s[0xCAA4 + MB(0)] == 0) *pp = (int)p + 1;                //   $40` (three bytes), else JMP CD/1A51 by b1
      else *pp = (int)battleFxBranchBack(s, MB(1), p);
      return 0;
    case 0xD6:                                                     // CD/1A66: the same while $CAA4,X != $5D8E
      if (s[0xCAA4 + MB(0)] == s[0x5D8E]) *pp = (int)p + 1;
      else *pp = (int)battleFxBranchBack(s, MB(1), p);
      return 0;
    case 0xF0: s[0xCAA4 + MB(0)] = s[0x5D8F]; return 0;            // CD/182A: X = b; `LDA $5D8F / STA $CAA4,X`
    case 0xE9: s[0xCD39] = (uint8_t)(s[0xCD39] + MB(0)); return 0; // CD/1879 -> D1/FB68: `$CD39 += [$40]`
    case 0xEB: {
      // CD/185F -> D1/EFE3: a ring of 106 point pairs around point 0 + its offset, into the line records $C15D.. (8 bytes a
      // step: x at +0 / +4, y at +2 / +6, 16-bit). `$CD3A += [$40]`, the radius $4B = $4D = 60 - $CD3A; the centre $4F =
      // $CA5A + $CA5E, $51 = $CA5C + $CA60. The angles start at $47 = $7C * 2 (x) and $45 = $7C * 4 (y), one step a pair:
      // CE:F48E[angle] * radius >> 8, negated for an angle >= 80, sign-extended before the centre is added. $48 / $46 take
      // the accumulator's hidden byte (`TAX / STX`), 00 here.
      int r = 0;
      s[0x47] = (uint8_t)(s[0x7C] << 1); s[0x48] = 0;              // D1/EFE3-EFE7 LDA $7C / ASL A / TAX / STX $47
      s[0x45] = (uint8_t)(s[0x7C] << 2); s[0x46] = 0;              // D1/EFE9-EFEB ASL A / TAX / STX $45
      s[0xCD3A] = (uint8_t)(s[0xCD3A] + MB(0));                    // D1/EFED-EFF3 CLC / ADC [$40]
      r = (0x60 - s[0xCD3A]) & 0xFF; s[0x4B] = s[0x4D] = (uint8_t)r;   // D1/EFF6-EFFE
      unsigned cx = (unsigned)(s[0xCA5A] | (s[0xCA5B] << 8)) + (unsigned)(s[0xCA5E] | (s[0xCA5F] << 8));   // D1/F002-F009
      unsigned cy = (unsigned)(s[0xCA5C] | (s[0xCA5D] << 8)) + (unsigned)(s[0xCA60] | (s[0xCA61] << 8));   // D1/F00B-F012
      s[0x4F] = (uint8_t)cx; s[0x50] = (uint8_t)(cx >> 8); s[0x51] = (uint8_t)cy; s[0x52] = (uint8_t)(cy >> 8);
      for (unsigned y = 0; y != 0x350; y += 8) {                   // D1/F017 TAY .. F078 CPY #0350 / BNE
        for (int k = 0; k < 2; k++) {                              // x from $47 (F019-F05D -> F07E), y from $45 (-> F0E9)
          int ang = k ? s[0x45] : s[0x47];
          int hi = ((unsigned)CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + ang)) * (unsigned)r) >> 8;   // STA $4202 / $4203 / LDA $4217
          if (ang & 0x80) hi = (-hi) & 0xFF;                       // EOR #FF / INC A
          unsigned v = (unsigned)((hi & 0x80) ? (0xFF00 | hi) : hi) + (k ? cy : cx);   // BPL / ORA #FF00 / ADC $4F|$51
          long o = 0xC15D + (long)y + (k ? 2 : 0);                 // STA $C15D,Y / $C161,Y (x), $C15F,Y / $C163,Y (y)
          s[o] = s[o + 4] = (uint8_t)v; s[o + 1] = s[o + 5] = (uint8_t)(v >> 8);
        }
        s[0x45]++; s[0x47]++;                                      // D1/F069 INC $45 / INC $47
      }
      return 0; }
    case 0xE8: {
      // CD/1874 -> D1/FB72: the horizontal band. `$CD38 += b`; $49 := $CD39, $4A := $CD39 ^ FF; lines 6A - $CD38 ..
      // 6A + $CD38 - 1 of the buffer being drawn get W1 = [$CD39, ~$CD39]. Note: the index is 16-bit and the store is
      // `STA abs,X` with DB = $7E, so a band whose start lies past its end ($CD38 > 6A) runs X round through $7F, as here.
      s[0xCD38] = (uint8_t)(s[0xCD38] + MB(0));                    // D1/FB72-FB78
      s[0x49] = s[0xCD39]; s[0x4A] = (uint8_t)(s[0xCD39] ^ 0xFF);  // D1/FB7B-FB82
      int c = s[0xCD38];
      unsigned x = (unsigned)((0x6A - c) & 0xFF) << 2, end = (unsigned)((c + 0x6A) & 0xFF) << 2;   // D1/FB84-FB9E
      s[0x45] = (uint8_t)end; s[0x46] = (uint8_t)(end >> 8);
      long base = (s[0x7C] & 1) ? 0xC4E1 : 0xC161;                 // D1/FBA4-FBA9
      while (x != end) {                                           // D1/FBA0 CPX $45 / BEQ, D1/FBB4 / FBC6 CPX $45 / BNE
        s[(base + (long)x) & 0x1FFFF] = s[0x49]; s[(base + (long)x + 1) & 0x1FFFF] = s[0x4A];
        x = (x + 4) & 0xFFFF;
      }
      return 0; }
    case 0xE7: {
      // CD/187E: the split. `$CA92 := 3` (CD/06B4's variant 3 this frame), $CC95 := b (BG3 takes the records when it is
      // nonzero). b >= 0: $CD37 += b; b = FF: $CD37 kept; any other negative b: `STZ $CD37` first. Then $45 := $CD37 and
      // $47 := -$CD37 (16-bit) into 32 records of each half ($0A00,X / $0A80,X): the upper half of the screen shifts one
      // way, the lower half the other.
      int b = MB(0);
      s[0xCA92] = 3; s[0xCC95] = (uint8_t)b;                       // CD/187E-1885
      int a = b;
      if (b & 0x80) { if (b != 0xFF) s[0xCD37] = 0; a = 0; }       // CD/1888-1891
      int v = (a + s[0xCD37]) & 0xFF;                              // CD/1892-1896
      s[0xCD37] = (uint8_t)v;
      unsigned n = (0x10000u - (unsigned)v) & 0xFFFF;              // CD/189D-18A0 `EOR #FFFF / INC A`
      s[0x45] = (uint8_t)v; s[0x46] = 0; s[0x47] = (uint8_t)n; s[0x48] = (uint8_t)(n >> 8);
      for (int x = 0; x < 0x80; x += 4) {                          // CD/18A5-18BC
        s[0x0A00 + x] = (uint8_t)v; s[0x0A01 + x] = 0; s[0x0A02 + x] = 0; s[0x0A03 + x] = 0;
        s[0x0A80 + x] = (uint8_t)n; s[0x0A81 + x] = (uint8_t)(n >> 8); s[0x0A82 + x] = 0; s[0x0A83 + x] = 0;
      }
      return 0; }
    case 0xDF: {
      // CD/1913 -> D1/F47C: the anchor jitter. Two random bytes (D1/F474 `ADC $7C / TAX / LDA $C0FE00,X`; the first call
      // meets CD/16A8's C = 1, the second the carry of the ADC before it), masked by b2, plus b0 / b1 into $45 / $47; then
      // the slot's anchor $CA5A,X := -$45, $CA5C,X := -$47 (16-bit): BG3 around (b0, b1) shaken by up to b2. `$40 += 2`.
      int b0 = MB(0), b1 = MB(1), b2 = MB(2);
      s[0x49] = (uint8_t)b2;                                       // D1/F47C-F481
      int t = b2 + s[0x7C] + 1;                                    // D1/F483 -> F474
      int a = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_RNG_TBL + (t & 0xFF))) & b2) + b0;        // D1/F486-F489
      s[0x45] = (uint8_t)a;
      t = (a & 0xFF) + s[0x7C] + (a >> 8);                         // D1/F490 -> F474, the carry of F489
      int a2 = ((CtRomByte(rom, 0x400000L, (long)(ROM_FX_RNG_TBL + (t & 0xFF))) & b2) + b1) & 0xFF;   // D1/F493-F496
      s[0x47] = (uint8_t)a2;
      unsigned ax = (0x10000u - s[0x45]) & 0xFFFF, ay = (0x10000u - (unsigned)a2) & 0xFFFF;   // D1/F49C-F4B3
      s[0xCA5A + X] = (uint8_t)ax; s[0xCA5B + X] = (uint8_t)(ax >> 8);
      s[0xCA5C + X] = (uint8_t)ay; s[0xCA5D + X] = (uint8_t)(ay >> 8);
      *pp = (int)p + 2;                                            // D1/F4B9-F4BD
      return 0; }
    case 0xEE: {
      // CD/1850 -> D1/EDCD: the window around point 0, growing a pixel a call.
      //   b == 0: W1 = [$5DA0 - $CD3A, $5DA0 + $CD3A] (clamped 0..FF) on lines 0..211 of the drawn buffer; `INC $CD3A`
      //           while < 8.
      //   b != 0: lines $5DA1 - $CD3B .. $5DA1 + $CD3B (clamped 0..D4) get W2 = full width (FF00); `INC $CD3B` while < 9.
      //           The same 16-bit index round through $7F as op E8 when the start is past the end.
      long odd = s[0x7C] & 1;
      if (MB(0) == 0) {
        int l = s[0x5DA0] - s[0xCD3A], r = s[0x5DA0] + s[0xCD3A];  // D1/EDD1-EDE8
        if (l < 0) l = 0;
        if (r > 0xFF) r = 0xFF;
        s[0x45] = (uint8_t)l; s[0x46] = (uint8_t)r;
        if (s[0xCD3A] < 8) s[0xCD3A]++;                            // D1/EDEA-EDF1
        long base = odd ? 0xC4E1 : 0xC161;                         // D1/EDFF-EE2D
        for (int k = 0; k < 4; k++)
          for (int x = 0; x < 0xD4; x += 4) { s[base + k * 0xD4 + x] = (uint8_t)l; s[base + k * 0xD4 + x + 1] = (uint8_t)r; }
      } else {
        int l = s[0x5DA1] - s[0xCD3B], r = s[0x5DA1] + s[0xCD3B];  // D1/EE33-EE4E
        if (l < 0) l = 0;
        if (r > 0xFF || r >= 0xD4) r = 0xD4;
        if (s[0xCD3B] < 9) s[0xCD3B]++;                            // D1/EE50-EE57
        unsigned x = (unsigned)l << 2, end = (unsigned)r << 2;     // D1/EE5A-EE6A
        s[0x45] = (uint8_t)end; s[0x46] = (uint8_t)(end >> 8);
        long base = odd ? 0xC4E3 : 0xC163;
        while (x != end) {                                         // D1/EE6C-EE93
          s[(base + (long)x) & 0x1FFFF] = 0x00; s[(base + (long)x + 1) & 0x1FFFF] = 0xFF;
          x = (x + 4) & 0xFFFF;
        }
      }
      return 0; }
    case 0xF4: {
      // CD/1805 -> D1/EBFF: the swaying beam. The sway is CE:F48E[$7C] * 28 >> 8, negated when $7C >= 80; quad n = b's
      // corners: top (sway + B0, 0) and (sway + D0, 0), bottom ($5DA0 - 10, $5DA1) and ($5DA0 + 10, $5DA1), then
      // `JSL D1/F9AF` with X = n: rasterized as window n.
      int n = MB(0), c = s[0x7C];
      int v = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + c)) * 0x28) >> 8;              // D1/EBFF-EC16 / EC1C-EC29 ($4202 = 28, $4203 = sine)
      if (c & 0x80) v = (-v) & 0xFF;                               // D1/EC2D-EC2F
      int a = (v + 0xB0) & 0xFF;                                   // D1/EC30-EC33
      s[0xCD0D + n] = (uint8_t)a; s[0xCD0F + n] = 0;
      s[0xCD11 + n] = (uint8_t)(a + 0x20); s[0xCD13 + n] = 0;      // D1/EC39-EC3F
      a = (s[0x5DA0] - 0x10) & 0xFF;                               // D1/EC42-EC4E
      s[0xCD15 + n] = (uint8_t)a; s[0xCD19 + n] = (uint8_t)(a + 0x20);
      s[0xCD17 + n] = s[0xCD1B + n] = s[0x5DA1];                   // D1/EC51-EC57
      battleFxRaster(h, n);                                        // D1/EC5A JSL D1/F9AF
      return 0; }
  }
  #undef MB
  return 1;
}
// ---- Ops 80.04 80.05 80.12, AF, B3, B8, E3 (entry state as above: M 8-bit, X/Y 16-bit, B = 0, DB = $7E) ----
// None moves $40: every one is two bytes (the runner's INY pair), 80's sub-op included.
// Op 80 04 (CD/2A4A -> CD:2A51[4] = CD/2CDC): the $380 bytes $C15D..$C4DC (buffer A's line records from the one before
// line 0, the table op B3 writes) zeroed, then `STZ $CC90` (op 8F's wave phase).
// Op 80 05 (CD/2CB3): object 0's triangle rotated one vertex (8-bit, absolute: object 1's bytes stay): (x2,y2) :=
// (x1,y1), (x1,y1) := (x0,y0), (x0,y0) := the old (x2,y2).
// Op 80 12 (CD/2B12): bound point 0's y clamped to 31..D4.
static void battleFxOp80Tri(uint8_t* s, int sub) {
  if (sub == 0x04) {
    memset(s + 0xC15D, 0, 0x380);                                  // CD/2CDC-2CED
    s[0xCC90] = 0;                                                 // CD/2CF1
  } else if (sub == 0x05) {
    uint8_t x2 = s[0xCAF2], y2 = s[0xCAF4];                        // CD/2CB3-2CBA
    s[0xCAF2] = s[0xCAEE]; s[0xCAF4] = s[0xCAF0];                  // CD/2CBB-2CC6
    s[0xCAEE] = s[0xCAEA]; s[0xCAF0] = s[0xCAEC];                  // CD/2CC7-2CD2
    s[0xCAEC] = y2; s[0xCAEA] = x2;                                // CD/2CD3-2CDA
  } else {                                                         // 0x12
    int v = s[0x5DA1];
    if (v < 0x31) v = 0x31; else if (v >= 0xD4) v = 0xD4;         // CD/2B12-2B21
    s[0x5DA1] = (uint8_t)v;                                        // CD/2B23
  }
}
// Program op E3 o (CD/18DF): object o's triangle from the script's bound points 0-2 (x0 x1 x2 := $5DA0 $5DA2 $5DA4,
// y0 y1 y2 := $5DA1 $5DA3 $5DA5).
static void battleFxTriFrom(uint8_t* s, int o, int xa, int xb, int xc, int ya, int yb, int yc) {
  s[0xCAEA + o] = s[xa]; s[0xCAEE + o] = s[xb]; s[0xCAF2 + o] = s[xc];
  s[0xCAEC + o] = s[ya]; s[0xCAF0 + o] = s[yb]; s[0xCAF4 + o] = s[yc];
}
// Program op AF o (CD/20F3): the same from the three PC seats' feet, x := $1D0C..$1D0E, y := $1D23..$1D25, whoever
// stands there (an absent seat's bytes are its formation point, staged once by CC/E941). The port keeps $1D0C+c /
// $1D23+c in h->mvLiveX/Y[c] (the movers' one live copy; the WRAM bytes belong to the field's page, see
// battleTechBootRecords), so a live host reads them there, as the other readers of $1D0C do; a bare page reads WRAM.
static void battleFxOpAF(CtBattleHost* h, int o) {
  uint8_t* s = h->mem;
  for (int i = 0; i < 3; i++) {
    s[0xCAEA + o + 4 * i] = h->mvInited ? (uint8_t)BT_LIVEX(h, i) : s[0x1D0C + i];   // CD/20F6-2105
    s[0xCAEC + o + 4 * i] = h->mvInited ? (uint8_t)BT_LIVEY(h, i) : s[0x1D23 + i];   // CD/2108-2117
  }
}
// Program op B8 o (CD/1F47 `LDA [$40] / JSR CD/3924`): op A1's head with the fill CD/3952, the right triangle on the
// hypotenuse 0-1 and the band above it (battleFxTriRasterV's `wedge`), into window `o & 1` of the buffer being drawn.
static void battleFxOpB8(CtBattleHost* h, int o) {
  uint8_t* s = h->mem;
  s[0xCC64] = (uint8_t)o;                                          // CD/3925
  uint8_t v[6] = { s[0xCAEA + o], s[0xCAEC + o], s[0xCAEE + o], s[0xCAF0 + o], s[0xCAF2 + o], s[0xCAF4 + o] };   // CD/392B-3947
  battleFxTriRasterV(h, v, 1);                                     // CD/394D JSR CD/3952
}
// Program op B3 b (CD/1FC8): a per-line scroll table in buffer A's records, two lines a pass. The operand is read and
// lost (`STA $45` is overwritten by `STX $45` before anything reads it). $49 := $CA5C + $CA60 (slot 0's anchor y +
// offset y), $45 := $7C, $47 := ($7C << 2) & FF; 106 passes (Y = 0..$350 by 8):
//   $C15D,Y = $C161,Y := CE:F48E[$47] * 32 >> 8, negated when $47 >= 80, sign-extended
//   $C15F,Y = $C163,Y := (CE:F48E[$45] * 0F >> 8, negated when $45 >= 80) + 20, sign-extended, + $49
//   `INC $45 / INC $47` (8-bit)
// The words are what HDMA channel 3 ($2111/$2112, BG3 H/V scroll) reads when the preset 87 0A points it at $C161.
static void battleFxOpB3(CtBattleHost* h) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  unsigned b49 = ((unsigned)(s[0xCA5C] | (s[0xCA5D] << 8)) + (unsigned)(s[0xCA60] | (s[0xCA61] << 8))) & 0xFFFF;   // CD/1FCC-1FD5
  s[0x49] = (uint8_t)b49; s[0x4A] = (uint8_t)(b49 >> 8);
  int a45 = s[0x7C], a47 = (s[0x7C] << 2) & 0xFF;                  // CD/1FDA-1FE2
  s[0x46] = 0; s[0x48] = 0;                                        // (the 16-bit STX $45 / STX $47)
  for (unsigned y = 0; y != 0x350; y += 8) {                       // CD/1FE6-2048
    int a = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + a47)) * 0x32) >> 8;              // CD/1FEB-1FFC / 2015-2026
    if (a47 & 0x80) a = (0 - a) & 0xFF;                            // CD/2000-2002
    unsigned w = (a & 0x80) ? (0xFF00u | (unsigned)a) : (unsigned)a;   // CD/204B-2052 / 2081-2083
    s[0xC15D + y] = s[0xC161 + y] = (uint8_t)w; s[0xC15E + y] = s[0xC162 + y] = (uint8_t)(w >> 8);
    int c = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + a45)) * 0x0F) >> 8;              // CD/205B-206A / 208B-209A
    if (a45 & 0x80) c = (0 - c) & 0xFF;                            // CD/2008-200E
    int d = (c + 0x20) & 0xFF;                                     // CD/20B1-20B2
    w = (((d & 0x80) ? (0xFF00u | (unsigned)d) : (unsigned)d) + b49) & 0xFFFF;   // CD/20B6-20BB / 20C6-20C8
    s[0xC15F + y] = s[0xC163 + y] = (uint8_t)w; s[0xC160 + y] = s[0xC164 + y] = (uint8_t)(w >> 8);
    a45 = (a45 + 1) & 0xFF; a47 = (a47 + 1) & 0xFF;                // CD/2036-2038
  }
  s[0x45] = (uint8_t)a45; s[0x47] = (uint8_t)a47;
}
// One negative op of a program slot (CD/16A6 -> the CD/16B5 table). `p` = $40 after the runner's pre-INY (the first
// operand); a handler that consumes operands moves it, and the runner's post-INY follows. Returns 1 to stop on an op
// the port has not derived (nothing is guessed).
// The era background a program asks for (op F2, CD/180A: `$CD45 = n / INC $CD44`), served by the main thread's CD/04AA
// (CD/04C7-04D8: `$CD44 != 0`, `$CD43 == 0` -> `LDA $CD45 / JSL D1ECF3 / STZ $CD44`; all of it behind CD/04B5's `$CE11`).
// D1/ECF3: `INC $CD43`, `$CD42 = n`; four packets F6:2220[D1:ECDB[n*4+k]] (FF: none) decompressed to $7E:D000 (C3/0002)
// and shipped by CD/3ECE, $1000 bytes each to VRAM $2000 + k*$800; the 0x60 bytes D0:FA00[D1:ECCF[n*2]..] to $2040;
// the packet D0:E000[n*3] to $7E:D000 and its $800 bytes to VRAM $6800; `STZ $CD43`.
// CD/3ED2 ships a packet in chunks of $400 (`$CE0F` clear) or $1000 (set), `INC $CA26` and a frame (CD/3E75) until the
// NMI's DMA clears it: a chunk a frame, each on the screen from the NMI that ships it. `$CE11` is 1 inside CD/3ED2.
// MEASURED on the rule's cartridge (Lavos's last form, n = 3): `$CD43`/`$CD44` 01 for 18 frames, $2040 on the 17th.
// (Transient: a state saved inside the 18 frames resumes without the rest of the swap.)
struct BattleBgSwap gBgSwap;
static uint8_t gBgSwapPkt[5][0x1000];
static struct { int vw, n; const uint8_t* b; } gBgDmaQ[4];
static int gBgDmaQn;
int gBgSwapGate;                                         // 1: only the caller's own CD/04AA serves (it sets 2)
// CD/3EB4 (the NMI): `LDA $CA26 / BEQ` -- a packet CD/3ED2 queued ($CA27 / $CA29 / $CA2A / $CA2C) shipped by CD/3E8E, then
// `STZ $CA26`; the host takes it from this queue.
int CtBattleBgDmaTake(int* vw, const uint8_t** bytes, int* n) {
  if (!gBgDmaQn) return 0;
  *vw = gBgDmaQ[0].vw; *bytes = gBgDmaQ[0].b; *n = gBgDmaQ[0].n;
  gBgDmaQn--; memmove(gBgDmaQ, gBgDmaQ + 1, sizeof gBgDmaQ[0] * (size_t)gBgDmaQn);
  return 1;
}
struct BattleLastEnd gLastEnd;     // tdw: CD/0453's last wait (CD/04A2) owed
void battleBgSwapReset(void) { gBgSwap.on = 0; gBgDmaQn = 0; gBgSwapGate = 0; gLastEnd.on = 0; }
void battleBgSwapFrame(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  static uint8_t scratch[1 << 17];
  if (!gBgSwap.on) {
    if (gBgSwapGate == 1) return;                                  // (the exit's own CD/04AA calls: battleExitLastForm)
    if (!rom || s[0xCE11] || !s[0xCD44] || s[0xCD43]) return;      // CD/04B5, CD/04C7-04CF
    int n = s[0xCD45], chunk = s[0xCE0F] ? 0x1000 : 0x400, ns = 0;
    s[0xCD43]++; s[0xCD42] = (uint8_t)n;                           // D1/ECF3-ECF6
    for (int k = 0; k < 5; k++) {
      long ent; int size = k < 4 ? 0x1000 : 0x800;
      memset(gBgSwapPkt[k], 0, sizeof gBgSwapPkt[k]);
      if (k < 4) {
        int idx = CtRomByte(rom, 0x400000L, (long)(0x11ECDB + ((n * 4 + k) & 0xFFFF)));   // D1/ED0B
        if (idx == 0xFF) continue;                                 // D1/ED0F `CMP #FF / BEQ`
        ent = 0x362220L + (long)idx * 3;
      } else {
        gBgSwap.palStep = ns;                                      // D1/ED69: the colours, before the map's packet
        ent = 0x10E000L + (long)n * 3;
      }
      int a16 = CtRomByte(rom, 0x400000L, ent) | (CtRomByte(rom, 0x400000L, ent + 1) << 8), bank = CtRomByte(rom, 0x400000L, ent + 2);
      size_t got = bank >= 0xC0 ? ct_lz_decompress(rom, scratch, ((size_t)(bank - 0xC0) << 16) | (size_t)a16) : 0;
      if (got > sizeof gBgSwapPkt[k]) got = sizeof gBgSwapPkt[k];
      memcpy(gBgSwapPkt[k], scratch, got);
      for (int o = 0; o < size && ns < 24; o += chunk, ns++) {     // CD/3EF8-3F97
        gBgSwap.st[ns].vw = (k < 4 ? 0x2000 + k * 0x800 : 0x6800) + o / 2; gBgSwap.st[ns].pkt = k; gBgSwap.st[ns].off = o;
        gBgSwap.st[ns].n = size - o < chunk ? size - o : chunk;
      }
    }
    gBgSwap.on = 1; gBgSwap.step = 0; gBgSwap.nstep = ns;
    if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "bgswap f%d n=%d chunks=%d\n", h->frames, n, ns);
  } else {
    int d = gBgSwap.step - 1;                                      // this frame's NMI shipped the chunk and cleared $CA26
    if (d >= 0 && d < gBgSwap.nstep && gBgDmaQn < 4) {
      gBgDmaQ[gBgDmaQn].vw = gBgSwap.st[d].vw; gBgDmaQ[gBgDmaQn].n = gBgSwap.st[d].n;
      gBgDmaQ[gBgDmaQn].b = gBgSwapPkt[gBgSwap.st[d].pkt] + gBgSwap.st[d].off; gBgDmaQn++;
    }
    s[0xCA26] = 0;
  }
  if (gBgSwap.step == gBgSwap.palStep) {                           // D1/ED69-ED85
    int n = s[0xCD42];
    int x = CtRomByte(rom, 0x400000L, (long)(0x11ECCF + n * 2)) | (CtRomByte(rom, 0x400000L, (long)(0x11ECD0 + n * 2)) << 8);
    for (int y = 0; y < 0x60; y++) s[0x2040 + y] = CtRomByte(rom, 0x400000L, (long)(0x10FA00 + ((x + y) & 0xFFFF)));
  }
  if (gBgSwap.step < gBgSwap.nstep) {                              // the next chunk: `INC $CA26`, a frame
    int k = gBgSwap.st[gBgSwap.step].pkt;
    if (gBgSwap.st[gBgSwap.step].off == 0) memcpy(s + 0xD000, gBgSwapPkt[k], k < 4 ? 0x1000 : 0x800);   // C3/0002 -> $7E:D000
    s[0xCE11] = 1; s[0xCA26] = 1; gBgSwap.step++;
    return;
  }
  s[0xCE11] = 0; s[0xCD43] = 0; s[0xCD44] = 0; gBgSwap.on = 0;     // CD/3F9A, D1/EDC9, CD/04D8
}
// The last form's two NMI machines, CD/0973-0985: with `$2A21` bit 0, `JSL CEE18E` every frame and, on the frames
// `$7C & $CE13` is 0, `JSL D1EA4B`.
// CE/E18E: `$CDC8` set -> the 0x80 bytes at $CD47 cleared; else the 0x80 bytes at CE:E08E + ((`$CDC7` >> 2) & 1F) * 4
// copied there (`MVN`, A = 007F), `INC $CDC7`.
// D1/EA4B: nothing while a program runs or one of the records $0580 / $058C / $0598 / $05A4 is live. Idle (`$CE0A` 0,
// D1/EB4C): the stage X = 1 + the eighths of the first enemy's max HP ($5FB2 >> 3) its HP ($5FB0) has reached, capped at
// 8, or `$CE0E & 7F` when `$CE0E` bit 7 forces one; `$CE0B = X`; a stage other than `$CE0C` starts a fade: `INC $CE0A`,
// `$CE0D = 20`, the 0x1C bytes D0:FBE2[D1:E9EF[old $CE0C * 2]..] into $CDCC, and `$CE0C` steps one toward X (or jumps,
// forced), `$CE0B = $CE0C`. Fading (D1/EA65): each of the 14 colours steps one toward D0:FBE2[D1:E9EF[$CE0B * 2]..] --
// red on the low byte (+-1), green on the word (+-0020), blue on the high byte (+-4) -- `DEC $CE0D` (0: `STZ $CE0A`),
// $CDCC copied behind itself at $CDE8, and three rows of 14 words go to $20A2 / $22A2, + 0, 20, 40, each from $CDCC +
// 2 * r, r = the row's table byte D1:EA21 / EA2F / EA3D[`$CDC9`] (`$CE10` set) or 0E minus it.
// CD/0ADE, the service's tail (CD/09C3, every fight): `$0524` 0 -> `DEC $CDC9`, 0D after 0.
void battleLastFormNmi(uint8_t* s) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!(s[0x2A21] & 1) || !rom) return;
  #define RB1(o) CtRomByte(rom, 0x400000L, (long)(o))
  #define RW1(o) (RB1(o) | (RB1((o) + 1) << 8))
  if (s[0xCDC8]) memset(s + 0xCD47, 0, 0x80);                      // CE/E193-E19F
  else { int o = ((s[0xCDC7] >> 2) & 0x1F) * 4; s[0xCDC7]++;       // CE/E1A6-E1BF
    for (int k = 0; k < 0x80; k++) s[0xCD47 + k] = RB1(0x0EE08E + o + k); }
  if (s[0x7C] & s[0xCE13]) return;                                 // CD/097E-0983
  if (s[0x5D9B] | s[0x05A4] | s[0x0598] | s[0x058C] | s[0x0580]) return;   // D1/EA4B-EA5C
  if (!s[0xCE0A]) {                                                // D1/EB4C
    unsigned step = (unsigned)(s[0x5FB2] | (s[0x5FB3] << 8)) >> 3, v = step, hp = (unsigned)(s[0x5FB0] | (s[0x5FB1] << 8));
    int x = 1;
    while (hp >= v) { v = (v + step) & 0xFFFF; x++; if (x == 8) break; }
    if (s[0xCE0E] & 0x80) x = s[0xCE0E] & 0x7F;
    s[0xCE0B] = (uint8_t)x;
    if (s[0xCE0B] == s[0xCE0C]) return;
    s[0xCE0A]++; s[0xCE0D] = 0x20;
    int ox = s[0xCE0C] * 2;
    if (s[0xCE0E] & 0x80) s[0xCE0C] = s[0xCE0B];
    else { if (s[0xCE0B] >= s[0xCE0C]) s[0xCE0C]++; else s[0xCE0C]--; s[0xCE0B] = s[0xCE0C]; }
    int src = RW1(0x11E9EF + ox);
    for (int y = 0; y < 0x1C; y++) s[0xCDCC + y] = RB1(0x10FBE2 + ((src + y) & 0xFFFF));
    return;
  }
  int src = RW1(0x11E9EF + s[0xCE0B] * 2);
  for (int y = 0; y < 0x1C; y += 2) {
    int t = RW1(0x10FBE2 + ((src + y) & 0xFFFF));
    int lo = s[0xCDCC + y];
    if ((lo & 0x1F) != (t & 0x1F)) s[0xCDCC + y] = (uint8_t)((lo & 0x1F) > (t & 0x1F) ? lo - 1 : lo + 1);
    int w = s[0xCDCC + y] | (s[0xCDCD + y] << 8);
    if ((w & 0x3E0) != (t & 0x3E0)) { w = ((w & 0x3E0) > (t & 0x3E0) ? w - 0x20 : w + 0x20) & 0xFFFF;
      s[0xCDCC + y] = (uint8_t)w; s[0xCDCD + y] = (uint8_t)(w >> 8); }
    int hi = s[0xCDCD + y], tb = (t >> 8) & 0x7C;
    if ((hi & 0x7C) != tb) s[0xCDCD + y] = (uint8_t)((hi & 0x7C) > tb ? hi - 4 : hi + 4);
  }
  if (--s[0xCE0D] == 0) s[0xCE0A] = 0;                             // D1/EAFE-EB03
  memcpy(s + 0xCDE8, s + 0xCDCC, 0x1C);                            // D1/EB06-EB15
  for (int k = 0; k < 3; k++) {                                    // D1/EB1A-EB48
    int v = RB1(0x11EA21 + k * 14 + s[0xCDC9]);
    int a = s[0xCE10] ? v : (0x0E - v) & 0xFF;
    for (int i = 0; i < 0x1C; i++) s[0x20A2 + k * 0x20 + i] = s[0x22A2 + k * 0x20 + i] = s[(0xCDCC + a * 2 + i) & 0xFFFF];
  }
  #undef RB1
  #undef RW1
}

// A raster wait of the NMI's service, CD/3B82 with A = the line (the line cuts above CtBattleFxLayerCompose). The wait
// runs out of vblank, through one whole HBlank edge pair and on until `$213D >= $45`: it ends on line max(b, L + 1) for
// a wait entered on line L (line 0 for a service that has not waited yet, so its first wait ends on line 1 or later).
// The copy is taken only inside the live NMI's service under the rule (gBattleLineCutOn; never for --sweepfxops).
int gBattleLineCutOn = 0, gBattleLineAt = 0;
void battleLineCut(const CtBattleHost* h, int b) {
  if (!gBattleLineCutOn || gBattleFxCutN >= BT_LINE_CUTS) return;
  int line = b > gBattleLineAt + 1 ? b : gBattleLineAt + 1;
  memcpy(gBattleLineCutRam[gBattleFxCutN], h->mem, sizeof gBattleLineCutRam[0]);
  gBattleFxCutSnap[gBattleFxCutN] = gBattleLineCutRam[gBattleFxCutN]; gBattleFxCutLine[gBattleFxCutN++] = line;
  gBattleLineAt = line;
  if (getenv("CT_BATTLE_LINECUT")) fprintf(stderr, "linecut f%d line %d (A=%02X)\n", h->frames, line, b);
}
// ct --sweepfxops: the op at D1:opAddr on a bare $7E/$7F image, slot X, as CD/16A6 runs it: returns $40 after the
// handler (the runner's post-INY not applied), or -1 when the port stops on it.
int CtBattleFxProgOpMem(uint8_t* mem, int X, int opAddr) {
  static CtBattleHost scratch;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return -1;
  memset(&scratch, 0, sizeof scratch);
  scratch.mem = mem;
  int p = (opAddr + 1) & 0xFFFF;
  if (battleFleeProgOp(&scratch, X, CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + (opAddr & 0xFFFF))), &p)) return -1;
  return p & 0xFFFF;
}
// D1/F108 (program op 80's subop 0D, CD/2B64 `JSL D1F108`): the wave subop 0C built at $0A00 (D = $0A00) added into the
// window records of the buffer the display is not reading -- `$7C` odd: $C5A1.. and $C6A1.. with the second pair from $0A40+X,
// even: $C221.. and $C321.. with it from $0A20+X; per line (Y += 4, 64 lines) W1L/W1R += $0A00+X, W2L/W2R += the second,
// in both blocks; X += 1. Every add is `ADC` with no CLC: the carry runs on from one add to the next, from 0 (the subop's
// `ASL` cleared it at CD/2A4C).
static void battleFxWaveAdd(uint8_t* s) {
  int odd = s[0x7C] & 1;
  unsigned b0 = odd ? 0xC5A1u : 0xC221u, b1 = odd ? 0xC6A1u : 0xC321u, w2 = odd ? 0x40u : 0x20u;
  int c = 0;
  for (unsigned y = 0, x = 0; y < 0x100; y += 4, x++) {
    const unsigned src[4] = { 0x0A00u + x, 0x0A00u + x, 0x0A00u + w2 + x, 0x0A00u + w2 + x };
    for (int blk = 0; blk < 2; blk++)
      for (int k = 0; k < 4; k++) {
        unsigned a = (blk ? b1 : b0) + y + (unsigned)k;
        int r = s[a] + s[src[k]] + c;
        c = r > 0xFF; s[a] = (uint8_t)r;
      }
  }
}
// D1/EEC4 (op ED), D1/EFD0 (op F3) and D1/EFE3 (op EB): the per-line scroll records $C15D.. bent by two sines, 106
// lines (Y += 8 to $0350). `$CD3A += [$40]`, the amplitude `$4B = 60 - $CD3A`; per line the magnitude CE:F48E[i] times
// the amplitude ($4217, the product's high byte), negated for an index with bit 7, sign-extended by its own bit 7 and
// added to a base word: the first (index $47, amplitude $4B) into $C15D,Y and $C161,Y, the second (index $45, amplitude
// $4D) into $C15F,Y and $C163,Y; both indices step a line. ED: indices $7C*2 / $7C*4, `$4D = $4B >> 1`, the first base
// the line's own word $E500,Y; F3: indices from `$CD3B + A8` (`INC $CD3B`), EB: from $7C; `$4D = $4B`, the first base
// `$CA5A + $CA5E`; the second base is `$CA5C + $CA60` in all three.
static void battleFxScrollSines(uint8_t* s, int op, int arg) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int i47, i45;
  if (op == 0xF3) { i47 = ((s[0xCD3B] + 0xA8) << 1) & 0xFF; i45 = (i47 << 1) & 0xFF; s[0xCD3B]++; }
  else if (op == 0xEB) { i47 = (s[0x7C] << 1) & 0xFF; i45 = (i47 << 1) & 0xFF; }
  else { i45 = (s[0x7C] << 2) & 0xFF; i47 = (s[0x7C] << 1) & 0xFF; }
  s[0xCD3A] = (uint8_t)(s[0xCD3A] + arg);
  int a4b = (0x60 - s[0xCD3A]) & 0xFF, a4d = op == 0xED ? a4b >> 1 : a4b;
  int b4f = ((s[0xCA5A] | (s[0xCA5B] << 8)) + (s[0xCA5E] | (s[0xCA5F] << 8))) & 0xFFFF;
  int b51 = ((s[0xCA5C] | (s[0xCA5D] << 8)) + (s[0xCA60] | (s[0xCA61] << 8))) & 0xFFFF;
  for (int y = 0; y < 0x350; y += 8) {                             // D1/EF63: a line's sign-extended store
    int v = (CtRomByte(rom, 0x400000L, (long)(0x0EF48E + i47)) * a4b) >> 8;
    if (i47 & 0x80) v = (-v) & 0xFF;
    int base = op == 0xED ? (s[0xE500 + y] | (s[0xE501 + y] << 8)) : b4f;
    int w = ((v & 0x80 ? v | 0xFF00 : v) + base) & 0xFFFF;
    s[0xC15D + y] = s[0xC161 + y] = (uint8_t)w; s[0xC15E + y] = s[0xC162 + y] = (uint8_t)(w >> 8);
    v = (CtRomByte(rom, 0x400000L, (long)(0x0EF48E + i45)) * a4d) >> 8;
    if (i45 & 0x80) v = (-v) & 0xFF;
    w = ((v & 0x80 ? v | 0xFF00 : v) + b51) & 0xFFFF;
    s[0xC15F + y] = s[0xC163 + y] = (uint8_t)w; s[0xC160 + y] = s[0xC164 + y] = (uint8_t)(w >> 8);
    i45 = (i45 + 1) & 0xFF; i47 = (i47 + 1) & 0xFF;
  }
}
int battleFleeProgOp(CtBattleHost* h, int X, int op, int* pp) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  uint32_t p = (uint32_t)*pp;
  #define PB(i) CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + ((p + (uint32_t)(i)) & 0xFFFFu)))
  #define PBP(n) CtRomPtr(rom, 0x400000L, (long)(ROM_BANK_D1 + (p & 0xFFFFu)), (n))   // the operands, a pointer (n read)
  switch (op) {
    case 0x80:                                                     // CD/2A4A `LDA [$40] / ASL / TAX / JMP ($2A51,X)`
      if (PB(0) == 0x16) {                                         // CD/2AC6: three lines picked by C0:FE00[$CD3B++] (CD/2AAF,
        for (int k = 0; k < 3; k++) {                              //   `INC $E850,X`, X = the byte * 4, a word), then every
          int x = CtRomByte(rom, 0x400000L, (long)(0x00FE00 + s[0xCD3B])) << 2; s[0xCD3B]++;   // picked line's $E500,X -= 0010
          int w = ((s[0xE850 + x] | (s[0xE851 + x] << 8)) + 1) & 0xFFFF; s[0xE850 + x] = (uint8_t)w; s[0xE851 + x] = (uint8_t)(w >> 8);
        }
        for (int x = 0; x < 0x350; x += 4)
          if (s[0xE850 + x] | s[0xE851 + x]) {
            int w = ((s[0xE500 + x] | (s[0xE501 + x] << 8)) - 0x10) & 0xFFFF; s[0xE500 + x] = (uint8_t)w; s[0xE501 + x] = (uint8_t)(w >> 8);
          }
        break; }
      if (PB(0) == 0x1A) {                                         // CD/2A9C `JSL D1E899`: the words $2040-$20FF, $2120-$217F
        for (int x = 0; x < 0xC0; x += 2) { s[0x2040 + x] = s[0x2240 + x] = 0xFF; s[0x2041 + x] = s[0x2241 + x] = 0x7F; }   // and
        for (int x = 0; x < 0x60; x += 2) { s[0x2120 + x] = s[0x2320 + x] = 0xFF; s[0x2121 + x] = s[0x2321 + x] = 0x7F; }   // their
        break; }                                                   //   live copies := 7FFF
      if (PB(0) == 0x1C) {                                         // CD/2A97 `JSL D1E8C1`: $21A0-$21FF and $23A0.. := 7FFF
        for (int x = 0; x < 0x60; x += 2) { s[0x21A0 + x] = s[0x23A0 + x] = 0xFF; s[0x21A1 + x] = s[0x23A1 + x] = 0x7F; }
        break; }
      if (PB(0) == 0x18) {                                         // CD/2AA5 `JSL D1E91A`: rows $2040.. move to $20A0 / $22A0 and
        for (int x = 0; x < 0x60; x++) { s[0x20A0 + x] = s[0x22A0 + x] = s[0x2040 + x]; s[0x2040 + x] = s[0x2240 + x] = 0; }   // clear;
        for (int x = 0; x < 0x24; x++) s[0x0520 + x] = s[0x0544 + x];   // the records $0544.. back to $0520.., dst + 30, mode 30
        s[0x0521] = (uint8_t)(s[0x0521] + 0x30); s[0x052D] = (uint8_t)(s[0x052D] + 0x30); s[0x0539] = (uint8_t)(s[0x0539] + 0x30);
        s[0x0520] = s[0x052C] = s[0x0538] = s[0xCD2F] = s[0xCD30] = s[0xCD31] = 0x30;
        s[0xCD32] = s[0xCD33] = s[0xCD34] = 0; s[0xCDC8] = 0; s[0xCE12]++;
        break; }
      if (PB(0) == 0x17) {                                         // CD/2AAA `JSL D1E984`: `INC $CDC8 / INC $CE0F`, D0:FD00's 0x60
        s[0xCDC8]++; s[0xCE0F]++;                                  //   bytes to $2040 / $2240, the records $0520.. to $0544.. with
        for (int x = 0; x < 0x60; x++) s[0x2040 + x] = s[0x2240 + x] = CtRomByte(rom, 0x400000L, (long)(0x10FD00 + x));   // dst - 30,
        for (int x = 0; x < 0x24; x++) s[0x0544 + x] = s[0x0520 + x];   // +4 := 0100, mode 30
        s[0x0545] = (uint8_t)(s[0x0545] - 0x30); s[0x0551] = (uint8_t)(s[0x0551] - 0x30); s[0x055D] = (uint8_t)(s[0x055D] - 0x30);
        s[0x0548] = s[0x0554] = s[0x0560] = 0x00; s[0x0549] = s[0x0555] = s[0x0561] = 0x01;
        s[0x0544] = s[0x0550] = s[0x055C] = s[0xCD32] = s[0xCD33] = s[0xCD34] = 0x30;
        s[0xCE12]++;
        break; }
      if (PB(0) == 0x19) { s[0xCE10]++; break; }                   // CD/2AA1 `INC $CE10`
      if (PB(0) == 0x15) { memset(s + 0xE500, 0, 0x6A0); break; }    // CD/2AEF: `STZ $E500,X / STZ $E502,X` to $06A0
      if (PB(0) == 0x14) { s[0xCD3A] = 0x60; s[0xCD3B] = 0; s[0x7C] = 0x40; s[0x7D] = 0; break; }   // CD/2B05 `LDX #0060 / STX $CD3A / LDX #0040 / STX $7C`
      if (PB(0) == 0x1B) { for (int k = 0; k < 8; k++) s[0x9FFA + k]++; break; }   // CD/2A8B: the hide flags
      if (PB(0) == 0x0F) { if (s[0xCD00] < 11) s[0x99B5 + s[0xCD00]] = 0; break; }   // CD/2B5C `LDX $CD00 / STZ $99B5,X`
      if (PB(0) == 0x11) {                                         // CD/2B27: the arena's records cut to its range --
        s[0x99D2] |= 0x80;                                         //   `$99D2 |= 80`, then records 9 and 10's dst := $99D3
        s[0x05A5] = s[0x0599] = s[0x99D3];                         //   and count := 80 - $99D3 (CGRAM $99D3..$7F)
        s[0x05A6] = s[0x059A] = (uint8_t)(0x80 - s[0x99D3]);
        break;
      }
      if (PB(0) == 0x10) {                                         // CD/2B45: the per-line COLDATA records to E0
        for (int k = 0; k < 0x80; k += 4) { s[0xBB07 + k] = 0xE0; s[0xBB87 + k] = 0xE0; s[0xBC07 + k] = 0xE0; }
        break;
      }
      if (PB(0) == 0x00) { s[0xCD04] = 0; battleFxColRamp(s, 0x04); break; }   // CD/2D4A `STZ $CD04 / LDA #04` -> 2D51
      if (PB(0) == 0x13) { s[0x5D9A] = 1; battleFxColRamp(s, 0x14); break; }   // CD/2D39 `$5D9A := 1 / LDA #14` -> 2D51
      if (PB(0) == 0x04 || PB(0) == 0x05 || PB(0) == 0x12) { battleFxOp80Tri(s, PB(0)); break; }   // CD/2CDC 2CB3 2B12
      // CD/2CF5 (02): the triangle's centred seed; CD/2D0C (03): two of its points apart by 2; CD/2C8B (07): two of them
      // in by 2; CD/2C7F (08): the six vertex-angle bytes $CAE4..$CAE9 zeroed (16-bit STX); CD/2D44 (0E): the colour ramp
      // of 00 without its `STZ $CD04`. (Zombor's action 4C runs 06 then 07 eight times.)
      if (PB(0) == 0x02) { s[0xCAEA] = s[0xCAEE] = s[0xCAF2] = 0x80; s[0xCAEC] = 0; s[0xCAF0] = s[0xCAF4] = 0xD4; break; }
      if (PB(0) == 0x03) { s[0xCAEE] = (uint8_t)(s[0xCAEE] + 2); s[0xCAF2] = (uint8_t)(s[0xCAF2] - 2); break; }
      if (PB(0) == 0x07) { s[0xCAEC] = (uint8_t)(s[0xCAEC] + 2); s[0xCAF0] = (uint8_t)(s[0xCAF0] - 2); break; }
      if (PB(0) == 0x08) { for (int k = 0; k < 6; k++) s[0xCAE4 + k] = 0; break; }
      if (PB(0) == 0x0E) { battleFxColRamp(s, 0x04); break; }
      if (PB(0) == 0x0D) { battleFxWaveAdd(s); break; }              // CD/2B64 `JSL D1/F108` (leg 114, D1/8D7A)
      if (PB(0) == 0x0C) {                                         // CD/2B69: a per-line wave into $0A00..$0AFF (8-bit X, Y):
        // `LDA #0C / STA $4202`, then for Y = 0..FF: CE:F48E[X] * 0C, the product's high byte ($4217), negated (`EOR #FF /
        // INC A`) when X >= 80 (`TXA / BPL`); `STA $0A00,Y`, X += 4. MEASURED, the rule's cartridge, playthrough leg 114
        // (Giga Gaia's counter, tech 86, program D1/6EEA): `80 0C` at D1/6F41; the port stopped the program there (an
        // unknown op) and its slot went idle 213 frames before the cartridge's (`$CA32` 00 at f39061, CD:16A4).
        for (int y = 0, x = 0; y < 0x100; y++, x = (x + 4) & 0xFF) {
          int v = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + (unsigned)x)) * 0x0C) >> 8;
          if (x & 0x80) v = (-v) & 0xFF;
          s[0x0A00 + y] = (uint8_t)v;
        }
        break;
      }
      if (PB(0) == 0x06) {                                         // CD/2C98: the triangle's three points, the rotation's seed --
        // `STZ $CAEA / STZ $CAEE / LDA #01 / STA $CAEC / LDA #9F / STA $CAF0 / LDA #50 / STA $CAF4 / LDA #C0 / STA $CAF2`.
        s[0xCAEA] = 0; s[0xCAEE] = 0; s[0xCAEC] = 0x01; s[0xCAF0] = 0x9F; s[0xCAF4] = 0x50; s[0xCAF2] = 0xC0;
        break;
      }
      if (PB(0) == 0x01) {                                         // CD/2D1F: rotate the per-line intensities by one
        // Every record's byte takes the next one's and the first wraps into the last: one linear sweep over all three
        // channel blocks ($BB07 / $BB87 / $BC07, contiguous, four bytes apart).
        uint8_t first = s[0xBB07];
        for (int k = 0; k < 0x17C; k += 4) s[0xBB07 + k] = s[0xBB0B + k];
        s[0xBB07 + 0x17C] = first;
        break;
      }
      if (PB(0) == 0x0B || PB(0) == 0x0A) {                        // CD/2BA8 / CD/2BD2: the wobble, one signed step
        // The signed table byte CE:F1D2[$CA79,X] (sign-extended into $46) is subtracted from (subop 0B) or added to
        // (0A) the 16-bit $CA60,X, and `INC $CA79,X` so the next visit takes the next entry.
        int idx = s[0xCA79 + X];
        int v = (int8_t)CtRomByte(rom, 0x400000L, (long)(ROM_CE_BASE + 0xF1D2u + (unsigned)idx));   // 2BAE / 2BD8 LDA $CEF1D2,X (signed)
        int y = (s[0xCA60 + X] | (s[0xCA61 + X] << 8)) + (PB(0) == 0x0A ? v : -v);
        s[0xCA60 + X] = (uint8_t)y; s[0xCA61 + X] = (uint8_t)(y >> 8);
        s[0xCA79 + X] = (uint8_t)(idx + 1);                        // 2BCE / 2BF8 INC $CA79,X
        break;
      }
      if (PB(0) == 0x09) {                                         // CD/2BFC: the slot's sprite cloud, staged at $0710
        // Two descending MVPs inside $7E first: the trail's history slides down by $40 bytes, oldest first.
        for (int k = 0; k <= 0x1AF; k++) s[0x08FF - k] = s[0x08BF - k];
        for (int k = 0; k <= 0x01A; k++) s[0x091F - k] = s[0x091B - k];
        // 2C16: the slot's point ($45 = $CA5A,X + $CA5E,X, $47 = $CA5C,X + $CA60,X: the anchor plus the offset op 0x82
        // steps), then sixteen 4-byte records from the template at $7E:4500 with that point added, into $0710:
        //   $0710,X = $45 + $4500,X (the low byte; its carry is dropped by the CLC)
        //   $0711,X = $47 + $4501,X, and `LDA $48 / ADC #00 / AND #01` takes the high byte plus that add's carry:
        //     odd -> below F0 becomes F0 (2C49: off the bottom of the screen); even -> D5 or more becomes F0 (2C57)
        //   $0712,X = $4502,X        $0713,X = $4503,X | 30
        int px = (s[0xCA5A + X] | (s[0xCA5B + X] << 8)) + (s[0xCA5E + X] | (s[0xCA5F + X] << 8));
        int py = (s[0xCA5C + X] | (s[0xCA5D + X] << 8)) + (s[0xCA60 + X] | (s[0xCA61 + X] << 8));
        for (int k = 0; k < 0x40; k += 4) {
          s[0x0710 + k] = (uint8_t)((px & 0xFF) + s[0x4500 + k]);
          int ylo = (py & 0xFF) + s[0x4501 + k];
          s[0x0711 + k] = (uint8_t)ylo;
          int hi = (((py >> 8) & 0xFF) + ((ylo >> 8) & 1)) & 0xFF;
          if (hi & 1) { if (s[0x0711 + k] < 0xF0) s[0x0711 + k] = 0xF0; }
          else        { if (s[0x0711 + k] >= 0xD5) s[0x0711 + k] = 0xF0; }
          s[0x0712 + k] = s[0x4502 + k];
          s[0x0713 + k] = (uint8_t)(s[0x4503 + k] | 0x30);
        }
        s[0x0901] = s[0x0902] = s[0x0903] = s[0x0904] = 0xAA;     // 2C75 `LDX #AAAA / STX $0901 / STX $0903`: 16x16
        h->fxCloudRan = 1;                                         // (after the frame's OAM compose: CF/E8AF vPos 13,
        break;                                                     //  this op vPos 155)
      }
      return 1;
    case 0x81: s[0xCA38 + X] = s[0xCA39 + X] = PB(0); break;       // CD/2DCB: the slot's divider, reloaded now
    case 0x82: {                                                   // CD/2DD6: step the slot's point in one of eight
      // directions. One operand carries both: `AND #1F / INC A / STX $45` is the step s (1..32) and `AND #E0 / LSR A x4
      // / TAX / JMP ($2DEA,X)` picks the arm; each arm makes 16-bit adds on the slot's pair $CA5E,X (X) and $CA60,X (Y):
      //   0 2E89  X += s, Y -= s      1 2E78  Y -= s            2 2E5E  Y -= s, X -= s   3 2E4D  X += s
      //   4 2E3C  X -= s              5 2E23  Y += s, X += s    6 2E13  Y += s           7 2DFA  Y += s, X -= s
      // (`REP #21` clears the carry before each ADC and every SBC follows a SEC, so both are plain.)
      int st = (PB(0) & 0x1F) + 1, dir = (PB(0) & 0xE0) >> 5;
      s[0x45] = (uint8_t)st; s[0x46] = 0;                          // CD/2DDC STX $45 (16-bit: op D7 reads $46 after it)
      int x = s[0xCA5E + X] | (s[0xCA5F + X] << 8), y = s[0xCA60 + X] | (s[0xCA61 + X] << 8);
      switch (dir) {
        case 0: x += st; y -= st; break;
        case 1: y -= st; break;
        case 2: y -= st; x -= st; break;
        case 3: x += st; break;
        case 4: x -= st; break;
        case 5: y += st; x += st; break;
        case 6: y += st; break;
        default: y += st; x -= st; break;
      }
      s[0xCA5E + X] = (uint8_t)x; s[0xCA5F + X] = (uint8_t)(x >> 8);
      s[0xCA60 + X] = (uint8_t)y; s[0xCA61 + X] = (uint8_t)(y >> 8);
      break;
    }
    case 0x8A: battleFxShapeSet(s, PB(0), PB(1), PB(2), PB(3)); *pp = (int)p + 3; break;    // CD/2FED (5 bytes)
    case 0x89: battleFxShapeStep(s, PB(0), PB(1), PB(2), PB(3)); *pp = (int)p + 3; break;   // CD/2FBC (5 bytes)
    case 0xAB: battleFxShapeAt(s, PB(0)); break;                                             // CD/24F3
    case 0x8B: return battleFxShapeDraw(h, PB(0));                                           // CD/2FB7
    case 0x87:                                                     // CD/2687: `LDA [$40] / STA $CA25 / INC $CA24`
      s[0xCA25] = PB(0); s[0xCA24]++; break;                       //   the staged byte and its request counter
    case 0xC2: {                                                   // CD/1D56 (X = a, 16-bit): object a's three radii stepped
      // under a cap: `$45` = b; for i = 0..2 `LDA $CADA+2i,X / CLC / ADC [$40],Y / CMP $45 / BCS skip / STA` (the 8-bit sum
      // kept only below the cap); `$40 += 4` and the runner's INY: six bytes. MEASURED, the rule's cartridge, playthrough
      // leg 114 (Giga Gaia's counter, tech 86): `C2 00 92 00 10 10` / `C2 01 92 00 10 10` at D1/8D5A -- the port stopped
      // the program there as an unknown op.
      int o = PB(0), cap = PB(1);
      for (int i = 0; i < 3; i++) {
        int v = (s[0xCADA + 2 * i + o] + PB(2 + i)) & 0xFF;
        if (v < cap) s[0xCADA + 2 * i + o] = (uint8_t)v;
      }
      *pp = (int)p + 4; break; }
    case 0xC1:                                                     // CD/1D93 `LDA [$40] / JMP CD/3B82`: a raster wait.
      // 3B82 spins on $4212 (out of vblank, then one full HBlank edge pair) and then on `LDA $213D / CMP $45 / BCC`
      // until the beam's scanline reaches the operand. It writes no state; under the rule it is a line cut (above).
      // The runner's post-INY consumes the operand.
      battleLineCut(h, PB(0));
      battleNmiWaitLine(PB(0));                                    // (and where the main thread will find the beam)
      break;
    case 0xCD: {                                                   // CD/1AEB: arm the slot's interpolation
      // The hardware divider ($FFFF / the operand) gives the step $CA7C,X; $CA52,X and $CA80,X := 0, $CA7A,X and
      // $CA7E,X := FFFF, and the slot's Y is latched ($CA54,X := $CA60,X).
      int d = PB(0), q = d ? (0xFFFF / d) : 0xFFFF;                // $4214 = $FFFF / $4206 (a zero divisor reads $FFFF)
      s[0xCA52 + X] = s[0xCA53 + X] = 0;
      s[0xCA7A + X] = s[0xCA7B + X] = 0xFF;
      s[0xCA7E + X] = s[0xCA7F + X] = 0xFF;
      s[0xCA80 + X] = s[0xCA81 + X] = 0;
      s[0xCA7C + X] = (uint8_t)q; s[0xCA7D + X] = (uint8_t)(q >> 8);
      s[0xCA54 + X] = s[0xCA60 + X]; s[0xCA55 + X] = s[0xCA61 + X];
      break;
    }
    case 0xC0:                                                     // CD/1D98: arm (or clear) the effect's two scroll pairs
      // A negative first operand just clears the three heads $CCB0 / $CCB8 / $CCC0; otherwise the seven bytes behind it
      // fill $CCB6 $CCB7 $CCB5 $CCBE $CCBF $CCBD $CCC0, the four counters are zeroed, $CCB3 and $CCBB are 1, and the two
      // heads are the OR of each pair. Both arms end `$40 += 7`, so the op eats the same eight bytes either way.
      if (PB(0) & 0x80) { s[0xCCB0] = 0; s[0xCCB8] = 0; s[0xCCC0] = 0; }
      else {
        s[0xCCB2] = s[0xCCB4] = s[0xCCBA] = s[0xCCBC] = 0;
        s[0xCCB3] = s[0xCCBB] = 1;
        s[0xCCB6] = PB(1); s[0xCCB7] = PB(2); s[0xCCB5] = PB(3);
        s[0xCCBE] = PB(4); s[0xCCBF] = PB(5); s[0xCCBD] = PB(6); s[0xCCC0] = PB(7);
        s[0xCCB0] = (uint8_t)(s[0xCCB6] | s[0xCCB7]);
        s[0xCCB8] = (uint8_t)(s[0xCCBE] | s[0xCCBF]);
      }
      *pp = (int)p + 7;                                            // 1DF9 REP #20 / LDA $40 / ADC #0007 / STA $40
      break;
    case 0xE5:                                                     // CD/18C8 `LDA [$40] / TAX / INC $5D80,X`: bump the
      s[0x5D80 + PB(0)]++; break;                                  //   flag the op-0xA9 / 0xBF loops wait on
    case 0xCE: {                                                   // CD/1AE6 `JSL D1/F559`: one step of the eased drop
      // D1/F559, a 32-bit integrator with a two-phase ramp: $CA52,X the phase, $CA7A,X the speed, $CA7C,X the increment
      // op 0xCD armed, $CA80:$CA7E,X the distance and $CA54,X the starting Y.
      //   phase != 0:  speed += inc (a carry -> phase = 0 and the speed is not stored); dist -= speed (32-bit)
      //   phase == 0:  speed -= inc (a borrow -> phase++ and the speed is not stored); dist += speed (32-bit)
      //   then `CPX #0010`: the slot at $10 takes `$CA60,X = $CA54,X - $CA80,X`, every other one adds.
      // It reads no operand of its own; the runner's INY pair moves past a byte either way.
      int ph  = s[0xCA52 + X] | (s[0xCA53 + X] << 8);
      int spd = s[0xCA7A + X] | (s[0xCA7B + X] << 8);
      int inc = s[0xCA7C + X] | (s[0xCA7D + X] << 8);
      int lo  = s[0xCA7E + X] | (s[0xCA7F + X] << 8);
      int hi  = s[0xCA80 + X] | (s[0xCA81 + X] << 8);
      if (ph != 0) {
        int a = spd + inc;
        if (a > 0xFFFF) ph = 0; else spd = a;                      // F569 BCC -> STA / carry -> STZ $CA52,X
        int t = lo - spd; int borrow = (t < 0);
        lo = t & 0xFFFF; hi = (hi - (borrow ? 1 : 0)) & 0xFFFF;
      } else {
        int a = spd - inc;
        if (a < 0) ph = (ph + 1) & 0xFFFF; else spd = a;            // F591 BCS -> STA / borrow -> INC $CA52,X
        int t = lo + spd;
        lo = t & 0xFFFF; hi = (hi + (t > 0xFFFF ? 1 : 0)) & 0xFFFF;
      }
      s[0xCA52 + X] = (uint8_t)ph;  s[0xCA53 + X] = (uint8_t)(ph >> 8);
      s[0xCA7A + X] = (uint8_t)spd; s[0xCA7B + X] = (uint8_t)(spd >> 8);
      s[0xCA7E + X] = (uint8_t)lo;  s[0xCA7F + X] = (uint8_t)(lo >> 8);
      s[0xCA80 + X] = (uint8_t)hi;  s[0xCA81 + X] = (uint8_t)(hi >> 8);
      int base = s[0xCA54 + X] | (s[0xCA55 + X] << 8);
      int y = (X == 0x10) ? (base - hi) : (base + hi);
      s[0xCA60 + X] = (uint8_t)y; s[0xCA61 + X] = (uint8_t)(y >> 8);
      break;
    }
    case 0x88:                                                     // CD/29DA `ASL / TAX / JSL D1/FBCE` -> ($FBD2,X)
      if (PB(0) == 0x00) { battleFxWinClear(s); break; }           //   [0] = D1/FCF4
      if (PB(0) == 0x01 || PB(0) == 0x02) { battleFxWinPairOff(s, PB(0) - 1); break; }   // [1] D1/FC38 W1, [2] D1/FC96 W2
      if (PB(0) == 0x03) { battleFxWinPairFull(s); break; }        // [3] D1/FBDA: W1 = 00..FF on every line
      return 1;
    case 0x91: {                                                   // CD/2F4E CALL: $CA75,X := $40 + 1, $40 := word - 1
      int ret = (int)p + 1; s[0xCA75 + X] = (uint8_t)ret; s[0xCA76 + X] = (uint8_t)(ret >> 8);
      *pp = ((PB(0) | (PB(1) << 8)) - 1) & 0xFFFF;
      return 0; }
    case 0x92:                                                     // CD/2F61 RETURN: $40 := $CA75,X (the post-INY
      *pp = s[0xCA75 + X] | (s[0xCA76 + X] << 8);                  //   steps past the CALL's operand)
      return 0;
    case 0x93:                                                     // CD/2F6E: TS, CGWSEL, CGADSUB (masked by $CD46)
      s[0xBE8A] = PB(0); s[0xBE91] = PB(1); s[0xBE92] = PB(2) & s[0xCD46];
      *pp = (int)p + 2;
      break;
    case 0x94:                                                     // CD/2F8B: W12SEL; bit 3 picks the top record
      { int w = (PB(0) & 0x08) ? 0x00FF : 0xFF00;                  //   D2F91/D2F9C `LDX #00FF|#FF00 / STX $C155 / STX $C157`
        s[0xC155] = s[0xC157] = (uint8_t)w; s[0xC156] = s[0xC158] = (uint8_t)(w >> 8); }
      s[0xC861] = PB(0);
      break;
    case 0x95: s[0xC862] = PB(0); break;                           // CD/2FAB W34SEL
    case 0x96: s[0xC863] = PB(0); break;                           // CD/2FB1 WOBJSEL
    case 0x98: {                                                   // CD/3092: WBGLOG, and the top record
      int v = PB(0);
      if (v & 0x80) { s[0xC157] = 0xFF; s[0xC158] = 0xFF; s[0xC155] = 0x00; s[0xC156] = 0xFF; }   // D30A4-30AF
      else if ((v & 0x30) == 0x30) { s[0xC155] = 0xFF; s[0xC156] = 0x00; }                         // D309C-30A2
      else { s[0xC155] = 0x00; s[0xC156] = 0xFF; }                                                   // D30AA-30AF
      s[0xC864] = (uint8_t)(v & 0x3F);
      break; }
    case 0x99: s[0xC865] = PB(0); break;                           // CD/30B8 WOBJLOG
    case 0x9A: s[0xBE91] = PB(0); break;                           // CD/308C CGWSEL
    case 0x9B: s[0xBE92] = PB(0) & s[0xCD46]; break;               // CD/3083 CGADSUB
    case 0x9C: {                                                   // CD/303B: COLDATA $C866
      int a = PB(0), b = PB(1), c = s[0xC866];
      if (b == 0) c = a;                                           // D3042 BEQ -> D3078
      else if (b & 0x80) { int v = ((c & 0x1F) + b) & 0xFF; if (v & 0xE0) v = 0; c = (c & 0xE0) | v; }   // D305F-3074
      else               { int v = ((c & 0x1F) + b) & 0xFF; if (v & 0xE0) v = 0x1F; c = (c & 0xE0) | v; } // D3044-305B
      s[0xC866] = (uint8_t)c;
      *pp = (int)p + 1;
      break; }
    case 0x9D: s[0xBE89] = PB(0) & s[0xCD46]; break;               // CD/3032 TM
    case 0xA0: s[0xBE8C] = PB(0) & s[0xCD46]; break;               // CD/3017 TSW
    case 0xAA: {                                                   // CD/1C32: the slot's anchor = minus bound point k
      // CD/2436 clamps points 0 and 1 in place (x 08..F8, y 08..D4), then `$CA5A,X = -($5DA0,Y & FF)` and `$CA5C,X =
      // -($5DA1,Y & FF)`, 16-bit, Y = k * 2. The operand is not consumed here (the runner's post-INY passes it). The
      // anchor is what CD/06B4's variant 1 scrolls BG3 by.
      for (int j = 0; j < 4; j++) {
        int v = s[0x5DA0 + j], hi = (j & 1) ? 0xD4 : 0xF8;
        if (v < 0x08) v = 0x08; else if (v >= hi) v = hi;
        s[0x5DA0 + j] = (uint8_t)v;
      }
      { int y = (PB(0) * 2) & 0xFF;
        unsigned ax = (0u - s[0x5DA0 + y]) & 0xFFFF, ay = (0u - s[0x5DA1 + y]) & 0xFFFF;
        s[0xCA5A + X] = (uint8_t)ax; s[0xCA5B + X] = (uint8_t)(ax >> 8);
        s[0xCA5C + X] = (uint8_t)ay; s[0xCA5D + X] = (uint8_t)(ay >> 8); }
      break; }
    case 0xA9:                                                     // CD/2518: branch back by d while $5D80[i] == 0
      if (s[0x5D80 + PB(0)] == 0) *pp = (int)battleFxBranchBack(s, PB(1), p);   // CD/2520-2534 = CD/1A51's code
      else *pp = (int)p + 1;
      return 0;
    case 0xB0: s[0xBE99] = PB(0); break;                           // CD/20ED BGMODE
    case 0xB2: battleFxWinCarry(s, PB(0)); break;                  // CD/20D3 -> CE/E000
    case 0xBF:                                                     // CD/1E07: branch back by d while an objslot
      if (s[0x05A4] | s[0x0598] | s[0x058C] | s[0x0580])          //   record 8..11 is live (CD/1E15-1E24: the same
        *pp = (int)battleFxBranchBack(s, PB(0), p);                //   `TAX / STX $45 / $40 -= $45` from [$40])
      return 0;
    case 0xCA: *pp = ((PB(0) | (PB(1) << 8)) - 1) & 0xFFFF; return 0;   // CD/1B6D JUMP
    case 0xCB:                                                     // CD/1B5E: jump when ($99D2 & 7F) == 1
      if ((s[0x99D2] & 0x7F) == 1) *pp = ((PB(0) | (PB(1) << 8)) - 1) & 0xFFFF;
      else *pp = (int)p + 1;
      return 0;
    case 0xD8:                                                     // CD/19C2: $5D80[a] += b, or STZ with a bit 7
      if (PB(0) & 0x80) s[0x5D80 + (PB(0) & 0x7F)] = 0;
      else s[0x5D80 + PB(0)] = (uint8_t)(s[0x5D80 + PB(0)] + PB(1));
      *pp = (int)p + 1;
      return 0;
    case 0xD9: battleFxLine(h, PB(0), PB(1)); *pp = (int)p + 1; return 0;   // CD/19B1
    case 0xEF:                                                     // CD/1834: a 256-frame timeout on the records
      if (++s[0xCD3C] == 0) { s[0x05A4] = 0; s[0x0598] = 0; s[0x058C] = 0; s[0x0580] = 0; }
      *pp = (int)p - 1;                                            // DEY: no operand
      return 0;
    case 0x83:                                                     // CD/2EA2: count = operand + 1, remember the
      s[0xCA74 + X] = (uint8_t)(PB(0) + 1);                        //   address of the count byte
      s[0xCA72 + X] = (uint8_t)p; s[0xCA73 + X] = (uint8_t)(p >> 8);
      break;
    case 0x84:                                                     // CD/2EB5: DEC; back to the count byte (the
      if (--s[0xCA74 + X]) *pp = s[0xCA72 + X] | (s[0xCA73 + X] << 8);   //   post-INY steps over it) or DEY so
      else *pp = (int)p - 1;                                       //   the post-INY lands right after the 84
      return 0;
    case 0x8E: {                                                   // CD/29E3: an objslot spawn, 7 operands
      int k = PB(5) & 7;                                           // D29E5-29EA: operand 5's low bits pick the slot
      int R = 0x0550 + CtRomByte(rom, 0x400000L, (long)(ROM_FX_OBJSLOT_TBL + k));                // CD/2A42[k]
      s[R + 0] = PB(0) & 0xF0; s[R + 6] = PB(0) & 0x0F;            // D29F2-29FF: the mode, the sub-mode
      s[R + 1] = PB(1); s[R + 2] = PB(2);                          // D2A02-2A0D: dst, count (CGRAM words)
      s[R + 7] = PB(3); s[R + 8] = PB(4);                          // D2A10-2A19: acc, limit
      s[R + 3] = PB(5) & 0xF8;                                     // D2A1C-2A21: the step
      s[R + 5] = PB(6) & 0x0F; s[R + 4] = PB(6) >> 4;              // D2A24-2A32: the period, the tick's start
      *pp = (int)p + 6;                                            // D2A35-2A3C
      if (battleFleeProgTraceOn())
        fprintf(stderr, "fleeprog f%d slot%d spawn rec=$%04X mode=%02X dst=%02X cnt=%02X acc=%02X lim=%02X step=%02X per=%d tick=%d\n",
                h->frames, X >> 4, R, s[R], s[R + 1], s[R + 2], s[R + 7], s[R + 8], s[R + 3], s[R + 5], s[R + 4]);
      break; }
    case 0x90: {                                                   // CD/2EF7: the MOSAIC shadow $BE9A
      int v = PB(0), lo = (v >> 4) & 0x0F, hi = (s[0xBE9A] >> 4) & 0x0F;   // D2EF7-2F10: the new low nibble, the old high
      if (!(v & 0x80)) { hi += v & 0x0F; if (hi & 0xF0) hi = 0x0F; }       // D2F05-2F1F: add, saturate at F
      else             { hi -= v & 0x0F; if (hi & 0xF0) hi = 0; }          // D2F29-2F42: subtract, floor at 0
      s[0xBE9A] = (uint8_t)((hi << 4) | lo);                              // D2F44-2F4A
      break; }
    case 0xDC:                                                     // CD/1923: `$CD24 = [$40] / $CD25 = 0080 / INC $CD23`
      s[0xCD24] = PB(0); s[0xCD25] = 0x80; s[0xCD26] = 0x00; s[0xCD23]++;
      break;
    case 0xE6: s[0xCFFF] = PB(0); break;                           // CD/18C2
    case 0xDE: *pp = (int)battleFxOpDE(h, rom, p); break;          // CD/1918 $CD29 (-> $A028)
    case 0xB7: *pp = (int)battleFxOpB7(h, rom, p); break;          // CD/1F4D $CA16
    case 0x8F: *pp = (int)battleFxOp8F(h, rom, p); break;          // CD/253B the line wave
    case 0x97: *pp = (int)battleFxOp97(h, rom, X, p); break;       // CD/30BE the rotating half-plane
    case 0xC9: *pp = (int)battleFxOpC9(h, p); break;               // CD/1B78 OBJ palettes n <-> n^4
    case 0xC8: {                                                   // CD/1B9F `LDA #6F / SEC / SBC $1D26 / TAX / STX $45 /
      unsigned d = (0x6F - s[0x1D26]) & 0xFF;                      //   JMP CD/2E13`: the slot's word `$CA60,X` += 6F - the
      unsigned w = (s[0xCA60 + X] | (s[0xCA61 + X] << 8)) + d;     //   first enemy's Y (`LDX $43 / REP #21 / ADC $45`); one
      s[0xCA60 + X] = (uint8_t)w; s[0xCA61 + X] = (uint8_t)(w >> 8);   // operand byte passed over (no `DEC $40`)
      break; }
    case 0xC7: {                                                   // CD/1BAB: `LDA [$40] / TAX`, `$CAD6,X -= 6F - $1D26` (8 bits)
      int x = PB(0);
      s[0xCAD6 + x] = (uint8_t)(s[0xCAD6 + x] - ((0x6F - s[0x1D26]) & 0xFF));
      break; }
    case 0xC6: {                                                   // CD/1BCE `C6 x a b c d e f` ($40 += 6, then the operand's own)
      // `$CAE4,X += a / $CAE6,X += b / $CAE8,X += c` (the three angles, 8 bits), then each one's CD/3C00 product with the
      // amplitude 20 / 20 / 24 (CD/1BC0: `LDY $45 / JSR CD/3C00`) plus d / e / f into `$CAF6,X / $CAF8,X / $CAFA,X`.
      int x = PB(0);
      s[0xCAE4 + x] = (uint8_t)(s[0xCAE4 + x] + PB(1));
      s[0xCAE6 + x] = (uint8_t)(s[0xCAE6 + x] + PB(2));
      s[0xCAE8 + x] = (uint8_t)(s[0xCAE8 + x] + PB(3));
      s[0xCAF6 + x] = (uint8_t)(battleFxTrig(rom, s[0xCAE4 + x], 0x20) + PB(4));
      s[0xCAF8 + x] = (uint8_t)(battleFxTrig(rom, s[0xCAE6 + x], 0x20) + PB(5));
      s[0xCAFA + x] = (uint8_t)(battleFxTrig(rom, s[0xCAE8 + x], 0x24) + PB(6));
      *pp = (int)p + 6; break; }
    case 0xE2: s[0xCD2E] = PB(0); break;                           // CD/1907 `LDA [$40] / STA $CD2E`
    case 0xED: case 0xF3: battleFxScrollSines(s, op, PB(0)); break;   // CD/1855 `JSL D1EEC4`, CD/184B `JSL D1EFD0`
    case 0xEC: {                                                   // CD/185A `JSL D1EEA5`: `C0 - $CD3A`, times 4 = Y; words
      int y = ((0xC0 - s[0xCD3A]) & 0xFF) << 2, v = 0;             //   0, 1, 2.. into $C15F,Y downwards (Y -= 4 to 0), then
      for (; y >= 0; y -= 4, v++) { s[0xC15F + y] = (uint8_t)v; s[0xC160 + y] = (uint8_t)(v >> 8); }   // `INC $CD3A` (16-bit)
      int w = ((s[0xCD3A] | (s[0xCD3B] << 8)) + 1) & 0xFFFF; s[0xCD3A] = (uint8_t)w; s[0xCD3B] = (uint8_t)(w >> 8);
      break; }
    case 0xF7: s[0xCE0E] = PB(0); break;                           // CD/17DF `LDA [$40] / STA $CE0E`: the last form's stage
    case 0xF5: s[0xCD46] = PB(0); break;                           // CD/17FF `LDA [$40] / STA $CD46`
    case 0xF6:                                                     // CD/17E5 `LDA $CE10 / BNE`, else `$40 -= [$40]`; `STZ $CE10`
      if (!s[0xCE10]) *pp = (int)((p - PB(0)) & 0xFFFFu);
      s[0xCE10] = 0;
      break;
    case 0xF2: s[0xCD45] = PB(0); s[0xCD44]++; break;              // CD/180A `LDA [$40] / STA $CD45 / INC $CD44`: the era
                                                                   //   background asked of the main thread (CD/04C7)
    case 0xF1:                                                     // CD/1813 `LDA $CD44 / BEQ ->RTS`, else `$40 -= [$40]`
      if (s[0xCD44]) *pp = (int)((p - PB(0)) & 0xFFFFu);           //   (16-bit): back while the main thread has not served it
      break;
    case 0xE1: *pp = (int)battleFxOpE1(h, p); break;               // CD/1B9A -> D1/E70A OBJ rows 1-3 <-> 5-7
    case 0x85: case 0x86: case 0xA1: case 0xA3: case 0xA4: case 0xAC: case 0xBD: case 0xC3: case 0xD2: case 0xDA: case 0xE0:
      return battleFxOpsQuadTri(h, X, op, PBP(7), pp);             // (above: CD/2EC8 2EDE 2952 2717 26E0 2460 1E36 1D4D 1AB2 1937 190D)
    case 0xC4: battleFxOpC4(h, X, PB(0)); break;                   // CD/1C7B: the anchor wobble around (80, 87)
    case 0xC5: battleFxOpC5(h, X, PB(0)); break;                   // CD/1C63: the anchor wobble around point 0
    case 0xA2: battleFxOpA2(s, PB(0), PB(1), PB(2), PB(3)); *pp = (int)p + 3; break;   // CD/278E, CD/27C2-27C7 $40 += 3
    case 0xA5: battleFxObjBlock(s, rom, PB(0), 0); break;          // CD/2690: save the 3-D object block
    case 0xA6: battleFxObjBlock(s, rom, PB(0), 1); break;          // CD/26C0: restore it
    case 0xA7: battleFxOpA7(s, PB(0), PB(1), PB(2), PB(3)); *pp = (int)p + 3; break;   // CD/2660, CD/267F-2684 $40 += 3
    case 0xB1: s[0xCAFC + PB(0)] = (uint8_t)(s[0xCAFC + PB(0)] + PB(1)); *pp = (int)p + 1; break;   // CD/20D8 CLC/ADC, $40 += 1
    case 0xB9: s[0xCA95] = s[0xCA96] = PB(0); battleFxPalReload(h); break;       // CD/1F3C `STA $CA95 / $CA96 / JMP CD/1004`
    case 0xD7: battleFxOpD7(h, X, PB(0)); break;                   // CD/19E5: step the point by the slot's random steps
    case 0xA8: battleFxOpA8(h, PBP(9)); *pp = (int)p + 8; break;   // CD/27CA: object stepped + rotated, CD/283F $40 += 8
    case 0xBC: battleFxOpBC(s, PBP(4)); *pp = (int)p + 4; break;   // CD/1E45: rotation steps, CD/1E73-1E79 $40 += 4
    case 0xBA: battleFxOpBA(h, PB(0)); break;                      // CD/1E91: spin model o<<4, drawn into window o&1
    case 0xBB: {                                                   // CD/1E7C: object o&1 around model o<<4 (`ASL` x4 -> $4F),
      int o = PB(0);                                               //   `$51 := $CAD8,X`, no rotation step; JMP CD/1EAA (the spin)
      s[0x4F] = (uint8_t)(o << 4); s[0x51] = s[0xCAD8 + (o & 1)];
      battleFxSpin(h, o & 1, o);
      break; }
    case 0xBE: battleFxOpBE(h, PB(0)); break;                      // CD/1E27: spin model 20, drawn into window o&1
    case 0xEA:                                                     // CD/1864 `REP #20 / LDA [$40] / STA $2000 / STA $2200 /
      s[0x2000] = s[0x2200] = PB(0); s[0x2001] = s[0x2201] = PB(1);   //   INC $40`: colour 0 of both pages := the word
      *pp = (int)p + 1; break;
    case 0xAF: battleFxOpAF(h, PB(0)); break;                      // CD/20F3: object b's triangle := the three PC feet
    case 0xE3: battleFxTriFrom(s, PB(0), 0x5DA0, 0x5DA2, 0x5DA4, 0x5DA1, 0x5DA3, 0x5DA5); break;   // CD/18DF
    case 0xB8: battleFxOpB8(h, PB(0)); break;                      // CD/1F47 -> CD/3924: the wedge fill of object b
    case 0xB3: battleFxOpB3(h); break;                             // CD/1FC8: the per-line BG3 scroll table
    case 0xD0: case 0xD1: case 0xD3: case 0xD4: case 0xD5: case 0xD6: case 0xDF: case 0xE7: case 0xE8: case 0xE9: case 0xEB: case 0xEE:
    case 0xF0: case 0xF4:
      return battleFxOpsMisc(h, X, op, pp);                        // (above: CD/1ACB 1ABE 1A9C 1A8B 1A7A 1A66 1913 187E 1874 1879 185F 1850 182A 1805)
    default: return 1;
  }
  #undef PB
  #undef PBP
  return 0;
}
