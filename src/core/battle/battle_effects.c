// battle_effects.c - the battle's effect layer: the effect program (bank CD) and its ops, the effect's sprites, the
// screen shake, the per-line scroll records, the palette fades, the windows and the colour math.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "rom_tables.h"
#include "fx_ops.h"
#include "battle_ram.h"
#include "field_ram.h"
#include "romview.h"
#include "battle.h"
#include "battle_fxmix.h"
#include "battle_fxwide.h"
#include "battle_fxpic.h"
#include "battle_fxscatter.h"
#include "lz.h"          // ct_lz_decompress: the effect sheets and the swapped backgrounds
#include "battle_module.h"

// ---- The effect's sprites: the OBJ sheets (CD/1323, CD/1314 -> CD/1368) and the frame table $7E:4500 (C1/486A) ----
// C1/45BB (PC tech), C1/4693 (enemy tech) and C1/476F (item) stage the same seven bytes and the three words they
// index, then JMP C1/4833. disasm/notes/battle_fx_sprites.md.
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
      long id = s[BR_ENEMY_ID_WORD + slot * 2] | (s[BR_ENEMY_ID_WORD + 1 + slot * 2] << 8);
      long x = (id * 6) & 0xFFFF;
      long base = s[BR_ACTION_ID] ? (long)ROM_ENEMY_ATK_ANIM_B : (long)ROM_ENEMY_ATK_ANIM_A;
      if (base + x + 6 > rl) return;
      s[BR_ANIM_SHEET_IDX_A] = CtRomByte(rom, 0x400000L, (long)(base + x + 1)); s[BR_ANIM_SHEET_IDX_B] = CtRomByte(rom, 0x400000L, (long)(base + x + 2)); s[BR_ANIM_PACKET_IDX] = CtRomByte(rom, 0x400000L, (long)(base + x + 3));
      s[BR_ANIM_PALETTE_IDX] = CtRomByte(rom, 0x400000L, (long)(base + x + 4)); s[BR_ANIM_SET_IDX] = CtRomByte(rom, 0x400000L, (long)(base + x + 5));
      long a = (long)ROM_D1_ANIM_WORD_TBL + s[BR_ANIM_PACKET_IDX] * 2;     s[BR_ANIM_PACKET_PTR] = CtRomByte(rom, 0x400000L, (long)(a)); s[BR_ANIM_PACKET_PTR + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));   // C1/450A-4515
      a = (long)ROM_ENEMY_TEC_WORD_TBL2 + s[BR_ANIM_PALETTE_IDX] * 2;      s[BR_ANIM_PALETTE_TBL] = CtRomByte(rom, 0x400000L, (long)(a)); s[BR_ANIM_PALETTE_TBL + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));   // C1/4518-4521
      a = (long)ROM_ENEMY_TEC_WORD_TBL3 + s[BR_ANIM_SET_IDX] * 2;      s[BR_ANIM_SET_PTR] = CtRomByte(rom, 0x400000L, (long)(a)); s[BR_ANIM_SET_PTR + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));   // C1/4524-452D
      if (getenv("CT_BATTLE_ASCTRACE"))
        fprintf(stderr, "fxstage f%d enemy-phys atk=%d AE91=%02X %02X %02X 9884=%02X 9885=%02X%02X\n", h->frames, h->actAttacker,
                s[BR_ACTION_ACTOR], s[BR_ACTION_KIND], s[BR_ACTION_ID], s[BR_ANIM_SET_IDX], s[BR_ANIM_SET_PTR + 1], s[BR_ANIM_SET_PTR]);
      return;
    }
    cfg = (long)ROM_ENEMY_ACT_CFG + (long)s[BR_ACTION_ID] * 7; t2 = ROM_ENEMY_TEC_WORD_TBL2; t3 = ROM_ENEMY_TEC_WORD_TBL3;
  } else if (h->actItemId > 0) {
    cfg = (long)ROM_ITEM_ANIM_CFG + (long)((h->actItemId - 0xBC) & 0xFF) * 7; t2 = ROM_ITEM_WORD_TBL2; t3 = ROM_CD_ANIM_WORD_TBL3;
  } else if (h->actTechId > 0) {
    cfg = (long)ROM_PC_TEC_ANIM_CFG + (long)h->actTechId * 7; t2 = ROM_CD_ANIM_WORD_TBL2; t3 = ROM_CD_ANIM_WORD_TBL3;
  } else {
    // A PC physical: the weapon's record (C1/432C-4401). X = $A4E7 * 15 (the weapon C1/4349 staged), and the five bytes
    // $987A/$987B/$987E/$9881/$9884 come from one of three variants: the crit's CD/401F (`$AE9B` bit 7), the close
    // CD/401A (`$9930 != 0`) or the far CD/4015. Then C1/4401-4424: $987F from D1:0000 (not the D1:0060 of the
    // tech/item path), $9882 from CD/686E, $9885 from CD/64B0. $987C stays C1/4319's FF (no third stage).
    long x = (long)s[BR_ATTACKER_WEAPON] * 15;
    long base = h->actCrit ? ROM_WEAPON_ANIM_CFG_CRIT : s[BR_ATTACK_IN_MELEE_RANGE] ? ROM_WEAPON_ANIM_CFG_CLOSE : ROM_WEAPON_ANIM_CFG_FAR;
    if (base + x + 5 > rl) return;
    s[BR_ANIM_SHEET_IDX_A] = CtRomByte(rom, 0x400000L, (long)(base + x)); s[BR_ANIM_SHEET_IDX_B] = CtRomByte(rom, 0x400000L, (long)(base + x + 1)); s[BR_ANIM_PACKET_IDX] = CtRomByte(rom, 0x400000L, (long)(base + x + 2));
    s[BR_ANIM_PALETTE_IDX] = CtRomByte(rom, 0x400000L, (long)(base + x + 3)); s[BR_ANIM_SET_IDX] = CtRomByte(rom, 0x400000L, (long)(base + x + 4));
    long a = (long)ROM_BANK_D1 + s[BR_ANIM_PACKET_IDX] * 2;  s[BR_ANIM_PACKET_PTR] = CtRomByte(rom, 0x400000L, (long)(a)); s[BR_ANIM_PACKET_PTR + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));   // C1/4401-440C
    a = ROM_PC_ATK_PALETTE_PTRS + s[BR_ANIM_PALETTE_IDX] * 2;       s[BR_ANIM_PALETTE_TBL] = CtRomByte(rom, 0x400000L, (long)(a)); s[BR_ANIM_PALETTE_TBL + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));   // C1/440F-4418
    a = ROM_PC_ATK_ANIM_SET_PTRS + s[BR_ANIM_SET_IDX] * 2;       s[BR_ANIM_SET_PTR] = CtRomByte(rom, 0x400000L, (long)(a)); s[BR_ANIM_SET_PTR + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));   // C1/441B-4424
    return;
  }
  if (cfg + 7 > rl) return;
  s[BR_ANIM_SHEET_IDX_A] = CtRomByte(rom, 0x400000L, (long)(cfg + 1)); s[BR_ANIM_SHEET_IDX_B] = CtRomByte(rom, 0x400000L, (long)(cfg + 2)); s[BR_ANIM_PACKET_IDX] = CtRomByte(rom, 0x400000L, (long)(cfg + 3));
  s[BR_ANIM_PALETTE_IDX] = CtRomByte(rom, 0x400000L, (long)(cfg + 4)); s[BR_ANIM_SET_IDX] = CtRomByte(rom, 0x400000L, (long)(cfg + 5)); s[BR_ANIM_FX_PROGRAM] = CtRomByte(rom, 0x400000L, (long)(cfg + 6));
  long a = (long)ROM_D1_ANIM_WORD_TBL + s[BR_ANIM_PACKET_IDX] * 2;  s[BR_ANIM_PACKET_PTR] = CtRomByte(rom, 0x400000L, (long)(a)); s[BR_ANIM_PACKET_PTR + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));
  a = (long)t2 + s[BR_ANIM_PALETTE_IDX] * 2;                         s[BR_ANIM_PALETTE_TBL] = CtRomByte(rom, 0x400000L, (long)(a)); s[BR_ANIM_PALETTE_TBL + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));
  a = (long)t3 + s[BR_ANIM_SET_IDX] * 2;                         s[BR_ANIM_SET_PTR] = CtRomByte(rom, 0x400000L, (long)(a)); s[BR_ANIM_SET_PTR + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));
}
// CD/1368 with X = sheet: 32 OBJ tiles into $7E:2D00..$30FF from the words at CF:A000 + X*64, each naming a pool tile
// at D0:0000 (planes by CF:E000 / CD:1300, flips by bits 15-14). disasm/notes/battle_fx_sprites.md sec. 2.
static void battleFxObjSheetBuild(CtBattleHost* h, int X) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  #define OSW(a) ((long)((a) + 1) < rl ? (CtRomByte(rom, 0x400000L, (long)((a))) | (CtRomByte(rom, 0x400000L, (long)((a) + 1)) << 8)) : 0)
  X &= 0xFF;
  int e = OSW(ROM_OBJSHEET_PALQ + (long)X * 2);                    // CD/1381-138A
  s[BR_FX_OBJSHEET_QUADRANTS] = s[BR_FX_OBJSHEET_QUADRANTS + 2] = (uint8_t)e; s[BR_FX_OBJSHEET_QUADRANTS + 1] = s[BR_FX_OBJSHEET_QUADRANTS + 3] = (uint8_t)(e >> 8);
  int y = 0;                                                       // CD/138D
  for (int t = 0; t < 32; t++) {                                   // CD/138F $5B = 0 .. CD/13C4 DEC $67
    int w = OSW(ROM_OBJSHEET_WORDS + (long)X * 64 + t * 2);        // CD/13AD LDA [$53]
    int pb = s[BR_FX_OBJSHEET_QUADRANTS + ((t & 0x18) >> 3)];                        // CD/1394-139F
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
      for (int k = 0; k < 32; k++) s[d + k] = CtRomByte(rom, 0x400000L, (long)(ROM_BIT_REVERSE + s[d + k]));
    y += 32;
  }
  #undef OSW
}
// C1/4833 `LDA $987A / JSL CD0015` (CD/1323) and C1/483A `LDA $987B / JSL CD002A` (CD/1314): per sheet CD/1368, then
// the $400-byte packet $7E:2D00 -> VRAM CD:1308[$CACF*2] (CD/3ED2). One frame of it, t = 0..8 from the action's $A013
// rise. disasm/notes/battle_fx_sprites.md, source notes.
static void battleFxObjSheetPack(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  battleFxObjSheetBuild(h, s[BR_FX_SHEET_CURSOR]);                             // CD/1331-133A
  int va = CtRomByte(rom, 0x400000L, (long)(ROM_OBJSHEET_VRAM + s[BR_FX_SHEET_VRAM_SLOT] * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_OBJSHEET_VRAM + s[BR_FX_SHEET_VRAM_SLOT] * 2 + 1)) << 8);
  long vb = (long)va * 2 - 0x1800;                                 // VRAM byte address, relative to fxObjChr
  if (vb >= 0 && vb + 0x400 <= (long)sizeof h->fxObjChr) {
    memcpy(h->fxObjChr + vb, s + 0x2D00, 0x400);                   // CD/3ED2
    if (g_ctBattleObjUploadHook) g_ctBattleObjUploadHook(s, -3, va);   // (the host's VRAM image: group -3 = a sheet at word va)
  }
}
static void battleFxObjSheetsFrame(CtBattleHost* h, int t) {
  uint8_t* s = h->mem;
  if (t < 0 || t > 8) return;
  if (t != 0 && t != 1 && t != 6) { s[BR_FX_SHEET_CURSOR]++; s[BR_FX_SHEET_VRAM_SLOT]++; }   // CD/1359-135C (then CD/135F `CMP $CAD0 / BNE`)
  if (t == 0) { s[BR_FX_SHEET_CURSOR] = s[BR_ANIM_SHEET_IDX_A]; s[BR_FX_SHEET_VRAM_SLOT] = 0; s[BR_FX_SHEET_VRAM_SLOT_END] = 4; }                 // CD/1323-132B
  else if (t == 5) { s[BR_FX_SHEET_CURSOR] = s[BR_ANIM_SHEET_IDX_B]; s[BR_FX_SHEET_VRAM_SLOT] = 4; s[BR_FX_SHEET_VRAM_SLOT_END] = 6; }            // C1/483A -> CD/1314-1321
  else if (t != 8) battleFxObjSheetPack(h);                        // t 1-4, 6, 7
}
static void battleFxObjSheets(CtBattleHost* h) {                   // the nine frames in one step (the run-off's path)
  for (int t = 0; t <= 8; t++) battleFxObjSheetsFrame(h, t);
}
// C1/486A: the effect's LZ packet D1:$987F -> $7E:2D00 (JSL C3/0002), then eight JSR C1/4943 building the table $4500
// and C1/48B3's sixteen records $5D00 + i*8. Each piece is one frame of the staging (battleFxActionLoadFrame);
// battleFxFramesBuild runs them in one step. disasm/notes/battle_fx_sprites.md sec. 3.
static void battleFxFramesLz(CtBattleHost* h) {                    // C1/486A-488A
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int src = s[BR_ANIM_PACKET_PTR] | (s[BR_ANIM_PACKET_PTR + 1] << 8);
  size_t n = ct_lz_decompress_bounded(rom, (size_t)rl, s + 0x2D00, 0x10000 - 0x2D00 - 2, (size_t)ROM_BANK_D1 + (size_t)src);
  s[BR_LZ_OUTPUT_LENGTH] = (uint8_t)n; s[BR_LZ_OUTPUT_LENGTH + 1] = (uint8_t)(n >> 8);            // C3/08A6-08AA
  s[0x2D00 + n] = 0; s[0x2D01 + n] = 0;                            // C1/4884-488A
}
static void battleFxFramesStart(CtBattleHost* h) {                 // C1/4893-4898 `TDC / TAX / STX $A650 / STX $A652`
  h->mem[BR_FX_FRAME_BUILD_INDEX] = h->mem[BR_FX_FRAME_BUILD_INDEX + 1] = h->mem[BR_FX_FRAME_STREAM_POS] = h->mem[BR_FX_FRAME_STREAM_POS + 1] = 0;
}
static void battleFxFramesCall(CtBattleHost* h) {                  // C1/4949-49FE: one call, up to four frames
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int a650 = s[BR_FX_FRAME_BUILD_INDEX] | (s[BR_FX_FRAME_BUILD_INDEX + 1] << 8), a652 = s[BR_FX_FRAME_STREAM_POS] | (s[BR_FX_FRAME_STREAM_POS + 1] << 8);
  for (int k = 0; k < 4; k++) {                                    // C1/494B .. C1/49F9 ($8C)
    int y = CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_BASE + a650 * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_BASE + a650 * 2 + 1)) << 8);
    s[BR_FX_FRAME_CELLS + a650] = 0;                                          // C1/495E
    int hdr = s[(0x2D00 + a652) & 0xFFFF];
    if (!hdr) break;                                               // C1/4967 BNE / JMP C1/49FE
    int rows = hdr & 0x0F;
    a652++;
    for (int r = 0; r < rows; r++) s[BR_FX_FRAME_ROW_MASK + r] = s[(0x2D00 + a652++) & 0xFFFF];   // C1/497E-4988
    for (int r = 0; r < rows; r++)
      for (int c = 0; c < 8; c++) {
        int m = s[BR_FX_FRAME_ROW_MASK + r];
        s[BR_FX_FRAME_ROW_MASK + r] = (uint8_t)(m << 1);                         // C1/4997-499B
        if (!(m & 0x80)) continue;
        if (0x4503 + y < 0x10000) {
          s[BR_FX_FRAME_TABLE + 2 + y] = s[(0x2D00 + a652) & 0xFFFF];
          s[BR_FX_FRAME_TABLE + 3 + y] = (uint8_t)(s[(0x2D01 + a652) & 0xFFFF] | s[BR_OBJ_PRIORITY_BASE]);
          s[BR_FX_FRAME_TABLE + 1 + y] = CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_GRID + r));
          s[BR_FX_FRAME_TABLE + y] = CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_GRID + c));
        }
        a652 += 2; y += 4;                                         // C1/49C6-49D2
        s[BR_FX_FRAME_CELLS + a650]++;                                        // C1/49D7
      }
    a652 += 2; a650++;                                             // C1/49E8-49F0
  }
  s[BR_FX_FRAME_BUILD_INDEX] = (uint8_t)a650; s[BR_FX_FRAME_BUILD_INDEX + 1] = (uint8_t)(a650 >> 8);
  s[BR_FX_FRAME_STREAM_POS] = (uint8_t)a652; s[BR_FX_FRAME_STREAM_POS + 1] = (uint8_t)(a652 >> 8);
}
static void battleFxOneCells(CtBattleHost* h) {                    // C1/48B3-48E9
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  for (int i = 0; i < 16; i++) {
    int y = i * 8;                                                 // C1/0112: ASL x3
    s[BR_FX_ONECELL_TABLE + y] = 0; s[BR_FX_ONECELL_TABLE + 1 + y] = 0;
    s[BR_FX_ONECELL_TABLE + 2 + y] = CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_ONECELL + i * 6));
    s[BR_FX_ONECELL_TABLE + 3 + y] = (uint8_t)(CtRomByte(rom, 0x400000L, (long)(ROM_FXFRAME_ONECELL + i * 6 + 1)) | s[BR_OBJ_PRIORITY_BASE]);
    s[BR_FX_FRAME_CELLS + 0x20 + i] = 1;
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
// D1/F692 stops it (`STZ $CCB0 / STZ $CCB8 / STZ $CCC0`); D1/F6B4 stops it and re-arms both axes from $54..$57, $CCC0 =
// the layers that take them. disasm/notes/battle_effect_orbit.md sec. 8.2.
#define ROM_SHAKE_PERIOD_TBL 0x11F69Cu   /* D1:F69C  01 02 03 04 08 10 20 40 */
#define ROM_SHAKE_STEP_TBL   0x11F6A4u   /* D1:F6A4  01 02 04 08 10 20 40 80 */
#define ROM_SHAKE_XMASK_TBL  0x11F6ACu   /* D1:F6AC  00 28 A0 A8 */
#define ROM_SHAKE_YMASK_TBL  0x11F6B0u   /* D1:F6B0  00 14 50 54 */
static void battleShakeStop(uint8_t* s) { s[BR_SHAKE_X_ON] = 0; s[BR_SHAKE_Y_ON] = 0; s[BR_SHAKE_LAYER_MASK] = 0; }   // D1/F692-F69B
static void battleShakeArm(uint8_t* s, const uint8_t* rom) {
  int a54 = s[0x54], a55 = s[0x55], a56 = s[0x56], a57 = s[0x57];
  s[BR_SHAKE_X_ON + 3] = CtRomByte(rom, 0x400000L, (long)(ROM_SHAKE_PERIOD_TBL + ((a54 & 0x1C) >> 2))); s[BR_SHAKE_X_ON + 2] = 0;   // D1/F6B7-F6C5
  s[BR_SHAKE_X_ON + 5] = CtRomByte(rom, 0x400000L, (long)(ROM_SHAKE_STEP_TBL + ((a54 & 0xE0) >> 5)));   s[BR_SHAKE_X_ON + 4] = 0;   // D1/F6C8-F6D9
  s[BR_SHAKE_X_ON + 7] = (uint8_t)(a55 & 0x0F); s[BR_SHAKE_X_ON + 6] = (uint8_t)(a55 >> 4);           // D1/F6DC-F6EB
  s[BR_SHAKE_Y_ON + 3] = CtRomByte(rom, 0x400000L, (long)(ROM_SHAKE_PERIOD_TBL + ((a56 & 0x1C) >> 2))); s[BR_SHAKE_Y_ON + 2] = 0;   // D1/F6EE-F6FC
  s[BR_SHAKE_Y_ON + 5] = CtRomByte(rom, 0x400000L, (long)(ROM_SHAKE_STEP_TBL + ((a56 & 0xE0) >> 5)));   s[BR_SHAKE_Y_ON + 4] = 0;   // D1/F6FF-F710
  s[BR_SHAKE_Y_ON + 7] = (uint8_t)(a57 & 0x0F); s[BR_SHAKE_Y_ON + 6] = (uint8_t)(a57 >> 4);           // D1/F713-F722
  s[BR_SHAKE_LAYER_MASK] = (uint8_t)(CtRomByte(rom, 0x400000L, (long)(ROM_SHAKE_YMASK_TBL + (a56 & 3))) | CtRomByte(rom, 0x400000L, (long)(ROM_SHAKE_XMASK_TBL + (a54 & 3))));   // D1/F725-F73B
  s[BR_SHAKE_X_ON] = (uint8_t)(a54 & 3); s[BR_SHAKE_Y_ON] = (uint8_t)(a56 & 3);               // D1/F73E-F749
}
// One axis of CD/0B64-0BB2 (X: $CCB0..$CCB7) / CD/0BC7-0C17 (Y: $CCB8..$CCBF), `o` = the axis base: the re-roll
// (CD/0B16, C0:FE00), the amplitude's step toward its target, the offset = the product's high byte ($4217).
// disasm/notes/battle_effect_orbit.md sec. 8.2.
static int battleShakeAxis(uint8_t* s, const uint8_t* rom, int o, int seed) {
  s[o + 2]++;
  if (s[o + 2] >= s[o + 3]) {
    int a = (seed < 0) ? s[o + 2] : seed;
    s[o + 2] = 0;
    s[o + 1] = CtRomByte(rom, 0x400000L, (long)(ROM_FIELD_RNG_TBL + ((a + s[0x7C] + 1) & 0xFF)));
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
  if (!s[BR_SHAKE_X_ON]) { for (int k = 0; k < 3; k++) { s[BR_SHAKE_OFFSET + k * 4] = 0; s[BR_SHAKE_OFFSET + 1 + k * 4] = 0; } }
  else x = battleShakeAxis(s, rom, 0xCCB0, -1);
  if (!s[BR_SHAKE_Y_ON]) { for (int k = 0; k < 3; k++) { s[BR_SHAKE_OFFSET + 2 + k * 4] = 0; s[BR_SHAKE_OFFSET + 3 + k * 4] = 0; } }
  else y = battleShakeAxis(s, rom, 0xCCB8, 0x40);
  int c0 = s[BR_SHAKE_LAYER_MASK];
  for (int k = 0; k < 6; k++)                                      // CD/0C1F-0C45: ASL, one bit per pair
    if (c0 & (0x80 >> k)) { s[BR_SHAKE_OFFSET + k * 2] = (uint8_t)((k & 1) ? y : x); s[BR_SHAKE_OFFSET + 1 + k * 2] = 0; }
}
// ---- CD/06B4 (the NMI, CD/0929): the three BG layers' per-line scroll records the HDMA channels read ----
// Refilled every frame through `LDA $CA92 / ASL / TAX / JMP ($06BC,X)`: variants 0-3 (battle_effect_orbit.md sec. 8.3).
// gArenaFillWords = the arena's scroll words as the records were last filled: the field's drift C0/2C41 stores
// `$2C74..$2C7A` after the fill in the same NMI, so the picture takes the layers' places from these.
uint8_t gArenaFillWords[12];
const uint8_t* gArenaFillMem;
// The HDMA the picture has (CtBattleLinesFill): 0 the fight's program; in the exit tail, 1 the FIELD's channels -- an NMI whose
// D1/F4E6 `STA $420C` found DB = 0 --, 2 none (DB = $7E: CD/0428's poll). With none the registers hold what the last line
// left, but for what D1/F4C0 stores itself with long addresses: INIDISP (D1/F4ED, `$45`) and the six scrolls (F4F8-F545).
int gBattleTailHdma;
int CtBattleTailHdma(void) { return gBattleTailHdma; }
const uint8_t* CtBattleArenaFillWords(const uint8_t* mem) { return (mem && mem == gArenaFillMem) ? gArenaFillWords : NULL; }
// What BG3 holds, for the mods that show more than the screen (btFxRowPixels): 0 = a picture of the screen, its column 0
// on the screen's (slot 0's anchor X `$CA5A` is 0 and its offset X `$CA5E` 0, or 0100: the map's other page); 1 = a
// figure the effect's program has placed or moved since it was armed. The shake `$CCAC` is not the program's.
// battle_effect_orbit.md sec. 13.
static int gBattleFxBg3Placed;
static int gBattleFxBg3At[2];                // ...and the program's own offset of the layer, x and y
void battleScrollFill(CtBattleHost* h) {
  uint8_t* s = h->mem;
  memcpy(gArenaFillWords, s + 0x2C70, sizeof gArenaFillWords); gArenaFillMem = s;
  #define W(a) ((unsigned)(s[a] | (s[(a) + 1] << 8)))
  int var = s[BR_SCROLL_REFILL_MODE] & 3;
  unsigned v45 = (W(0x2C70) + W(0xCCA4) + W(0xBB01)) & 0xFFFF, v47 = (W(0x2C72) + W(0xCCA6) + W(0xBB03)) & 0xFFFF;
  unsigned v49 = (W(0x2C74) + W(0xCCA8)) & 0xFFFF, v4B = (W(0x2C76) + W(0xCCAA)) & 0xFFFF;
  unsigned v4D, v4F;
  if (var == 0) { v4D = (W(0x2C78) + W(0xCCAC)) & 0xFFFF; v4F = (W(0x2C7A) + W(0xCCAE)) & 0xFFFF; }   // CD/06F4-0704
  else { v4D = (W(0xCA5A) + W(0xCA5E) + W(0xCCAC)) & 0xFFFF; v4F = (W(0xCA5C) + W(0xCA60) + W(0xCCAE)) & 0xFFFF;      // CD/079C-07B4
         if (W(0xCA5A) || (W(0xCA5E) & 0xFF)) gBattleFxBg3Placed = 1; }
  gBattleFxBg3At[0] = (int16_t)(v4D - W(BR_SHAKE_OFFSET + 8)); gBattleFxBg3At[1] = (int16_t)(v4F - W(BR_SHAKE_OFFSET + 10));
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
  for (int o = 0; o < 8; o++) if (s[BR_FX_OBJ_ANIM_MODE + o] || s[BR_FX_OBJ_SHOWN + o] || s[BR_FX_OBJ_DWELL + o]) any = 1;
  if (!any) return;
  char b[1400]; int n = 0;
  #define FXH(name, a, len) do { n += sprintf(b + n, " " name "="); for (int i = 0; i < (len); i++) n += sprintf(b + n, "%02X", s[(a) + i]); } while (0)
  FXH("A1A8", 0xA1A8, 8); FXH("A1B0", 0xA1B0, 8); FXH("A1B8", 0xA1B8, 8); FXH("A2C0", 0xA2C0, 8); FXH("A1D8", 0xA1D8, 8);
  FXH("AB5F", 0xAB5F, 8); FXH("A230", 0xA230, 8); FXH("A260", 0xA260, 16); FXH("A270", 0xA270, 16);
  FXH("A240", 0xA240, 16); FXH("A250", 0xA250, 16);
  #undef FXH
  n += sprintf(b + n, " A3DF=");
  for (int k = 0; k < 0x58 && n < 1300; k++) if (s[BR_FX_OBJ_ORDER + k]) n += sprintf(b + n, "%02X:%02X,", k, s[BR_FX_OBJ_ORDER + k]);
  fprintf(stderr, "fxobj f%d%s\n", h->frames, b);
}
void battleShakeTrace(CtBattleHost* h) {
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_SHAKETRACE"); tr = (e && *e) ? 1 : 0; }
  if (!tr) return;
  const uint8_t* s = h->mem; char b[512]; int n = 0;
  n += sprintf(b + n, "shake f%d CCA4=", h->frames); for (int i = 0; i < 12; i++) n += sprintf(b + n, "%02X", s[BR_SHAKE_OFFSET + i]);
  n += sprintf(b + n, " CCB0="); for (int i = 0; i < 17; i++) n += sprintf(b + n, "%02X", s[BR_SHAKE_X_ON + i]);
  n += sprintf(b + n, " BC89=%02X%02X%02X%02X BD09=%02X%02X%02X%02X BD89=%02X%02X%02X%02X", s[BR_ARENA_BG1_SCROLL_REC], s[BR_ARENA_BG1_SCROLL_REC + 1], s[BR_ARENA_BG1_SCROLL_REC + 2], s[BR_ARENA_BG1_SCROLL_REC + 3],
               s[BR_ARENA_BG2_SCROLL_REC], s[BR_ARENA_BG2_SCROLL_REC + 1], s[BR_ARENA_BG2_SCROLL_REC + 2], s[BR_ARENA_BG2_SCROLL_REC + 3], s[BR_ARENA_BG3_SCROLL_REC], s[BR_ARENA_BG3_SCROLL_REC + 1], s[BR_ARENA_BG3_SCROLL_REC + 2], s[BR_ARENA_BG3_SCROLL_REC + 3]);
  n += sprintf(b + n, " CA5A="); for (int i = 0; i < 8; i++) n += sprintf(b + n, "%02X", s[BR_FX_PROG_ANCHOR_X + i]);
  n += sprintf(b + n, " CA92=%02X 007C=%02X CA32=%02X CA35=%02X%02X", s[BR_SCROLL_REFILL_MODE], s[0x7C], s[BR_FX_PROG_ACTIVE], s[BR_FX_PROG_PTR], s[BR_FX_PROG_PTR + 1]);
  n += sprintf(b + n, " 0580="); for (int i = 0; i < 0x30; i++) n += sprintf(b + n, "%02X", s[BR_OBJSLOT_REC + 0x60 + i]);
  n += sprintf(b + n, " CD3C=%02X", s[BR_FX_REC_TIMEOUT]);
  n += sprintf(b + n, " CA42=%02X CA45=%02X%02X CA6A=", s[BR_FX_PROG_ACTIVE + 0x10], s[BR_FX_PROG_PTR + 0x10], s[BR_FX_PROG_PTR + 0x11]);
  for (int i = 0; i < 8; i++) n += sprintf(b + n, "%02X", s[BR_FX_PROG_ANCHOR_X + 0x10 + i]);
  n += sprintf(b + n, " BB05="); for (int i = 0; i < 16; i++) n += sprintf(b + n, "%02X", s[BR_COLRAMP_REC + i]);
  n += sprintf(b + n, " BD8B=%02X%02X", s[BR_ARENA_BG3_SCROLL_REC + 2], s[BR_ARENA_BG3_SCROLL_REC + 3]);
  fprintf(stderr, "%s\n", b);
}
// ---- The palette-fade request: script op `80 nn ..` (C1/621B) ----
// nn operand bytes to $53.., then CD/001B -> CD/003E -> D1/F67A (dispatch on $53's high nibble, D1:F686). D1/F74D
// stages two objslot records in $CCC1 / $CCCD and does `INC $CCE5`; the NMI's CD/0C48 publishes them.
// battle_effect_orbit.md sec. 8.1.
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
              h->frames, s[0x53], s[0x54], s[0x55], s[0x56], s[0x57], s[BR_SHAKE_X_ON], s[BR_SHAKE_X_ON + 3], s[BR_SHAKE_X_ON + 5], s[BR_SHAKE_X_ON + 6], s[BR_SHAKE_X_ON + 7],
              s[BR_SHAKE_Y_ON], s[BR_SHAKE_Y_ON + 3], s[BR_SHAKE_Y_ON + 5], s[BR_SHAKE_Y_ON + 6], s[BR_SHAKE_Y_ON + 7], s[BR_SHAKE_LAYER_MASK]);
    return;
  }
  if (hn > 5) {                                                    // D1/F686 holds six handlers; past them the words are code
    if (battleFleeProgTraceOn()) fprintf(stderr, "fxpal f%d op80 $53=%02X past D1/F686's six handlers\n", h->frames, a53);
    return;
  }
  int X = a53 & 0xF0;                                              // D1/F74D
  for (int y = 0; y < 8; y++) { s[BR_PAL_STAGE_A_REC + 1 + y] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALREC_A + X + y)); s[BR_PAL_STAGE_B_REC + 1 + y] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALREC_B + X + y)); }
  s[BR_PAL_STAGE_A_REC] = s[BR_PAL_STAGE_B_REC] = (uint8_t)(((a54 & 0x40) ? 0x10 : 0x00) | 0x40);   // D1/F769-F776
  s[BR_PAL_STAGE_A_REC + 6] = s[BR_PAL_STAGE_B_REC + 6] = (uint8_t)(a54 & 0x07);                   // D1/F779-F780
  { int x = (a54 & 0x38) >> 1;                                     // D1/F783-F7A2
    s[BR_PAL_STAGE_A_REC + 4] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALTICK_TBL + x)); s[BR_PAL_STAGE_A_REC + 5] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALTICK_TBL + x + 1));
    s[BR_PAL_STAGE_B_REC + 4] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALTICK_TBL + x + 2)); s[BR_PAL_STAGE_B_REC + 5] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALTICK_TBL + x + 3)); }
  { int x = (a54 & 0x38) >> 2;                                     // D1/F7A5-F7B7
    s[BR_PAL_STAGE_A_REC + 3] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALSTEP_TBL + x)); s[BR_PAL_STAGE_B_REC + 3] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALSTEP_TBL + x + 1)); }
  static const uint16_t al[4] = { 0xCCC8, 0xCCC9, 0xCCD4, 0xCCD5 };
  if (a54 & 0x80) {                                                // D1/F7BA BPL
    if (a54 & 0x40) { for (int i = 0; i < 4; i++) if (s[al[i]] == 0) s[al[i]] = 0x80; }   // D1/F7EF-F814
    else { for (int i = 0; i < 4; i++) s[al[i]] = s[al[i]] ? 0x80 : 0x00; s[BR_PAL_RECORD_COMMIT]++; goto staged; }   // D1/F7C4-F7EC
  }
  if (a54 & 0x40) {                                                // D1/F817-F836: swap acc and limit
    uint8_t t = s[BR_PAL_STAGE_A_ACC]; s[BR_PAL_STAGE_A_ACC] = s[BR_PAL_STAGE_A_LIMIT]; s[BR_PAL_STAGE_A_LIMIT] = t;
    t = s[BR_PAL_STAGE_B_ACC]; s[BR_PAL_STAGE_B_ACC] = s[BR_PAL_STAGE_B_LIMIT]; s[BR_PAL_STAGE_B_LIMIT] = t;
  }
  s[BR_PAL_RECORD_COMMIT]++;                                                     // D1/F839
staged:
  if (battleFleeProgTraceOn())
    fprintf(stderr, "fxpal f%d op80 %02X %02X -> A %02X %02X %02X %02X %02X %02X %02X %02X %02X  B %02X %02X %02X %02X %02X %02X %02X %02X %02X\n",
            h->frames, a53, a54, s[BR_PAL_STAGE_A_REC], s[BR_PAL_STAGE_A_REC + 1], s[BR_PAL_STAGE_A_REC + 2], s[BR_PAL_STAGE_A_REC + 3], s[BR_PAL_STAGE_A_REC + 4], s[BR_PAL_STAGE_A_REC + 5], s[BR_PAL_STAGE_A_REC + 6], s[BR_PAL_STAGE_A_ACC], s[BR_PAL_STAGE_A_LIMIT],
            s[BR_PAL_STAGE_B_REC], s[BR_PAL_STAGE_B_REC + 1], s[BR_PAL_STAGE_B_REC + 2], s[BR_PAL_STAGE_B_REC + 3], s[BR_PAL_STAGE_B_REC + 4], s[BR_PAL_STAGE_B_REC + 5], s[BR_PAL_STAGE_B_REC + 6], s[BR_PAL_STAGE_B_ACC], s[BR_PAL_STAGE_B_LIMIT]);
}
// CD/0B51 (NMI, D092C): the shake's two axes and $CCC0 (battleShakeFrame), then CD/0C48: $CCE5 bit 0 -> $CCC1 x18 to
// $0580 (records 8/9), bit 7 -> $CCD9 x12 to $0598 (records 10/11). A record the main loop's CD/0009 arms is staged
// after the frame's NMI, so it waits for the next tick's commit (battle_effect_orbit.md, source notes).
int g_fxTeardownPreNmi, g_fxPalArmedPreNmi;
int g_fxShadowStageDue;                                    // CD/048F's stage, owed after this tick's NMI head
int g_fxTdTailDue;                                         // CD/0497-04A1, owed after this tick's NMI (its tail)
void battleFxPalCommit(CtBattleHost* h) {
  uint8_t* s = h->mem;
  battleShakeFrame(h);                                             // CD/0B51-0C47 (the shake's two axes and $CCC0)
  int e = s[BR_PAL_RECORD_COMMIT];
  if (!e) return;                                                  // CD/0C4B
  int held = g_fxPalArmedPreNmi ? (e & 0x80) : 0;                 // armed this frame by the main loop's CD/0453: this
  g_fxPalArmedPreNmi = 0;                                          //   NMI ran before it, so it sees $CCE5 without bit 7
  e &= ~held;
  if (!e) return;
  if (e & 0x80) { memmove(s + 0x0598, s + 0xCCD9, 0x0C); s[BR_PAL_RECORD_COMMIT] = (uint8_t)(e & 0x7F); }   // CD/0C4F-0C65 (`LDA #000B`: 12 bytes)
  else          { memmove(s + 0x0580, s + 0xCCC1, 0x18); s[BR_PAL_RECORD_COMMIT] = (uint8_t)((e & 0xFE) | held); }   // CD/0C69-0C7F
  if (battleFleeProgTraceOn()) fprintf(stderr, "fxpal f%d commit CCE5=%02X -> %02X\n", h->frames, e, s[BR_PAL_RECORD_COMMIT]);
}
// CD/092F-0972 (the NMI, after CD/092C): the battle windows' side. On even $7C with no layout open ($CA1E == 0), $EC
// against $CA21, then the held pad $00F8 bit 0 toggles $CA21 / $EC once per press ($CA23). The pad is the previous
// frame's latch (the NMI's `JSL C2/8002` comes after, CD/09C6): padF8Prev. battle_effect_orbit.md, source notes.
void battleWindowSideFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if ((s[BR_NMI_FRAME_COUNT] & 1) || s[BR_HUD_BAND_MODE]) return;                       // CD/092F-0938
  if (s[BR_BAND_SIDE_REQ] != s[BR_HUD_SIDE_WANTED]) {                                    // CD/093A-094A
    s[BR_HUD_SIDE_WANTED] = (uint8_t)((s[BR_HUD_SIDE_WANTED] + 1) & 1); s[BR_BAND_SIDE_REQ] = s[BR_HUD_SIDE_WANTED];
  }
  if ((s[BR_BATTLE_FLAGS_BOOT_COPY] & 0x20) || !(h->padF8Prev & 0x01)) { s[BR_HUD_SIDE_KEY_LATCH] = 0; return; }   // CD/094C-0957 -> CD/0970
  if (s[BR_HUD_SIDE_KEY_LATCH]) return;                                           // CD/0959-095C
  s[BR_HUD_SIDE_WANTED] = (uint8_t)((s[BR_HUD_SIDE_WANTED] + 1) & 1); s[BR_BAND_SIDE_REQ] = s[BR_HUD_SIDE_WANTED];   // CD/095E-0967
  s[BR_HUD_SIDE_KEY_LATCH] = 1;                                                   // CD/0969-096B
}
// CD/0B1E (after the runner, CD/09B8): while $99D2 is 01..7F, a live record 8..11 whose range runs past $99D3 is cut to it.
void battleFxPalClamp(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if ((s[BR_ARENA_KIND] & 0x80) || !s[BR_ARENA_KIND]) return;                    // CD/0B21-0B23
  for (int X = 0; X < 0x30; X += 0x0C) {
    if (!s[BR_OBJSLOT_REC + 0x60 + X] || (s[BR_OBJSLOT_REC + 0x61 + X] & 0x80)) continue;        // CD/0B27-0B2F
    int end = s[BR_OBJSLOT_REC + 0x61 + X] + s[BR_OBJSLOT_REC + 0x62 + X];
    if ((end & 0xFF) > s[BR_ARENA_CGRAM_FIRST])                                  // CD/0B31-0B3A (8-bit ADC; CMP / BEQ / BCC)
      s[BR_OBJSLOT_REC + 0x62 + X] = (uint8_t)(s[BR_ARENA_CGRAM_FIRST] - s[BR_OBJSLOT_REC + 0x61 + X]);        // CD/0B3C-0B43
  }
}
// CD/0E9D: carry clear (0) for the effects that load no graphics -- $CCA2 in {86, 7B..7F} -- set (1) for the rest.
int battleFxHasGraphics(int fx) { return !(fx == 0x86 || (fx >= 0x7B && fx <= 0x7F)); }
// CD/107D: the effect's BG3 tile blocks, 16 x $CA01 tiles each, built into $7E:D000 + 0x200 per block from the layout
// D1:A575[$C9FE] (a stride byte, presence masks, a tile stream). $73 = X on entry; only its low byte reaches CD/1169's
// 8-bit ADC. battle_fx_program_census.md, source notes.
static void battleFxBlocksBuild(CtBattleHost* h, int x73) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  s[BR_FX_LAYOUT_CYCLE_COUNT] = 0;                                                   // CD/107F
  const int v70 = 0x00, v71 = 0x38, v6F = 0x00;                    // CD/1082-1088
  long dst = 0xD000;                                               // CD/108E [$57] = 7E:D000
  s[BR_FX_LAYOUT_ROW] &= 0x3F;                                               // CD/1097
  for (int blk = 0; blk < 256 && dst + 0x200 <= 0x10000; blk++) {
    int rows = s[BR_FX_LAYOUT_ROW + 5];                                          // CD/109F $6D
    int li = s[BR_FX_LAYOUT_ROW + 2] | (s[BR_FX_LAYOUT_ROW + 3] << 8);
    long pa = (long)ROM_FX_LAYOUT_PTR + ((li * 2) & 0xFFFF);
    if (pa + 1 >= rl) return;
    int lp = CtRomByte(rom, 0x400000L, (long)(pa)) | (CtRomByte(rom, 0x400000L, (long)(pa + 1)) << 8);                         // CD/10AB $53 (bank $55 = D1)
    s[BR_FX_LAYOUT_STRIDE] = CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + lp)); s[BR_FX_LAYOUT_STRIDE + 1] = 0;              // CD/10B1 `AND #00FF / STA $CAAB`
    for (int y = 1; y < 0x21; y++) s[BR_FX_LAYOUT_CYCLE_COUNT + y] = CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + ((lp + y) & 0xFFFF)));   // CD/10BC: $CAAE..$CACD
    lp = (lp + ((s[BR_FX_LAYOUT_ROW + 5] * 2) + 1)) & 0xFFFF;                    // CD/10C8-10D3
    int col = 0, row = 0, mi = 0, n5F = 1, m63 = 0;                // CD/10D5 16-bit STZ $65 (+$66), STZ $61; $5F = 1
    for (;;) {
      if (--n5F == 0) { n5F = 8; m63 = s[BR_FX_LAYOUT_CYCLE_COUNT + 1 + mi++]; }         // CD/10E0-10EF
      int bit = m63 & 0x80; m63 = (m63 << 1) & 0xFF;               // CD/10F1 ASL $63
      if (bit) {
        int y = row * 32 + CtRomByte(rom, 0x400000L, (long)(ROM_FX_COL_TBL + ((col + v6F) & 0xFF)));   // CD/10F8-1111
        int t = CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + lp));                             // CD/1115 LDA [$53]
        if (s[BR_FX_LAYOUT_STRIDE] & 0x80) {                                    // CD/111E: one byte per tile, cycling
          s[BR_FX_LAYOUT_CYCLE_COUNT]++; lp = (lp + 1) & 0xFFFF;
          if (!(s[BR_FX_LAYOUT_CYCLE_COUNT] & 0x1F)) lp = (lp - 0x20) & 0xFFFF;
        } else lp = (lp + s[BR_FX_LAYOUT_STRIDE]) & 0xFFFF;                     // CD/113A $53 += stride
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
    li = (li + 1) & 0xFFFF; s[BR_FX_LAYOUT_ROW + 2] = (uint8_t)li; s[BR_FX_LAYOUT_ROW + 3] = (uint8_t)(li >> 8);   // CD/11A9 16-bit INC
    if (--s[BR_FX_LAYOUT_ROW] == 0) break;                                   // CD/11AF DEC $C9FC / BEQ
  }
}
// The effect load: JSL CD/0018 -> CD/0D28 `STZ $5D9B / JSR CD/0EBD / JSR CD/0D33`; its frames are
// battleFxActionLoadFrame's (disasm/notes/battle_fx_program_census.md sec. 8.1).
// CD/1004-1051 (battleFxPalReload): D1:6002[id*8]'s words for $CA95 / $CA96 into the base page and the live one; FF
// skips. The load falls into it; program ops D2 (CD/1AB2) and B9 (CD/1F3C) JMP to it.
static void battleFxPalReload(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  for (int k = 0; k < 2; k++) {
    int id = s[BR_FX_PALETTE_ID + k]; if (id == 0xFF) continue;              // CD/1009 / CD/1030 BEQ
    int base = k ? 0x203A : 0x2032;
    for (int w = 0; w < 3; w++) {                                  // CD/1013-1024 / CD/103B-104C (Y = 0, 2, 4)
      long a = (long)ROM_FX_PAL_TBL + id * 8 + w * 2;
      s[base + w * 2] = s[base + 0x200 + w * 2] = CtRomByte(rom, 0x400000L, (long)(a));
      s[base + w * 2 + 1] = s[base + 0x200 + w * 2 + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));
    }
  }
}
// The load on its frames (every CD/3E75 wait is one frame): f = frames from the load's start, w = the palette wait
// (battleActLoadWait). f 0 begin, f w / w+1 the regs, f w+2..w+5 the head and the four sheets, f w+6 the fill, f w+7
// the map's second packet, f w+8 the blocks, the palette and CD/0D33's arm. battle_fx_program_census.md sec. 8.1.
int battleFxLoadRemap(const uint8_t* s, int fx) {           // CD/0EBD-0EDA: effect 88 is one of three
  if (fx != 0x88) return fx;
  if (s[BR_ACTION_ROLES + 4] == 7) return 0x88;                                 // CD/0EC2-0EC7
  if (s[BR_ACTION_ROLES + 3] == 7) return 0x89;                                 // CD/0EC9-0ECE
  return 0x8A;                                                     // CD/0ED0
}
void battleFxLoadBegin(CtBattleHost* h, int fx) {           // f 0
  uint8_t* s = h->mem;
  s[BR_FX_PROGRAM_RUNNING] = 0;                                                   // CD/0D28
  fx = battleFxLoadRemap(s, fx);
  s[BR_FX_PROGRAM_ID] = (uint8_t)fx; s[BR_FX_WOBBLE_STEP] = 0; s[BR_FX_REC_TIMEOUT] = 0;           // CD/0EDE-0EE4
  s[BR_FX_LINE_WAVE_LAYER] = s[BR_FX_LINE_WAVE_LAYER + 1] = s[BR_FX_LINE_WAVE_LAYER + 2] = s[BR_FX_LINE_WAVE_LAYER + 3] = s[BR_FX_LINE_WAVE_LAYER + 4] = s[BR_FX_LINE_WAVE_LAYER + 5] = 0;   // CD/0EE9-0EEF
  s[BR_FX_BAND_HALF_HEIGHT] = s[BR_FX_BAND_LEFT] = s[0xCD3A] = s[0xCD3B] = 0;               // CD/0EF2-0EF5
}
void battleFxLoadRegs(CtBattleHost* h) {                    // f w (graphics only)
  uint8_t* s = h->mem;
  if (s[BR_BATTLE_FLAGS_3] & 1) s[BR_PPU_STAGE_TM] &= 0xFD; else s[BR_PPU_STAGE_TM] = 0x13;     // CD/0F0C-0F11 / CD/0F28-0F2A
  s[BR_PPU_STAGE_TM + 2] = s[BR_PPU_STAGE_TM + 3] = 0;                                       // CD/0F2D-0F30
}
void battleFxLoadRegs2(CtBattleHost* h) {                   // f w+1 (graphics only)
  uint8_t* s = h->mem;
  s[BR_PPU_STAGE_CGWSEL + 2] = s[BR_PPU_STAGE_CGWSEL + 3] = 0; s[BR_PPU_STAGE_CGWSEL] = s[BR_PPU_STAGE_CGWSEL + 1] = 0;            // CD/0F36-0F3C
}
static int battleFxLoadSheetBase(const uint8_t* s) {               // CD/0F75-0F82: the X CD/0FA2 keeps on the stack
  return s[BR_FX_LAYOUT_ROW + 1] | (((s[BR_FX_LAYOUT_ROW] >> 6) & 1) << 8);
}
void battleFxLoadHead(CtBattleHost* h, int fx) {            // f w+2 (graphics), f 0 (none)
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  fx = battleFxLoadRemap(s, fx);
  s[BR_FX_PROGRAM_ID] = (uint8_t)fx;                                         // CD/0F43
  for (int k = 0; k < 4; k++) s[BR_FX_SLOT_PROGRAM_ID + k] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PROGRAM_TBL + fx * 4 + k));   // CD/0F4F-0F5C
  s[BR_FX_BLOCK_LAST_QUADRANT] = s[BR_FX_BLOCK_LAST_SRC] = s[BR_FX_BLOCK_LAST_SRC + 1] = s[0xCD22] = 0xFF;            // CD/0F62-0F68
  for (int k = 0; k < 6; k++) s[BR_FX_LAYOUT_ROW + k] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + fx * 6 + k));    // CD/11B8
  s[0xCA33] = s[BR_FX_LAYOUT_ROW + 4]; s[0xCA34] = s[BR_FX_LAYOUT_ROW + 5];                    // CD/11DA
  s[0xCA1B] = s[BR_FX_LAYOUT_ROW + 4]; s[0xCA1C] = s[BR_FX_LAYOUT_ROW + 5];                    // CD/0F6F
  s[BR_FX_COLRAMP_COUNT] = 0x1F;                                                // CD/0F84
  if (!battleFxHasGraphics(fx)) return;                            // CD/0F8C BCS
  s[BR_BGSC_SHADOW + 2] = 0x7C; s[BR_BGMODE] = 0x49; s[BR_PPU_STAGE_TM + 2] = 0x17; s[BR_PPU_STAGE_TM + 3] = 0x17;   // CD/0F8F-0F9C
  s[BR_FX_SHEET_CURSOR] = 0;                                                   // CD/0F9F
}
void battleFxLoadSheet(CtBattleHost* h, int i) {            // f w+2+i, i = 0..3
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || i < 0 || i > 3) return;
  if (i) { s[BR_FX_SHEETS_LOADED]++; s[BR_FX_SHEET_CURSOR]++; }                             // CD/0FDD / CD/0FE3 (the sheet before's)
  battleFxSheetBuild(h, battleFxLoadSheetBase(s) + 2 * i);         // CD/0FA6 JSR CD/11E4 (X = $53 + 2i, CD/0FE0-0FE2)
  if (i == 3) for (int x = 0; x < 0x20; x++) { s[0x2FE0 + x] = 0; s[0x30E0 + x] = 0; }   // CD/0FB3-0FC3
  int va = CtRomByte(rom, 0x400000L, (long)(ROM_FX_SHEET_VRAM + i * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_FX_SHEET_VRAM + i * 2 + 1)) << 8);   // CD/0FC8
  long vb = (long)va * 2 - 0xA000;                                 // VRAM byte address, relative to fxBg3Chr
  if (vb >= 0 && vb + 0x400 <= (long)sizeof h->fxBg3Chr) memcpy(h->fxBg3Chr + vb, s + 0x2D00, 0x400);   // CD/0FDA
}
void battleFxLoadFill(CtBattleHost* h) {                    // f w+6
  uint8_t* s = h->mem;
  s[BR_FX_SHEETS_LOADED]++; s[BR_FX_SHEET_CURSOR]++;                                        // CD/0FDD / CD/0FE3 (sheet 3's), CD/0FE9 = 4
  for (long x = 0xD000; x < 0x10000; x += 2) { s[x] = 0xEE; s[x + 1] = 0x00; }   // CD/1052-107C
  memcpy(h->fxBg3Map, s + 0xD000, 0x400);                          // CD/0FF0-0FFD: the first packet, $7E:D000 -> VRAM $7C00
}
void battleFxLoadMap2(CtBattleHost* h) {                    // f w+7: the second, $7E:D400 -> VRAM $7E00
  memcpy(h->fxBg3Map + 0x400, h->mem + 0xD400, 0x400);
}
void battleFxLoadEnd(CtBattleHost* h) {                     // f w+8 (graphics only)
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int fx = s[BR_FX_PROGRAM_ID];
  battleFxBlocksBuild(h, battleFxLoadSheetBase(s));                // CD/1000 PLX, CD/1001 JSR CD/107D
  battleFxPalReload(h);                                            // CD/1004-1051
  if (battleFleeProgTraceOn())
    fprintf(stderr, "fxload f%d fx=%02X layout=%02X%02X%02X%02X%02X%02X pal=%02X/%02X map0=%02X%02X\n", h->frames, fx,
            CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + fx * 6)), CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + fx * 6 + 1)), CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + fx * 6 + 2)),
            CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + fx * 6 + 3)), CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + fx * 6 + 4)), CtRomByte(rom, 0x400000L, (long)(ROM_FX_LAYOUT_ROW + fx * 6 + 5)),
            s[BR_FX_PALETTE_ID], s[BR_FX_PALETTE_ID + 1], s[0xD000], s[0xD001]);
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
  h->mem[BR_ANIM_FX_PROGRAM] = (uint8_t)fx;                                    // the config's own store (C1/45E5 / C1/47E3 / C1/4523)
  battleFxLoad(h, fx);
  battleFxArmSlots(h, fx);
}
void battleFxArmSlots(CtBattleHost* h, int fx) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || fx == 0xFF) return;
  memset(s + 0xCA32, 0, 0x60);                                     // CD/0D33-0D46
  gBattleFxBg3Placed = 0;                                          // (a new program: slot 0's point is 0 again)
  for (int slot = 0; slot < 2; slot++) {
    int id = s[BR_FX_SLOT_PROGRAM_ID + slot]; if (id == 0xFF) continue;           // CD/0D53
    int X = slot * 0x10;
    int ptr = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PROGRAM_PTR + id * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_FX_PROGRAM_PTR + id * 2 + 1)) << 8);   // D15DC
    s[BR_FX_PROG_PTR + 2 + X] = 0xD1;                                          // D15EB
    s[BR_FX_PROG_DIVIDER + X] = CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + ptr)) & 0x0F;                 // D15EE-15F2: the per-frame divider
    s[BR_FX_PROG_DIVIDER_COUNT + X]++;                                               // D15F5
    s[BR_FX_PROG_PTR + X] = (uint8_t)(ptr + 1); s[BR_FX_PROG_PTR + 1 + X] = (uint8_t)((ptr + 1) >> 8);   // D15FA-15FD
    s[BR_FX_PROG_ACTIVE + X]++;                                               // D1603
    if (battleFleeProgTraceOn())
      fprintf(stderr, "fleeprog f%d slot%d arm id=%02X ptr=D1/%04X div=%d fx=%02X\n", h->frames, slot, id, ptr + 1, s[BR_FX_PROG_DIVIDER + X], fx);
  }
}
// The action's staging, frame by frame: C1/4833-48EB, one wait per frame, anchored at A = pr - CT_FX_LOAD_TO_FIRST_OP.
// The caster's sheets on rel 0-8, the effect load from rel 9, the tables at A+1..A+11, the script's first op at A+12; a
// no-graphics effect is the one-step load on rel 9 (CD/0EFB BCC). battle_fx_program_census.md sec. 8.1.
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
// HDMA channel 7 writes $2126-$2129 on every line from a 4-byte-per-line buffer [W1L W1R W2L W2R]; the program fills
// the one the display is not reading (`$7C & 1`, CD/0AEE / CD/38B6): A = $7E:C161.., B = $7E:C4E1.. .
// CD/3C00 (CD/3BFD = the same after `CLC / ADC #40`): the signed product of CE:F48E[a] and w = $5D8E.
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
  int t = CtRomByte(rom, 0x400000L, (long)((uint32_t)ROM_ANGLE_TBL + idx));                              // EE85B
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
static void btFxPolySides(const uint8_t* s, int w, const int* x, const int* y, int n, int wedge);
static void battleFxRaster(CtBattleHost* h, int n) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  s[BR_FX_WINDOW_PAIR] = (uint8_t)n;                                          // D1/F9B0
  int px[4], py[4];
  for (int k = 0; k < 4; k++) { px[k] = s[BR_FX_QUAD_X + n + k * 4]; py[k] = s[BR_FX_QUAD_Y + n + k * 4]; }   // D1/F9B3-F9D9
  int cx[4], cy[4]; for (int k = 0; k < 4; k++) { cx[k] = px[k]; cy[k] = py[k]; }   // (round the shape: 0-1, 1-3, 3-2, 2-0)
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
  btFxPolySides(s, n & 1, cx, cy, 4, 0);
}
// CD/2466-2493, the shared arms: `LDA $5D8E / TAY` (the half-width w), `$45 = $CD08 - 40`, `$47 = $45 + 80`, and with
// SEP #10 the four signed products of CD/3BFD / CD/3C00: c[0] = $49 = 3BFD($45) (+40: the cosine), c[1] = $4B = 3C00($45),
// c[2] = $45 = 3BFD($47), c[3] = $47 = 3C00($47). Ops D9 and AC reach it through CD/2466, op DA has its own copy
// (CD/193D-196A, the same instructions).
static void battleFxQuadArms(const uint8_t* rom, const uint8_t* s, int c[4]) {
  int w = s[BR_ASC_STORE + 0xE];
  int a45 = (s[BR_FX_SEGMENT_ANGLE] - 0x40) & 0xFF, a47 = (a45 + 0x80) & 0xFF;  // CD/246A-2475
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
  int x1 = s[BR_ASC_BOUND_POINT + Y], y1 = s[BR_ASC_BOUND_POINT + 1 + Y], x2 = s[BR_ASC_BOUND_POINT + 2 + Y], y2 = s[BR_ASC_BOUND_POINT + 3 + Y];
  s[BR_FX_QUAD_X + n] = (uint8_t)(x1 + c[0]); s[BR_FX_QUAD_Y + n] = (uint8_t)(y1 + c[1]);   // CD/249F-24E4
  s[BR_FX_QUAD_X + 4 + n] = (uint8_t)(x1 + c[2]); s[BR_FX_QUAD_Y + 4 + n] = (uint8_t)(y1 + c[3]);
  s[BR_FX_QUAD_X + 8 + n] = (uint8_t)(x2 + c[0]); s[BR_FX_QUAD_Y + 8 + n] = (uint8_t)(y2 + c[1]);
  s[BR_FX_QUAD_X + 0xC + n] = (uint8_t)(x2 + c[2]); s[BR_FX_QUAD_Y + 0xC + n] = (uint8_t)(y2 + c[3]);
  battleFxRaster(h, n);                                            // CD/24E9 JSL D1/F9AF
}
// Program op D9 n k (CD/19B1): the segment $5DA0+4k -> $5DA2+4k, clamped to x 08..F8, y 08..D4 in place (CD/2433),
// its angle to $CD08 (CD/1B22), the four corners at half-width w = $5D8E across it (CD/2466), rasterized as window n.
static void battleFxLine(CtBattleHost* h, int n, int k) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int X = (k * 4) & 0xFF;
  for (int j = 0; j < 4; j++) {                                    // CD/2433: CD/1B42 (x) / CD/1B50 (y)
    int v = s[BR_ASC_BOUND_POINT + X + j], hi = (j & 1) ? 0xD4 : 0xF8;
    if (v < 0x08) v = 0x08; else if (v >= hi) v = hi;
    s[BR_ASC_BOUND_POINT + X + j] = (uint8_t)v;
  }
  int x1 = s[BR_ASC_BOUND_POINT + X], y1 = s[BR_ASC_BOUND_POINT + 1 + X], x2 = s[BR_ASC_BOUND_POINT + 2 + X], y2 = s[BR_ASC_BOUND_POINT + 3 + X];
  int th = battleFxAngle(rom, x1, y1, x2, y2);
  s[BR_FX_SEGMENT_ANGLE] = (uint8_t)th;                                         // CD/1B3D
  battleFxQuadTail(h, n, X);                                       // CD/19BF JMP CD/2466
}
// ---- The battle effect layer: BG3 through the two windows, and colour math, per scanline ----
// Evaluated from the ROM's own HDMA tables (channels 0, 3-7: $C867 $C8EE $C91B $C948 $C975, h->fxWinTbl); fb row y
// takes transfers 0..y. `cov` = the arena composite's main-screen layer per pixel; gBattleFxRowModelled[] marks the
// lines whose sub screen is modelled. disasm/notes/battle_effect_orbit.md sec. 8.4, 9, 10.
typedef struct { const uint8_t* mem; uint16_t tbl; int unit; uint16_t ind, base; uint8_t rep; int doT, term; } BtHdmaCh;
static int battleFxBg3PixelP(const CtBattleHost* h, int x, int line, int bg3sc, int hs, int vs, int big, int* pri);
static int battleFxBg3Pixel(const CtBattleHost* h, int x, int line, int bg3sc, int hs, int vs, int big) {
  return battleFxBg3PixelP(h, x, line, bg3sc, hs, vs, big, NULL);
}
// ...and the tile's priority bit (map word bit 13) into *pri when asked.
static int battleFxBg3PixelP(const CtBattleHost* h, int x, int line, int bg3sc, int hs, int vs, int big, int* pri) {
  if (x >= CT_FXPIC_COLOUR) { if (pri) *pri = (x & CT_FXSCATTER_FRONT) != 0; return x & (CT_FXSCATTER_FRONT - 1); }   // (a scatter's, past the screen)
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
// The line cuts (docs/DECISIONS.md): every raster wait of the NMI's service (CD/3B82: CD/09AA's line 64, op C1's
// CD/1D93) ends at a line. Cut k keeps WRAM as it stood at its wait's exit; the HDMA runs above it read that copy, the
// runs from the last cut on the live WRAM. gBattleFxCutN = 0: no cut.
#define BT_LINE_CUTS 4
static uint8_t gBattleLineCutRam[BT_LINE_CUTS][0x10000];
const uint8_t* gBattleFxCutSnap[BT_LINE_CUTS];
int gBattleFxCutLine[BT_LINE_CUTS], gBattleFxCutN = 0;
// A preset is on the screen a frame after its install: D1/FE4C is the V-IRQ's, at the bottom of the picture
// (battleIrqFrame). battlePresetKeepOld saves the nine tables and the `$CA22` the install replaced;
// CtBattlePictureTables puts them in the picture's own copy of the page. battle_picture_lags.md, source notes.
static uint8_t gPresetOld[0xC9ED - 0xC867], gPresetOldSide;
static const CtBattleHost* gPresetOldH; static int gPresetOldF = -1;
void battlePresetKeepOld(CtBattleHost* h) {
  memcpy(gPresetOld, h->mem + 0xC867, sizeof gPresetOld); gPresetOldSide = h->mem[BR_HUD_SIDE_INSTALLED];
  gPresetOldH = h; gPresetOldF = h->frames;
}
void CtBattlePictureTables(const CtBattleHost* h, uint8_t* page) {
  // (in the exit tail the fight's frames stand still, and the picture's tables are the field's)
  if (!h || !h->mem || gPresetOldH != h || gPresetOldF != h->frames || gBattleTailHdma) return;
  for (int k = 0; k <= gBattleFxCutN; k++) {                       // the page, then each line cut's copy of it
    uint8_t* m = k ? gBattleLineCutRam[k - 1] : page;
    memcpy(m + 0xC867, gPresetOld, sizeof gPresetOld); m[BR_HUD_SIDE_INSTALLED] = gPresetOldSide;
  }
}
// The fixed colour carries over. COLDATA ($2132) is written only through channel 3's HDMA tables (no CPU store in the
// battle code), and an entry writes only the components its bits 5-7 name, so a frame's top lines keep the others from
// the previous frame's last run. That run is line 210's: at line 211 the V-IRQ D1/FE97 stores 0 into $420C and the HDMA
// stands. The compose leaves the components of that line here for the next compose (--sweepfxcompose sets them from the
// oracle's PPU). R | G << 5 | B << 10.
int gBattleFxFixCarry = 0;
// The MOSAIC register row by row: HDMA channel 6 feeds $2106 (CD/0A91-0A9B, table $7E:C975; the shadows `$BE9A` /
// `$C150`). A run on line L sets the lines after it and anchors the blocks' rows there; runs above a line cut read that
// cut's copy. battle_flee.md, "The MOSAIC" and its source notes.
// CtBattleLinesFill reads it with the other channels.
// gBattleFxFront[y * 256 + x] = 1 where the pixel this compositor wrote is BG3 in front of the sprites: mode 1 with $2105
// bit 3 (ppu.c's actMode 8: BG3's priority tiles ahead of OBJ priority 3). The host puts those pixels back after drawing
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
  uint8_t on, cgwsel, cgadsub, ts, tsw, bg3sc, big3, fix[3];
  int16_t w[4];                                                    // (a side's column may ask past the screen's 0-255)
  uint16_t hs3, vs3;
} BtFxRow;
static BtFxRow gBattleFxRow[256];
// `x0` > 0 / `wide`: the widescreen mod's arena (settings.h widescreen): `fb` is the wider picture with the view's
// column 0 at x0. A column outside the view takes its windows from the view's nearest column and samples BG3 at its own
// place; the frame's state (rows, front marks, the fixed colour's carry) stays the view's compose's, and BG3's front
// pixels are finished here, since no sprite stands in the sides.
// A line whose colour math adds a sub screen of the sprites alone (TS = OBJ, CGWSEL bit 1) to BG3 and nothing else
// (battle_effect_orbit.md sec. 12); and one whose sub screen is the main screen less BG3 (sec. 10), the two screens
// windowed alike: a layer's TMW / TSW bit counts only where one of its windows is on (ppu_getWindowState).
static int battleFxSubRest(int TM, int TS, int TMW, int TSW, int cgwsel, int cgadsub, const uint8_t* ws) {
  const int won = ((ws[0] & 0x0A) ? 0x01 : 0) | ((ws[0] & 0xA0) ? 0x02 : 0) | ((ws[1] & 0xA0) ? 0x08 : 0)
                | ((ws[2] & 0x0A) ? 0x10 : 0);                    // (THE LAYERS A WINDOW IS ON)
  return (cgwsel & 0x02) && (TS & 0x1B) && !(TS & 0x04) && (TS & 0x1B) == (TM & 0x1B) && !((TSW ^ TMW) & 0x1B & won)
         && !(cgadsub & 0x3B);
}
// The sub screen is the arena alone (`TS & 1F` = `TM & 03`): a BG3 pixel takes the arena's pixel under it, or the fixed
// colour over the backdrop. And the main screen less BG3 with one more BG layer (`TS & 3 & ~TM`): the extra layer's
// pixels are the field's to hand in (CtBattleFxLayerAlone: R G B and flag bits 0-4). battle_effect_orbit.md,
// "The sub screen with one more BG layer" and source notes.
static const uint8_t* gBattleFxAlone[2]; static const uint8_t* gBattleFxSubEObjPrio;   // BG1's, BG2's own picture
void CtBattleFxLayerAlone(int layer, const uint8_t* rgbf) { if (layer == 1 || layer == 2) gBattleFxAlone[layer - 1] = rgbf; }
void CtBattleFxObjPrio(const uint8_t* objPrio) { gBattleFxSubEObjPrio = objPrio; }
static int battleFxSubMore(int TM, int TS, int TMW, int TSW, int cgwsel, int cgadsub, const uint8_t* ws) {
  const int won = ((ws[0] & 0x0A) ? 0x01 : 0) | ((ws[0] & 0xA0) ? 0x02 : 0) | ((ws[1] & 0xA0) ? 0x08 : 0)
                | ((ws[2] & 0x0A) ? 0x10 : 0);
  const int ex = TS & 0x03 & ~TM;
  return (ex == 1 || ex == 2) && (cgwsel & 0x02) && !(TS & 0x04) && (TS & 0x1B & ~ex) == (TM & 0x1B)
         && !((TSW ^ TMW) & 0x1B & ~ex & won) && !(TSW & ex & won) && !(cgadsub & 0x3B);
}
// ...whose own picture this frame has none of (it is drawn after the lines are read: the reading goes by the registers alone, and
// whoever draws from them asks here). 1: the line's math cannot be made, the arena stands.
static int btFxAloneNone(const CtFrameFightRegs* R) {
  const int ex = R->TS & 0x03 & ~R->TM;
  return (R->cgwsel & 0x02) && (R->cgadsub & 0x3F) && (ex == 1 || ex == 2) && !gBattleFxAlone[ex - 1];
}
static int battleFxSubArena(int TM, int TS, int TMW, int TSW, int cgwsel, int cgadsub, const uint8_t* ws) {
  const int won = ((ws[0] & 0x0A) ? 0x01 : 0) | ((ws[0] & 0xA0) ? 0x02 : 0);
  return (cgwsel & 0x02) && (TS & 0x03) && (TS & 0x1F) == (TM & 0x03) && !((TSW ^ TMW) & 0x03 & won) && !(cgadsub & 0x3B);
}
static int battleFxSubObjOnly(int TS, int TSW, int cgwsel, int cgadsub, const uint8_t* ws) {
  return (cgwsel & 0x02) && (TS & 0x1F) == 0x10 && !(cgadsub & 0x3B) && !((TSW & 0x10) && (ws[2] & 0x0A));
}
// A line under its registers (R = what the HDMA left for it): what decides its pixels, and which of its columns' it shares. It
// reads nothing of another line's pixels and marks its own line only: the lines are drawn on every core. `past`: a line of a
// taller picture past the screen's, `line` the line it would be. 0 = no math, no BG3, no window on it: the arena stands.
static int btFxLineOf(CtBattleFxLine* c, const CtBattleHost* h, int W, int x0, int wide, int line, const CtFrameFightRegs* R, int past) {
    const uint8_t* ws = h->fxWinSel;
    const int TM = R->TM, TS = R->TS, TMW = R->TMW, TSW = R->TSW, cgwsel = R->cgwsel, cgadsub = R->cgadsub;
    const int hs3 = R->hs3, vs3 = R->vs3; const uint8_t* reg = R->reg;
    int bg3Main = (TM & 0x04) != 0;
    c->subRest = battleFxSubRest(TM, TS, TMW, TSW, cgwsel, cgadsub, ws);
    c->subObj = battleFxSubObjOnly(TS, TSW, cgwsel, cgadsub, ws);   // the sub screen is the sprites alone (below)
    c->subArena = battleFxSubArena(TM, TS, TMW, TSW, cgwsel, cgadsub, ws);   // ...or the arena alone
    c->subMore = battleFxSubMore(TM, TS, TMW, TSW, cgwsel, cgadsub, ws);     // ...or the main screen's and one more BG
    // ...the arena's layers the main screen carries (`TM & 3`), every one of them behind a window (its TMW bit and an
    // enable in W12SEL): where they are all inside, the pixel is the backdrop's. battle_effect_orbit.md, source notes.
    const int tmA = TM & 0x03;
    const int arenaWin = tmA && (!(tmA & 1) || ((TMW & 1) && (ws[0] & 0x0A))) && (!(tmA & 2) || ((TMW & 2) && (ws[0] & 0xA0)));
    const int oneWin = tmA == 3 && !arenaWin && (((TMW & 1) && (ws[0] & 0x0A)) || ((TMW & 2) && (ws[0] & 0xA0)))
                       && gBattleFxAlone[((TMW & 1) && (ws[0] & 0x0A)) ? 1 : 0];
    if (!(cgadsub & 0x3F) && !bg3Main && !arenaWin && !oneWin) return 0;
    const int sub3 = (TS & 0x04) != 0, big3 = (reg[0x05] & 0x40) != 0;
    // Past the view (mods): a figure the program placed has its own pixels there, and of the map's repeats (every 256, 512 or
    // 1024 columns) only the one nearest the view (`once`: the columns on each side); a picture of the screen goes on by
    // battle_fxpic.h, and on the taller picture's lines (`past`) where its map has nothing.
    int ly = line;
    c->once = !gBattleFxBg3Placed ? 1 << 20 : (((big3 ? 0x200 : 0x100) << (reg[0x09] & 1)) - 256) / 2;
    c->pic = (bg3Main || sub3) && big3 && CtBattleFxPicLine(c, line, hs3, vs3, past, &ly);
    c->h = h; c->R = R; c->W = W; c->x0 = x0; c->wide = wide; c->line = line; c->arenaWin = arenaWin; c->oneWin = oneWin;
    c->ly = ly; c->marks = !wide && W <= 256 && line < 256;
    return 1;
}
// The 8 bits of a channel whose math came to v (-62..124), whole or halved, clamped to 5 bits: s_actOut[v + ACT_ZERO(halved)].
#define ACT_ZERO(half) (64 + 192 * (half))
static uint8_t s_actOut[2 * 192];
static void btFxOutMake(void) {
  for (int i = 0; i < 2 * 192; i++) { int v = (i % 192 - 64) >> (i / 192); v = v < 0 ? 0 : v > 31 ? 31 : v; s_actOut[i] = (uint8_t)(v << 3 | v >> 2); }
}
// The windows' edges as column xs of a side meets them: the shape's own where they are known; else the column is in or out of
// the window as the view's nearest column is (a flash that fills the view fills the sides).
static void btFxSideEdges(const CtFrameFightRegs* R, int xs, int w, int* left, int* right) {
  if (R->sideOn >> w & 1) { *left = R->side[w][0]; *right = R->side[w][1]; return; }
  const int near = xs < 0 ? 0 : 255, in = *left <= near && near <= *right;
  *left = in ? xs : xs + 1; *right = xs;
}
// What the line does to a pixel of column x whose arena layer is `layer` (0 BG1, 1 BG2, 2 BG3, 5 the backdrop), whatever the
// arena's colour there: s_actOut[mul * arena + add], 5 bits a channel; and what it marks (the view's).
static void btFxAct(const CtBattleFxLine* c, int x, int layer, CtBattleFxAct* o) {
    const CtBattleHost* h = c->h; const CtFrameFightRegs* R = c->R; const uint8_t* ws = h->fxWinSel; const uint8_t* reg = R->reg;
    const int TM = R->TM, TS = R->TS, TMW = R->TMW, TSW = R->TSW, cgwsel = R->cgwsel, cgadsub = R->cgadsub, wide = c->wide, line = c->line, ly = c->ly;
    const int fixR = R->fixR, fixG = R->fixG, fixB = R->fixB, hs3 = R->hs3, vs3 = R->vs3, tmA = TM & 0x03;
    const int subRest = c->subRest, subObj = c->subObj, subArena = c->subArena, subMore = c->subMore;
    int bg3Main = (TM & 0x04) != 0, addSub = (cgwsel & 0x02) != 0;
    int sub3 = (TS & 0x04) != 0, win3M = (TMW & 0x04) != 0, win3S = (TSW & 0x04) != 0;
    int half = (cgadsub & 0x40) != 0, subtract = (cgadsub & 0x80) != 0;
    int clip = (cgwsel >> 6) & 3, prevent = (cgwsel >> 4) & 3;
    int big3 = (reg[0x05] & 0x40) != 0;
    int bg3Top = (reg[0x05] & 0x07) == 1 && (reg[0x05] & 0x08);    // ppu.c actMode 8: BG3's priority tiles ahead of everything
    int w1l = reg[0x26], w1r = reg[0x27], w2l = reg[0x28], w2r = reg[0x29];
    int e31 = (ws[1] >> 1) & 1, i31 = ws[1] & 1, e32 = (ws[1] >> 3) & 1, i32 = (ws[1] >> 2) & 1, l3 = (ws[3] >> 4) & 3;
    int e51 = (ws[2] >> 5) & 1, i51 = (ws[2] >> 4) & 1, e52 = (ws[2] >> 7) & 1, i52 = (ws[2] >> 6) & 1, l5 = (ws[4] >> 2) & 3;
    const int back = layer > 1;                                    // (no pixel of BG1's or BG2's there)
    int mul = 1, r = 0, g = 0, b = 0, shift = 0;                   // the pixel: mul times the arena's own, and r g b
    #define BT_FX_MATH(m, R_, G_, B_, H_) { shift = H_; if (subtract) { mul -= m; r -= R_; g -= G_; b -= B_; } else { mul += m; r += R_; g += G_; b += B_; } }
    #define BT_FX_PENDING() ((uint32_t)r | (uint32_t)g << 5 | (uint32_t)b << 10 | (uint32_t)subtract << 15 | (uint32_t)half << 16 \
                             | (uint32_t)fixR << 17 | (uint32_t)fixG << 22 | (uint32_t)fixB << 27)
    memset(o, 0, sizeof *o);
      const int xs = x - c->x0;                                    // (the view's column)
      if (xs < 0 || xs > 255) { btFxSideEdges(R, xs, 0, &w1l, &w1r); btFxSideEdges(R, xs, 1, &w2l, &w2r); }
      const int xb = CtBattleFxPicColumn(c, xs), far3 = xb == CT_FXPIC_NOTHING;   // (BG3's column)
      int w3 = -1, px3 = -1, front = 0, low3 = 0, r3 = 0, g3 = 0, b3 = 0;
      // The arena's own layers through the windows (ppu_getPixel: TMW with W12SEL's enables, WBGLOG combining): both taken
      // away -> the backdrop's pixel; one of the two alone -> inside its window the other layer's own
      // (CtBattleFxLayerAlone) or the backdrop's. battle_effect_orbit.md, "one arena layer behind a window".
      if (layer < 2 && c->oneWin && !wide && xs >= 0 && xs < 256 && line < 256) {
        const int wl = ((TMW & 1) && (ws[0] & 0x0A)) ? 1 : 2;      // the layer its window takes away
        const int in = wl == 1 ? battleFxWinState((ws[0] >> 1) & 1, ws[0] & 1, (ws[0] >> 3) & 1, (ws[0] >> 2) & 1, ws[3] & 3, xs, w1l, w1r, w2l, w2r)
                               : battleFxWinState((ws[0] >> 5) & 1, (ws[0] >> 4) & 1, (ws[0] >> 7) & 1, (ws[0] >> 6) & 1, (ws[3] >> 2) & 3, xs, w1l, w1r, w2l, w2r);
        if (in) {
          const uint8_t* e = gBattleFxAlone[2 - wl] + ((size_t)line * 256 + xs) * 4;
          if (e[3] & 1) { mul = 0; r = e[0] >> 3; g = e[1] >> 3; b = e[2] >> 3; layer = 2 - wl; }
          else { int wv = h->fxCgram[0] | (h->fxCgram[1] << 8); mul = 0; r = wv & 0x1F; g = (wv >> 5) & 0x1F; b = (wv >> 10) & 0x1F; layer = 5; }
          o->off = c->W <= 256;     // (the layer's priority tiles are gone with it)
        }
      }
      if (layer < 2 && c->arenaWin) {
        int in1 = !(tmA & 1) || battleFxWinState((ws[0] >> 1) & 1, ws[0] & 1, (ws[0] >> 3) & 1, (ws[0] >> 2) & 1, ws[3] & 3, xs, w1l, w1r, w2l, w2r);
        int in2 = !(tmA & 2) || battleFxWinState((ws[0] >> 5) & 1, (ws[0] >> 4) & 1, (ws[0] >> 7) & 1, (ws[0] >> 6) & 1, (ws[3] >> 2) & 3, xs, w1l, w1r, w2l, w2r);
        if (in1 && in2) {
          int wv = h->fxCgram[0] | (h->fxCgram[1] << 8);
          mul = 0; r = wv & 0x1F; g = (wv >> 5) & 0x1F; b = (wv >> 10) & 0x1F; layer = 5;
          if (c->marks) o->off = 1;
        }
      }
      if ((layer == 5 || bg3Top) && bg3Main) {                     // the backdrop: BG3 shows through on the main screen --
        w3 = battleFxWinState(e31, i31, e32, i32, l3, xs, w1l, w1r, w2l, w2r);   // or, in actMode 8, its priority tiles
        if (!(win3M && w3) && !far3) {                             //   in front of the arena's BG1/BG2
          int pri3 = 0;
          px3 = battleFxBg3PixelP(h, xb, ly + 1, reg[0x09], hs3, vs3, big3, &pri3);
          if (px3 && (layer == 5 || pri3)) {
            int wv = h->fxCgram[px3 * 2] | (h->fxCgram[px3 * 2 + 1] << 8);
            mul = 0; r = wv & 0x1F; g = (wv >> 5) & 0x1F; b = (wv >> 10) & 0x1F; layer = 2;
            if (bg3Top && pri3 && c->marks) { o->mark = 1; front = 1; }
            else if (!bg3Top && pri3 && c->marks) { low3 = 1; r3 = r; g3 = g; b3 = b; }
            else if (bg3Top && pri3 && wide) front = 1;
          }
        }
      }
      int cw = battleFxWinState(e51, i51, e52, i52, l5, xs, w1l, w1r, w2l, w2r);
      if (clip == 3 || (clip == 2 && cw) || (clip == 1 && !cw)) mul = r = g = b = 0;
      int math = ((cgadsub >> layer) & 1) && !(prevent == 3 || (prevent == 2 && cw) || (prevent == 1 && !cw));
      if (math && layer == 2 && px3 > 0 && subArena) {             // the arena under BG3, sprite or not (the pixel in the
        if (back) BT_FX_MATH(0, fixR, fixG, fixB, 0) else BT_FX_MATH(1, 0, 0, 0, half)   //  fb is the arena's: the sprites come after)
        goto done;
      }
      if (math && layer == 2 && px3 > 0 && subMore && !front && !wide && xs >= 0 && xs < 256 && line < 256) {
        const uint8_t* e = gBattleFxAlone[(TS & 0x03 & ~TM) - 1] + ((size_t)line * 256 + xs) * 4;   // BG3 over the backdrop: the extra
        if (!(e[3] & 1)) BT_FX_MATH(0, fixR, fixG, fixB, 0)          //  layer's pixel is the sub screen's there, or nothing
        else BT_FX_MATH(0, (e[0] >> 3), (e[1] >> 3), (e[2] >> 3), half)
        goto done;
      }
      if (math && front && subMore && c->marks == 1) {   // in front of the sprites: finished once they
        o->mark = (uint8_t)(3 + (TS & 0x03 & ~TM));   //   are drawn (CtBattleFxFrontApply): 4 BG1, 5 BG2
        o->math = BT_FX_PENDING(); o->keep = 1; return;
      }
      if (math && front && (subRest || subMore) && c->marks == 2) { o->mark = 2; o->math = BT_FX_PENDING(); o->keep = 1; return; }   // (a side's sprite)
      if (math && front && (subRest || subMore) && wide) {         // (the sides: no sprite here -- CtBattleFxFrontApply's
        if (back) BT_FX_MATH(0, fixR, fixG, fixB, 0) else BT_FX_MATH(1, 0, 0, 0, half)   //  math against the arena's pixel, now)
        goto done;
      }
      if (math && front && subRest && !wide) {                     // in front of the sprites, over the sprites: finished
        o->mark = 2;                          //   by CtBattleFxFrontApply once they are drawn
        o->math = BT_FX_PENDING(); o->keep = 1; return;            // the fb keeps the arena's pixel for now
      }
      if (math && front && subObj) {                               // the sub screen is the sprites alone: the sprite under
        if (wide && c->marks != 2) {                               //   this pixel, or the fixed colour (no halving) where
          BT_FX_MATH(0, fixR, fixG, fixB, 0)                       //   there is none -- the sides have no sprite
          goto done;
        }
        o->mark = 3;                          // finished by CtBattleFxFrontApply once the sprites
        o->math = BT_FX_PENDING(); o->keep = 1; return;            //   are drawn (the fb keeps the arena's pixel)
      }
      if (math) {
        int sr = fixR, sg = fixG, sb = fixB, subLayer = 5;
        if (addSub && sub3) {
          if (w3 < 0) w3 = battleFxWinState(e31, i31, e32, i32, l3, xs, w1l, w1r, w2l, w2r);
          if (!(win3S && w3) && !far3) {
            int p = battleFxBg3Pixel(h, xb, ly + 1, reg[0x09], hs3, vs3, big3);
            if (p) { int wv = h->fxCgram[p * 2] | (h->fxCgram[p * 2 + 1] << 8);
                     sr = wv & 0x1F; sg = (wv >> 5) & 0x1F; sb = (wv >> 10) & 0x1F; subLayer = 2; }
          }
        }
        if (addSub && subLayer != 5) BT_FX_MATH(0, sr, sg, sb, half) else BT_FX_MATH(0, fixR, fixG, fixB, half && !addSub)
      }
      // Mode 1 without BGMODE bit 3 puts BG3's priority tiles between the sprites of OBJ priority 1 and 0: a sprite of
      // priority 0 drawn later is BEHIND this pixel, and BG3's math takes it as the sub pixel when the sub screen is the
      // sprites (CtBattleFxFrontApply marks 6-8). battle_effect_orbit.md, source notes.
      if (low3 && layer == 2 && (!math || !addSub || !(TS & 0x1B) || subObj)) {
        const int toObj = math && addSub && subObj;
        o->mark = (uint8_t)(!math ? 6 : toObj ? 8 : 7);
        o->math = (uint32_t)r3 | (uint32_t)g3 << 5 | (uint32_t)b3 << 10 | (uint32_t)subtract << 15
                                           | (uint32_t)(half && (toObj || !addSub)) << 16 | (uint32_t)fixR << 17
                                           | (uint32_t)fixG << 22 | (uint32_t)fixB << 27;
      }
    done:
      o->mul = (int8_t)mul;
      o->add[0] = (int16_t)(r + ACT_ZERO(shift)); o->add[1] = (int16_t)(g + ACT_ZERO(shift)); o->add[2] = (int16_t)(b + ACT_ZERO(shift));
    #undef BT_FX_MATH
    #undef BT_FX_PENDING
}
static inline int btFxLayerAt(int cov) { return cov & 1 ? 0 : cov & 2 ? 1 : cov & 4 ? 2 : 5; }   // ppu_getPixel's returned layer
static inline void btFxActDo(const CtBattleFxAct* a, uint8_t* d) {
  const int m = a->mul;
  d[0] = s_actOut[m * (d[0] >> 3) + a->add[0]]; d[1] = s_actOut[m * (d[1] >> 3) + a->add[1]]; d[2] = s_actOut[m * (d[2] >> 3) + a->add[2]];
}
// One row of a picture `d`, its arena layers `cv`.
static void btFxRowPixels(uint8_t* d, int W, const uint8_t* cv, const CtBattleHost* h, int x0, int wide, int line, const CtFrameFightRegs* R, int past) {
  CtBattleFxLine c;
  if (!btFxLineOf(&c, h, W, x0, wide, line, R, past)) return;
  for (int x = 0; x < W; x++, d += 3) {
    CtBattleFxAct a; btFxAct(&c, x, btFxLayerAt(cv[x]), &a);
    if (a.off) gBattleFxArenaOff[line * 256 + x] = 1;
    if (a.mark) { gBattleFxFront[line * W + x] = a.mark; if (a.mark > 1) gBattleFxFrontMath[line * W + x] = a.math; }
    if (!a.keep) btFxActDo(&a, d);
  }
}
// A line of several pictures (battle.h): each column's act is worked out once.
void CtBattleFxLineDo(CtBattleFxLine* c, uint8_t* rgb, const uint8_t* cov, int n) {
  for (int x = 0; x < c->W; x++)
    for (int i = 0; i < n; i++, rgb += 3) {
      const int layer = btFxLayerAt(*cov++), l = layer > 2 ? 3 : layer;
      CtBattleFxAct* const a = &c->act[l][x];
      if (!c->have[l][x]) { c->have[l][x] = 1; btFxAct(c, x, layer, a); }
      btFxActDo(a, rgb);
    }
}
// A band row that shows the arena takes the registers of arena row `best`, except what a program writes a line at a time,
// four bytes a record. There the row takes its own record, counted on from the best row's: the tables only leave the
// records for the band. docs/WIDESCREEN.md.
//   $C161 / $C4E1  a record a line: a circle's edges (CD/35A5, to line DE), BG3's scroll (ops B3, EB, ED, F3, to line 211)
//   $BD89          BG3's scroll, 32 records over and over (CD/0706)
//   $BB05          the colour ramp, 96 records over and over, each one setting B, G or R (CD/2D51)
static uint16_t btFxRecOn(uint16_t p, int d) {      // the record d lines on from p, or 0
  static const struct { uint16_t at, size; uint8_t loop; } T[] = {
    { BR_FX_LINE_BUFFER_A, 0x380, 0 }, { BR_FX_LINE_BUFFER_B, 0x380, 0 },
    { BR_ARENA_BG3_SCROLL_REC, 0x80, 1 }, { BR_COLRAMP_REC, 0x180, 1 } };
  for (int i = 0; i < 4; i++) {
    int o = p - T[i].at;
    if (o < 0 || o >= T[i].size) continue;
    o += 4 * d;
    if (T[i].loop) o = ((o % T[i].size) + T[i].size) % T[i].size;
    return o >= 0 && o < T[i].size ? (uint16_t)(T[i].at + o) : 0;
  }
  return 0;
}
// What a line buffer's two windows would have on the lines under the screen's last one, had the ROM gone on: its programs
// stop where the console stops showing. A circle's placer trims the rows past line DE, and more with the top clipped too
// (CD/35E1, CD/33FD), and op B2 carries 216 lines of the 224 from one buffer to the other. The lines a mod shows there take
// what was left out, not the buffer's own words, which are empty or an earlier frame's. `from`: the first line left out;
// `last`: the edges the ROM did write on the line above, by which a reader knows the buffer still holds that shape. The
// game reads none of this. BT_FX_KEPT: past the buffers' 224 lines, for the display's taller picture.
enum { BT_FX_LINES = CT_FIGHT_LINES, BT_FX_CARRIED = 216, BT_FX_KEPT = BT_FX_LINES + CT_FIGHT_PAST, BT_FX_NO_EDGES = 0x00FF };   // (left FF, right 00: empty)
typedef struct { int from, n; uint16_t last, row[BT_FX_KEPT]; } BtFxBelow;
static BtFxBelow s_fxBelow[2][2];
static uint16_t btFxEdges(const uint8_t* rd, int buf, int w, int line) {   // window w's edges on a line: left, right << 8
  const uint8_t* p = rd + (buf ? BR_FX_LINE_BUFFER_B : BR_FX_LINE_BUFFER_A) + 4 * line + 2 * w;
  return (uint16_t)(p[0] | (p[1] << 8));
}
// Window w's edges on a line the ROM left out: 1 and the kept shape's (none past its end), or 0: no shape is kept there.
static int btFxEdgesKept(const uint8_t* rd, int buf, int w, int line, uint16_t* edges) {
  const BtFxBelow* t = &s_fxBelow[buf][w];
  if (!t->n || line < t->from || btFxEdges(rd, buf, w, t->from - 1) != t->last) return 0;
  *edges = line < t->from + t->n ? t->row[line - t->from] : BT_FX_NO_EDGES;
  return 1;
}
// A window edge is a byte: a shape that goes on past the view's 256 columns has it cut at 0 or FF, and the line buffer does not
// tell where the shape ends. The ops that work an edge out in more bits leave it here too, for the widescreen's sides (a mod),
// by buffer, window and line. `edges`: the bytes the line got, by which a reader knows the buffer still holds that shape; an op
// that fills lines without a shape forgets them. The game reads none of this.
// `reach`: the shape ends short of the view's own edge, at the column the ROM keeps its points inside (btFxPolySides).
typedef struct { uint8_t on, reach; uint16_t edges; int16_t left, right; } BtFxSide;
static BtFxSide s_fxSide[2][2][BT_FX_KEPT];
static void btFxSideKeep(int buf, int w, int line, uint16_t edges, int left, int right) {
  if (line >= 0 && line < BT_FX_KEPT) s_fxSide[buf][w][line] = (BtFxSide){ 1, 0, edges, (int16_t)left, (int16_t)right };
}
// ...and the shape's edges on the lines above the buffer's first, for the display's taller picture (line -1 - k at row k), while
// line 0 still has the edges `first`.
typedef struct { uint8_t on; uint16_t first; int16_t row[CT_FIGHT_PAST][2]; } BtFxAbove;
static BtFxAbove s_fxAbove[2][2];
static uint16_t btFxCut(int left, int right) {      // the edges as the line buffer would have them
  return left > 255 || right < 0 || left > right ? BT_FX_NO_EDGES : (uint16_t)((left < 0 ? 0 : left) | (right > 255 ? 255 : right) << 8);
}
static int btFxDrawn(const uint8_t* s) { return s[BR_NMI_FRAME_COUNT] & 1; }   // the line buffer being drawn
static void btFxSidesDrop(const uint8_t* s, int w, int other) {   // (`other`: something that is no circle's takes the window)
  memset(s_fxSide[btFxDrawn(s)][w], 0, sizeof s_fxSide[0][0]); s_fxAbove[btFxDrawn(s)][w].on = 0;
  battleFxGoOnEmptied(w, other);
}
static void btFxSidesForget(const uint8_t* s, int w) { btFxSidesDrop(s, w, 1); }
void battleFxSidesForgetAll(void) { memset(s_fxSide, 0, sizeof s_fxSide); memset(s_fxAbove, 0, sizeof s_fxAbove); battleFxGoOnForget(); }
static int btFxInLineBuffers(uint16_t at) { return at >= BR_FX_LINE_BUFFER_A && at < BR_FX_LINE_BUFFER_B + 4 * BT_FX_LINES; }
// The edges past the view of the windows R has from line `line` of the buffer the record `at` stands in.
static void btFxSidesTake(CtFrameFightRegs* R, uint16_t at, int line) {
  R->sideOn = 0;
  if (!btFxInLineBuffers(at)) return;
  for (int w = 0; w < 2; w++) {
    const BtFxSide* const e = &s_fxSide[at >= BR_FX_LINE_BUFFER_B][w][line];
    if (!e->on || e->edges != (R->reg[0x26 + 2 * w] | (R->reg[0x27 + 2 * w] << 8))) continue;
    R->sideOn |= (uint8_t)(1 << w); R->side[w][0] = e->left; R->side[w][1] = e->right;
    if (e->reach && battleFxPictureWide()) { const uint16_t cut = btFxCut(e->left, e->right); R->reg[0x26 + 2 * w] = (uint8_t)cut; R->reg[0x27 + 2 * w] = (uint8_t)(cut >> 8); }
  }
}
static int btFxRecLine(uint16_t at) { return (at - (at >= BR_FX_LINE_BUFFER_B ? BR_FX_LINE_BUFFER_B : BR_FX_LINE_BUFFER_A)) / 4; }
// Every table of the fight ends after line 211 (each preset at CE:F58E is 212 lines long): no line below reads a record.
enum { BT_FX_LAST_READ = 211, BT_FX_LAST_EDGE = 0xDE };   // (...and the last line a circle's edges are written for)
static uint16_t s_fxRec[CT_FIGHT_LINES][3];        // the record the line's BG3 scroll, colour math and window edges were read from, or 0
enum { BT_FX_RAMP = 0x180 / 4 };                    // (the colour ramp's records, a line each: the block goes round)
// The colour the ramp has given the fixed colour by the record `d` lines on from `rec`: each of the three as the last record up
// to there set it. 0: `rec` is not the ramp's.
static int btFxRampAt(CtFrameFightRegs* R, const uint8_t* rd, uint16_t rec, int d) {
  if (rec < BR_COLRAMP_REC || rec >= BR_COLRAMP_REC + 4 * BT_FX_RAMP) return 0;
  for (int l = d, left = 7; left && l > d - BT_FX_RAMP; l--) {
    const uint8_t v = rd[btFxRecOn(rec, l) + 2]; const int now = (v >> 5) & left;
    if (now & 4) R->fixB = v & 0x1F;
    if (now & 2) R->fixG = v & 0x1F;
    if (now & 1) R->fixR = v & 0x1F;
    left &= ~now;
  }
  return 1;
}
static CtFrameFightRegs btFxBandRow(const CtFrameFight* o, const uint8_t* mem, int best, int line) {
  CtFrameFightRegs R = o->regs[best];
  const uint8_t* rd = mem;
  for (int k = 0; k < gBattleFxCutN; k++) if (line < gBattleFxCutLine[k]) { rd = gBattleFxCutSnap[k]; break; }
  // (BG3's scroll in the line buffers is written to line 211 and holds below; the 32 records at $BD89 go round)
  const uint16_t at = s_fxRec[best][0];
  uint16_t p = btFxRecOn(at, (btFxInLineBuffers(at) && line > BT_FX_LAST_READ ? BT_FX_LAST_READ : line) - best);
  if (p) { R.hs3 = (rd[p] | (rd[p + 1] << 8)) & 0x3FF; R.vs3 = (rd[p + 2] | (rd[p + 3] << 8)) & 0x3FF; }
  const int ramp = line - BT_FX_RAMP > best ? line - BT_FX_RAMP : best;   // (once round the ramp's records is enough)
  for (int l = ramp + 1; l <= line; l++) {                      // (COLDATA: each record sets one of the three, the rest hold)
    if (!(p = btFxRecOn(s_fxRec[best][1], l - best))) break;
    const uint8_t v = rd[p + 2];
    if (v & 0x80) R.fixB = v & 0x1F;
    if (v & 0x40) R.fixG = v & 0x1F;
    if (v & 0x20) R.fixR = v & 0x1F;
  }
  if (line < best) btFxRampAt(&R, rd, s_fxRec[best][1], line - best);   // (the band over the arena)
  p = btFxRecOn(s_fxRec[best][2], (line > BT_FX_LAST_EDGE ? BT_FX_LAST_EDGE : line) - best);
  if (p) memcpy(R.reg + 0x26, rd + p, 4);
  for (int w = 0; w < 2 && line > BT_FX_LAST_READ && btFxInLineBuffers(p); w++) {
    uint16_t edges;
    if (btFxEdgesKept(rd, p >= BR_FX_LINE_BUFFER_B, w, line, &edges)) { R.reg[0x26 + 2 * w] = (uint8_t)edges; R.reg[0x27 + 2 * w] = (uint8_t)(edges >> 8); }
  }
  if (p) btFxSidesTake(&R, p, line);
  return R;
}
#define BT_FX_SIG(R) (((R).TM & 0xFF) | (((R).cgwsel & 0xFF) << 8) | (((R).cgadsub & 0xFF) << 16))
// The arena line a band's line takes its registers from: the nearest with the arena's setup `sig`, towards the screen's
// middle first (the arena the band borders, not the margin rows past it). -1 = none.
static int btFxNearest(const CtFrameFight* o, int line, int sig) {
  const int dir = line < CT_FIGHT_LINES / 2 ? 1 : -1;
  for (int d = 1; d < 256; d++) {
    const int a = line + dir * d, b = line - dir * d;
    if (a >= 0 && a < CT_FIGHT_LINES && o->own[a] && BT_FX_SIG(o->regs[a]) == sig) return a;
    if (b >= 0 && b < CT_FIGHT_LINES && o->own[b] && BT_FX_SIG(o->regs[b]) == sig && d > 64) return b;
  }
  return -1;
}
// The registers of the lines past the picture's edge (0: above, line -1 - k at row k; 1: under it, line 224 + k), counted on from
// arena row `best`: what a program writes line by line goes on, a window's edges with the shape the ROM cut there.
static void btFxPastTake(CtFrameFight* o, const uint8_t* mem, int best, int edge) {
  // (the lines the tables no longer reach hold line 211's records: count from that one)
  const int from = edge && best > BT_FX_LAST_READ && o->own[BT_FX_LAST_READ] ? BT_FX_LAST_READ : best;
  if (edge) { for (int k = 0; k < CT_FIGHT_PAST; k++) o->under[k] = btFxBandRow(o, mem, from, CT_FIGHT_LINES + k); return; }
  const CtFrameFightRegs first = btFxBandRow(o, mem, from, 0);     // (its windows: the buffer has no line above its first)
  const uint16_t at = btFxRecOn(s_fxRec[from][2], -from);
  for (int k = 0; k < CT_FIGHT_PAST; k++) {
    CtFrameFightRegs* R = &o->over[k];
    *R = btFxBandRow(o, mem, from, -1 - k);
    memcpy(R->reg + 0x26, first.reg + 0x26, 4); R->sideOn = first.sideOn; memcpy(R->side, first.side, sizeof R->side);
    for (int w = 0; w < 2 && btFxInLineBuffers(at); w++) {
      const BtFxAbove* const t = &s_fxAbove[at >= BR_FX_LINE_BUFFER_B][w];
      if (!t->on || t->first != (first.reg[0x26 + 2 * w] | (first.reg[0x27 + 2 * w] << 8))) continue;
      const uint16_t cut = btFxCut(t->row[k][0], t->row[k][1]);
      R->reg[0x26 + 2 * w] = (uint8_t)cut; R->reg[0x27 + 2 * w] = (uint8_t)(cut >> 8);
      R->sideOn |= (uint8_t)(1 << w); R->side[w][0] = t->row[k][0]; R->side[w][1] = t->row[k][1];
    }
  }
}
// The colour ramp goes on where the tables leave it, for the lines a mod shows: under the bottom windows (the table's last entry
// is one record, held to the end), and past the screen's first and last line.
static void btFxRampOn(CtFrameFight* o, const uint8_t* mem, int sig) {
  int at = -1;
  for (int l = 0; l <= BT_FX_LAST_READ; l++)
    if (o->own[l] && BT_FX_SIG(o->regs[l]) == sig && s_fxRec[l][1] >= BR_COLRAMP_REC && s_fxRec[l][1] < BR_COLRAMP_REC + 4 * BT_FX_RAMP) at = l;
  if (at < 0) return;
  const uint16_t rec = s_fxRec[at][1];
  for (int l = at + 1; l < CT_FIGHT_LINES; l++) {
    if (!o->own[l] || s_fxRec[l][1] || BT_FX_SIG(o->regs[l]) != sig) continue;
    o->band[l] = o->regs[l]; o->side[l] = 1; btFxRampAt(&o->band[l], mem, rec, l - at);
    if (l > BT_FX_LAST_READ) o->regs[l] = o->band[l];            // (under the screen's last the game shows none: a mod's, as the sides')
  }
  const uint8_t* const top = gBattleFxCutN ? gBattleFxCutSnap[0] : mem;   // (the lines over the first cut)
  if (o->edgeOn[0]) for (int k = 0; k < CT_FIGHT_PAST; k++) btFxRampAt(&o->over[k], top, rec, -1 - k - at);
  if (o->edgeOn[1]) for (int k = 0; k < CT_FIGHT_PAST; k++) btFxRampAt(&o->under[k], mem, rec, CT_FIGHT_LINES + k - at);
}
// Under a circle that goes on, and where a mod shows lines over the screen's first, the first lines too: until the ramp has set
// each of the three they hold what the last picture ended with. The game's own circle is gone by the time its ramp turns, and the
// lines above have the ramp's colours: the first ones would be a band of another colour between.
static void btFxRampTop(CtFrameFight* o, const uint8_t* mem) {
  const uint8_t* const rd = gBattleFxCutN ? gBattleFxCutSnap[0] : mem;
  for (int l = 0, left = 7; l < BT_FX_RAMP && left && o->own[l]; l++) {
    const uint16_t rec = s_fxRec[l][1];
    if (!btFxRampAt(&o->regs[l], rd, rec, 0)) return;
    left &= ~(rd[rec + 2] >> 5);
  }
}
// The fight's eight channels: 0, 3-7 the effect layer's (battle_effect_orbit.md sec. 8.4, 9, 10), 1 and 2 the arena's scroll
// (tables CD/09F1 sets up; sec. 8.3), 6 $2105 and the MOSAIC. In the order of `BT_CH_*`, not the DMA's.
enum { BT_CH_BASES, BT_CH_BG3, BT_CH_SCREENS, BT_CH_MATH, BT_CH_MODE, BT_CH_WIN, BT_CH_BG1, BT_CH_BG2, BT_CHANNELS };
void CtBattleLinesFill(CtFrameFight* o, const uint8_t* mem, const uint8_t* words, const CtBattleHost* h) {
  if (!s_actOut[191]) btFxOutMake();
  const int H = CT_FIGHT_LINES;
  o->on = mem != NULL; o->fx = mem && h && h->mvInited; o->mosaics = 0; o->edgeOn[0] = o->edgeOn[1] = 0;
  if (!mem) return;
  static const uint16_t tblFight[BT_CHANNELS] = { 0xC867, 0xC8EE, 0xC91B, 0xC948, 0xC975, 0, 0xC894, 0xC8C1 };
  static const int unitFight[BT_CHANNELS] = { 4, 4, 4, 4, 2, 4, 4, 4 };
  // The exit tail (gBattleTailHdma): the FIELD's program, FD/C1EE's channels over the table set `$0153 & 0F` names (FD/C264-C2BD:
  // $7F:0F80 or $7F:1238, a channel every $57 bytes) -- 0 the map bases, 1 / 2 / 3 the layers' scrolls, 4 TM / TS and their
  // windows, 5 window 1's edges ($2126, mode 1), 6 CGADSUB and COLDATA ($2131, mode 1), none for BGMODE. CGWSEL, BGMODE, the
  // mosaic and window 2 keep what the fight's last line left (gBtRegHeld); in the frames without HDMA every one of these does.
  // The scrolls do not: D1/F4F5-F545 store `$2C70`-`$2C7A` into them on every tail NMI (long stores), and the channels go on
  // from there.
  static const uint16_t tblField[BT_CHANNELS] = { 0 * 0x57, 3 * 0x57, 4 * 0x57, 6 * 0x57, 0, 5 * 0x57, 1 * 0x57, 2 * 0x57 };
  static const int unitField[BT_CHANNELS] = { 4, 4, 4, 2, 0, 2, 4, 4 };
  static const uint8_t onField[BT_CHANNELS] = { 0x01, 0x08, 0x10, 0x40, 0, 0x20, 0x02, 0x04 };   // (their bits of `$28`, the mask C0/0AFF returns)
  static uint8_t gBtRegHeld[0x40];
  const int tail = gBattleTailHdma;
  const int* unit = tail ? unitField : unitFight;
  const uint16_t setBase = (mem[FR_HDMA_BUILD_FLAGS] & 0x0F) ? 0x1238 : 0x0F80;
  const uint8_t hdmaen = tail == 1 ? mem[FR_HDMAEN_SHADOW] : 0;
  // The scroll counters the records were filled from, as the picture has them ($2C70..$2C7B: a drifting layer's step is not a shake).
  const uint8_t* const sw = words ? words : mem + BR_BATTLE_SCROLL;
  int base[4], cur[4]; for (int k = 0; k < 4; k++) o->words[k] = (int16_t)(base[k] = cur[k] = (sw[k * 2] | (sw[k * 2 + 1] << 8)) & 0x3FF);
  const uint8_t* fw = tail ? words : NULL;
  if (tail) mem += 0x10000;                                        // (the tables and their records are bank $7F's)
  BtHdmaCh ch[BT_CHANNELS];
  const uint8_t* early = !tail && gBattleFxCutN ? gBattleFxCutSnap[0] : mem;  // the tables the runs below the first cut read
  for (int i = 0; i < BT_CHANNELS; i++) {                          // dma_initHdma (line 0: before the cut)
    BtHdmaCh* c = &ch[i];
    c->mem = mem; c->unit = unit[i];
    c->tbl = tail ? (uint16_t)(setBase + tblField[i]) : i == BT_CH_WIN ? (h ? h->fxWinTbl : 0) : tblFight[i];
    c->rep = early[c->tbl++]; c->term = c->rep == 0 || (tail && !(hdmaen & onField[i])) || (i == BT_CH_WIN && !h);
    c->ind = c->base = (uint16_t)(early[c->tbl] | (early[(uint16_t)(c->tbl + 1)] << 8)); c->tbl += 2;
    c->doT = 1;
  }
  uint8_t reg[0x40]; if (tail) memcpy(reg, gBtRegHeld, sizeof reg); else memset(reg, 0, sizeof reg);
  // The entry each channel's registers came from (its base, at the last transfer): the table steps to its NEXT entry a
  // line before that entry's first transfer, so `ch[i].base` on a band's last row is already the next band's.
  // battle_effect_orbit.md, source notes.
  uint16_t from[BT_CHANNELS]; for (int i = 0; i < BT_CHANNELS; i++) from[i] = ch[i].base;
  int rowOf[2] = { -1, -1 };                                       // (the record BG1's / BG2's scroll was read from)
  static const int rowLo[2] = { BR_ARENA_BG1_SCROLL_REC, BR_ARENA_BG2_SCROLL_REC };
  int mosAt = 0, mosBand = 0;                                      // (the mosaic's anchor line, whose shadow it is)
  int hs3 = fw ? (fw[8] | (fw[9] << 8)) & 0x3FF : 0, vs3 = fw ? (fw[10] | (fw[11] << 8)) & 0x3FF : 0, sp = 0, sp2 = 0;
  static const uint8_t noWin[5];
  const uint8_t* ws = h ? h->fxWinSel : noWin;                     // $2123 $2124 $2125 $212A $212B
  int fixR = gBattleFxFixCarry & 0x1F, fixG = (gBattleFxFixCarry >> 5) & 0x1F, fixB = (gBattleFxFixCarry >> 10) & 0x1F;
  static int dbgF = -2; if (dbgF == -2) { const char* e = getenv("CT_BATTLE_FXLINES"); dbgF = e ? atoi(e) : -1; }
  uint16_t rec[3] = { 0, 0, 0 };                                   // (channels 1, 3, 5: the record this line read, or 0)
  for (int line = 0; line < H; line++) {
    const uint8_t* rd = mem;                                       // this run is line `line`'s (h 1104): the cuts
    for (int k = 0; k < gBattleFxCutN && !tail; k++) if (line < gBattleFxCutLine[k]) { rd = gBattleFxCutSnap[k]; break; }
    if (line == CT_FIGHT_IRQ_LINE) {                               // the V-IRQ D1/FE97: `STA $420C` = 0, the registers hold
      if (o->fx) { gBattleFxFixCarry = fixR | (fixG << 5) | (fixB << 10); memcpy(gBtRegHeld, reg, sizeof gBtRegHeld); }
      if (tail) for (int i = 0; i < BT_CHANNELS; i++) ch[i].term = 1;   // (the fight's tables are read on: frame.h)
    }
    for (int i = 0; i < BT_CHANNELS; i++) {                        // dma_doHdma: transfers
      BtHdmaCh* c = &ch[i];
      if (c->term || !c->doT) continue;
      from[i] = c->base;
      if ((i & 1) && i < BT_CH_BG1) rec[i >> 1] = c->rep & 0x80 ? c->ind : 0;
      if (i >= BT_CH_BG1) rowOf[i - BT_CH_BG1] = c->ind;
      if (i == BT_CH_MODE) { mosAt = line; mosBand = c->ind == BR_BAND_BGMODE; }
      for (int j = 0; j < c->unit; j++) {
        uint8_t v = rd[c->ind++];
        switch (i) {
          case BT_CH_BASES: reg[0x07 + j] = v; break;
          case BT_CH_BG3: if (j < 2) { hs3 = ((v << 8) | (sp & 0xF8) | (sp2 & 7)) & 0x3FF; sp = sp2 = v; }   // ppu.c $2111
                  else { vs3 = ((v << 8) | sp) & 0x3FF; sp = v; } break;                              //       $2112
          case BT_CH_SCREENS: reg[0x2C + j] = v; break;
          case BT_CH_MATH: reg[(tail ? 0x31 : 0x30) + j] = v;
                  if (j == (tail ? 1 : 2)) { if (v & 0x80) fixB = v & 0x1F; if (v & 0x40) fixG = v & 0x1F; if (v & 0x20) fixR = v & 0x1F; }
                  break;
          case BT_CH_MODE: reg[0x05 + j] = v; break;
          case BT_CH_WIN: reg[0x26 + j] = v; break;
          default: { int* const w = &cur[(i - BT_CH_BG1) * 2 + (j >> 1)];   // BG1's / BG2's (H, V), low byte then high
                  *w = j & 1 ? (*w & 0xFF) | ((v & 3) << 8) : v; } break;
        }
      }
    }
    for (int i = 0; i < BT_CHANNELS; i++) {                        // dma_doHdma: updates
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
    // The arena's scroll and the mosaic (CD/0A91-0A9B; the shadows `$BE9A` / `$C150`, battle_flee.md): a run on line L sets the
    // lines after it and anchors the blocks' rows there.
    for (int k = 0; k < 4; k++) o->scroll[line][k] = (int16_t)((((cur[k] - base[k]) + 0x200) & 0x3FF) - 0x200);
    o->arena[line] = 0;
    for (int b = 0; b < 2; b++) if (tail || (rowOf[b] >= rowLo[b] && rowOf[b] < rowLo[b] + 0x80)) o->arena[line] |= (uint8_t)(1 << b);
    { const int sz = (reg[0x06] >> 4) + 1, mos = sz > 1 && (reg[0x06] & 0x0F);   // row `line` of the fb = PPU line line + 1
      o->mosSize[line] = (uint8_t)(mos ? sz : 1); o->mosSrc[line] = (int16_t)(mos ? line - (line + 1 - mosAt) % sz : line);
      o->mosBand[line] = (uint8_t)mosBand; o->mosaics += mos; }
    if (!o->fx) continue;
    // row `line` of the fb = PPU line line+1, rendered with the transfers of lines 0..line
    int TM = reg[0x2C], TS = reg[0x2D], TMW = reg[0x2E], TSW = reg[0x2F];
    int cgwsel = reg[0x30], cgadsub = reg[0x31];
    if (dbgF == h->frames)                                         // CT_BATTLE_FXLINES=<frame>: the evaluated registers
      printf("fxline f%d line %3d TM=%02X TS=%02X TMW=%02X TSW=%02X CGWSEL=%02X CGADSUB=%02X fix=(%d,%d,%d) W1=%d..%d W2=%d..%d "
             "BG3SC=%02X bg3=(%d,%d) mode=%02X sel=%02X/%02X/%02X log=%02X/%02X\n", h->frames, line + 1, TM, TS, TMW, TSW,
             cgwsel, cgadsub, fixR, fixG, fixB, reg[0x26], reg[0x27], reg[0x28], reg[0x29], reg[0x09], hs3, vs3, reg[0x05],
             ws[0], ws[1], ws[2], ws[3], ws[4]);
    const int addSub = (cgwsel & 0x02) != 0;
    int subRest = battleFxSubRest(TM, TS, TMW, TSW, cgwsel, cgadsub, ws);   // the sub screen = the main screen less BG3
    // Whose line this is: the effect's registers reach a line only through the shadow blocks: channel 4's entry at $BE8D
    // (D1/E7AF) and channel 5's at $BE95, or a per-line colour ramp's records $BB05..$BC84 (`80 00` / `80 10`, cleared by
    // CD/0CF7). The HUD band's lines ($C02B / $C02F) are CtBattleHudRender's. battle_effect_orbit.md sec. 9.
    if (tail) { from[2] = BR_PPU_HDMA_TM; from[3] = BR_PPU_HDMA_CGWSEL; }              // (the field's program has no band: every line is the arena's)
    const int ok = from[2] == BR_PPU_HDMA_TM && (from[3] == BR_PPU_HDMA_CGWSEL || (from[3] >= BR_COLRAMP_REC && from[3] < BR_COLRAMP_REC + 0x180))
                   && !(cgwsel & 0x01) && (!(addSub && (TS & 0x1B) && (cgadsub & 0x3F)) || subRest
                                           || battleFxSubObjOnly(TS, TSW, cgwsel, cgadsub, ws)
                                           || battleFxSubArena(TM, TS, TMW, TSW, cgwsel, cgadsub, ws)
                                           || battleFxSubMore(TM, TS, TMW, TSW, cgwsel, cgadsub, ws));
    CtFrameFightRegs* R = &o->regs[line]; o->own[line] = (uint8_t)ok;
    o->hud[line] = from[2] == 0xC02B || from[2] == 0xC02F || from[3] == 0xC02B || from[3] == 0xC02F;
    R->TM = TM; R->TS = TS; R->TMW = TMW; R->TSW = TSW; R->cgwsel = cgwsel; R->cgadsub = cgadsub;
    R->fixR = fixR; R->fixG = fixG; R->fixB = fixB; R->hs3 = hs3; R->vs3 = vs3; memcpy(R->reg, reg, sizeof R->reg);
    btFxSidesTake(R, tail ? 0 : rec[2], btFxRecLine(rec[2]));
    if (tail) memset(s_fxRec[line], 0, sizeof s_fxRec[line]); else memcpy(s_fxRec[line], rec, sizeof rec);
  }
  if (!o->fx) return;
  // The lines past the tables' end, which the game leaves black and a mod may show: with the windows at the top they are the
  // arena's, and go on from line 211's records as the uncovered lines of a band do.
  if (!tail && o->own[BT_FX_LAST_READ])
    for (int line = BT_FX_LAST_READ + 1; line < H; line++)
      if (o->own[line]) o->regs[line] = btFxBandRow(o, mem, BT_FX_LAST_READ, line);
  int pic = 0;                                                     // (BG3 with 16-pixel tiles on a line of the arena's)
  for (int line = 0; line < H && !pic; line++) pic = o->own[line] && ((o->regs[line].TM | o->regs[line].TS) & 0x04) && (o->regs[line].reg[0x05] & 0x40);
  CtBattleFxPicMake(pic ? h : NULL, gBattleFxBg3Placed, gBattleFxBg3At[0], gBattleFxBg3At[1]);
  // For the mods that show the arena on the HUD band's lines (the widescreen's sides, a lowered window): the arena's effect as
  // the nearest arena row has it (a tech's flash covers the whole screen). The
  // arena's setup is the TM, CGWSEL and CGADSUB most arena rows carry, so a band's edge line with its own setup (the
  // HUD's border) is not taken for the arena.
  int sigBulk = -1;
  { int sigs[CT_FIGHT_LINES], cnts[CT_FIGHT_LINES], ns = 0, bestN = 0;
    for (int l = 0; l < H; l++) {
      if (!o->own[l]) continue;
      int s = BT_FX_SIG(o->regs[l]), k = 0;
      while (k < ns && sigs[k] != s) k++;
      if (k == ns) { sigs[ns] = s; cnts[ns++] = 0; }
      if (++cnts[k] > bestN) { bestN = cnts[k]; sigBulk = s; }
    } }
  for (int e = 0; e < 2; e++) {
    int best = -1;
    for (int k = 0; k < H && best < 0; k++) { const int l = e ? H - 1 - k : k;
      if (o->own[l] && BT_FX_SIG(o->regs[l]) == sigBulk) best = l; }
    o->edgeOn[e] = best >= 0;
    if (best < 0) continue;
    btFxPastTake(o, mem, best, e);
  }
  for (int line = 0; line < H; line++) {
    // (the band's rows, and its border lines: an arena row touching the band whose layer set is not the arena's -- the
    //  HUD's edge line under the top HUD, TM 05 without math)
    int band = !o->own[line] && o->hud[line];
    if (!band && o->own[line] && BT_FX_SIG(o->regs[line]) != sigBulk)
      for (int e = -1; e <= 1; e += 2) { int n = line + e;
        if (n >= 0 && n < H && !o->own[n] && o->hud[n]) band = 1; }
    const int best = band || !o->own[line] ? btFxNearest(o, line, sigBulk) : -1;
    o->near[line] = best >= 0; o->side[line] = (uint8_t)(band && best >= 0);
    if (best >= 0) o->band[line] = btFxBandRow(o, mem, best, line);
  }
  if (!tail) btFxRampOn(o, mem, sigBulk);
  uint8_t lines[CT_FIGHT_LINES];                                   // (the widescreen's circles that go on, a mod)
  for (int line = 0; line < H; line++) lines[line] = (uint8_t)btFxInLineBuffers(s_fxRec[line > BT_FX_LAST_READ ? BT_FX_LAST_READ : line][2]);
  const int goOn = !tail && battleFxGoOnApply(o, mem, h->frames, lines);
  if (goOn || (!tail && battleFxPictureAbove())) btFxRampTop(o, mem);
}
// The registers a line is drawn from, or NULL: nobody's. The view: its own; a band row it shows as arena (a mod: a lowered HUD
// or message window leaves the top of its band to the arena, host_text.c fillBoxArenaRows), the nearest arena row's.
static const CtFrameFightRegs* btFxViewRegs(const CtFrameFight* F, int line) {
  const CtFrameFightRegs* R = F->own[line] ? &F->regs[line] : gBattleFxArenaRows[line] && F->near[line] ? &F->band[line] : NULL;
  return R && !btFxAloneNone(R) ? R : NULL;
}
static const CtFrameFightRegs* btFxSideRegs(const CtFrameFight* F, int line) {
  const CtFrameFightRegs* R = F->side[line] ? &F->band[line] : F->own[line] ? &F->regs[line] : NULL;
  return R && !btFxAloneNone(R) ? R : NULL;
}
static void btFxDraw(const CtFrameFight* F, uint8_t* fb, int W, int H, const uint8_t* cov, const CtBattleHost* h, int x0, int wide) {
  int line;
  #pragma omp parallel for schedule(dynamic, 8)
  for (line = 0; line < H; line++) {
    const CtFrameFightRegs* R = wide ? btFxSideRegs(F, line) : btFxViewRegs(F, line);
    if (R) btFxRowPixels(fb + (size_t)line * W * 3, W, cov + (size_t)line * W, h, x0, wide, line, R, 0);
  }
}
static void btFxRowOf(const CtFrameFightRegs* R, BtFxRow* rw) {
  rw->on = 1; rw->cgwsel = (uint8_t)R->cgwsel; rw->cgadsub = (uint8_t)R->cgadsub; rw->ts = (uint8_t)R->TS; rw->tsw = (uint8_t)R->TSW;
  rw->bg3sc = R->reg[0x09]; rw->big3 = (R->reg[0x05] & 0x40) != 0; rw->hs3 = (uint16_t)R->hs3; rw->vs3 = (uint16_t)R->vs3;
  rw->fix[0] = (uint8_t)R->fixR; rw->fix[1] = (uint8_t)R->fixG; rw->fix[2] = (uint8_t)R->fixB;
  for (int k = 0; k < 4; k++) rw->w[k] = R->reg[0x26 + k];
}
void CtBattleFxLayerCompose(uint8_t* fb, int W, int H, const uint8_t* cov, const CtFrameFight* F, const CtBattleHost* h) {
  if (H > CT_FIGHT_LINES) H = CT_FIGHT_LINES;
  if (W > 0 && H > 0 && W <= 256) memset(gBattleFxFront, 0, (size_t)W * H);
  memset(gBattleFxArenaOff, 0, sizeof gBattleFxArenaOff);
  memset(gBattleFxRow, 0, sizeof gBattleFxRow);
  if (!F->fx || !fb || !cov || W <= 0 || H <= 0) return;
  for (int line = 0; line < H; line++) {                           // the rows, for the sprites' pass
    const CtFrameFightRegs* R = btFxViewRegs(F, line); BtFxRow* rw = &gBattleFxRow[line];
    gBattleFxRowModelled[line] = F->own[line] && R;
    if (!R) continue;
    btFxRowOf(R, rw);
  }
  btFxDraw(F, fb, W, H, cov, h, 0, 0);
}
int CtBattleFxWideLine(CtBattleFxLine* c, int W, const CtFrameFight* F, const CtBattleHost* h, int x0, int line) {
  const CtFrameFightRegs* R = F->fx ? btFxSideRegs(F, line) : NULL;
  if (!R || !btFxLineOf(c, h, W, x0, 1, line, R, 0)) return 0;
  memset(c->have, 0, sizeof c->have); return 1;
}
void CtBattleFxLayerComposeWide(uint8_t* fb, int W, int H, const uint8_t* cov, const CtFrameFight* F, const CtBattleHost* h, int x0) {
  if (F->fx) btFxDraw(F, fb, W, H, cov, h, x0, 1);
}
// BG3's front pixels, once the sprites are in `fb`. Marked 1: the compositor's pixel comes back (`atCompose`), in front
// of every OBJ and BG1/BG2 priority tile. Marked 2: ppu_handlePixel's math against the sub screen, now the pixel under
// it. A sub-screen pixel that is the backdrop (no BG1/BG2 there in `cov`, and no sprite) is layer 5: the fixed colour is
// added instead, without halving.
// fxFrontMix: what becomes of the pixel the compositor marked 2-8, as math on the colour that stands there now. `obj`: a
// sprite's, of OBJ priority `prio`. 0: it stays.
// (fxMarkMix: by the mark and its math, `e` the extra BG layer's pixel or NULL, `arena`: BG1 or BG2 is there.)
static int fxMarkMix(int mark, uint32_t m, const uint8_t* e, int arena, int obj, int prio, CtFrameMix* o) {
  const int main[3] = { m & 0x1F, (m >> 5) & 0x1F, (m >> 10) & 0x1F }, minus = (m >> 15) & 1;
  const int fix[3] = { (m >> 17) & 0x1F, (m >> 22) & 0x1F, (m >> 27) & 0x1F };
  int sub[3] = { 0, 0, 0 }, under = 0;                             // the sub screen's pixel: `under`, the one there now, or this
  int half = (m >> 16) & 1;
  if (mark >= 6) {                                                 // BG3's priority tile over a sprite of OBJ priority 0
    if (!obj || prio != 0) return 0;                               // (any other sprite is in front of it: its own pixel)
    if (mark == 6) half = 0; else if (mark == 8) under = 1; else memcpy(sub, fix, sizeof sub);
  } else {
    const int ec = e && (e[3] & 1), ep = e ? (e[3] >> 1) & 1 : 0, mb = e ? (e[3] >> 2) & 1 : arena,
              mp = e ? (e[3] >> 3) & 1 : 0, e1 = e ? (e[3] >> 4) & 1 : 0;
    // (a sprite on the main screen is on the sub screen too, unless the extra layer is in front of it. 3: the sub screen is
    //  the sprites alone)
    const int extra = ec && (obj ? (ep ? prio <= 2 : prio <= 1) : !mb || ep > mp || (ep == mp && e1));
    const int back = !obj && !extra && (mark == 3 || (mark == 2 ? !arena : !mb));
    if (back) { memcpy(sub, fix, sizeof sub); half = 0; }
    else if (extra) for (int z = 0; z < 3; z++) sub[z] = e[z] >> 3;
    else under = 1;
  }
  o->a = (int8_t)(under ? minus ? -1 : 1 : 0); o->half = (uint8_t)half;
  for (int z = 0; z < 3; z++) o->b[z] = (int8_t)(mark == 6 ? main[z] : minus ? main[z] - sub[z] : main[z] + sub[z]);
  return 1;
}
static int fxFrontMix(int i, int obj, int prio, const uint8_t* cov, CtFrameMix* o) {
  const int mark = gBattleFxFront[i];
  if (mark < 2 || mark > 8) return 0;
  const uint8_t* al = mark == 4 || mark == 5 ? gBattleFxAlone[mark - 4] : NULL;   // the sub screen has one BG layer more (battleFxSubMore)
  return fxMarkMix(mark, gBattleFxFrontMath[i], al ? al + (size_t)i * 4 : NULL, cov ? (cov[i] & 3) != 0 : mark == 2, obj, prio, o);
}
void CtBattleFxFrontApply(uint8_t* fb, int W, int H, const uint8_t* atCompose, const uint8_t* cov, const uint8_t* objPal) {
  if (!fb || !atCompose || W != 256 || H <= 0 || H > 256) return;
  for (int i = 0; i < W * H; i++) {
    const int mark = gBattleFxFront[i], obj = objPal && objPal[i] != 0xFF;
    uint8_t* d = fb + (size_t)i * 3;
    CtFrameMix m;
    const uint8_t* c = atCompose + (size_t)i * 3;
    if (mark == 1) { memcpy(d, c, 3); continue; }
    // (2: a sprite with no palette of its own -- objPal has none of it -- is told by its colour)
    const int mixed = fxFrontMix(i, obj || (mark == 2 && memcmp(d, c, 3)), gBattleFxSubEObjPrio ? gBattleFxSubEObjPrio[i] & 3 : 3, cov, &m);
    if (mixed) ctFrameMixApply(&m, d, d);
    if (mark >= 6 && mark <= 8) gBattleFxFront[i] = (uint8_t)mixed;   // (BG3's pixel now: not the sprite's for its own math)
  }
}
void CtBattleFxNoSprites(uint8_t* fb, const uint8_t* cov, uint8_t* front) {
  CtFrameMix m;
  for (int i = 0; i < 256 * 224; i++) {
    if (fxFrontMix(i, 0, 3, cov, &m)) ctFrameMixApply(&m, fb + (size_t)i * 3, fb + (size_t)i * 3);
    front[i] = gBattleFxFront[i] == 1;
  }
}
// ---- The sprites under the colour math (disasm/notes/battle_effect_orbit.md sec. 11) ----
// ppu_handlePixel's rule for an OBJ pixel (clip, math for palettes 4-7 with CGADSUB bit 4, sub pixel or fixed colour),
// applied after the port's sprite pass. `objPal` = per pixel the OBJ palette (0-7) of the sprite drawn on top, 0xFF =
// none; pixels BG3 took back in front (gBattleFxFront) are not the sprite's. Returns the pixels it changed.
// fxObjMix: what it makes of a sprite's pixel of palette `pal` at column x of row y, of registers `rw`; `xb` BG3's column
// there (< -1000: it has none). 0: nothing.
static int fxObjMix(const CtBattleHost* h, const BtFxRow* rw, int x, int xb, int y, int pal, CtFrameMix* o) {
  const uint8_t* ws = h->fxWinSel;                                 // $2123 $2124 $2125 $212A $212B
  if (!rw->on) return 0;
  const int clip = (rw->cgwsel >> 6) & 3, prevent = (rw->cgwsel >> 4) & 3, addSub = (rw->cgwsel & 0x02) != 0;
  const int minus = (rw->cgadsub & 0x80) != 0, objMath = (rw->cgadsub & 0x10) != 0 && (pal & 7) >= 4;
  if (!clip && !objMath) return 0;                                 // nothing an OBJ pixel of this row takes
  const int cw = battleFxWinState((ws[2] >> 5) & 1, (ws[2] >> 4) & 1, (ws[2] >> 7) & 1, (ws[2] >> 6) & 1, (ws[4] >> 2) & 3,
                                  x, rw->w[0], rw->w[1], rw->w[2], rw->w[3]);
  const int black = clip == 3 || (clip == 2 && cw) || (clip == 1 && !cw);
  const int math = objMath && !(prevent == 3 || (prevent == 2 && cw) || (prevent == 1 && !cw));
  if (!black && !math) return 0;
  memset(o, 0, sizeof *o); o->a = (int8_t)!black;
  if (!math) return 1;
  int sub[3] = { rw->fix[0], rw->fix[1], rw->fix[2] }, back = 1;
  if (addSub && (rw->ts & 0x04)) {
    const int w3 = battleFxWinState((ws[1] >> 1) & 1, ws[1] & 1, (ws[1] >> 3) & 1, (ws[1] >> 2) & 1, (ws[3] >> 4) & 3,
                                    x, rw->w[0], rw->w[1], rw->w[2], rw->w[3]);
    const int p = ((rw->tsw & 0x04) && w3) || xb == CT_FXPIC_NOTHING ? 0 : battleFxBg3Pixel(h, xb, y + 1, rw->bg3sc, rw->hs3, rw->vs3, rw->big3);
    if (p) { const int wv = h->fxCgram[p * 2] | (h->fxCgram[p * 2 + 1] << 8);
             sub[0] = wv & 0x1F; sub[1] = (wv >> 5) & 0x1F; sub[2] = (wv >> 10) & 0x1F; back = 0; }
  }
  for (int z = 0; z < 3; z++) o->b[z] = (int8_t)(minus ? -sub[z] : sub[z]);
  o->half = (rw->cgadsub & 0x40) && (!back || !addSub);
  return 1;
}
long CtBattleFxObjMath(uint8_t* fb, int W, int H, const uint8_t* objPal, const CtBattleHost* h) {
  if (!fb || !objPal || !h || W <= 0 || H <= 0 || W > 256 || H > 256) return 0;
  long changed = 0;
  for (int y = 0; y < H; y++) {
    if (!gBattleFxRow[y].on) continue;
    for (int x = 0; x < W; x++) {
      const int i = y * W + x;
      uint8_t* d = fb + (size_t)i * 3; uint8_t was[3]; CtFrameMix m;
      if (objPal[i] == 0xFF || gBattleFxFront[i] || !fxObjMix(h, &gBattleFxRow[y], x, x, y, objPal[i], &m)) continue;
      memcpy(was, d, 3); ctFrameMixApply(&m, d, d);
      if (was[0] >> 3 == d[0] >> 3 && was[1] >> 3 == d[1] >> 3 && was[2] >> 3 == d[2] >> 3) memcpy(d, was, 3);
      else changed++;
    }
  }
  return changed;
}
int CtBattleFxSpriteMix(int x, int y, int prio, int pal, const uint8_t* cov, const CtBattleHost* h, CtFrameMix* out) {
  const int i = y * 256 + x, mark = gBattleFxFront[i];
  if (pal == 0xFF && mark != 2) return fxFrontMix(i, 0, prio, cov, out);   // (as CtBattleFxFrontApply tells such a sprite)
  if (fxFrontMix(i, 1, prio, cov, out)) return 1;
  return pal != 0xFF && (!mark || mark >= 6) && fxObjMix(h, &gBattleFxRow[y], x, x, y, pal, out) ? 2 : 0;
}
// The widescreen's sides (a mod): a sprite that stands past the view (battle_fxmix.h).
int CtBattleFxSideLine(CtBattleFxLine* c, int W, const CtFrameFight* F, const CtBattleHost* h, int x0, int line) {
  const CtFrameFightRegs* R = F->fx ? btFxSideRegs(F, line) : NULL;
  if (!R) return 0;
  const int full = btFxLineOf(c, h, W, x0, 1, line, R, 0);
  if (!full) { c->h = h; c->R = R; c->W = W; c->x0 = x0; c->line = line; c->pic = 0; c->once = 1 << 20; }
  c->marks = 2;
  return full ? 2 : 1;
}
int CtBattleFxSideSpriteMix(const CtBattleFxLine* c, int kind, int x, int prio, int pal, int cov, CtFrameMix* out, int* off) {
  *off = 0;
  if (!kind) return 0;
  CtBattleFxAct a; memset(&a, 0, sizeof a);
  if (kind == 2) btFxAct(c, x, btFxLayerAt(cov), &a);
  *off = a.off;
  if (a.mark == 1) return -1;
  if (a.mark >= 2 && fxMarkMix(a.mark, a.math, NULL, (cov & 3) != 0, 1, prio, out)) return 1;
  if (pal == 0xFF || (a.mark && a.mark < 6)) return 0;
  const CtFrameFightRegs* R = c->R; const int xs = x - c->x0;
  BtFxRow rw; btFxRowOf(R, &rw);
  int l[2] = { rw.w[0], rw.w[2] }, r[2] = { rw.w[1], rw.w[3] };
  for (int w = 0; w < 2; w++) if (xs < 0 || xs > 255) btFxSideEdges(R, xs, w, &l[w], &r[w]);
  const int xb = CtBattleFxPicColumn(c, xs);
  rw.w[0] = l[0]; rw.w[1] = r[0]; rw.w[2] = l[1]; rw.w[3] = r[1];
  return fxObjMix(c->h, &rw, xs, xb, c->line, pal, out) ? 2 : 0;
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
  btFxSidesDrop(s, 0, 0); btFxSidesDrop(s, 1, 0);
}
// Program op B2 k (CD/20D3 -> CE/E000): window k's pair of the first 216 lines (8 x 27) carried from the buffer on
// screen into the one being drawn, so a frame that rasterizes only the other window keeps this one.
static void battleFxWinCarry(uint8_t* s, int k) {
  battleFxGoOnCarried(k & 1);
  const int drawn = s[0x7C] & 1, w = k & 1;
  BtFxBelow* to = &s_fxBelow[drawn][w]; const BtFxBelow* was = &s_fxBelow[!drawn][w];
  const int from = was->n && was->from < BT_FX_CARRIED ? was->from : BT_FX_CARRIED;
  static const uint16_t segA[8] = { 0xC161, 0xC1CD, 0xC239, 0xC2A5, 0xC311, 0xC37D, 0xC3E9, 0xC455 };
  int odd = s[0x7C] & 1;
  for (int g = 0; g < 8; g++)
    for (int X = (k * 2) & 0xFF; X != (((k * 2) & 0xFF) + 0x6C); X += 4) {
      long a = segA[g] + X, b = a + 0x380;
      if (odd) { s[b] = s[a]; s[b + 1] = s[a + 1]; } else { s[a] = s[b]; s[a + 1] = s[b + 1]; }
    }
  for (int line = from; line < BT_FX_KEPT; line++)
    if (!btFxEdgesKept(s, !drawn, w, line, &to->row[line - from]))
      to->row[line - from] = btFxEdges(s, !drawn, w, line < BT_FX_LINES ? line : BT_FX_LINES - 1);
  to->from = from; to->n = BT_FX_KEPT - from; to->last = btFxEdges(s, drawn, w, from - 1);
  memcpy(s_fxSide[drawn][w], s_fxSide[!drawn][w], sizeof s_fxSide[0][0]); s_fxAbove[drawn][w] = s_fxAbove[!drawn][w];
}
// ---- The shape window: program ops 8A (set), 89 (step), AB (centre on a bound point) and 8B (draw) ----
// Two shape records k = 0 / 1 (centre $CAA6+k / $CAA8+k, radius $CAA4+k, shape $CAD1+k); op 8B draws record k into
// window k&1's pair of the buffer not on screen. battle_fx_program_census.md, "The window-shape routines in detail".
// Op 8A b0 b1 b2 b3 (CD/2FED): X = b0 & 1, the shape b0 >> 4, then x, y and the radius; five bytes with the runner's INY.
static void battleFxShapeSet(uint8_t* s, int b0, int b1, int b2, int b3) {
  int X = b0 & 1;                                                  // D2FED-2FF1
  s[BR_FX_SHAPE_KIND + X] = (uint8_t)(b0 >> 4);                              // D2FF2-2FF8: the shape
  s[BR_FX_SHAPE_CENTRE_X + X] = (uint8_t)b1;                                     // D2FFB-3000: x
  s[BR_FX_SHAPE_CENTRE_Y + X] = (uint8_t)b2;                                     // D3003-3006: y
  s[BR_FX_SHAPE_RADIUS + X] = (uint8_t)b3;                                     // D3009-300C: the radius
}
// Op 89 b0 b1 b2 b3 (CD/2FBC): X = the whole b0 (no mask), then three 8-bit adds: x += b1; y += b2, the wrapped sum
// capped at D3; radius += b3. Five bytes, as 8A.
static void battleFxShapeStep(uint8_t* s, int b0, int b1, int b2, int b3) {
  int X = b0 & 0xFF;                                               // D2FBC-2FBE
  s[BR_FX_SHAPE_CENTRE_X + X] = (uint8_t)(s[BR_FX_SHAPE_CENTRE_X + X] + b1);                   // D2FC2-2FC8
  int y = (s[BR_FX_SHAPE_CENTRE_Y + X] + b2) & 0xFF;                             // D2FCC-2FD0
  if (y >= 0xD3) y = 0xD3;                                         // D2FD2-2FD6
  s[BR_FX_SHAPE_CENTRE_Y + X] = (uint8_t)y;                                      // D2FD8
  s[BR_FX_SHAPE_RADIUS + X] = (uint8_t)(s[BR_FX_SHAPE_RADIUS + X] + b3);                   // D2FDC-2FE2
}
// Op AB b (CD/24F3): `JSR CD/2436` clamps bound points 0 and 1 in place (x to 08..F8, y to 08..D4), then record 0's
// centre := point b & 7F (bit 7: record 1's). The operand is not consumed here: two bytes.
static void battleFxShapeAt(uint8_t* s, int b) {
  for (int j = 0; j < 4; j++) {                                    // D2436-245F
    int v = s[BR_ASC_BOUND_POINT + j], hi = (j & 1) ? 0xD4 : 0xF8;
    if (v < 0x08) v = 0x08; else if (v >= hi) v = hi;
    s[BR_ASC_BOUND_POINT + j] = (uint8_t)v;
  }
  int y = (b << 1) & 0xFF;                                         // D24F6-24F9
  if (b & 0x80) { s[BR_FX_SHAPE_CENTRE_X + 1] = s[BR_ASC_BOUND_POINT + y]; s[BR_FX_SHAPE_CENTRE_Y + 1] = s[BR_ASC_BOUND_POINT + 1 + y]; }   // D250B-2514
  else          { s[BR_FX_SHAPE_CENTRE_X] = s[BR_ASC_BOUND_POINT + y]; s[BR_FX_SHAPE_CENTRE_Y] = s[BR_ASC_BOUND_POINT + 1 + y]; }   // D24FE-2507
}
// The two-byte stores of the shape code: `STA $xxxx,X` with M = 16 lands at DB:xxxx + X, 24-bit (a carry walks into
// bank $7F, s + 0x10000 in the port's flat image).
static void battleFxShapePut16(uint8_t* s, long a, int w) { s[a & 0x1FFFF] = (uint8_t)w; s[(a + 1) & 0x1FFFF] = (uint8_t)(w >> 8); }
static int battleFxShapeGet16(const uint8_t* s, long a) { return s[a & 0x1FFFF] | (s[(a + 1) & 0x1FFFF] << 8); }
// The shape op's row table (BR_FX_SHAPE_ROWS) before the cut to 0..FF, a left / right pair a row, and its row at a word's
// address as a line of a window: `x` = the line's offset in the buffer, the window's pair in it.
static int16_t s_fxShapeRow[256][2];
static void battleFxShapeSide(const uint8_t* s, long word, int x) {
  const int row = (int)((word - BR_FX_SHAPE_ROWS) >> 1) & 0xFF;
  btFxSideKeep(btFxDrawn(s), (x >> 1) & 1, x >> 2, (uint16_t)battleFxShapeGet16(s, word), s_fxShapeRow[row][0], s_fxShapeRow[row][1]);
}
// CD/3616, the placers' copy through the unrolled CE/E1C7..E7C7 block: word k of the table to line k of the window,
// k = d/2 - 1 .. 0. Returns 1 when the entry falls outside the block (d above 512, or "negative"): the ROM would run
// code that is not the copy, so it is reported as a stop and nothing is guessed.
static int battleFxShapeCopy(uint8_t* s, int y, int e, int x) {   // CD/3640 JSL CE/E7C8 -> CE/E7CC JMP ($004B)
  int d = (e - y) & 0xFFFF;                                        // D3616-361D `STY $45 / LDA $4B / SEC / SBC $45`
  if ((d & 1) || d > 512) return 1;
  long base = (s[0x7C] & 1) ? 0xC4E1 : 0xC161;                     // D362D-3632 / D3636-3651
  long src = (0xB900 + y) & 0xFFFF, dst = (base + x) & 0xFFFF;     // `TYA / CLC / ADC #B900 / TAY`: 16-bit registers (the
                                                                   //   pairs' `$2k,Y` / `$4k,X` then carry into bank $7F)
  for (int k = d / 2 - 1; k >= 0; k--) {                           // CE/E7C7 - 6(k+1): `LDA $2k,Y / STA $4k,X`
    battleFxShapePut16(s, dst + 4 * k, battleFxShapeGet16(s, src + 2 * k));
    battleFxShapeSide(s, src + 2 * k, x + 4 * k);
  }
  return 0;
}
// The rows [row, end) of the shape's table the bottom trim leaves out, `lines` lines each, from line `line` on.
static void battleFxShapeBelow(const uint8_t* s, int w, int line, int row, int end, int lines) {
  BtFxBelow* t = &s_fxBelow[s[0x7C] & 1][w];
  t->n = 0;
  if (line < 1 || line > BT_FX_LINES || row <= 0) return;
  t->from = line; t->last = (uint16_t)battleFxShapeGet16(s, BR_FX_SHAPE_ROWS + 2L * (row - 1));
  for (; row < end; row++)
    for (int i = 0; i < lines && line + t->n < BT_FX_KEPT; i++) {
      battleFxShapeSide(s, BR_FX_SHAPE_ROWS + 2L * row, 4 * (line + t->n) + 2 * w);
      t->row[t->n++] = (uint16_t)battleFxShapeGet16(s, BR_FX_SHAPE_ROWS + 2L * row);
    }
}
// The shape's rows the top trim leaves out, `lines` lines each: down from `row`, the one on line 0 (when `top`, the shape's
// first line, is 0), to `end`, and no edges past it.
static void battleFxShapeAbove(const uint8_t* s, int w, int top, int row, int end, int lines) {
  BtFxAbove* t = &s_fxAbove[btFxDrawn(s)][w];
  if (end < 0) end = 0;                                            // (a radius past 7F: the table begins at row 0)
  t->on = top == 0 && row >= end && row < 256;
  if (!t->on) return;
  t->first = (uint16_t)battleFxShapeGet16(s, BR_FX_SHAPE_ROWS + 2L * row);
  for (int k = 0; k < CT_FIGHT_PAST; k++) {
    const int r = row - 1 - k / lines;
    t->row[k][0] = r >= end ? s_fxShapeRow[r][0] : 1; t->row[k][1] = r >= end ? s_fxShapeRow[r][1] : 0;
  }
}
// Op 8B k (CD/2FB7 `LDA [$40] / JMP CD/3189`): `STA $CAAA`, CD/31AA's half-chords (nothing drawn when `$CAA4,k & 7F` is
// 0), then one of six shapes through CD:319E, each a table builder and a placer. Returns 1 when the ROM would leave
// the six (a shape number above 5, or a placer's copy entered outside its block): a stop.
static int battleFxShapeDraw(CtBattleHost* h, int k) {
  uint8_t* s = h->mem;
  s[BR_FX_SHAPE_DRAWN] = (uint8_t)k;                                          // D3189
  // CD/31AA (X 8-bit): the midpoint circle of radius r = $CAA4,k & 7F over one octant, in 8 bits.
  int r = s[BR_FX_SHAPE_RADIUS + k] & 0x7F;                                    // D31AA-31B3
  if (!r) return 0;                                                // D31B5 CLC / RTS -> D318F BCC -> D319D RTS
  int a49 = r, x = r, a51 = 0, y = 0, a = 0xFF, a47;
  for (;;) {
    a47 = a;                                                       // D31C1
    if (x < a51) break;                                            // D31C3-31C6
    s[BR_FX_SHAPE_HALF_CHORD + y] = (uint8_t)x; y = (y + 1) & 0xFF;                // D31C8-31CB
    a = ((((a51 << 1) & 0xFF) ^ 0xFF) + a49) & 0xFF; a49 = a;      // D31CC-31D4
    a51 = (a51 + 1) & 0xFF;                                        // D31D6
    if (a < a47) continue;                                         // D31D8-31DA
    x = (x - 1) & 0xFF;                                            // D31DC
    a = (((x << 1) & 0xFF) + a49) & 0xFF; a49 = a;                 // D31DD-31E2
  }
  int n = y;                                                       // D31E6 STY $47: the rows of the octant
  long wm = 0xBA00;                                                // D31E8-31F6: WMADD := $7E:BA00 (the $2180 stream)
  int shape = s[BR_FX_SHAPE_KIND + k] & 0x7F;                                // D3191-319A: `ASL A` (8-bit) drops bit 7 before the
  if (shape > 5) return 1;                                         //   16-bit TAX; 6..7F index code bytes past the table
  // The table builders (X 8-bit): rows [cx - h, cx + h] (floored at 0, capped at FF) at $B900+X / $B901+X with X from FE
  // down by two (the upper half) and, on the rows that go through `STA $2180`, streamed from $BA00 up (the lower half).
  // CD/31FE (shapes 0 3): every row both ways; CD/3273 (1 2): the odd rows skip the stream; 3337 (4 5): h doubled.
  int cx = s[BR_FX_SHAPE_CENTRE_X + k], xi = 0xFE, a4F = 0xFF;
  int wide = (shape == 4 || shape == 5), alt = (shape == 1 || shape == 2);
  #define SHAPE_ROW(hw) do {                                                                     \
      int l_ = cx - (hw), r_ = (hw) + cx, both_ = 1;                                              \
      if (alt) { a4F = (a4F + 1) & 0xFF; both_ = !(a4F & 1); }     /* D3288-328E / D32ED-32F3 */  \
      for (int half_ = 0; half_ <= both_; half_++) {               /* (the row in each half) */   \
        int16_t* side_ = s_fxShapeRow[(half_ ? (wm - BR_FX_SHAPE_ROWS) >> 1 : xi >> 1) & 0xFF];   \
        side_[0] = (int16_t)l_; side_[1] = (int16_t)r_; }                                         \
      if (l_ < 0) l_ = 0;                                                                         \
      if (r_ > 0xFF) r_ = 0xFF;                                                                   \
      s[BR_FX_SHAPE_ROWS + xi] = (uint8_t)l_; if (both_) { s[wm & 0x1FFFF] = (uint8_t)l_; wm++; }          \
      s[BR_FX_SHAPE_ROWS + 1 + xi] = (uint8_t)r_; if (both_) { s[wm & 0x1FFFF] = (uint8_t)r_; wm++; }          \
      xi = (xi - 2) & 0xFF;                                                                       \
    } while (0)
  y = 0;
  do {                                                             // D320F-3235 / D3288-32D8 / D3348-3372
    int hw = s[BR_FX_SHAPE_HALF_CHORD + y]; if (wide) hw = (hw << 1) & 0xFF;
    SHAPE_ROW(hw);
    y = (y + 1) & 0xFF;
  } while (y != n);
  s[BR_FX_SHAPE_HALF_CHORD + y] = 0;                                               // D3237 / D32DA / D3374 `TDC / STA $B800,Y`
  y = (y - 1) & 0xFF;
  int h47 = (s[BR_FX_SHAPE_HALF_CHORD + y] - 1) & 0xFF;                            // D323B-3240 / D32DE-32E3 / D3378-337D
  do {                                                             // D3242-326E / D32E5-3332 / D337F-33B0
    if (s[BR_FX_SHAPE_HALF_CHORD + y] != s[0xB7FF + y]) {
      int hw = wide ? ((h47 << 1) & 0xFF) : h47;
      SHAPE_ROW(hw);
    }
    h47 = (h47 - 1) & 0xFF; y = (y - 1) & 0xFF;
  } while (y != 0);
  #undef SHAPE_ROW
  // The placers (`REP #10`, then M = 16): the table's rows around its centre $BA00 into the window lines from the shape's
  // top, clipped at line 0 and at line DE. r and cy are the whole bytes $CAA4,k / $CAA8,k (bit 7 of the radius stays).
  int R = s[BR_FX_SHAPE_RADIUS + k], cy = s[BR_FX_SHAPE_CENTRE_Y + k];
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
    battleFxShapeBelow(s, k & 1, (int)a4Fu + (int)(a4Bu >> 1) - (int)a49u, (int)(a4Bu >> 1), 0x80 + R, 1);
    battleFxShapeAbove(s, k & 1, (int)a4Fu, (int)a49u, 0x80 - R, 1);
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
    battleFxShapeBelow(s, k & 1, (int)a4Fu + (int)(a4Bu >> 1) - (int)a49u, (int)(a4Bu >> 1), 0x80 + (R >> 1), 1);
    battleFxShapeAbove(s, k & 1, shape == 1 ? (int)a4Fu : -1, (int)a49u, 0x80 - R, 1);   // (2: the row of its middle, all the way up)
    if (Y != (int)a4Bu && battleFxShapeCopy(s, Y, a4Bu, X)) return 1;   // D359A-359E / D34EA-34EE `CPY $4B / BEQ`
    if (shape == 1) return 0;                                      // D35A1 RTS
    // CD/34F1 (shape 2): lines 0 .. cy-1 take the equator row, the word at $BA00. A do-while to X = cy*4 + w2 (with
    // cy = 0 the 16-bit X goes all the way round, as the ROM's does).
    int end = ((cy << 2) + w2) & 0xFFFF, X2 = w2, w = battleFxShapeGet16(s, 0xBA00);   // D34F1-3502, D350B / D351B
    do { battleFxShapePut16(s, buf + X2, w); battleFxShapeSide(s, BR_FX_SHAPE_ROWS + 0x100, X2); X2 = (X2 + 4) & 0xFFFF; } while (X2 != end);   // D350E-3517 / D351E-3527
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
  battleFxShapeBelow(s, k & 1, (int)a4Fu + 2 * ((int)(a4Bu >> 1) - (int)a49u), (int)(a4Bu >> 1), 0x80 + R, 2);
  battleFxShapeAbove(s, k & 1, (int)a4Fu, (int)a49u, 0x80 - R, 2);
  do {                                                             // D344D-3460 / D3464-3477 (a do-while: Y = $4B at the
                                                                   //   start runs the 16-bit Y all the way round, as the ROM)
    int w = battleFxShapeGet16(s, 0xB900 + (long)Y);
    battleFxShapePut16(s, buf + X, w); battleFxShapePut16(s, buf + 4 + X, w);
    battleFxShapeSide(s, BR_FX_SHAPE_ROWS + (long)Y, X); battleFxShapeSide(s, BR_FX_SHAPE_ROWS + (long)Y, X + 4);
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
    case FXOP_SHAPE_SET: battleFxShapeSet(mem, b[0], b[1], b[2], b[3]); if (adv) *adv = 3; return 0;
    case FXOP_SHAPE_STEP: battleFxShapeStep(mem, b[0], b[1], b[2], b[3]); if (adv) *adv = 3; return 0;
    case FXOP_SHAPE_AT_POINT: battleFxShapeAt(mem, b[0]); return 0;
    case FXOP_SHAPE_DRAW: return battleFxShapeDraw(&scratch, b[0]);
  }
  return 1;
}

// DE b (CD/1918 `LDA [$40] / STA $CD29`): the effect's freeze byte. The frame service copies it every frame right after
// the runner (CD/09B2 `LDA $CD29 / STA $A028`), and $A028 gates the combatants' OAM compose (CF/E764), the pose
// engine's publish (C1/4269) and CD/098E's OAM clear (JSL CE/F066). Lightning 2 (program 02) brackets its bolts with
// DE 01 / DE 00.
static uint32_t battleFxOpDE(CtBattleHost* h, const uint8_t* rom, uint32_t p) {
  h->mem[BR_FX_FREEZE_REQ] = FXPB(0);
  return p;
}
// B7 b (CD/1F4D `LDA [$40] / STA $CA16`): the quadrant of the next block request's upload. CD/0607
// (battleFxTilemapUpload) sends the 16x16 block to CD:05FF[$CA16*2] = VRAM 7C00 / 7C10 / 7E00 / 7E10 and zeroes $CA16.
static uint32_t battleFxOpB7(CtBattleHost* h, const uint8_t* rom, uint32_t p) {
  h->mem[BR_FX_BLOCK_UPLOAD_QUADRANT] = FXPB(0);
  return p;
}
// 8F b0 b1 b2 (CD/253B): the line wave. Amplitude b1, rate mask b0 & 1F, phase $CC90 stepped by b2; one record per
// line group at $0A00,Y (64 with b2 bit 7, $CA92 := 3; else 32, $CA92 := 2 -- CD/06B4's variant). CD/2630-2648: the
// layers from b0 into $CC95 / $CC93 / $CC91. `$40 += 2`. battle_fx_program_census.md, source notes.
static uint32_t battleFxOp8F(CtBattleHost* h, const uint8_t* rom, uint32_t p) {
  uint8_t* s = h->mem;
  int b0 = FXPB(0), amp = FXPB(1), b2 = FXPB(2), mask = b0 & 0x1F;
  int big = (b2 & 0x80) != 0;
  if (!(s[0x7C] & mask)) s[BR_FX_LINE_WAVE_PHASE] = (uint8_t)(s[BR_FX_LINE_WAVE_PHASE] + (big ? (b2 & 0x7F) : b2));
  int x = s[BR_FX_LINE_WAVE_PHASE];
  for (int y = 0; y < (big ? 0x100 : 0x80); y += 4) {
    int v = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL) + (long)(x)) * amp) >> 8;                                  // $4217
    if (x & 0x80) v = (-v) & 0xFF;                                 // CD/2580 / CD/25F2 `EOR #FF / INC A`
    s[BR_FX_LINE_WAVE + y] = (uint8_t)v; s[BR_FX_LINE_WAVE + 1 + y] = (v & 0x80) ? 0xFF : 0x00;
    x = (x + (big ? 4 : 8)) & 0xFF;                                // CD/25AF-25B3 / CD/2622-2626
  }
  s[BR_SCROLL_REFILL_MODE] = big ? 3 : 2;                                         // CD/25BA / CD/262B
  for (int k = 0; k < 6; k++) s[BR_FX_LINE_WAVE_LAYER + k] = 0;                   // CD/2630-263A
  s[BR_FX_LINE_WAVE_LAYER + 4] = (uint8_t)((b0 >> 7) & 1); s[BR_FX_LINE_WAVE_LAYER + 2] = (uint8_t)((b0 >> 6) & 1); s[BR_FX_LINE_WAVE_LAYER] = (uint8_t)((b0 >> 5) & 1);
  if ((s[BR_ARENA_KIND] & 0x7F) == 1) { s[BR_FX_LINE_WAVE_LAYER] = 0; s[BR_FX_LINE_WAVE_LAYER + 1] = 0; }   // CD/2651-265C
  return p + 2;                                                    // CD/264B-264F
}
// Angle 0, the line level: over it the ROM writes the right edges alone (CE/E89B), and the left ones are still those of the
// buffer's last shape -- a leftover wedge the game shows for a frame. The sides keep that shape's left edges with them.
static void btFxHalfPlaneLevel(const uint8_t* s, int buf, int w) {
  for (int line = 0; line < BT_FX_KEPT; line++) {
    BtFxSide* const e = &s_fxSide[buf][w][line];
    const uint16_t now = line < BT_FX_LINES / 2 ? btFxEdges(s, buf, w, line) : 0;
    e->on = e->on && line < BT_FX_LINES / 2 && (uint8_t)e->edges == (uint8_t)now;
    e->edges = now; e->right = INT16_MAX;
  }
  BtFxAbove* const above = &s_fxAbove[buf][w]; const uint16_t top = btFxEdges(s, buf, w, 0);
  above->on = above->on && (uint8_t)above->first == (uint8_t)top; above->first = top;
  for (int k = 0; k < CT_FIGHT_PAST; k++) above->row[k][1] = INT16_MAX;
}
// The half-plane's line past the view: the ROM draws it from the view's rim to the centre and turns that half about the centre
// for the other, so here it goes on both ways through ($4F,$51) with the segment's slope; also above the buffer's first line and
// under its last.
static void battleFxHalfPlaneSides(const uint8_t* s, int w, int x4f, int y51) {
  const int buf = btFxDrawn(s), dy = s[BR_FX_LINE_SEGMENT + 7], leftOf = s[BR_FX_LINE_ANGLE] & 0x80;
  const int dx = s[BR_FX_LINE_SEGMENT + 4] & 0x80 ? -s[BR_FX_LINE_SEGMENT + 6] : s[BR_FX_LINE_SEGMENT + 6];
  if (!dy && !s[BR_FX_LINE_ANGLE]) { btFxHalfPlaneLevel(s, buf, w); return; }
  btFxSidesForget(s, w);
  if (!dy) return;                                                 // (level: whole lines in or out, the sides as the view)
  BtFxBelow* t = &s_fxBelow[buf][w];
  t->from = BT_FX_LINES; t->n = BT_FX_KEPT - BT_FX_LINES; t->last = btFxEdges(s, buf, w, BT_FX_LINES - 1);
  BtFxAbove* above = &s_fxAbove[buf][w];
  above->on = 1; above->first = btFxEdges(s, buf, w, 0);
  for (int line = -CT_FIGHT_PAST; line < BT_FX_KEPT; line++) {
    int at = x4f + (line - y51) * dx / dy; at = at < -0x4000 ? -0x4000 : at > 0x4000 ? 0x4000 : at;   // (nearly level: far off)
    const int left = leftOf ? INT16_MIN : at, right = leftOf ? at : INT16_MAX;
    if (line < 0) { above->row[-1 - line][0] = (int16_t)left; above->row[-1 - line][1] = (int16_t)right; continue; }
    if (line >= BT_FX_LINES) t->row[line - BT_FX_LINES] = btFxCut(left, right);
    btFxSideKeep(buf, w, line, line < BT_FX_LINES ? btFxEdges(s, buf, w, line) : t->row[line - BT_FX_LINES], left, right);
  }
}
// CE/EA7E, JSL'd by op 97 with A = b2 & 7F and the segment's top point in $4F/$51: window w's half-plane, the side of
// the segment ($CA9B,$CA9C)-($CA9D,$CA9E) the angle $CAA3 faces, into the buffer being drawn. `a & 2` picks W2.
// Step by step: battle_fx_program_census.md, "The half-plane (op 97, CD/30BE -> CE/EA7E)".
static void battleFxHalfPlane(uint8_t* s, int a, int x4f, int y51) {
  long base = (s[0x7C] & 1) ? 0xC4E1 : 0xC161;
  #define HP(o, v) do { long a_ = base + (long)(o); if (a_ >= 0 && a_ < 0x10000) s[a_] = (uint8_t)(v); } while (0)
  #define HR(o) (((base + (long)(o)) >= 0 && (base + (long)(o)) < 0x10000) ? s[base + (long)(o)] : 0)
  int ang = s[BR_FX_LINE_ANGLE], v45 = a & 0xFF, sel = a & 2;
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
  int dx = s[BR_FX_LINE_SEGMENT + 6], dy = s[BR_FX_LINE_SEGMENT + 7], X = dy;                      // EAFB-EB09: X = dy until EB0F
  if (dy) {
    int e = dx, n = dy, neg = (s[BR_FX_LINE_SEGMENT + 4] & 0x80) != 0;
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
  battleFxHalfPlaneSides(s, sel >> 1, x4f, y51);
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
  if (b2 & 0x80) { s[BR_FX_PROG_LINE_ANGLE + x] = (uint8_t)b0; return p + 2; }    // CD/30D8-30DD -> 312D
  int ang = (s[BR_FX_PROG_LINE_ANGLE + x] + b1) & 0xFF;                           // CD/30D3 / 30DF-30E3
  s[BR_FX_PROG_LINE_ANGLE + x] = (uint8_t)ang; s[BR_FX_LINE_ANGLE] = (uint8_t)ang;          // CD/30E5-30E8
  s[BR_FX_LINE_SEGMENT] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_VEC_TBL + ang * 2)); s[BR_FX_LINE_SEGMENT + 1] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_VEC_TBL + ang * 2 + 1));   // CD/30EB-30F3
  s[BR_FX_LINE_SEGMENT + 2] = 0x80; s[BR_FX_LINE_SEGMENT + 3] = 0x70;                              // CD/30F6-30F9
  if (s[BR_FX_LINE_SEGMENT + 3] < s[BR_FX_LINE_SEGMENT + 1]) {                                     // CD/30FF-3105 `CMP / BCS`
    uint8_t t0 = s[BR_FX_LINE_SEGMENT], t1 = s[BR_FX_LINE_SEGMENT + 1];
    s[BR_FX_LINE_SEGMENT] = s[BR_FX_LINE_SEGMENT + 2]; s[BR_FX_LINE_SEGMENT + 1] = s[BR_FX_LINE_SEGMENT + 3]; s[BR_FX_LINE_SEGMENT + 2] = t0; s[BR_FX_LINE_SEGMENT + 3] = t1;
  }
  s[BR_FX_LINE_SEGMENT + 4] = s[BR_FX_LINE_SEGMENT + 5] = s[BR_FX_LINE_SEGMENT + 6] = s[BR_FX_LINE_SEGMENT + 7] = 0;               // CD/3134-3139
  if (s[BR_FX_LINE_SEGMENT] > s[BR_FX_LINE_SEGMENT + 2])      { s[BR_FX_LINE_SEGMENT + 4] = 0xFF; s[BR_FX_LINE_SEGMENT + 6] = (uint8_t)(s[BR_FX_LINE_SEGMENT] - s[BR_FX_LINE_SEGMENT + 2]); }   // CD/3146-3150
  else if (s[BR_FX_LINE_SEGMENT] < s[BR_FX_LINE_SEGMENT + 2]) { s[BR_FX_LINE_SEGMENT + 4] = 0x01; s[BR_FX_LINE_SEGMENT + 6] = (uint8_t)(s[BR_FX_LINE_SEGMENT + 2] - s[BR_FX_LINE_SEGMENT]); }   // CD/3155-315F
  if (s[BR_FX_LINE_SEGMENT + 1] > s[BR_FX_LINE_SEGMENT + 3])      { s[BR_FX_LINE_SEGMENT + 5] = 0xFF; s[BR_FX_LINE_SEGMENT + 7] = (uint8_t)(s[BR_FX_LINE_SEGMENT + 1] - s[BR_FX_LINE_SEGMENT + 3]); }   // CD/316C-3176
  else if (s[BR_FX_LINE_SEGMENT + 1] < s[BR_FX_LINE_SEGMENT + 3]) { s[BR_FX_LINE_SEGMENT + 5] = 0x01; s[BR_FX_LINE_SEGMENT + 7] = (uint8_t)(s[BR_FX_LINE_SEGMENT + 3] - s[BR_FX_LINE_SEGMENT + 1]); }   // CD/317B-3185
  battleFxHalfPlane(s, b2 & 0x7F, s[BR_FX_LINE_SEGMENT], s[BR_FX_LINE_SEGMENT + 1]);           // CD/3118-3129
  return p + 2;                                                    // CD/312D-3131
}
// C9 (CD/1B78, no operand: `REP #20 / DEC $40`): `INC $A101`, EOR #08 on the eleven combatants' OBJ palette bytes
// $993C..$9946 and on the bracket's $9F46: palette n <-> n^4, so the combatants swap between the colour-math half (OBJ
// palettes 4-7) and the other one. All three are WRAM (BT_OBJPAL); $9F46 and $A101 are read by the bracket's
// attribute (battleBracketOam) and CF/E5AA's grey (battlePulseFrame).
static uint32_t battleFxOpC9(CtBattleHost* h, uint32_t p) {
  uint8_t* s = h->mem;
  s[BR_OBJ_PALETTE_FLIPPED]++;                                                     // CD/1B78
  for (int k = 0; k < 11; k++) BT_OBJPAL(h, k) ^= 0x08;               // CD/1B7B-1B89
  s[BR_OAM_PALETTE_BITS] ^= 0x08;                                               // CD/1B8B-1B90
  return p - 1;                                                    // CD/1B93-1B97
}
// E1 (CD/1B9A `JSL D1/E70A`, no operand; D1/E776 `DEC $40`): `STZ $A101`; with `$2A21` bit 1, `$0575 ^= 40` (objslot
// record 2's destination); then both pages swap OBJ palettes 1-3 with 5-7 word by word ($2120-217F <-> $21A0-21FF,
// $2320-237F <-> $23A0-23FF), so after C9 the combatants' colours follow them to their new rows.
static uint32_t battleFxOpE1(CtBattleHost* h, uint32_t p) {
  uint8_t* s = h->mem;
  s[BR_OBJ_PALETTE_FLIPPED] = 0;                                                   // D1/E70A
  if (s[BR_BATTLE_FLAGS_3] & 0x02) s[BR_OBJSLOT_REC + 0x55] ^= 0x40;                         // D1/E70D-E719
  for (int page = 0x2100; page <= 0x2300; page += 0x200)
    for (int k = 0x20; k < 0x80; k++) { uint8_t t = s[page + k]; s[page + k] = s[page + 0x80 + k]; s[page + 0x80 + k] = t; }
  return p - 1;                                                    // D1/E776
}

// ---- Program ops 85 86 A1 A3 A4 AC BD C3 D2 DA E0 (battleFxOpsQuadTri) ----
// Each takes its operand bytes `b` and moves *pp as the handler moves $40; ct --sweepfxquad grades them.
// CD/1B1F with X = 4 (ops AC and DA): `JSR CD/2436` clamps bound points 0 and 1 in place (x 08..F8, y 08..D4), then
// CD/1B22: the angle CE/E7CF of pair 1 ($5DA4,$5DA5 -> $5DA6,$5DA7), unclamped, into $CD08.
static void battleFxAnglePair1(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  for (int j = 0; j < 4; j++) {                                    // CD/2436-245F
    int v = s[BR_ASC_BOUND_POINT + j], hi = (j & 1) ? 0xD4 : 0xF8;
    if (v < 0x08) v = 0x08; else if (v >= hi) v = hi;
    s[BR_ASC_BOUND_POINT + j] = (uint8_t)v;
  }
  s[BR_FX_SEGMENT_ANGLE] = (uint8_t)battleFxAngle(rom, s[BR_ASC_BOUND_POINT + 4], s[BR_ASC_BOUND_POINT + 5], s[BR_ASC_BOUND_POINT + 6], s[BR_ASC_BOUND_POINT + 7]);   // CD/1B22-1B3D
}
// CD/38E5: an edge's 8.8 x-step through the divider (battleFxSlope), and the flag it returns in A: 0 on the add path,
// `LDA #01` (CD/3921) on the negated one.
static int battleFxTriSlope(int xend, int xstart, int dy, int* neg) {
  *neg = (xend & 0xFF) < (xstart & 0xFF);
  return battleFxSlope(xend & 0xFF, xstart & 0xFF, dy & 0xFF);
}
// A polygon's corners are bytes, and the ROM keeps its points inside the screen (CD/1B42: x 08..F8): a shape that leaves the
// view stands on one of its edges with an upright side there. Past it (a mod) the two edges that meet that side go on: a beam
// widens as it does in the view, a level trail stays level. The same above the screen's first line for a side lying on it, and
// for the band over a `wedge` (corners 0-1 its level side, 2 the point), whose slope goes on where the ROM fills straight up.
// `x`, `y`: the corners, in the order 0-1, 1-3, 3-2, 2-0 (n = 4) or any (n = 3).
enum { BT_FX_POLY_NEAR = 0x08, BT_FX_POLY_FAR = 0xF8 };
static int btFxPolyNext(int n, int i, int j) {      // the corner beside i that is not j
  static const uint8_t beside[4][2] = { { 1, 2 }, { 0, 3 }, { 0, 3 }, { 1, 2 } };
  return n == 3 ? 3 - i - j : beside[i][0] == j ? beside[i][1] : beside[i][0];
}
static int btFxFar(double v) { return v < -0x4000 ? -0x4000 : v > 0x4000 ? 0x4000 : (int)floor(v + 0.5); }
static void btFxPolySides(const uint8_t* s, int w, const int* x, const int* y, int n, int wedge) {
  const int buf = btFxDrawn(s);
  btFxSidesForget(s, w);
  static int16_t row[CT_FIGHT_PAST + BT_FX_KEPT][2]; static uint8_t has[CT_FIGHT_PAST + BT_FX_KEPT];   // (from line -CT_FIGHT_PAST)
  int any = 0, reach = 0;
  memset(has, 0, sizeof has);
  #define ROWS for (int at = 0, line = -CT_FIGHT_PAST; line < BT_FX_KEPT; at++, line++)
  #define VIEW(l) ((l) < BT_FX_LINES ? btFxEdges(s, buf, w, (l) < 0 ? 0 : (l)) : BT_FX_NO_EDGES)
  int flat = 1;                                                    // (all corners in one column: a line of the ROM's fill, no shape)
  for (int k = 1; k < n; k++) flat &= x[k] == x[0];
  if (flat) ROWS if (line >= 0 && line < BT_FX_LINES && VIEW(line) != BT_FX_NO_EDGES) { row[at][0] = 1; row[at][1] = 0; has[at] = 1; any = 1; }
  if (wedge && y[0] == y[1] && y[2] > y[0]) {
    const int k = x[0] == x[2] ? 1 : 0, out = x[k];                // (the slope's end; the other corner stands over the point)
    if (x[!k] == x[2] && (out <= BT_FX_POLY_NEAR || out >= BT_FX_POLY_FAR))
      ROWS if (line < y[0]) {
        const int e = btFxFar(out + (double)(line - y[0]) * (x[2] - out) / (y[2] - y[0])), left = out < x[2];
        row[at][0] = (int16_t)(left ? e : x[2]); row[at][1] = (int16_t)(left ? x[2] : e); has[at] = 1; any = 1; reach |= out != 0 && out != 255;
      }
  }
  for (int i = 0; i < n && !flat; i++)
    for (int j = 0; j < n; j++) {
      if (i == j || (n == 4 && i + j == 3)) continue;              // (a diagonal)
      const int a = btFxPolyNext(n, i, j), b = btFxPolyNext(n, j, i);
      if (x[i] == x[j] && y[i] < y[j] && (x[i] <= BT_FX_POLY_NEAR || x[i] >= BT_FX_POLY_FAR)) {
        const int out = x[i], dir = out <= BT_FX_POLY_NEAR ? -1 : 1;
        if ((x[a] - out) * dir >= 0 || (x[b] - out) * dir >= 0) continue;
        // (d columns out: from y[i] + up * d to y[j] + down * d)
        const double up = (double)(y[a] - y[i]) / (x[a] - out) * dir, down = (double)(y[b] - y[j]) / (x[b] - out) * dir;
        ROWS {
          double d0 = 0, d1 = 1e6;
          if (up < 0) d0 = fmax(d0, (line - y[i]) / up); else if (line < y[i]) continue; else if (up > 0) d1 = fmin(d1, (line - y[i]) / up);
          if (down > 0) d0 = fmax(d0, (line - y[j]) / down); else if (line >= y[j]) continue; else if (down < 0) d1 = fmin(d1, (line - y[j]) / down);
          if (d0 > d1) continue;
          const uint16_t v = VIEW(line); const int in = d0 <= 0, near = btFxFar(out + dir * d0), far_ = btFxFar(out + dir * d1);
          if (!has[at]) { row[at][0] = (int16_t)(in ? v & 0xFF : near); row[at][1] = (int16_t)(in ? v >> 8 : near); }
          row[at][dir > 0] = (int16_t)far_; has[at] = 1; any = 1; reach |= out != 0 && out != 255;
        }
      }
      if (y[i] == y[j] && !y[i] && x[i] < x[j] && y[a] > 0 && y[b] > 0)
        ROWS if (line < 0) {
          row[at][0] = (int16_t)btFxFar(x[i] + (double)line * (x[a] - x[i]) / y[a]); row[at][1] = (int16_t)btFxFar(x[j] + (double)line * (x[b] - x[j]) / y[b]);
          has[at] = 1; any = 1;
        }
    }
  if (!any) return;
  BtFxAbove* const above = &s_fxAbove[buf][w]; BtFxBelow* const below = &s_fxBelow[buf][w];
  above->on = 1; above->first = btFxEdges(s, buf, w, 0);
  below->from = BT_FX_LINES; below->n = BT_FX_KEPT - BT_FX_LINES; below->last = btFxEdges(s, buf, w, BT_FX_LINES - 1);
  ROWS {
    const int left = has[at] ? row[at][0] : 1, right = has[at] ? row[at][1] : 0;   // (none)
    if (line < 0) { above->row[-1 - line][0] = (int16_t)left; above->row[-1 - line][1] = (int16_t)right; continue; }
    if (line >= BT_FX_LINES) below->row[line - BT_FX_LINES] = btFxCut(left, right);
    if (!has[at]) continue;
    btFxSideKeep(buf, w, line, line < BT_FX_LINES ? btFxEdges(s, buf, w, line) : below->row[line - BT_FX_LINES], left, right);
    s_fxSide[buf][w][line].reach = (uint8_t)reach;
  }
  #undef VIEW
  #undef ROWS
}
// CD/3685 (JSR from CD/367C): fill the window pair `$CC64 & 1` of the buffer being drawn with the triangle v = $12..$17
// (x0 y0 x1 y1 x2 y2). `wedge` = CD/3952 (op B8's fill). battle_fx_program_census.md, "The triangle fill".
static void battleFxTriRasterV(CtBattleHost* h, uint8_t v[6], int wedge) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  #define TSW(i, j) do { uint8_t t0_ = v[2 * (i)], t1_ = v[2 * (i) + 1]; v[2 * (i)] = v[2 * (j)]; v[2 * (i) + 1] = v[2 * (j) + 1]; \
                         v[2 * (j)] = t0_; v[2 * (j) + 1] = t1_; } while (0)
  if (wedge) {                                                     // CD/3952-3969
    if (v[1] < v[3]) { v[5] = v[1]; v[4] = v[2]; }                 //   y0 < y1: $17 := y0, $16 := x1
    else             { v[5] = v[3]; v[4] = v[0]; }                 //   else:    $17 := y1, $16 := x0
  }
  const int cx[3] = { v[0], v[2], v[4] }, cy[3] = { v[1], v[3], v[5] };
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
  int sel = ((s[0x7C] & 1) * 2 + (s[BR_FX_WINDOW_PAIR] & 1)) * 2;             // CD/38BD-38D0 (CD/3B15-3B28)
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
  if (!wedge) btFxPolySides(s, s[BR_FX_WINDOW_PAIR] & 1, cx, cy, 3, 0);
  else {                                                           // (the level side first: v[4], v[5] made corner 2 level with 0 or 1)
    const int p = cy[0] == cy[2] ? 0 : 1, q = !p;
    btFxPolySides(s, s[BR_FX_WINDOW_PAIR] & 1, (const int[3]){ cx[p], cx[2], cx[q] }, (const int[3]){ cy[p], cy[2], cy[q] }, 3, 1);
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
    s[yo[i] + X] = (uint8_t)(battleFxProj(rom, s[BR_FX3D_VERTEX_ANGLE + 2 * i + X] + 0x40, s[BR_FX3D_SCALE_ANGLE_Y + X], s[BR_FX3D_RADIUS + 2 * i + X]) + s[BR_FX3D_Y + X]);
  for (int i = 0; i < 3; i++)                                      // CD/2916-294E
    s[xo[i] + X] = (uint8_t)(battleFxProj(rom, s[BR_FX3D_VERTEX_ANGLE + 2 * i + X], s[BR_FX3D_SCALE_ANGLE_X + X], s[BR_FX3D_RADIUS + 2 * i + X]) + s[BR_FX3D_X + X]);
}
static int battleFxOpsQuadTri(CtBattleHost* h, int X, int op, const uint8_t* b, int* pp) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int p = *pp;
  switch (op) {
    case FXOP_BLOCK_LOOP_START:                                    // CD/2EC8: op 83's loop head, and `STZ $CA3A,X` --
      s[BR_FX_PROG_LOOP_COUNT + X] = (uint8_t)(b[0] + 1);                         //   the block offset the positive ops add (CD/1675)
      s[BR_FX_PROG_LOOP_HEAD + X] = (uint8_t)p; s[BR_FX_PROG_LOOP_HEAD + 1 + X] = (uint8_t)(p >> 8);   // CD/2ED0-2ED4: the count byte's address
      s[BR_FX_PROG_BLOCK_OFFSET + X] = 0;                                           // CD/2EDA
      return 0;
    case FXOP_BLOCK_LOOP_END:                                      // CD/2EDE: op 84's tail, and the offset --
      if (--s[BR_FX_PROG_LOOP_COUNT + X]) {                                       //   `DEC $CA74,X / BEQ`
        *pp = s[BR_FX_PROG_LOOP_HEAD + X] | (s[BR_FX_PROG_LOOP_HEAD + 1 + X] << 8);                //   CD/2EE5-2EE8 back to the count byte
        s[BR_FX_PROG_BLOCK_OFFSET + X]++;                                           //   CD/2EEA INC $CA3A,X: the next pass's blocks +1
      } else {
        s[BR_FX_PROG_BLOCK_OFFSET + X] = 0;                                         //   CD/2EEE STZ $CA3A,X
        *pp = p - 1;                                               //   CD/2EF1-2EF4 DEY: no operand
      }
      return 0;
    case FXOP_INC_STORE_0F: s[BR_ASC_STORE + 0xF]++; *pp = p - 1; return 0;    // CD/1D4D INC $5D8F; CD/1D50 DEY (no operand)
    case FXOP_KEEP_SPRITES: s[BR_FX_OAM_CLEAR_OFF] = b[0]; return 0;            // CD/190D -- CD/0989 skips CE/F066 (the OAM clear) while set
    case FXOP_SHAPE_KIND: s[BR_FX_SHAPE_KIND + (b[0] & 1)] = (uint8_t)(b[0] >> 4); return 0;  // CD/1E36: op 8B's shape for object b&1
    case FXOP_PALETTE_FROM_STORE:                                  // CD/1AB2 `LDA $5D8A / STA $CA95 / STA $CA96 / JMP CD/1004`
      s[BR_FX_PALETTE_ID] = s[BR_FX_PALETTE_ID + 1] = s[BR_ASC_STORE + 0xA];
      battleFxPalReload(h);
      return 0;
    case FXOP_OBJECT_VERTICES: {                                   // CD/26E0 (X = b0, 16-bit): the three vertex angles and
      int o = b[0];                                                //   the three radii set; `$40 += 6`
      s[BR_FX3D_VERTEX_ANGLE + o] = b[1]; s[BR_FX3D_VERTEX_ANGLE + 2 + o] = b[2]; s[BR_FX3D_VERTEX_ANGLE + 4 + o] = b[3];
      s[BR_FX3D_RADIUS + o] = b[4]; s[BR_FX3D_RADIUS + 2 + o] = b[5]; s[BR_FX3D_RADIUS + 4 + o] = b[6];
      *pp = p + 6;
      return 0; }
    case FXOP_OBJECT_STEP: {                                       // CD/2717 (SEP #10, X = b0): object X stepped, 8-bit
      int o = b[0];                                                //   `CLC / ADC [$40],Y` each
      if (!rom) return 1;
      s[BR_FX3D_X + o] += b[1]; s[BR_FX3D_Y + o] += b[2];                // Y = 1, 2
      s[BR_FX3D_RADIUS + o] += b[3]; s[BR_FX3D_RADIUS + 2 + o] += b[3]; s[BR_FX3D_RADIUS + 4 + o] += b[3];   // Y = 3: the three radii
      s[BR_FX3D_SCALE_ANGLE_X + o] += b[4]; s[BR_FX3D_SCALE_ANGLE_Y + o] += b[5];                // Y = 4, 5: the two scale angles
      s[BR_FX3D_VERTEX_ANGLE + o] += b[6]; s[BR_FX3D_VERTEX_ANGLE + 2 + o] += b[6]; s[BR_FX3D_VERTEX_ANGLE + 4 + o] += b[6];   // Y = 6: the three vertex angles
      battleFxProject(rom, s, o);                                  // CD/277D JSR CD/28D2
      *pp = p + 6;                                                 // CD/2780-2788
      return 0; }
    case FXOP_TRIANGLE_FILL: {                                     // CD/2952 -> CD/3657 `TAX / STA $CC64`: object b's
      int o = b[0];                                                //   triangle ($CAEA,X ..$CAF4,X) filled as window b
      s[BR_FX_WINDOW_PAIR] = b[0];
      uint8_t v[6] = { s[BR_FX3D_TRI_X + o], s[BR_FX3D_TRI_Y + o], s[BR_FX3D_TRI_X + 4 + o], s[BR_FX3D_TRI_Y + 4 + o], s[BR_FX3D_TRI_X + 8 + o], s[BR_FX3D_TRI_Y + 8 + o] };
      battleFxTriRaster(h, v);                                     // CD/367C
      return 0; }
    case FXOP_BEAM_ROTATED:                                        // CD/2460: pair 0 clamped, the angle of pair 1, then
      battleFxAnglePair1(h);                                       //   CD/2466 on the segment of pair b1 into window b0
      battleFxQuadTail(h, b[0], (b[1] * 4) & 0xFF);                //   (CD/2495-249E: Y = b1*4, X = b0); `$40 += 1`
      *pp = p + 1;
      return 0;
    case FXOP_CONE: {                                              // CD/1937: the same head (LDX #0004 / JSR CD/1B1F) and
      if (!rom) return 1;                                          //   arms (CD/193D-196A); then a triangle -- base across
      battleFxAnglePair1(h);                                       //   point 2k+1 at +/-w, apex point 2k (CD/1976-199E) --
      int c[4]; battleFxQuadArms(rom, s, c);                       //   into window 0 always (`STZ $CC64`, CD/19A2: b0 goes
      int y = (b[1] * 4) & 0xFF;                                   //   to X at CD/1975 and is never read again)
      uint8_t v[6] = { (uint8_t)(s[BR_ASC_BOUND_POINT + 2 + y] + c[0]), (uint8_t)(s[BR_ASC_BOUND_POINT + 3 + y] + c[1]),
                       (uint8_t)(s[BR_ASC_BOUND_POINT + 2 + y] + c[2]), (uint8_t)(s[BR_ASC_BOUND_POINT + 3 + y] + c[3]), s[BR_ASC_BOUND_POINT + y], s[BR_ASC_BOUND_POINT + 1 + y] };
      s[BR_FX_WINDOW_PAIR] = 0;                                               // CD/19A2 (and STZ $0020: DP, the NMI restores it)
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
// Handlers are entered as CD/16AF's `JSR ($16B5,X)` leaves them: M 8-bit, X/Y 16-bit, DB = $7E, DP = 0, B = 0, $43 = the
// slot, $40-$42 = the pointer at the first operand, carry = 1 (CD/16A8's `ASL A`).
// Op 88 01 / 88 02 (CD/29DA -> D1/FC38 / D1/FC96): one window's pair of the drawn buffer emptied, `FF 00` on lines 0-223.
static void battleFxWinPairOff(uint8_t* s, int pair) {
  long b = ((s[0x7C] & 1) ? 0xC4E1 : 0xC161) + pair * 2;
  for (long x = 0; x < 0x380; x += 4) { s[b + x] = 0xFF; s[b + x + 1] = 0x00; }
  btFxSidesDrop(s, pair, 0);
}
// Program op 88 03 (CD/29DA -> D1/FBD2[3] = D1/FBDA): FC38's twin with `LDA #FF00`, the W1 pair of the buffer being
// drawn set to `00 FF` on lines 0-223 (window 1 covering the whole line). No PC action's program reaches it; ct
// --sweepfxops grades it against the ROM routine on seeded WRAM.
static void battleFxWinPairFull(uint8_t* s) {
  long b = (s[0x7C] & 1) ? 0xC4E1 : 0xC161;
  for (long x = 0; x < 0x380; x += 4) { s[b + x] = 0x00; s[b + x + 1] = 0xFF; }
  btFxSidesForget(s, 0);
}
// D1/FBCE's sub-op `sub` (0-3: FCF4 FC38 FC96 FBDA) on a bare $7E page, as CD/29DA reaches it; 0 = done, -1 = past the
// table's four entries (the ROM would jump through the code that follows it). ct --sweepfxops.
int CtBattleFxOp88Mem(uint8_t* mem, int sub) {
  switch (sub) {
    case FXOP_WINDOW_FILL_EMPTY_BOTH: battleFxWinClear(mem); return 0;
    case FXOP_WINDOW_FILL_EMPTY_1: case FXOP_WINDOW_FILL_EMPTY_2: battleFxWinPairOff(mem, sub - 1); return 0;
    case FXOP_WINDOW_FILL_ALL_1: battleFxWinPairFull(mem); return 0;
    default: return -1;
  }
}
// CD/2D51-2DCA, the per-line COLDATA ramp shared by 80.00 ($45 = 4, `STZ $CD04` first), 80.0E ($45 = 4) and 80.13
// ($45 = 14): $CD04 counts down, and sixteen records up then sixteen down get CGADSUB = $45 and the B / G / R
// intensity X - $CD04 (0 on a borrow). The records are HDMA channel 5's units, so $45 = 04 is BG3's colour math, 14
// BG3's and the sprites'. Details and a disassembly pitfall: battle_fx_program_census.md, "The per-line COLDATA ramp".
static void battleFxColRamp(uint8_t* s, int a45) {
  s[0x45] = (uint8_t)a45;                                          // the caller's `LDA #nn / STA $45`
  if (s[BR_FX_COLRAMP_COUNT]) s[BR_FX_COLRAMP_COUNT]--;                                      // CD/2D51-2D56
  int a47 = s[BR_FX_COLRAMP_COUNT], x = 0, y = 0;                               // CD/2D59-2D62
  s[0x47] = (uint8_t)a47;
  for (int half = 0; half < 2; half++) {
    for (int k = 0; k < 16; k++, y += 4) {
      s[BR_COLRAMP_REC + 1 + y] = s[BR_COLRAMP_REC + 0x81 + y] = s[BR_COLRAMP_REC + 0x101 + y] = (uint8_t)a45;                 // CD/2D63-2D6B / 2D96-2D9E
      int v = (x >= a47) ? ((x - a47) & 0xFF) : 0;                                   // CD/2D6E-2D75 / 2DA1-2DA8
      s[0x49] = (uint8_t)v;
      s[BR_COLRAMP_COLDATA + y] = (uint8_t)(v | 0x80); s[BR_COLRAMP_COLDATA + 0x80 + y] = (uint8_t)(v | 0x40); s[BR_COLRAMP_COLDATA + 0x100 + y] = (uint8_t)(v | 0x20);
      x = (x + (half ? -2 : 2)) & 0xFF;                            // CD/2D8A INX x2 / CD/2DBE DEX x2
    }
    if (!half) x = (x - 2) & 0xFF;                                 // CD/2D94 DEX / DEX
  }
}
// CD/1CD5-1D4C, the anchor wobble's body (C4 / C5): the slot's three angles step ($CA81 += 6, $CA80 += 5, $CA7F += 2),
// then battleFxTrig (CD/3BFD / CD/3C00) with the amplitudes $49-$4C gives the anchor $CA5A,X / $CA5C,X, negated -- what
// CD/06B4 scrolls BG3 by. battle_fx_program_census.md, source notes.
static void battleFxWobbleBody(uint8_t* s, const uint8_t* rom, int X, int a49, int a4A, int a4B, int a4C, int a4D, int a4E) {
  s[0xCA81 + X] = (uint8_t)(s[0xCA81 + X] + 6);                    // CD/1CD7-1CDD
  s[0xCA80 + X] = (uint8_t)(s[0xCA80 + X] + 5);                    // CD/1CE0-1CE6
  s[0xCA7F + X] = (uint8_t)(s[0xCA7F + X] + 2);                    // CD/1CE9-1CEF
  int a45 = battleFxTrig(rom, s[0xCA7F + X] + 0x40, a49);          // CD/1CF8-1D00 JSR CD/3BFD
  int a47 = battleFxTrig(rom, s[0xCA7F + X], a4A);                 // CD/1D04-1D0C JSR CD/3C00
  int a = (battleFxTrig(rom, s[0xCA81 + X] + 0x40, a4B) + a4D + a45) & 0xFF;   // CD/1D10-1D1E
  unsigned w = (0x10000u - (unsigned)a) & 0xFFFF;                  // CD/1D20-1D25
  s[BR_FX_PROG_ANCHOR_X + X] = (uint8_t)w; s[BR_FX_PROG_ANCHOR_X + 1 + X] = (uint8_t)(w >> 8);   // CD/1D26
  a = (battleFxTrig(rom, s[0xCA80 + X], a4C) + a4E + a47) & 0xFF;  // CD/1D2C-1D3C
  w = (0x10000u - (unsigned)a) & 0xFFFF;                           // CD/1D3E-1D43
  s[BR_FX_PROG_ANCHOR_Y + X] = (uint8_t)w; s[BR_FX_PROG_ANCHOR_Y + 1 + X] = (uint8_t)(w >> 8);   // CD/1D44
  s[0x45] = (uint8_t)a45; s[0x47] = (uint8_t)a47;                  // the DP locals the ROM leaves (CD/1D00, CD/1D0C)
}
// Program op C4 b (CD/1C7B): the anchor wobble around (80, 87). Every fourth frame `INC $CD28`; `$49 = $4A = $4C :=
// $CD28`, `$4B := $CD28 << 1`; b = 0 -> CD/1CBF (row 0 overrides all four), else CD/1CD5 with them. Then on an odd
// frame the low bytes of $CA5C,X and $CA5A,X are negated (M 8-bit: the high bytes stay). Two bytes long.
static void battleFxOpC4(CtBattleHost* h, int X, int b) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  s[0x4D] = 0x80; s[0x4E] = 0x87;                                  // CD/1C7B-1C81
  if (!(s[0x7C] & 3)) s[BR_FX_WOBBLE_STEP]++;                                 // CD/1C83-1C89
  int c = s[BR_FX_WOBBLE_STEP];                                               // CD/1C8C-1C96
  s[0x49] = s[0x4A] = s[0x4C] = (uint8_t)c; s[0x4B] = (uint8_t)(c << 1);
  if (b == 0) {                                                    // CD/1C98 LDA [$40] / BNE
    int t = ROM_FX_WOBBLE_ROWS;                                              // CD/1C9C JSR CD/1CBF (row 0)
    s[0x49] = CtRomByte(rom, 0x400000L, (long)(t)); s[0x4A] = CtRomByte(rom, 0x400000L, (long)(t + 1)); s[0x4B] = CtRomByte(rom, 0x400000L, (long)(t + 2)); s[0x4C] = CtRomByte(rom, 0x400000L, (long)(t + 3));
  }
  battleFxWobbleBody(s, rom, X, s[0x49], s[0x4A], s[0x4B], s[0x4C], 0x80, 0x87);   // CD/1CA1 JSR CD/1CD5
  if (s[0x7C] & 1) {                                               // CD/1CA4-1CBB
    s[BR_FX_PROG_ANCHOR_Y + X] = (uint8_t)(0 - s[BR_FX_PROG_ANCHOR_Y + X]);
    s[BR_FX_PROG_ANCHOR_X + X] = (uint8_t)(0 - s[BR_FX_PROG_ANCHOR_X + X]);
  }
}
// Program op C5 b (CD/1C63): `TDC / JSR CD/1C34` = op AA's body on point 0 (CD/2436 clamps points 0-1 in place, and
// $CA5A,X / $CA5C,X := -$5DA0 / -$5DA1, 16-bit), `$4D := -$CA5A,X` and `$4E := -$CA5C,X` (8-bit: the clamped point
// back), then `BRA CD/1CBF`: row b of CD:1C5B and the wobble body, no odd-frame negation. Two bytes.
static void battleFxOpC5(CtBattleHost* h, int X, int b) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  for (int j = 0; j < 4; j++) {                                    // CD/2436 (CD/1B42 x, CD/1B50 y)
    int v = s[BR_ASC_BOUND_POINT + j], hi = (j & 1) ? 0xD4 : 0xF8;
    if (v < 0x08) v = 0x08; else if (v >= hi) v = hi;
    s[BR_ASC_BOUND_POINT + j] = (uint8_t)v;
  }
  unsigned ax = (0u - s[BR_ASC_BOUND_POINT]) & 0xFFFF, ay = (0u - s[BR_ASC_BOUND_POINT + 1]) & 0xFFFF;   // CD/1C3B-1C54
  s[BR_FX_PROG_ANCHOR_X + X] = (uint8_t)ax; s[BR_FX_PROG_ANCHOR_X + 1 + X] = (uint8_t)(ax >> 8);
  s[BR_FX_PROG_ANCHOR_Y + X] = (uint8_t)ay; s[BR_FX_PROG_ANCHOR_Y + 1 + X] = (uint8_t)(ay >> 8);
  s[0x4D] = (uint8_t)(0 - s[BR_FX_PROG_ANCHOR_X + X]);                          // CD/1C69-1C6F
  s[0x4E] = (uint8_t)(0 - s[BR_FX_PROG_ANCHOR_Y + X]);                          // CD/1C71-1C77
  int t = ROM_FX_WOBBLE_ROWS + ((b << 2) & 0xFF);                            // CD/1C79 BRA CD/1CBF
  s[0x49] = CtRomByte(rom, 0x400000L, (long)(t)); s[0x4A] = CtRomByte(rom, 0x400000L, (long)(t + 1)); s[0x4B] = CtRomByte(rom, 0x400000L, (long)(t + 2)); s[0x4C] = CtRomByte(rom, 0x400000L, (long)(t + 3));
  battleFxWobbleBody(s, rom, X, s[0x49], s[0x4A], s[0x4B], s[0x4C], s[0x4D], s[0x4E]);
}
// Program op A2 o x y z (CD/278E): 3-D object o's init: $CAD4,X := x, $CAD6,X := y, the three radii := z, and the
// constants $CAE4/$CAE6/$CAE8,X := C0/15/6A, $CAE0,X = $CAE2,X := 40. Five bytes.
static void battleFxOpA2(uint8_t* s, int o, int x, int y, int z) {
  s[BR_FX3D_X + o] = (uint8_t)x; s[BR_FX3D_Y + o] = (uint8_t)y;         // CD/2794-279C
  s[BR_FX3D_RADIUS + o] = s[BR_FX3D_RADIUS + 2 + o] = s[BR_FX3D_RADIUS + 4 + o] = (uint8_t)z;      // CD/27A0-27A8
  s[BR_FX3D_VERTEX_ANGLE + o] = 0xC0; s[BR_FX3D_VERTEX_ANGLE + 2 + o] = 0x15; s[BR_FX3D_VERTEX_ANGLE + 4 + o] = 0x6A;   // CD/27AB-27B7
  s[BR_FX3D_SCALE_ANGLE_X + o] = s[BR_FX3D_SCALE_ANGLE_Y + o] = 0x40;                            // CD/27BA-27BF
}
// Program ops A5 k / A6 k (CD/2690 / CD/26C0): the 3-D object block $CAD4..$CAFD (42 bytes) saved to / restored from
// $CB0E + CD:26B0[k] (0000 002A 0054 007E 00A8 00D2 00FC 0126). Two bytes each.
static void battleFxObjBlock(uint8_t* s, const uint8_t* rom, int k, int restore) {
  int ix = (k << 1) & 0xFF;
  int off = CtRomByte(rom, 0x400000L, (long)(ROM_FX_OBJ_BLOCK_OFS + ix)) | (CtRomByte(rom, 0x400000L, (long)(ROM_FX_OBJ_BLOCK_OFS + ix + 1)) << 8);
  for (int y = 0; y < 0x2A; y++) {
    long a = 0xCAD4 + y, b = (0xCB0E + off + y) & 0xFFFF;
    if (restore) s[a] = s[b]; else s[b] = s[a];
  }
}
// Program op A7 o a b c (CD/2660): object o's rotation $CAF6/$CAF8/$CAFA,X := a/b/c, `STZ $CAD8,X`, $CAFC,X := FF.
// Five bytes.
static void battleFxOpA7(uint8_t* s, int o, int a, int b, int c) {
  s[BR_FX3D_ROTATION + o] = (uint8_t)a; s[BR_FX3D_ROTATION + 2 + o] = (uint8_t)b; s[BR_FX3D_ROTATION + 4 + o] = (uint8_t)c;   // CD/2666-2674
  s[BR_FX3D_Z + o] = 0;                                               // CD/2677
  s[BR_FX3D_SCALE + o] = 0xFF;                                            // CD/267A-267C
}
// Program op D7 b (CD/19E5): the slot's point stepped by its own random steps. b bit 7: six random bytes (CD/0B16)
// into $CA7A..$CA7F,X; else $CA60,X / $CA5E,X stepped by $CA7A,i / $CA7D,i (bit 6: add). The 16-bit reads of $45 take
// $46 from the WRAM image (D7 stores only $45). Two bytes. battle_fx_program_census.md, source notes.
static void battleFxOpD7(CtBattleHost* h, int X, int b) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  if (b & 0x80) {                                                  // CD/19E7 BMI -> CD/1A14
    int a = b, c = 1;
    for (int i = 0; i < 6; i++) {                                  // CD/1A14-1A4F
      int t = a + s[0x7C] + c; c = t >> 8;                         // CD/0B16 ADC $7C
      a = CtRomByte(rom, 0x400000L, (long)((uint32_t)ROM_FIELD_RNG_TBL + (t & 0xFF))) & 0x1F;                 // CD/0B19 LDA $C0FE00,X / AND #1F
      s[0xCA7A + X + i] = (uint8_t)a;
    }
    return;
  }
  int i = ((b & 0x0B) + X) & 0xFF;                                 // CD/19E9-19EE
  int y = s[BR_FX_PROG_OFFSET_Y + X] | (s[BR_FX_PROG_OFFSET_Y + 1 + X] << 8), x = s[BR_FX_PROG_OFFSET_X + X] | (s[BR_FX_PROG_OFFSET_X + 1 + X] << 8);
  s[0x45] = s[0xCA7A + i];                                         // CD/19EF-19F2
  int d = s[0x45] | (s[0x46] << 8);
  y = (b & 0x40) ? y + d : y - d;                                  // CD/2E13 ADC / CD/2E78 SBC
  s[0x45] = s[0xCA7D + i];                                         // CD/19FF-1A02 / CD/1A0C-1A0F
  d = s[0x45] | (s[0x46] << 8);
  x = (b & 0x40) ? x + d : x - d;                                  // CD/2E4D ADC / CD/2E3C SBC
  s[BR_FX_PROG_OFFSET_Y + X] = (uint8_t)y; s[BR_FX_PROG_OFFSET_Y + 1 + X] = (uint8_t)(y >> 8);
  s[BR_FX_PROG_OFFSET_X + X] = (uint8_t)x; s[BR_FX_PROG_OFFSET_X + 1 + X] = (uint8_t)(x >> 8);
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
  int a = s[0x49], b = s[0x4B], c = s[0x4D], x = s[BR_FX3D_ROTATE_IN_X], y = s[BR_FX3D_ROTATE_IN_Y], z = s[BR_FX3D_ROTATE_IN_Z], t;
  t = battleFxRotMul(rom, b + 0x40, x);                            // CD/3C8F-3CA0
  s[BR_FX3D_ROTATED_X] = (uint8_t)(battleFxRotMul(rom, b, z) + t);            // CD/3CA2-3CB6
  s[BR_FX3D_ROTATED_Y] = (uint8_t)y;                                          // CD/3CB9-3CBC
  t = battleFxRotMul(rom, b, (-x) & 0xFF);                         // CD/3CBF-3CD4
  s[BR_FX3D_ROTATED_Z] = (uint8_t)(battleFxRotMul(rom, b + 0x40, z) + t);     // CD/3CD6-3CEA
  t = battleFxRotMul(rom, a, s[BR_FX3D_ROTATED_Z]);                           // CD/3CED-3CFE
  s[BR_FX3D_ROTATED_Y] = (uint8_t)(battleFxRotMul(rom, a + 0x40, y) - t);     // CD/3D00-3D14 (Y = the old $CB00 = y)
  t = battleFxRotMul(rom, a, y);                                   // CD/3D17-3D25
  s[BR_FX3D_ROTATED_Z] = (uint8_t)(battleFxRotMul(rom, a + 0x40, s[BR_FX3D_ROTATED_Z]) + t);   // CD/3D27-3D3B
  int y1 = s[BR_FX3D_ROTATED_Y];
  t = battleFxRotMul(rom, c, s[BR_FX3D_ROTATED_X]);                           // CD/3D3E-3D4F
  s[BR_FX3D_ROTATED_Y] = (uint8_t)(battleFxRotMul(rom, c + 0x40, y1) + t);    // CD/3D51-3D65 (Y = y1)
  t = battleFxRotMul(rom, c, y1);                                  // CD/3D68-3D76
  s[0x47] = (uint8_t)t;
  s[BR_FX3D_ROTATED_X] = (uint8_t)(battleFxRotMul(rom, c + 0x40, s[BR_FX3D_ROTATED_X]) - t);   // CD/3D78-3D8C
}
// Program op A8 o dx dy dz dr da db dc ds (CD/27CA, X = o, 8-bit): object o stepped (position, the three radii, the
// rotation, the scale; `CLC / ADC [$40],Y` each), then CD/2843 and `$40 += 8`: ten bytes. CD/2843 projects each
// vertex i (radius $CADA+2i, angle $CAE4+2i) through CD/28A1 and CD/3C8F into $CAEA+4i / $CAEC+4i (8-bit stores:
// $CB07/$CB09/$CB0B keep their high bytes). Op A1 draws what this leaves.
static void battleFxOpA8(CtBattleHost* h, const uint8_t* b) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  int o = b[0];
  s[BR_FX3D_X + o] += b[1]; s[BR_FX3D_Y + o] += b[2]; s[BR_FX3D_Z + o] += b[3];   // CD/27D1-27ED (Y = 1, 2, 3)
  s[BR_FX3D_RADIUS + o] += b[4]; s[BR_FX3D_RADIUS + 2 + o] += b[4]; s[BR_FX3D_RADIUS + 4 + o] += b[4];   // CD/27EF-2807 (Y = 4)
  s[BR_FX3D_ROTATION + o] += b[5]; s[BR_FX3D_ROTATION + 2 + o] += b[6]; s[BR_FX3D_ROTATION + 4 + o] += b[7];   // CD/280B-2825 (Y = 5, 6, 7)
  s[BR_FX3D_SCALE + o] += b[8];                                                  // CD/2829-282F (Y = 8)
  for (int i = 0; i < 3; i++) {                                    // CD/2843-28A0
    s[0x47] = s[BR_FX3D_RADIUS + 2 * i + o];
    int ang = s[BR_FX3D_VERTEX_ANGLE + 2 * i + o];
    s[BR_FX3D_ROTATE_IN_Y] = (uint8_t)battleFxRadial(rom, ang + 0x40, s[0x47]); // CD/28A3-28A9
    s[BR_FX3D_ROTATE_IN_X] = (uint8_t)battleFxRadial(rom, ang, s[0x47]);        // CD/28AC-28B0
    s[BR_FX3D_ROTATE_IN_Z] = s[BR_FX3D_Z + o];                                     // CD/28B3-28B6
    s[0x49] = s[BR_FX3D_ROTATION + o]; s[0x4B] = s[BR_FX3D_ROTATION + 2 + o]; s[0x4D] = s[BR_FX3D_ROTATION + 4 + o];   // CD/28B9-28C6
    battleFxRotate(rom, s);                                        // CD/28CD JSR CD/3C8F
    s[BR_FX3D_TRI_X + 4 * i + o] = (uint8_t)(s[BR_FX3D_ROTATED_X] + s[BR_FX3D_X + o]);  // CD/284E-2855 / 286D-2874 / 288C-2893
    s[BR_FX3D_TRI_Y + 4 * i + o] = (uint8_t)(s[BR_FX3D_ROTATED_Y] + s[BR_FX3D_Y + o]);  // CD/2858-285F / 2877-287E / 2896-289D
  }
}
// Program op BC o da db dc dz (CD/1E45, X = o): the rotation and $CAD8 stepped (8-bit adds). Six bytes. No projection:
// BE/BA draw with them.
static void battleFxOpBC(uint8_t* s, const uint8_t* b) {
  int o = b[0];
  s[BR_FX3D_ROTATION + o] += b[1]; s[BR_FX3D_ROTATION + 2 + o] += b[2]; s[BR_FX3D_ROTATION + 4 + o] += b[3]; s[BR_FX3D_Z + o] += b[4];   // CD/1E4B-1E6F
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
// Program op AE o (CD/2173), the tail of BA / BB / BE too: the triangle of object o & 1 ($CAEA..$CAF4) pulled toward its
// centre ($CAD4 / $CAD6) by the scale $CAFC (CD/211B) and filled into window o & 1 of the buffer being drawn (CD/367C).
static void battleFxTriScaled(CtBattleHost* h, int b) {
  uint8_t* s = h->mem;
  int w = b & 1, sc = s[BR_FX3D_SCALE + w];                               // CD/2173-217E
  s[BR_FX_WINDOW_PAIR] = (uint8_t)w;
  uint8_t v[6];
  s[0x47] = s[BR_FX3D_X + w];                                         // CD/2180-2183
  v[0] = (uint8_t)battleFxScale(s, s[BR_FX3D_TRI_X + w], sc);             // CD/2185-218B
  v[2] = (uint8_t)battleFxScale(s, s[BR_FX3D_TRI_X + 4 + w], sc);             // CD/218D-2193
  v[4] = (uint8_t)battleFxScale(s, s[BR_FX3D_TRI_X + 8 + w], sc);             // CD/2195-219B
  s[0x47] = s[BR_FX3D_Y + w];                                         // CD/219D-21A0
  v[1] = (uint8_t)battleFxScale(s, s[BR_FX3D_TRI_Y + w], sc);             // CD/21A2-21A8
  v[3] = (uint8_t)battleFxScale(s, s[BR_FX3D_TRI_Y + 4 + w], sc);             // CD/21AA-21B0
  v[5] = (uint8_t)battleFxScale(s, s[BR_FX3D_TRI_Y + 8 + w], sc);             // CD/21B2-21B8
  battleFxTriRaster(h, v);                                         // CD/21BD JMP CD/367C
}
// Program op DD o (CD/191E `JSL D1/F5CD`): object o's triangle := the three points the script stored at $5DA0-$5DA5.
static void battleFxOpDD(uint8_t* s, int o) {
  for (int i = 0; i < 3; i++) {
    s[BR_FX3D_TRI_X + o + 4 * i] = s[BR_ASC_STORE + 0x20 + 2 * i];      // D1/F5D0-F5DF
    s[BR_FX3D_TRI_Y + o + 4 * i] = s[BR_ASC_STORE + 0x21 + 2 * i];      // D1/F5E2-F5F1
  }
}
// CD/21C8-21DF: the middle of a and b, from b, the half of the distance cut toward b.
static uint8_t battleFxMiddle(int a, int b) { return (uint8_t)(a >= b ? b + ((a - b) >> 1) : b - ((b - a) >> 1)); }
// CD/3BD4 with the sign its callers put back (CD/22B6-22DA): x * the 8.8 slope m, the whole part (16-bit).
static int battleFxSlopeTimes(int x, int m) {
  return (m & 0x8000) ? -((x * (-m & 0xFFFF)) >> 8) : (x * m) >> 8;
}
// CD/23BB, then CD/3BAB: n / d as an 8.8 fraction. n goes up by as many bits as it has free, eight at the most, and d down by
// the rest of the eight; the divide is by subtraction in 16 bits, and gives 0 for a 0 on either side.
static int battleFxFraction(int n, int d) {
  int up = 0;
  while (up < 8 && !((n << up) & 0x8000)) up++;                    // CD/23BB-23D3: the first ASL that carries
  n = (n << up) & 0xFFFF; d = (d & 0xFFFF) >> (8 - up);            // CD/23B2 / 23A1 / 2390 / 2422 .. 23D5
  int q = 0, rem = 0;
  if (!n || !d) return 0;                                          // CD/3BAF-3BB5
  for (int k = 0; k < 16; k++) {                                   // CD/3BB7-3BD1
    rem = ((rem << 1) | ((n >> 15) & 1)) & 0xFFFF; n = (n << 1) & 0xFFFF;
    q <<= 1;
    if (rem >= d) { rem -= d; q |= 1; }
  }
  return q & 0xFFFF;
}
// Program op AD o (CD/21C0): object o's scale := FF and its centre := where two medians of its triangle meet -- the line from
// the middle of 0-1 to vertex 2, and the one from the middle of 0-2 to vertex 1. No fill.
static void battleFxOpAD(uint8_t* s, int o) {
  s[BR_FX3D_SCALE + o] = 0xFF;                                     // CD/21C3-21C5
  int x0 = s[BR_FX3D_TRI_X + o], x1 = s[BR_FX3D_TRI_X + 4 + o], x2 = s[BR_FX3D_TRI_X + 8 + o];
  int y0 = s[BR_FX3D_TRI_Y + o], y1 = s[BR_FX3D_TRI_Y + 4 + o], y2 = s[BR_FX3D_TRI_Y + 8 + o];
  int ax = battleFxMiddle(x0, x1), ay = battleFxMiddle(y0, y1);    // CD/21C8-21F8 ($12 / $13)
  int cx = battleFxMiddle(x0, x2), cy = battleFxMiddle(y0, y2);    // CD/2204-2234 ($16 / $17)
  int bx = x2, by = y2, dx = x1, dy = y1, t;                       // CD/21FA-2202 ($14 / $15), CD/2236-223E ($18 / $19)
  t = (ax - cx) & 0xFF; if (t >= 0xFC || t < 4) ax = (ax + 4) & 0xFF;   // CD/2244-2256: the two middles kept apart
  t = (ay - cy) & 0xFF; if (t >= 0xFC || t < 4) ay = (ay + 4) & 0xFF;   // CD/2258-226A
  if (ax >= bx) { t = ax; ax = bx; bx = t; t = ay; ay = by; by = t; }   // CD/226C-2278 (each line left to right)
  if (cx >= dx) { t = cx; cx = dx; dx = t; t = cy; cy = dy; dy = t; }   // CD/227A-2286
  int m0 = battleFxSlope(by, ay, bx - ax), m1 = battleFxSlope(dy, cy, dx - cx);   // CD/2288-22AE JSR CD/38E5 ($45 / $47)
  int k0 = (ay - battleFxSlopeTimes(ax, m0)) & 0xFFFF;             // CD/22B0-22E4: each line's height at x = 0 ($49)
  int k1 = (cy - battleFxSlopeTimes(cx, m1)) & 0xFFFF;             // CD/22E9-231D ($4B)
  int n = (k1 - k0) & 0xFFFF, d = (m0 - m1) & 0xFFFF;              // CD/231F-2346
  int neg = ((n ^ d) & 0x8000) != 0;
  if (n & 0x8000) n = -n & 0xFFFF;
  if (d & 0x8000) d = -d & 0xFFFF;
  int x = battleFxFraction(n, d);                                  // CD/234C-2361
  if (neg) x = -x;                                                 // CD/2352-2358
  x = x & 0xFF;                                                    // CD/236B `LDA $27`, 8-bit
  s[BR_FX3D_X + o] = (uint8_t)x;                                   // CD/236D
  s[BR_FX3D_Y + o] = (uint8_t)(((x * m0) >> 8) + k0);              // CD/2371-2389
  s[0x45] = (uint8_t)m0; s[0x46] = (uint8_t)(m0 >> 8); s[0x47] = (uint8_t)m1; s[0x48] = (uint8_t)(m1 >> 8);   // (the scratch
  s[0x49] = (uint8_t)k0; s[0x4A] = (uint8_t)(k0 >> 8); s[0x4B] = (uint8_t)k1; s[0x4C] = (uint8_t)(k1 >> 8);   //   it leaves)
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
    s[BR_FX3D_ROTATE_IN_X] = CtRomByte(rom, 0x400000L, (long)(t)); s[BR_FX3D_ROTATE_IN_X + 1] = 0;                             // CD/1EFE-1F03
    s[BR_FX3D_ROTATE_IN_Y] = CtRomByte(rom, 0x400000L, (long)(t + 1)); s[BR_FX3D_ROTATE_IN_Y + 1] = 0;                         // CD/1F06-1F0B
    s[BR_FX3D_ROTATE_IN_Z] = (uint8_t)(CtRomByte(rom, 0x400000L, (long)(t + 2)) + s[0x51]); s[BR_FX3D_ROTATE_IN_Z + 1] = 0;    // CD/1F0E-1F16
    s[0x49] = s[BR_FX3D_ROTATION + o]; s[0x4A] = 0;                          // CD/1F1B-1F1F
    s[0x4B] = s[BR_FX3D_ROTATION + 2 + o]; s[0x4C] = 0;                          // CD/1F21-1F25
    s[0x4D] = s[BR_FX3D_ROTATION + 4 + o]; s[0x4E] = 0;                          // CD/1F27-1F2B
    battleFxRotate(rom, s);                                        // CD/1F35 JSR CD/3C8F
    s[BR_FX3D_TRI_X + 4 * i + o] = (uint8_t)(s[BR_FX3D_ROTATED_X] + s[BR_FX3D_X + o]);  // CD/1EAE-1EB5 / 1EC7-1ECE / 1EE0-1EE7
    s[BR_FX3D_TRI_Y + 4 * i + o] = (uint8_t)(s[BR_FX3D_ROTATED_Y] + s[BR_FX3D_Y + o]);  // CD/1EB8-1EBF / 1ED1-1ED8 / 1EEA-1EF1
  }
  battleFxTriScaled(h, b);                                         // CD/1EF4 JMP CD/2173
}
static void battleFxOpBA(CtBattleHost* h, int b) {
  uint8_t* s = h->mem;
  s[0x4F] = (uint8_t)(b << 4); s[0x51] = 0;                        // CD/1E94-1E9C
  s[BR_FX3D_ROTATION + 2 + b]++; s[BR_FX3D_ROTATION + b] += 2; s[BR_FX3D_ROTATION + 4 + b]++;            // CD/1E9E-1EA7
  battleFxSpin(h, b, b);
}
static void battleFxOpBE(CtBattleHost* h, int b) {
  uint8_t* s = h->mem;
  s[0x4F] = 0x20; s[0x51] = s[BR_FX3D_Z + b];                         // CD/1E2A-1E31
  battleFxSpin(h, b, b);
}
// ---- Program ops D0 D1 D3 D4 D5 D6 DF E7 E8 E9 EE F0 F4 ----
// Entered as CD/16A6 leaves them; `p` = $40 = the first operand. ct --sweepfxmisc grades them. The direct-page locals
// $45-$4A they leave are written too (the NMI restores only $00-$2A; op D7 reads $46).
// CD/1A51, the branch back of D5 / D6 (op A9's CD/2520 is the same code): `$45 := d`, `$46 := 0`, `$40 -= $45`.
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
    case FXOP_JUMP_TABLE_LOW: case FXOP_JUMP_TABLE_HIGH: {
      // Computed jump. D0 (CD/1ACB): the flag $5D80,b's low nibble times 2; D1 (CD/1ABE): its high nibble times 2.
      // CD/1AD4: entry k of the word table right after the index byte, minus 1 (the post-INY lands on it). Nothing
      // bounds the nibble: the table is whatever follows (the anim script writes the flags, e.g. program 4E's $5D8B / $5D8D).
      int v = s[BR_ASC_STORE + MB(0)];
      int y = ((op == FXOP_JUMP_TABLE_LOW) ? ((v & 0x0F) << 1) : ((v & 0xF0) >> 3)) + 1;
      *pp = (int)(((MB(y) | (MB(y + 1) << 8)) - 1) & 0xFFFF);
      return 0; }
    case FXOP_RADIUS_GROW: {                                       // CD/1A9C: X = b; `$CAA4,X + $5D8C` (8-bit, the carry
      int o = MB(0);                                               //   dropped), `CMP $5D8E / BCC` keeps it, else := $5D8E
      int a = (s[BR_FX_SHAPE_RADIUS + o] + s[BR_ASC_STORE + 0xC]) & 0xFF;
      if (a >= s[BR_ASC_STORE + 0xE]) a = s[BR_ASC_STORE + 0xE];
      s[BR_FX_SHAPE_RADIUS + o] = (uint8_t)a;
      return 0; }
    case FXOP_RADIUS_SHRINK: {                                     // CD/1A8B: X = b; `$CAA4,X - $5D89`, a borrow -> TDC (0)
      int o = MB(0), a = s[BR_FX_SHAPE_RADIUS + o] - s[BR_ASC_STORE + 9];
      s[BR_FX_SHAPE_RADIUS + o] = (uint8_t)(a < 0 ? 0 : a);
      return 0; }
    case FXOP_LOOP_UNTIL_RADIUS_ZERO:                              // CD/1A7A: X = b0; $CAA4,X == 0 -> `LDY $40 / INY / STY
      if (s[BR_FX_SHAPE_RADIUS + MB(0)] == 0) *pp = (int)p + 1;                //   $40` (three bytes), else JMP CD/1A51 by b1
      else *pp = (int)battleFxBranchBack(s, MB(1), p);
      return 0;
    case FXOP_LOOP_UNTIL_RADIUS_FULL:                              // CD/1A66: the same while $CAA4,X != $5D8E
      if (s[BR_FX_SHAPE_RADIUS + MB(0)] == s[BR_ASC_STORE + 0xE]) *pp = (int)p + 1;
      else *pp = (int)battleFxBranchBack(s, MB(1), p);
      return 0;
    case FXOP_RADIUS_FROM_STORE: s[BR_FX_SHAPE_RADIUS + MB(0)] = s[BR_ASC_STORE + 0xF]; return 0;  // CD/182A: X = b; `LDA $5D8F / STA $CAA4,X`
    case FXOP_BAND_INSET: s[BR_FX_BAND_LEFT] = (uint8_t)(s[BR_FX_BAND_LEFT] + MB(0)); return 0; // CD/1879 -> D1/FB68: `$CD39 += [$40]`
    case FXOP_SCROLL_SINES_BY_FRAME: {
      // CD/185F -> D1/EFE3: a ring of 106 point pairs around point 0 + its offset, into the line records $C15D.. (8 bytes
      // a step). `$CD3A += [$40]`, the radius 60 - $CD3A; angles from $7C * 2 (x) and $7C * 4 (y), CE:F48E[angle] *
      // radius >> 8. battle_fx_program_census.md, source notes.
      int r = 0;
      s[0x47] = (uint8_t)(s[0x7C] << 1); s[0x48] = 0;              // D1/EFE3-EFE7 LDA $7C / ASL A / TAX / STX $47
      s[0x45] = (uint8_t)(s[0x7C] << 2); s[0x46] = 0;              // D1/EFE9-EFEB ASL A / TAX / STX $45
      s[0xCD3A] = (uint8_t)(s[0xCD3A] + MB(0));                    // D1/EFED-EFF3 CLC / ADC [$40]
      r = (0x60 - s[0xCD3A]) & 0xFF; s[0x4B] = s[0x4D] = (uint8_t)r;   // D1/EFF6-EFFE
      unsigned cx = (unsigned)(s[BR_FX_PROG_ANCHOR_X] | (s[BR_FX_PROG_ANCHOR_X + 1] << 8)) + (unsigned)(s[BR_FX_PROG_OFFSET_X] | (s[BR_FX_PROG_OFFSET_X + 1] << 8));   // D1/F002-F009
      unsigned cy = (unsigned)(s[BR_FX_PROG_ANCHOR_Y] | (s[BR_FX_PROG_ANCHOR_Y + 1] << 8)) + (unsigned)(s[BR_FX_PROG_OFFSET_Y] | (s[BR_FX_PROG_OFFSET_Y + 1] << 8));   // D1/F00B-F012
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
    case FXOP_BAND_GROW: {
      // CD/1874 -> D1/FB72: the horizontal band. `$CD38 += b`; $49 := $CD39, $4A := $CD39 ^ FF; lines 6A - $CD38 ..
      // 6A + $CD38 - 1 of the buffer being drawn get W1 = [$CD39, ~$CD39]. Note: the index is 16-bit and the store is
      // `STA abs,X` with DB = $7E, so a band whose start lies past its end ($CD38 > 6A) runs X round through $7F, as here.
      s[BR_FX_BAND_HALF_HEIGHT] = (uint8_t)(s[BR_FX_BAND_HALF_HEIGHT] + MB(0));                    // D1/FB72-FB78
      s[0x49] = s[BR_FX_BAND_LEFT]; s[0x4A] = (uint8_t)(s[BR_FX_BAND_LEFT] ^ 0xFF);  // D1/FB7B-FB82
      int c = s[BR_FX_BAND_HALF_HEIGHT];
      unsigned x = (unsigned)((0x6A - c) & 0xFF) << 2, end = (unsigned)((c + 0x6A) & 0xFF) << 2;   // D1/FB84-FB9E
      s[0x45] = (uint8_t)end; s[0x46] = (uint8_t)(end >> 8);
      btFxSidesForget(s, 0);
      long base = (s[0x7C] & 1) ? 0xC4E1 : 0xC161;                 // D1/FBA4-FBA9
      while (x != end) {                                           // D1/FBA0 CPX $45 / BEQ, D1/FBB4 / FBC6 CPX $45 / BNE
        s[(base + (long)x) & 0x1FFFF] = s[0x49]; s[(base + (long)x + 1) & 0x1FFFF] = s[0x4A];
        x = (x + 4) & 0xFFFF;
      }
      return 0; }
    case FXOP_BG3_SPLIT_SHIFT: {
      // CD/187E: the split. `$CA92 := 3` (CD/06B4's variant 3 this frame), $CC95 := b (BG3 takes the records when it is
      // nonzero). b >= 0: $CD37 += b; b = FF: $CD37 kept; any other negative b: `STZ $CD37` first. Then $45 := $CD37 and
      // $47 := -$CD37 (16-bit) into 32 records of each half ($0A00,X / $0A80,X): the upper half of the screen shifts one
      // way, the lower half the other.
      int b = MB(0);
      s[BR_SCROLL_REFILL_MODE] = 3; s[BR_FX_LINE_WAVE_LAYER + 4] = (uint8_t)b;                       // CD/187E-1885
      int a = b;
      if (b & 0x80) { if (b != 0xFF) s[BR_FX_SPLIT_SHIFT] = 0; a = 0; }       // CD/1888-1891
      int v = (a + s[BR_FX_SPLIT_SHIFT]) & 0xFF;                              // CD/1892-1896
      s[BR_FX_SPLIT_SHIFT] = (uint8_t)v;
      unsigned n = (0x10000u - (unsigned)v) & 0xFFFF;              // CD/189D-18A0 `EOR #FFFF / INC A`
      s[0x45] = (uint8_t)v; s[0x46] = 0; s[0x47] = (uint8_t)n; s[0x48] = (uint8_t)(n >> 8);
      for (int x = 0; x < 0x80; x += 4) {                          // CD/18A5-18BC
        s[BR_FX_LINE_WAVE + x] = (uint8_t)v; s[BR_FX_LINE_WAVE + 1 + x] = 0; s[BR_FX_LINE_WAVE + 2 + x] = 0; s[BR_FX_LINE_WAVE + 3 + x] = 0;
        s[BR_FX_LINE_WAVE + 0x80 + x] = (uint8_t)n; s[BR_FX_LINE_WAVE + 0x81 + x] = (uint8_t)(n >> 8); s[BR_FX_LINE_WAVE + 0x82 + x] = 0; s[BR_FX_LINE_WAVE + 0x83 + x] = 0;
      }
      return 0; }
    case FXOP_ANCHOR_JITTER: {
      // CD/1913 -> D1/F47C: the anchor jitter. Two random bytes (D1/F474 `ADC $7C / TAX / LDA $C0FE00,X`; the first call
      // meets CD/16A8's C = 1, the second the carry of the ADC before it), masked by b2, plus b0 / b1 into $45 / $47; then
      // the slot's anchor $CA5A,X := -$45, $CA5C,X := -$47 (16-bit): BG3 around (b0, b1) shaken by up to b2. `$40 += 2`.
      int b0 = MB(0), b1 = MB(1), b2 = MB(2);
      s[0x49] = (uint8_t)b2;                                       // D1/F47C-F481
      int t = b2 + s[0x7C] + 1;                                    // D1/F483 -> F474
      int a = (CtRomByte(rom, 0x400000L, (long)(ROM_FIELD_RNG_TBL + (t & 0xFF))) & b2) + b0;        // D1/F486-F489
      s[0x45] = (uint8_t)a;
      t = (a & 0xFF) + s[0x7C] + (a >> 8);                         // D1/F490 -> F474, the carry of F489
      int a2 = ((CtRomByte(rom, 0x400000L, (long)(ROM_FIELD_RNG_TBL + (t & 0xFF))) & b2) + b1) & 0xFF;   // D1/F493-F496
      s[0x47] = (uint8_t)a2;
      unsigned ax = (0x10000u - s[0x45]) & 0xFFFF, ay = (0x10000u - (unsigned)a2) & 0xFFFF;   // D1/F49C-F4B3
      s[BR_FX_PROG_ANCHOR_X + X] = (uint8_t)ax; s[BR_FX_PROG_ANCHOR_X + 1 + X] = (uint8_t)(ax >> 8);
      s[BR_FX_PROG_ANCHOR_Y + X] = (uint8_t)ay; s[BR_FX_PROG_ANCHOR_Y + 1 + X] = (uint8_t)(ay >> 8);
      *pp = (int)p + 2;                                            // D1/F4B9-F4BD
      return 0; }
    case FXOP_POINT_BAND_GROW: {
      // CD/1850 -> D1/EDCD: the window around point 0, growing a pixel a call. b == 0: W1 = $5DA0 -+ $CD3A on lines
      // 0..211 (`INC $CD3A` while < 8); b != 0: lines $5DA1 -+ $CD3B get W2 = full width (`INC $CD3B` while < 9).
      // battle_fx_program_census.md, source notes.
      long odd = s[0x7C] & 1;
      btFxSidesForget(s, MB(0) != 0);
      if (MB(0) == 0) {
        int l = s[BR_ASC_BOUND_POINT] - s[0xCD3A], r = s[BR_ASC_BOUND_POINT] + s[0xCD3A];  // D1/EDD1-EDE8
        if (l < 0) l = 0;
        if (r > 0xFF) r = 0xFF;
        s[0x45] = (uint8_t)l; s[0x46] = (uint8_t)r;
        if (s[0xCD3A] < 8) s[0xCD3A]++;                            // D1/EDEA-EDF1
        long base = odd ? 0xC4E1 : 0xC161;                         // D1/EDFF-EE2D
        for (int k = 0; k < 4; k++)
          for (int x = 0; x < 0xD4; x += 4) { s[base + k * 0xD4 + x] = (uint8_t)l; s[base + k * 0xD4 + x + 1] = (uint8_t)r; }
      } else {
        int l = s[BR_ASC_BOUND_POINT + 1] - s[0xCD3B], r = s[BR_ASC_BOUND_POINT + 1] + s[0xCD3B];  // D1/EE33-EE4E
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
    case FXOP_SWAYING_BEAM: {
      // CD/1805 -> D1/EBFF: the swaying beam. The sway is CE:F48E[$7C] * 28 >> 8, negated when $7C >= 80; quad n = b's
      // corners: top (sway + B0, 0) and (sway + D0, 0), bottom ($5DA0 - 10, $5DA1) and ($5DA0 + 10, $5DA1), then
      // `JSL D1/F9AF` with X = n: rasterized as window n.
      int n = MB(0), c = s[0x7C];
      int v = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + c)) * 0x28) >> 8;              // D1/EBFF-EC16 / EC1C-EC29 ($4202 = 28, $4203 = sine)
      if (c & 0x80) v = (-v) & 0xFF;                               // D1/EC2D-EC2F
      int a = (v + 0xB0) & 0xFF;                                   // D1/EC30-EC33
      s[BR_FX_QUAD_X + n] = (uint8_t)a; s[BR_FX_QUAD_Y + n] = 0;
      s[BR_FX_QUAD_X + 4 + n] = (uint8_t)(a + 0x20); s[BR_FX_QUAD_Y + 4 + n] = 0;      // D1/EC39-EC3F
      a = (s[BR_ASC_BOUND_POINT] - 0x10) & 0xFF;                               // D1/EC42-EC4E
      s[BR_FX_QUAD_X + 8 + n] = (uint8_t)a; s[BR_FX_QUAD_X + 0xC + n] = (uint8_t)(a + 0x20);
      s[BR_FX_QUAD_Y + 8 + n] = s[BR_FX_QUAD_Y + 0xC + n] = s[BR_ASC_BOUND_POINT + 1];                   // D1/EC51-EC57
      battleFxRaster(h, n);                                        // D1/EC5A JSL D1/F9AF
      return 0; }
  }
  #undef MB
  return 1;
}
// ---- Ops 80.04 80.05 80.12, AF, B3, B8, E3 (entry state as above; none moves $40: every one is two bytes) ----
// Op 80 04 (CD/2CDC): the $380 bytes $C15D..$C4DC zeroed, then `STZ $CC90`. Op 80 05 (CD/2CB3): object 0's triangle
// rotated one vertex. Op 80 12 (CD/2B12): bound point 0's y clamped to 31..D4.
static void battleFxOp80Tri(uint8_t* s, int sub) {
  if (sub == FXOP_MISC_CLEAR_LINE_TABLE) {
    memset(s + 0xC15D, 0, 0x380);                                  // CD/2CDC-2CED
    s[BR_FX_LINE_WAVE_PHASE] = 0;                                                 // CD/2CF1
  } else if (sub == FXOP_MISC_TRIANGLE_ROTATE) {
    uint8_t x2 = s[BR_FX3D_TRI_X + 8], y2 = s[BR_FX3D_TRI_Y + 8];                        // CD/2CB3-2CBA
    s[BR_FX3D_TRI_X + 8] = s[BR_FX3D_TRI_X + 4]; s[BR_FX3D_TRI_Y + 8] = s[BR_FX3D_TRI_Y + 4];                  // CD/2CBB-2CC6
    s[BR_FX3D_TRI_X + 4] = s[BR_FX3D_TRI_X]; s[BR_FX3D_TRI_Y + 4] = s[BR_FX3D_TRI_Y];                  // CD/2CC7-2CD2
    s[BR_FX3D_TRI_Y] = y2; s[BR_FX3D_TRI_X] = x2;                                // CD/2CD3-2CDA
  } else {                                                         // 0x12
    int v = s[BR_ASC_BOUND_POINT + 1];
    if (v < 0x31) v = 0x31; else if (v >= 0xD4) v = 0xD4;         // CD/2B12-2B21
    s[BR_ASC_BOUND_POINT + 1] = (uint8_t)v;                                        // CD/2B23
  }
}
// Program op E3 o (CD/18DF): object o's triangle from the script's bound points 0-2 (x0 x1 x2 := $5DA0 $5DA2 $5DA4,
// y0 y1 y2 := $5DA1 $5DA3 $5DA5).
static void battleFxTriFrom(uint8_t* s, int o, int xa, int xb, int xc, int ya, int yb, int yc) {
  s[BR_FX3D_TRI_X + o] = s[xa]; s[BR_FX3D_TRI_X + 4 + o] = s[xb]; s[BR_FX3D_TRI_X + 8 + o] = s[xc];
  s[BR_FX3D_TRI_Y + o] = s[ya]; s[BR_FX3D_TRI_Y + 4 + o] = s[yb]; s[BR_FX3D_TRI_Y + 8 + o] = s[yc];
}
// Program op AF o (CD/20F3): the same from the three PC seats' feet, x := $1D0C..$1D0E, y := $1D23..$1D25, whoever
// stands there (an absent seat's bytes are its formation point, staged once by CC/E941). The port keeps $1D0C+c /
// $1D23+c in h->mvLiveX/Y[c] (the movers' one live copy; the WRAM bytes belong to the field's page, see
// battleTechBootRecords), so a live host reads them there, as the other readers of $1D0C do; a bare page reads WRAM.
static void battleFxOpAF(CtBattleHost* h, int o) {
  uint8_t* s = h->mem;
  for (int i = 0; i < 3; i++) {
    s[BR_FX3D_TRI_X + o + 4 * i] = h->mvInited ? (uint8_t)BT_LIVEX(h, i) : s[BR_FOOT_X + i];   // CD/20F6-2105
    s[BR_FX3D_TRI_Y + o + 4 * i] = h->mvInited ? (uint8_t)BT_LIVEY(h, i) : s[BR_FOOT_Y + i];   // CD/2108-2117
  }
}
// Program op B8 o (CD/1F47 `LDA [$40] / JSR CD/3924`): op A1's head with the fill CD/3952, the right triangle on the
// hypotenuse 0-1 and the band above it (battleFxTriRasterV's `wedge`), into window `o & 1` of the buffer being drawn.
static void battleFxOpB8(CtBattleHost* h, int o) {
  uint8_t* s = h->mem;
  s[BR_FX_WINDOW_PAIR] = (uint8_t)o;                                          // CD/3925
  uint8_t v[6] = { s[BR_FX3D_TRI_X + o], s[BR_FX3D_TRI_Y + o], s[BR_FX3D_TRI_X + 4 + o], s[BR_FX3D_TRI_Y + 4 + o], s[BR_FX3D_TRI_X + 8 + o], s[BR_FX3D_TRI_Y + 8 + o] };   // CD/392B-3947
  battleFxTriRasterV(h, v, 1);                                     // CD/394D JSR CD/3952
}
// Program op B3 b (CD/1FC8): a per-line scroll table in buffer A's records ($C15D.. / $C161.., 106 passes of two
// lines), two sines of CE:F48E from $7C around slot 0's anchor y; the operand is read and lost. HDMA channel 3
// ($2111/$2112) reads it under preset 87 0A. battle_fx_program_census.md, source notes.
static void battleFxOpB3(CtBattleHost* h) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  unsigned b49 = ((unsigned)(s[BR_FX_PROG_ANCHOR_Y] | (s[BR_FX_PROG_ANCHOR_Y + 1] << 8)) + (unsigned)(s[BR_FX_PROG_OFFSET_Y] | (s[BR_FX_PROG_OFFSET_Y + 1] << 8))) & 0xFFFF;   // CD/1FCC-1FD5
  s[0x49] = (uint8_t)b49; s[0x4A] = (uint8_t)(b49 >> 8);
  int a45 = s[0x7C], a47 = (s[0x7C] << 2) & 0xFF;                  // CD/1FDA-1FE2
  s[0x46] = 0; s[0x48] = 0;                                        // (the 16-bit STX $45 / STX $47)
  for (unsigned y = 0; y != 0x350; y += 8) {                       // CD/1FE6-2048
    int a = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + a47)) * 0x32) >> 8;              // CD/1FEB-1FFC / 2015-2026
    if (a47 & 0x80) a = (0 - a) & 0xFF;                            // CD/2000-2002
    unsigned w = (a & 0x80) ? (0xFF00u | (unsigned)a) : (unsigned)a;   // CD/204B-2052 / 2081-2083
    s[0xC15D + y] = s[BR_FX_LINE_BUFFER_A + y] = (uint8_t)w; s[0xC15E + y] = s[BR_FX_LINE_BUFFER_A + 1 + y] = (uint8_t)(w >> 8);
    int c = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + a45)) * 0x0F) >> 8;              // CD/205B-206A / 208B-209A
    if (a45 & 0x80) c = (0 - c) & 0xFF;                            // CD/2008-200E
    int d = (c + 0x20) & 0xFF;                                     // CD/20B1-20B2
    w = (((d & 0x80) ? (0xFF00u | (unsigned)d) : (unsigned)d) + b49) & 0xFFFF;   // CD/20B6-20BB / 20C6-20C8
    s[0xC15F + y] = s[BR_FX_LINE_BUFFER_A + 2 + y] = (uint8_t)w; s[0xC160 + y] = s[BR_FX_LINE_BUFFER_A + 3 + y] = (uint8_t)(w >> 8);
    a45 = (a45 + 1) & 0xFF; a47 = (a47 + 1) & 0xFF;                // CD/2036-2038
  }
  s[0x45] = (uint8_t)a45; s[0x47] = (uint8_t)a47;
}
// One negative op of a program slot (CD/16A6 -> the CD/16B5 table). `p` = $40 after the runner's pre-INY; a handler
// that consumes operands moves it. Returns 1 to stop on an op the port has not derived (nothing is guessed).
// gBgSwap: the era background op F2 asks for (CD/180A `$CD45 = n / INC $CD44`), served by CD/04AA -> D1/ECF3, a chunk
// a frame through CD/3ED2 (transient: not in a saved state). battle_fx_program_census.md, source notes.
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
    if (!rom || s[BR_SHEET_UPLOAD_BUSY] || !s[BR_BG_SWAP_REQ] || s[BR_BG_SWAP_BUSY]) return;      // CD/04B5, CD/04C7-04CF
    int n = s[BR_BG_SWAP_ID], chunk = s[BR_VRAM_POST_WIDE] ? 0x1000 : 0x400, ns = 0;
    s[BR_BG_SWAP_BUSY]++; s[BR_BG_SWAP_RUNNING_ID] = (uint8_t)n;                           // D1/ECF3-ECF6
    for (int k = 0; k < 5; k++) {
      long ent; int size = k < 4 ? 0x1000 : 0x800;
      memset(gBgSwapPkt[k], 0, sizeof gBgSwapPkt[k]);
      if (k < 4) {
        int idx = CtRomByte(rom, 0x400000L, (long)(ROM_ERA_BG_TILE_PACKETS + ((n * 4 + k) & 0xFFFF)));   // D1/ED0B
        if (idx == 0xFF) continue;                                 // D1/ED0F `CMP #FF / BEQ`
        ent = ROM_TILE_PACKET_PTRS + (long)idx * 3;
      } else {
        gBgSwap.palStep = ns;                                      // D1/ED69: the colours, before the map's packet
        ent = ROM_ERA_BG_MAP_PTRS + (long)n * 3;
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
    s[BR_VRAM_POST_REQ] = 0;
  }
  if (gBgSwap.step == gBgSwap.palStep) {                           // D1/ED69-ED85
    int n = s[BR_BG_SWAP_RUNNING_ID];
    int x = CtRomByte(rom, 0x400000L, (long)(ROM_ERA_BG_COLOUR_OFS + n * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_ERA_BG_COLOUR_OFS + 1 + n * 2)) << 8);
    for (int y = 0; y < 0x60; y++) s[BR_CGRAM_BASE + 0x40 + y] = CtRomByte(rom, 0x400000L, (long)(ROM_ERA_BG_COLOURS + ((x + y) & 0xFFFF)));
  }
  if (gBgSwap.step < gBgSwap.nstep) {                              // the next chunk: `INC $CA26`, a frame
    int k = gBgSwap.st[gBgSwap.step].pkt;
    if (gBgSwap.st[gBgSwap.step].off == 0) memcpy(s + 0xD000, gBgSwapPkt[k], k < 4 ? 0x1000 : 0x800);   // C3/0002 -> $7E:D000
    s[BR_SHEET_UPLOAD_BUSY] = 1; s[BR_VRAM_POST_REQ] = 1; gBgSwap.step++;
    return;
  }
  s[BR_SHEET_UPLOAD_BUSY] = 0; s[BR_BG_SWAP_BUSY] = 0; s[BR_BG_SWAP_REQ] = 0; gBgSwap.on = 0;     // CD/3F9A, D1/EDC9, CD/04D8
}
// The last form's two NMI machines, CD/0973-0985: with `$2A21` bit 0, `JSL CEE18E` every frame ($CD47's 0x80 bytes
// from CE:E08E by `$CDC7`) and, on the frames `$7C & $CE13` is 0, `JSL D1EA4B` (the palette's HP stages, $CE0A-$CE0E,
// $CDCC). CD/0ADE, the service's tail: `$0524` 0 -> `DEC $CDC9`, 0D after 0. battle_fx_program_census.md, source notes.
void battleLastFormNmi(uint8_t* s) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!(s[BR_BATTLE_FLAGS_3] & 1) || !rom) return;
  #define RB1(o) CtRomByte(rom, 0x400000L, (long)(o))
  #define RW1(o) (RB1(o) | (RB1((o) + 1) << 8))
  if (s[0xCDC8]) memset(s + 0xCD47, 0, 0x80);                      // CE/E193-E19F
  else { int o = ((s[0xCDC7] >> 2) & 0x1F) * 4; s[0xCDC7]++;       // CE/E1A6-E1BF
    for (int k = 0; k < 0x80; k++) s[0xCD47 + k] = RB1(ROM_LASTFORM_TABLE_0EE08E + o + k); }
  if (s[0x7C] & s[BR_LASTFORM_FRAME_MASK]) return;                                 // CD/097E-0983
  if (s[BR_FX_PROGRAM_RUNNING] | s[BR_OBJSLOT_REC + 0x84] | s[BR_OBJSLOT_REC + 0x78] | s[BR_OBJSLOT_REC + 0x6C] | s[BR_OBJSLOT_REC + 0x60]) return;   // D1/EA4B-EA5C
  if (!s[BR_LASTFORM_FADE_ON]) {                                                // D1/EB4C
    unsigned step = (unsigned)(s[BR_ENEMY_BLOCK + 5] | (s[BR_ENEMY_BLOCK + 6] << 8)) >> 3, v = step, hp = (unsigned)(s[BR_ENEMY_BLOCK + 3] | (s[BR_ENEMY_BLOCK + 4] << 8));
    int x = 1;
    while (hp >= v) { v = (v + step) & 0xFFFF; x++; if (x == 8) break; }
    if (s[BR_LASTFORM_STAGE_FORCE] & 0x80) x = s[BR_LASTFORM_STAGE_FORCE] & 0x7F;
    s[BR_LASTFORM_STAGE_TARGET] = (uint8_t)x;
    if (s[BR_LASTFORM_STAGE_TARGET] == s[BR_LASTFORM_STAGE]) return;
    s[BR_LASTFORM_FADE_ON]++; s[BR_LASTFORM_FADE_STEPS] = 0x20;
    int ox = s[BR_LASTFORM_STAGE] * 2;
    if (s[BR_LASTFORM_STAGE_FORCE] & 0x80) s[BR_LASTFORM_STAGE] = s[BR_LASTFORM_STAGE_TARGET];
    else { if (s[BR_LASTFORM_STAGE_TARGET] >= s[BR_LASTFORM_STAGE]) s[BR_LASTFORM_STAGE]++; else s[BR_LASTFORM_STAGE]--; s[BR_LASTFORM_STAGE_TARGET] = s[BR_LASTFORM_STAGE]; }
    int src = RW1(ROM_LASTFORM_COLOUR_OFS + ox);
    for (int y = 0; y < 0x1C; y++) s[BR_LASTFORM_FADE_COLOURS + y] = RB1(ROM_LASTFORM_COLOURS + ((src + y) & 0xFFFF));
    return;
  }
  int src = RW1(ROM_LASTFORM_COLOUR_OFS + s[BR_LASTFORM_STAGE_TARGET] * 2);
  for (int y = 0; y < 0x1C; y += 2) {
    int t = RW1(ROM_LASTFORM_COLOURS + ((src + y) & 0xFFFF));
    int lo = s[BR_LASTFORM_FADE_COLOURS + y];
    if ((lo & 0x1F) != (t & 0x1F)) s[BR_LASTFORM_FADE_COLOURS + y] = (uint8_t)((lo & 0x1F) > (t & 0x1F) ? lo - 1 : lo + 1);
    int w = s[BR_LASTFORM_FADE_COLOURS + y] | (s[BR_LASTFORM_FADE_COLOURS + 1 + y] << 8);
    if ((w & 0x3E0) != (t & 0x3E0)) { w = ((w & 0x3E0) > (t & 0x3E0) ? w - 0x20 : w + 0x20) & 0xFFFF;
      s[BR_LASTFORM_FADE_COLOURS + y] = (uint8_t)w; s[BR_LASTFORM_FADE_COLOURS + 1 + y] = (uint8_t)(w >> 8); }
    int hi = s[BR_LASTFORM_FADE_COLOURS + 1 + y], tb = (t >> 8) & 0x7C;
    if ((hi & 0x7C) != tb) s[BR_LASTFORM_FADE_COLOURS + 1 + y] = (uint8_t)((hi & 0x7C) > tb ? hi - 4 : hi + 4);
  }
  if (--s[BR_LASTFORM_FADE_STEPS] == 0) s[BR_LASTFORM_FADE_ON] = 0;                             // D1/EAFE-EB03
  memcpy(s + 0xCDE8, s + 0xCDCC, 0x1C);                            // D1/EB06-EB15
  for (int k = 0; k < 3; k++) {                                    // D1/EB1A-EB48
    int v = RB1(ROM_LASTFORM_COLOUR_ROTATE + k * 14 + s[BR_LASTFORM_ROW_PHASE]);
    int a = s[BR_FX_OP_F6_RELEASE] ? v : (0x0E - v) & 0xFF;
    for (int i = 0; i < 0x1C; i++) s[BR_CGRAM_BASE + 0xA2 + k * 0x20 + i] = s[BR_CGRAM_LIVE + 0xA2 + k * 0x20 + i] = s[(0xCDCC + a * 2 + i) & 0xFFFF];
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
// D1/F108 (program op 80's subop 0D, CD/2B64 `JSL D1F108`): the wave subop 0C built at $0A00 added into the window
// records of the buffer the display is not reading, 64 lines. Every add is `ADC` with no CLC: the carry runs on from
// one add to the next, from 0 (CD/2A4C's `ASL`). battle_fx_program_census.md, source notes.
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
// D1/EEC4 (op ED), D1/EFD0 (op F3) and D1/EFE3 (op EB): the per-line scroll records $C15D.. bent by two sines of
// CE:F48E, 106 lines. `$CD3A += [$40]`, the amplitude `$4B = 60 - $CD3A`; the ops differ in the indices, `$4D` and the
// first base. battle_fx_program_census.md, source notes.
static void battleFxScrollSines(uint8_t* s, int op, int arg) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int i47, i45;
  if (op == FXOP_SCROLL_SINES_BY_VISIT) { i47 = ((s[0xCD3B] + 0xA8) << 1) & 0xFF; i45 = (i47 << 1) & 0xFF; s[0xCD3B]++; }
  else if (op == FXOP_SCROLL_SINES_BY_FRAME) { i47 = (s[0x7C] << 1) & 0xFF; i45 = (i47 << 1) & 0xFF; }
  else { i45 = (s[0x7C] << 2) & 0xFF; i47 = (s[0x7C] << 1) & 0xFF; }
  s[0xCD3A] = (uint8_t)(s[0xCD3A] + arg);
  int a4b = (0x60 - s[0xCD3A]) & 0xFF, a4d = op == FXOP_SCROLL_SINES_LINE_BASE ? a4b >> 1 : a4b;
  int b4f = ((s[BR_FX_PROG_ANCHOR_X] | (s[BR_FX_PROG_ANCHOR_X + 1] << 8)) + (s[BR_FX_PROG_OFFSET_X] | (s[BR_FX_PROG_OFFSET_X + 1] << 8))) & 0xFFFF;
  int b51 = ((s[BR_FX_PROG_ANCHOR_Y] | (s[BR_FX_PROG_ANCHOR_Y + 1] << 8)) + (s[BR_FX_PROG_OFFSET_Y] | (s[BR_FX_PROG_OFFSET_Y + 1] << 8))) & 0xFFFF;
  for (int y = 0; y < 0x350; y += 8) {                             // D1/EF63: a line's sign-extended store
    int v = (CtRomByte(rom, 0x400000L, (long)((int)ROM_FX_TRIG_TBL + i47)) * a4b) >> 8;
    if (i47 & 0x80) v = (-v) & 0xFF;
    int base = op == FXOP_SCROLL_SINES_LINE_BASE ? (s[BR_FX_LINE_BASE + y] | (s[BR_FX_LINE_BASE + 1 + y] << 8)) : b4f;
    int w = ((v & 0x80 ? v | 0xFF00 : v) + base) & 0xFFFF;
    s[0xC15D + y] = s[BR_FX_LINE_BUFFER_A + y] = (uint8_t)w; s[0xC15E + y] = s[BR_FX_LINE_BUFFER_A + 1 + y] = (uint8_t)(w >> 8);
    v = (CtRomByte(rom, 0x400000L, (long)((int)ROM_FX_TRIG_TBL + i45)) * a4d) >> 8;
    if (i45 & 0x80) v = (-v) & 0xFF;
    w = ((v & 0x80 ? v | 0xFF00 : v) + b51) & 0xFFFF;
    s[0xC15F + y] = s[BR_FX_LINE_BUFFER_A + 2 + y] = (uint8_t)w; s[0xC160 + y] = s[BR_FX_LINE_BUFFER_A + 3 + y] = (uint8_t)(w >> 8);
    i45 = (i45 + 1) & 0xFF; i47 = (i47 + 1) & 0xFF;
  }
}
int battleFleeProgOp(CtBattleHost* h, int X, int op, int* pp) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  uint32_t p = (uint32_t)*pp;
  #define PB(i) CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + ((p + (uint32_t)(i)) & 0xFFFFu)))
  #define PBP(n) CtRomPtr(rom, 0x400000L, (long)(ROM_BANK_D1 + (p & 0xFFFFu)), (n))   // the operands, a pointer (n read)
  switch (op) {
    case FXOP_MISC:                                                // CD/2A4A `LDA [$40] / ASL / TAX / JMP ($2A51,X)`
      if (PB(0) == FXOP_MISC_LINE_BASES_DRIFT) {                   // CD/2AC6: three lines picked by C0:FE00[$CD3B++] (CD/2AAF,
        for (int k = 0; k < 3; k++) {                              //   `INC $E850,X`, X = the byte * 4, a word), then every
          int x = CtRomByte(rom, 0x400000L, (long)(ROM_FIELD_RNG_TBL + s[0xCD3B])) << 2; s[0xCD3B]++;   // picked line's $E500,X -= 0010
          int w = ((s[BR_FX_LINE_PICKS + x] | (s[BR_FX_LINE_PICKS + 1 + x] << 8)) + 1) & 0xFFFF; s[BR_FX_LINE_PICKS + x] = (uint8_t)w; s[BR_FX_LINE_PICKS + 1 + x] = (uint8_t)(w >> 8);
        }
        for (int x = 0; x < 0x350; x += 4)
          if (s[BR_FX_LINE_PICKS + x] | s[BR_FX_LINE_PICKS + 1 + x]) {
            int w = ((s[BR_FX_LINE_BASE + x] | (s[BR_FX_LINE_BASE + 1 + x] << 8)) - 0x10) & 0xFFFF; s[BR_FX_LINE_BASE + x] = (uint8_t)w; s[BR_FX_LINE_BASE + 1 + x] = (uint8_t)(w >> 8);
          }
        break; }
      if (PB(0) == FXOP_MISC_WHITEN_BG_AND_SPRITES) {              // CD/2A9C `JSL D1E899`: the words $2040-$20FF, $2120-$217F
        for (int x = 0; x < 0xC0; x += 2) { s[BR_CGRAM_BASE + 0x40 + x] = s[BR_CGRAM_LIVE + 0x40 + x] = 0xFF; s[BR_CGRAM_BASE + 0x41 + x] = s[BR_CGRAM_LIVE + 0x41 + x] = 0x7F; }   // and
        for (int x = 0; x < 0x60; x += 2) { s[BR_CGRAM_BASE + 0x120 + x] = s[BR_CGRAM_LIVE + 0x120 + x] = 0xFF; s[0x2121 + x] = s[BR_CGRAM_LIVE + 0x121 + x] = 0x7F; }   // their
        break; }                                                   //   live copies := 7FFF
      if (PB(0) == FXOP_MISC_WHITEN_SPRITES) {                     // CD/2A97 `JSL D1E8C1`: $21A0-$21FF and $23A0.. := 7FFF
        for (int x = 0; x < 0x60; x += 2) { s[BR_CGRAM_BASE + 0x1A0 + x] = s[BR_CGRAM_LIVE + 0x1A0 + x] = 0xFF; s[BR_CGRAM_BASE + 0x1A1 + x] = s[BR_CGRAM_LIVE + 0x1A1 + x] = 0x7F; }
        break; }
      if (PB(0) == FXOP_MISC_BG_ROWS_MOVE) {                       // CD/2AA5 `JSL D1E91A`: rows $2040.. move to $20A0 / $22A0 and
        for (int x = 0; x < 0x60; x++) { s[BR_CGRAM_BASE + 0xA0 + x] = s[BR_CGRAM_LIVE + 0xA0 + x] = s[BR_CGRAM_BASE + 0x40 + x]; s[BR_CGRAM_BASE + 0x40 + x] = s[BR_CGRAM_LIVE + 0x40 + x] = 0; }   // clear;
        for (int x = 0; x < 0x24; x++) s[BR_OBJSLOT_REC + x] = s[BR_OBJSLOT_REC + 0x24 + x];   // the records $0544.. back to $0520.., dst + 30, mode 30
        s[BR_OBJSLOT_REC + 1] = (uint8_t)(s[BR_OBJSLOT_REC + 1] + 0x30); s[BR_OBJSLOT_REC + 0xD] = (uint8_t)(s[BR_OBJSLOT_REC + 0xD] + 0x30); s[BR_OBJSLOT_REC + 0x19] = (uint8_t)(s[BR_OBJSLOT_REC + 0x19] + 0x30);
        s[BR_OBJSLOT_REC] = s[BR_OBJSLOT_REC + 0xC] = s[BR_OBJSLOT_REC + 0x18] = s[BR_OBJSLOT_MODE_SAVED] = s[BR_OBJSLOT_MODE_SAVED + 1] = s[BR_OBJSLOT_MODE_SAVED + 2] = 0x30;
        s[BR_OBJSLOT_MODE_SAVED + 3] = s[BR_OBJSLOT_MODE_SAVED + 4] = s[BR_OBJSLOT_MODE_SAVED + 5] = 0; s[0xCDC8] = 0; s[BR_EFFECT_LOCK_LATCH]++;
        break; }
      if (PB(0) == FXOP_MISC_BG_ROWS_LOAD) {                       // CD/2AAA `JSL D1E984`: `INC $CDC8 / INC $CE0F`, D0:FD00's 0x60
        s[0xCDC8]++; s[BR_VRAM_POST_WIDE]++;                                  //   bytes to $2040 / $2240, the records $0520.. to $0544.. with
        for (int x = 0; x < 0x60; x++) s[BR_CGRAM_BASE + 0x40 + x] = s[BR_CGRAM_LIVE + 0x40 + x] = CtRomByte(rom, 0x400000L, (long)(ROM_BG_COLOURS_10FD00 + x));   // dst - 30,
        for (int x = 0; x < 0x24; x++) s[BR_OBJSLOT_REC + 0x24 + x] = s[BR_OBJSLOT_REC + x];   // +4 := 0100, mode 30
        s[BR_OBJSLOT_REC + 0x25] = (uint8_t)(s[BR_OBJSLOT_REC + 0x25] - 0x30); s[BR_OBJSLOT_REC + 0x31] = (uint8_t)(s[BR_OBJSLOT_REC + 0x31] - 0x30); s[BR_OBJSLOT_REC + 0x3D] = (uint8_t)(s[BR_OBJSLOT_REC + 0x3D] - 0x30);
        s[BR_OBJSLOT_REC + 0x28] = s[BR_OBJSLOT_REC + 0x34] = s[BR_OBJSLOT_REC + 0x40] = 0x00; s[BR_OBJSLOT_REC + 0x29] = s[BR_OBJSLOT_REC + 0x35] = s[BR_OBJSLOT_REC + 0x41] = 0x01;
        s[BR_OBJSLOT_REC + 0x24] = s[BR_OBJSLOT_REC + 0x30] = s[BR_OBJSLOT_REC + 0x3C] = s[BR_OBJSLOT_MODE_SAVED + 3] = s[BR_OBJSLOT_MODE_SAVED + 4] = s[BR_OBJSLOT_MODE_SAVED + 5] = 0x30;
        s[BR_EFFECT_LOCK_LATCH]++;
        break; }
      if (PB(0) == FXOP_MISC_RELEASE) { s[BR_FX_OP_F6_RELEASE]++; break; }      // CD/2AA1 `INC $CE10`
      if (PB(0) == FXOP_MISC_LINE_BASES_CLEAR) { memset(s + 0xE500, 0, 0x6A0); break; }  // CD/2AEF: `STZ $E500,X / STZ $E502,X` to $06A0
      if (PB(0) == FXOP_MISC_SCROLL_SINES_RESET) { s[0xCD3A] = 0x60; s[0xCD3B] = 0; s[0x7C] = 0x40; s[0x7D] = 0; break; }  // CD/2B05 `LDX #0060 / STX $CD3A / LDX #0040 / STX $7C`
      if (PB(0) == FXOP_MISC_HIDE_ENEMIES) { for (int k = 0; k < 8; k++) s[BR_HIDDEN + 3 + k]++; break; }  // CD/2A8B: the hide flags
      if (PB(0) == FXOP_MISC_DEAD_PRIORITY_ZERO) { if (s[BR_DEATH_COMBATANT] < 11) s[BR_OBJ_PRIORITY + s[BR_DEATH_COMBATANT]] = 0; break; }   // CD/2B5C `LDX $CD00 / STZ $99B5,X`
      if (PB(0) == FXOP_MISC_ARENA_PALETTE_RANGE) {                // CD/2B27: the arena's records cut to its range --
        s[BR_ARENA_KIND] |= 0x80;                                         //   `$99D2 |= 80`, then records 9 and 10's dst := $99D3
        s[BR_OBJSLOT_REC + 0x85] = s[BR_OBJSLOT_REC + 0x79] = s[BR_ARENA_CGRAM_FIRST];                         //   and count := 80 - $99D3 (CGRAM $99D3..$7F)
        s[BR_OBJSLOT_REC + 0x86] = s[BR_OBJSLOT_REC + 0x7A] = (uint8_t)(0x80 - s[BR_ARENA_CGRAM_FIRST]);
        break;
      }
      if (PB(0) == FXOP_MISC_COLOUR_RAMP_BLACK) {                  // CD/2B45: the per-line COLDATA records to E0
        for (int k = 0; k < 0x80; k += 4) { s[BR_COLRAMP_COLDATA + k] = 0xE0; s[BR_COLRAMP_COLDATA + 0x80 + k] = 0xE0; s[BR_COLRAMP_COLDATA + 0x100 + k] = 0xE0; }
        break;
      }
      if (PB(0) == FXOP_MISC_COLOUR_RAMP_FULL) { s[BR_FX_COLRAMP_COUNT] = 0; battleFxColRamp(s, 0x04); break; }  // CD/2D4A `STZ $CD04 / LDA #04` -> 2D51
      if (PB(0) == FXOP_MISC_COLOUR_RAMP_SPRITES) { s[BR_ASC_STORE + 0x1A] = 1; battleFxColRamp(s, 0x14); break; }  // CD/2D39 `$5D9A := 1 / LDA #14` -> 2D51
      if (PB(0) == FXOP_MISC_CLEAR_LINE_TABLE || PB(0) == FXOP_MISC_TRIANGLE_ROTATE ||
          PB(0) == FXOP_MISC_CLAMP_POINT_Y) { battleFxOp80Tri(s, PB(0)); break; }   // CD/2CDC 2CB3 2B12
      // CD/2CF5 (02): the triangle's centred seed; CD/2D0C (03): two of its points apart by 2; CD/2C8B (07): two of them
      // in by 2; CD/2C7F (08): the six vertex-angle bytes $CAE4..$CAE9 zeroed (16-bit STX); CD/2D44 (0E): the colour ramp
      // of 00 without its `STZ $CD04`. (Zombor's action 4C runs 06 then 07 eight times.)
      if (PB(0) == FXOP_MISC_TRIANGLE_LINE) { s[BR_FX3D_TRI_X] = s[BR_FX3D_TRI_X + 4] = s[BR_FX3D_TRI_X + 8] = 0x80; s[BR_FX3D_TRI_Y] = 0; s[BR_FX3D_TRI_Y + 4] = s[BR_FX3D_TRI_Y + 8] = 0xD4; break; }
      if (PB(0) == FXOP_MISC_TRIANGLE_WIDEN) { s[BR_FX3D_TRI_X + 4] = (uint8_t)(s[BR_FX3D_TRI_X + 4] + 2); s[BR_FX3D_TRI_X + 8] = (uint8_t)(s[BR_FX3D_TRI_X + 8] - 2); break; }
      if (PB(0) == FXOP_MISC_TRIANGLE_NARROW) { s[BR_FX3D_TRI_Y] = (uint8_t)(s[BR_FX3D_TRI_Y] + 2); s[BR_FX3D_TRI_Y + 4] = (uint8_t)(s[BR_FX3D_TRI_Y + 4] - 2); break; }
      if (PB(0) == FXOP_MISC_VERTEX_ANGLES_ZERO) { for (int k = 0; k < 6; k++) s[BR_FX3D_VERTEX_ANGLE + k] = 0; break; }
      if (PB(0) == FXOP_MISC_COLOUR_RAMP_FADE_IN) { battleFxColRamp(s, 0x04); break; }
      if (PB(0) == FXOP_MISC_EDGE_WAVE_ADD) { battleFxWaveAdd(s); break; }  // CD/2B64 `JSL D1/F108` (leg 114, D1/8D7A)
      if (PB(0) == FXOP_MISC_EDGE_WAVE_BUILD) {                    // CD/2B69: a per-line wave into $0A00..$0AFF (8-bit X, Y):
        // `LDA #0C / STA $4202`, then for Y = 0..FF: CE:F48E[X] * 0C, the product's high byte ($4217), negated (`EOR #FF /
        // INC A`) when X >= 80 (`TXA / BPL`); `STA $0A00,Y`, X += 4. MEASURED, the rule's cartridge, playthrough leg 114
        // (Giga Gaia's counter, tech 86, program D1/6EEA): `80 0C` at D1/6F41; the port stopped the program there (an
        // unknown op) and its slot went idle 213 frames before the cartridge's (`$CA32` 00 at f39061, CD:16A4).
        for (int y = 0, x = 0; y < 0x100; y++, x = (x + 4) & 0xFF) {
          int v = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + (unsigned)x)) * 0x0C) >> 8;
          if (x & 0x80) v = (-v) & 0xFF;
          s[BR_FX_LINE_WAVE + y] = (uint8_t)v;
        }
        break;
      }
      if (PB(0) == FXOP_MISC_TRIANGLE_SIDE) {                      // CD/2C98: the triangle's three points, the rotation's seed --
        // `STZ $CAEA / STZ $CAEE / LDA #01 / STA $CAEC / LDA #9F / STA $CAF0 / LDA #50 / STA $CAF4 / LDA #C0 / STA $CAF2`.
        s[BR_FX3D_TRI_X] = 0; s[BR_FX3D_TRI_X + 4] = 0; s[BR_FX3D_TRI_Y] = 0x01; s[BR_FX3D_TRI_Y + 4] = 0x9F; s[BR_FX3D_TRI_Y + 8] = 0x50; s[BR_FX3D_TRI_X + 8] = 0xC0;
        break;
      }
      if (PB(0) == FXOP_MISC_COLOUR_RAMP_ROTATE) {                 // CD/2D1F: rotate the per-line intensities by one
        // Every record's byte takes the next one's and the first wraps into the last: one linear sweep over all three
        // channel blocks ($BB07 / $BB87 / $BC07, contiguous, four bytes apart).
        uint8_t first = s[BR_COLRAMP_COLDATA];
        for (int k = 0; k < 0x17C; k += 4) s[BR_COLRAMP_COLDATA + k] = s[BR_COLRAMP_COLDATA + 4 + k];
        s[BR_COLRAMP_COLDATA + 0x17C] = first;
        break;
      }
      if (PB(0) == FXOP_MISC_BOB_SUB || PB(0) == FXOP_MISC_BOB_ADD) {  // CD/2BA8 / CD/2BD2: the wobble, one signed step
        // The signed table byte CE:F1D2[$CA79,X] (sign-extended into $46) is subtracted from (subop 0B) or added to
        // (0A) the 16-bit $CA60,X, and `INC $CA79,X` so the next visit takes the next entry.
        int idx = s[BR_FX_PROG_Y_STEP_INDEX + X];
        int v = (int8_t)CtRomByte(rom, 0x400000L, (long)((uint32_t)ROM_BANK_CE + 0xF1D2u + (unsigned)idx));   // 2BAE / 2BD8 LDA $CEF1D2,X (signed)
        int y = (s[BR_FX_PROG_OFFSET_Y + X] | (s[BR_FX_PROG_OFFSET_Y + 1 + X] << 8)) + (PB(0) == FXOP_MISC_BOB_ADD ? v : -v);
        s[BR_FX_PROG_OFFSET_Y + X] = (uint8_t)y; s[BR_FX_PROG_OFFSET_Y + 1 + X] = (uint8_t)(y >> 8);
        s[BR_FX_PROG_Y_STEP_INDEX + X] = (uint8_t)(idx + 1);                        // 2BCE / 2BF8 INC $CA79,X
        break;
      }
      if (PB(0) == FXOP_MISC_SPRITE_CLOUD) {                       // CD/2BFC: the slot's sprite cloud, staged at $0710
        // Two descending MVPs inside $7E first: the trail's history slides down by $40 bytes, oldest first.
        for (int k = 0; k <= 0x1AF; k++) s[0x08FF - k] = s[0x08BF - k];
        for (int k = 0; k <= 0x01A; k++) s[BR_OAM_HIGH_TABLE + 0x1F - k] = s[BR_OAM_HIGH_TABLE + 0x1B - k];
        // 2C16: the slot's point ($CA5A,X + $CA5E,X, $CA5C,X + $CA60,X), then sixteen 4-byte records from the template at
        // $7E:4500 with that point added, into $0710; a Y off the screen becomes F0 (2C49 / 2C57), attributes | 30.
        // battle_fx_sprites.md sec. 5 and source notes.
        int px = (s[BR_FX_PROG_ANCHOR_X + X] | (s[BR_FX_PROG_ANCHOR_X + 1 + X] << 8)) + (s[BR_FX_PROG_OFFSET_X + X] | (s[BR_FX_PROG_OFFSET_X + 1 + X] << 8));
        int py = (s[BR_FX_PROG_ANCHOR_Y + X] | (s[BR_FX_PROG_ANCHOR_Y + 1 + X] << 8)) + (s[BR_FX_PROG_OFFSET_Y + X] | (s[BR_FX_PROG_OFFSET_Y + 1 + X] << 8));
        for (int k = 0; k < 0x40; k += 4) {
          s[BR_FX_CLOUD_OAM_X + k] = (uint8_t)((px & 0xFF) + s[BR_FX_FRAME_TABLE + k]);
          int ylo = (py & 0xFF) + s[BR_FX_FRAME_TABLE + 1 + k];
          s[BR_FX_CLOUD_OAM_Y + k] = (uint8_t)ylo;
          int hi = (((py >> 8) & 0xFF) + ((ylo >> 8) & 1)) & 0xFF;
          if (hi & 1) { if (s[BR_FX_CLOUD_OAM_Y + k] < 0xF0) s[BR_FX_CLOUD_OAM_Y + k] = 0xF0; }
          else        { if (s[BR_FX_CLOUD_OAM_Y + k] >= 0xD5) s[BR_FX_CLOUD_OAM_Y + k] = 0xF0; }
          s[BR_FX_CLOUD_OAM_X + 2 + k] = s[BR_FX_FRAME_TABLE + 2 + k];
          s[BR_FX_CLOUD_OAM_X + 3 + k] = (uint8_t)(s[BR_FX_FRAME_TABLE + 3 + k] | 0x30);
        }
        s[BR_OAM_HIGH_TABLE + 1] = s[BR_OAM_HIGH_TABLE + 2] = s[BR_OAM_HIGH_TABLE + 3] = s[BR_OAM_HIGH_TABLE + 4] = 0xAA;     // 2C75 `LDX #AAAA / STX $0901 / STX $0903`: 16x16
        h->fxCloudRan = 1;                                         // (after the frame's OAM compose: CF/E8AF vPos 13,
        break;                                                     //  this op vPos 155)
      }
      return 1;
    case FXOP_SET_DIVIDER: s[BR_FX_PROG_DIVIDER + X] = s[BR_FX_PROG_DIVIDER_COUNT + X] = PB(0); break;  // CD/2DCB: the slot's divider, reloaded now
    case FXOP_STEP_OFFSET: {                                       // CD/2DD6: step the slot's point in one of eight
      // directions. `AND #1F / INC A` is the step s (1..32) and `AND #E0 / LSR A x4 / TAX / JMP ($2DEA,X)` picks the arm:
      // 16-bit adds on the slot's pair $CA5E,X (X) and $CA60,X (Y), all plain (REP #21 / SEC).
      // battle_fx_program_census.md, source notes.
      int st = (PB(0) & 0x1F) + 1, dir = (PB(0) & 0xE0) >> 5;
      s[0x45] = (uint8_t)st; s[0x46] = 0;                          // CD/2DDC STX $45 (16-bit: op D7 reads $46 after it)
      int x = s[BR_FX_PROG_OFFSET_X + X] | (s[BR_FX_PROG_OFFSET_X + 1 + X] << 8), y = s[BR_FX_PROG_OFFSET_Y + X] | (s[BR_FX_PROG_OFFSET_Y + 1 + X] << 8);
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
      s[BR_FX_PROG_OFFSET_X + X] = (uint8_t)x; s[BR_FX_PROG_OFFSET_X + 1 + X] = (uint8_t)(x >> 8);
      s[BR_FX_PROG_OFFSET_Y + X] = (uint8_t)y; s[BR_FX_PROG_OFFSET_Y + 1 + X] = (uint8_t)(y >> 8);
      break;
    }
    case FXOP_SHAPE_SET: battleFxShapeSet(s, PB(0), PB(1), PB(2), PB(3)); *pp = (int)p + 3; break;  // CD/2FED (5 bytes)
    case FXOP_SHAPE_STEP: battleFxShapeStep(s, PB(0), PB(1), PB(2), PB(3)); *pp = (int)p + 3; break;  // CD/2FBC (5 bytes)
    case FXOP_SHAPE_AT_POINT: battleFxShapeAt(s, PB(0)); break;                              // CD/24F3
    case FXOP_SHAPE_DRAW: battleFxGoOnDrawn(s, h->frames, X, PB(0)); return battleFxShapeDraw(h, PB(0));  // CD/2FB7
    case FXOP_HDMA_PRESET:                                         // CD/2687: `LDA [$40] / STA $CA25 / INC $CA24`
      s[BR_HDMA_PRESET_BASE] = PB(0); s[BR_TILEMAP_UPLOAD_REQ]++; break;                       //   the staged byte and its request counter
    case FXOP_OBJECT_RADII_STEP: {                                 // CD/1D56 (X = a, 16-bit): object a's three radii stepped
      // under a cap: `$45` = b; for i = 0..2 `LDA $CADA+2i,X / CLC / ADC [$40],Y / CMP $45 / BCS skip / STA` (the 8-bit sum
      // kept only below the cap); `$40 += 4` and the runner's INY: six bytes. MEASURED, the rule's cartridge, playthrough
      // leg 114 (Giga Gaia's counter, tech 86): `C2 00 92 00 10 10` / `C2 01 92 00 10 10` at D1/8D5A -- the port stopped
      // the program there as an unknown op.
      int o = PB(0), cap = PB(1);
      for (int i = 0; i < 3; i++) {
        int v = (s[BR_FX3D_RADIUS + 2 * i + o] + PB(2 + i)) & 0xFF;
        if (v < cap) s[BR_FX3D_RADIUS + 2 * i + o] = (uint8_t)v;
      }
      *pp = (int)p + 4; break; }
    case FXOP_WAIT_LINE:                                           // CD/1D93 `LDA [$40] / JMP CD/3B82`: a raster wait.
      // 3B82 spins on $4212 (out of vblank, then one full HBlank edge pair) and then on `LDA $213D / CMP $45 / BCC`
      // until the beam's scanline reaches the operand. It writes no state; under the rule it is a line cut (above).
      // The runner's post-INY consumes the operand.
      battleLineCut(h, PB(0));
      battleNmiWaitLine(PB(0));                                    // (and where the main thread will find the beam)
      break;
    case FXOP_BOUNCE_START: {                                      // CD/1AEB: arm the slot's interpolation
      // The hardware divider ($FFFF / the operand) gives the step $CA7C,X; $CA52,X and $CA80,X := 0, $CA7A,X and
      // $CA7E,X := FFFF, and the slot's Y is latched ($CA54,X := $CA60,X).
      int d = PB(0), q = d ? (0xFFFF / d) : 0xFFFF;                // $4214 = $FFFF / $4206 (a zero divisor reads $FFFF)
      s[BR_FX_PROG_DROP_PHASE + X] = s[BR_FX_PROG_DROP_PHASE + 1 + X] = 0;
      s[0xCA7A + X] = s[0xCA7B + X] = 0xFF;
      s[0xCA7E + X] = s[0xCA7F + X] = 0xFF;
      s[0xCA80 + X] = s[0xCA81 + X] = 0;
      s[0xCA7C + X] = (uint8_t)q; s[0xCA7D + X] = (uint8_t)(q >> 8);
      s[BR_FX_PROG_DROP_START_Y + X] = s[BR_FX_PROG_OFFSET_Y + X]; s[BR_FX_PROG_DROP_START_Y + 1 + X] = s[BR_FX_PROG_OFFSET_Y + 1 + X];
      break;
    }
    case FXOP_SHAKE:                                               // CD/1D98: arm (or clear) the effect's two scroll pairs
      // A negative first operand just clears the three heads $CCB0 / $CCB8 / $CCC0; otherwise the seven bytes behind it
      // fill $CCB6 $CCB7 $CCB5 $CCBE $CCBF $CCBD $CCC0, the four counters are zeroed, $CCB3 and $CCBB are 1, and the two
      // heads are the OR of each pair. Both arms end `$40 += 7`, so the op eats the same eight bytes either way.
      if (PB(0) & 0x80) { s[BR_SHAKE_X_ON] = 0; s[BR_SHAKE_Y_ON] = 0; s[BR_SHAKE_LAYER_MASK] = 0; }
      else {
        s[BR_SHAKE_X_ON + 2] = s[BR_SHAKE_X_ON + 4] = s[BR_SHAKE_Y_ON + 2] = s[BR_SHAKE_Y_ON + 4] = 0;
        s[BR_SHAKE_X_ON + 3] = s[BR_SHAKE_Y_ON + 3] = 1;
        s[BR_SHAKE_X_ON + 6] = PB(1); s[BR_SHAKE_X_ON + 7] = PB(2); s[BR_SHAKE_X_ON + 5] = PB(3);
        s[BR_SHAKE_Y_ON + 6] = PB(4); s[BR_SHAKE_Y_ON + 7] = PB(5); s[BR_SHAKE_Y_ON + 5] = PB(6); s[BR_SHAKE_LAYER_MASK] = PB(7);
        s[BR_SHAKE_X_ON] = (uint8_t)(s[BR_SHAKE_X_ON + 6] | s[BR_SHAKE_X_ON + 7]);
        s[BR_SHAKE_Y_ON] = (uint8_t)(s[BR_SHAKE_Y_ON + 6] | s[BR_SHAKE_Y_ON + 7]);
      }
      *pp = (int)p + 7;                                            // 1DF9 REP #20 / LDA $40 / ADC #0007 / STA $40
      break;
    case FXOP_INC_STORE:                                           // CD/18C8 `LDA [$40] / TAX / INC $5D80,X`: bump the
      s[BR_ASC_STORE + PB(0)]++; break;                                  //   flag the op-0xA9 / 0xBF loops wait on
    case FXOP_BOUNCE_STEP: {                                       // CD/1AE6 `JSL D1/F559`: one step of the eased drop
      // D1/F559, a 32-bit integrator with a two-phase ramp: $CA52,X the phase, $CA7A,X the speed, $CA7C,X the increment
      // op 0xCD armed, $CA80:$CA7E,X the distance, $CA54,X the starting Y; the slot at $10 subtracts, every other adds.
      // It reads no operand. battle_fx_program_census.md, source notes.
      int ph  = s[BR_FX_PROG_DROP_PHASE + X] | (s[BR_FX_PROG_DROP_PHASE + 1 + X] << 8);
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
      s[BR_FX_PROG_DROP_PHASE + X] = (uint8_t)ph;  s[BR_FX_PROG_DROP_PHASE + 1 + X] = (uint8_t)(ph >> 8);
      s[0xCA7A + X] = (uint8_t)spd; s[0xCA7B + X] = (uint8_t)(spd >> 8);
      s[0xCA7E + X] = (uint8_t)lo;  s[0xCA7F + X] = (uint8_t)(lo >> 8);
      s[0xCA80 + X] = (uint8_t)hi;  s[0xCA81 + X] = (uint8_t)(hi >> 8);
      int base = s[BR_FX_PROG_DROP_START_Y + X] | (s[BR_FX_PROG_DROP_START_Y + 1 + X] << 8);
      int y = (X == 0x10) ? (base - hi) : (base + hi);
      s[BR_FX_PROG_OFFSET_Y + X] = (uint8_t)y; s[BR_FX_PROG_OFFSET_Y + 1 + X] = (uint8_t)(y >> 8);
      break;
    }
    case FXOP_WINDOW_FILL:                                         // CD/29DA `ASL / TAX / JSL D1/FBCE` -> ($FBD2,X)
      if (PB(0) == FXOP_WINDOW_FILL_EMPTY_BOTH) { battleFxWinClear(s); break; }  //   [0] = D1/FCF4
      if (PB(0) == FXOP_WINDOW_FILL_EMPTY_1 || PB(0) == FXOP_WINDOW_FILL_EMPTY_2) { battleFxWinPairOff(s, PB(0) - 1); break; }  // [1] D1/FC38 W1, [2] D1/FC96 W2
      if (PB(0) == FXOP_WINDOW_FILL_ALL_1) { battleFxWinPairFull(s); break; }  // [3] D1/FBDA: W1 = 00..FF on every line
      return 1;
    case FXOP_CALL: {                                              // CD/2F4E CALL: $CA75,X := $40 + 1, $40 := word - 1
      int ret = (int)p + 1; s[BR_FX_PROG_CALL_RETURN + X] = (uint8_t)ret; s[BR_FX_PROG_CALL_RETURN + 1 + X] = (uint8_t)(ret >> 8);
      *pp = ((PB(0) | (PB(1) << 8)) - 1) & 0xFFFF;
      return 0; }
    case FXOP_RETURN:                                              // CD/2F61 RETURN: $40 := $CA75,X (the post-INY
      *pp = s[BR_FX_PROG_CALL_RETURN + X] | (s[BR_FX_PROG_CALL_RETURN + 1 + X] << 8);                  //   steps past the CALL's operand)
      return 0;
    case FXOP_COLOUR_MATH:                                         // CD/2F6E: TS, CGWSEL, CGADSUB (masked by $CD46)
      s[BR_PPU_STAGE_TM + 1] = PB(0); s[BR_PPU_STAGE_CGWSEL] = PB(1); s[BR_PPU_STAGE_CGWSEL + 1] = PB(2) & s[BR_FX_PPU_MASK];
      *pp = (int)p + 2;
      break;
    case FXOP_W12SEL:                                              // CD/2F8B: W12SEL; bit 3 picks the top record
      { int w = (PB(0) & 0x08) ? 0x00FF : 0xFF00;                  //   D2F91/D2F9C `LDX #00FF|#FF00 / STX $C155 / STX $C157`
        s[BR_WINDOW_TOP_STAGE] = s[BR_WINDOW_TOP_STAGE + 2] = (uint8_t)w; s[BR_WINDOW_TOP_STAGE + 1] = s[BR_WINDOW_TOP_STAGE + 3] = (uint8_t)(w >> 8); }
      s[BR_WINDOW_REG_STAGE] = PB(0);
      break;
    case FXOP_W34SEL: s[BR_WINDOW_REG_STAGE + 1] = PB(0); break;                    // CD/2FAB W34SEL
    case FXOP_WOBJSEL: s[BR_WINDOW_REG_STAGE + 2] = PB(0); break;                   // CD/2FB1 WOBJSEL
    case FXOP_WBGLOG: {                                            // CD/3092: WBGLOG, and the top record
      int v = PB(0);
      if (v & 0x80) { s[BR_WINDOW_TOP_STAGE + 2] = 0xFF; s[BR_WINDOW_TOP_STAGE + 3] = 0xFF; s[BR_WINDOW_TOP_STAGE] = 0x00; s[BR_WINDOW_TOP_STAGE + 1] = 0xFF; }   // D30A4-30AF
      else if ((v & 0x30) == 0x30) { s[BR_WINDOW_TOP_STAGE] = 0xFF; s[BR_WINDOW_TOP_STAGE + 1] = 0x00; }                         // D309C-30A2
      else { s[BR_WINDOW_TOP_STAGE] = 0x00; s[BR_WINDOW_TOP_STAGE + 1] = 0xFF; }                                                   // D30AA-30AF
      s[BR_WINDOW_REG_STAGE + 3] = (uint8_t)(v & 0x3F);
      break; }
    case FXOP_WOBJLOG: s[BR_WINDOW_REG_STAGE + 4] = PB(0); break;                   // CD/30B8 WOBJLOG
    case FXOP_CGWSEL: s[BR_PPU_STAGE_CGWSEL] = PB(0); break;                    // CD/308C CGWSEL
    case FXOP_CGADSUB: s[BR_PPU_STAGE_CGWSEL + 1] = PB(0) & s[BR_FX_PPU_MASK]; break;       // CD/3083 CGADSUB
    case FXOP_COLDATA: {                                           // CD/303B: COLDATA $C866
      int a = PB(0), b = PB(1), c = s[BR_COLDATA_REQ];
      if (b == 0) c = a;                                           // D3042 BEQ -> D3078
      else if (b & 0x80) { int v = ((c & 0x1F) + b) & 0xFF; if (v & 0xE0) v = 0; c = (c & 0xE0) | v; }   // D305F-3074
      else               { int v = ((c & 0x1F) + b) & 0xFF; if (v & 0xE0) v = 0x1F; c = (c & 0xE0) | v; } // D3044-305B
      s[BR_COLDATA_REQ] = (uint8_t)c;
      *pp = (int)p + 1;
      break; }
    case FXOP_MAIN_SCREEN: s[BR_PPU_STAGE_TM] = PB(0) & s[BR_FX_PPU_MASK]; break;   // CD/3032 TM
    case FXOP_SUB_SCREEN_WINDOW: s[BR_PPU_STAGE_TM + 3] = PB(0) & s[BR_FX_PPU_MASK]; break;  // CD/3017 TSW
    case FXOP_ANCHOR_AT_POINT: {                                   // CD/1C32: the slot's anchor = minus bound point k
      // CD/2436 clamps points 0 and 1 in place (x 08..F8, y 08..D4), then `$CA5A,X = -($5DA0,Y & FF)` and `$CA5C,X =
      // -($5DA1,Y & FF)`, 16-bit, Y = k * 2. The operand is not consumed here (the runner's post-INY passes it). The
      // anchor is what CD/06B4's variant 1 scrolls BG3 by.
      for (int j = 0; j < 4; j++) {
        int v = s[BR_ASC_BOUND_POINT + j], hi = (j & 1) ? 0xD4 : 0xF8;
        if (v < 0x08) v = 0x08; else if (v >= hi) v = hi;
        s[BR_ASC_BOUND_POINT + j] = (uint8_t)v;
      }
      { int y = (PB(0) * 2) & 0xFF;
        unsigned ax = (0u - s[BR_ASC_BOUND_POINT + y]) & 0xFFFF, ay = (0u - s[BR_ASC_BOUND_POINT + 1 + y]) & 0xFFFF;
        s[BR_FX_PROG_ANCHOR_X + X] = (uint8_t)ax; s[BR_FX_PROG_ANCHOR_X + 1 + X] = (uint8_t)(ax >> 8);
        s[BR_FX_PROG_ANCHOR_Y + X] = (uint8_t)ay; s[BR_FX_PROG_ANCHOR_Y + 1 + X] = (uint8_t)(ay >> 8); }
      break; }
    case FXOP_LOOP_UNTIL_FLAG:                                     // CD/2518: branch back by d while $5D80[i] == 0
      if (s[BR_ASC_STORE + PB(0)] == 0) *pp = (int)battleFxBranchBack(s, PB(1), p);   // CD/2520-2534 = CD/1A51's code
      else *pp = (int)p + 1;
      return 0;
    case FXOP_BGMODE: s[BR_BGMODE] = PB(0); break;                    // CD/20ED BGMODE
    case FXOP_WINDOW_CARRY: battleFxWinCarry(s, PB(0)); break;     // CD/20D3 -> CE/E000
    case FXOP_LOOP_WHILE_PALETTE_ANIM:                             // CD/1E07: branch back by d while an objslot
      if (s[BR_OBJSLOT_REC + 0x84] | s[BR_OBJSLOT_REC + 0x78] | s[BR_OBJSLOT_REC + 0x6C] | s[BR_OBJSLOT_REC + 0x60])          //   record 8..11 is live (CD/1E15-1E24: the same
        *pp = (int)battleFxBranchBack(s, PB(0), p);                //   `TAX / STX $45 / $40 -= $45` from [$40])
      return 0;
    case FXOP_JUMP: *pp = ((PB(0) | (PB(1) << 8)) - 1) & 0xFFFF; return 0;  // CD/1B6D JUMP
    case FXOP_JUMP_IF_ARENA_1:                                     // CD/1B5E: jump when ($99D2 & 7F) == 1
      if ((s[BR_ARENA_KIND] & 0x7F) == 1) *pp = ((PB(0) | (PB(1) << 8)) - 1) & 0xFFFF;
      else *pp = (int)p + 1;
      return 0;
    case FXOP_ADD_STORE:                                           // CD/19C2: $5D80[a] += b, or STZ with a bit 7
      if (PB(0) & 0x80) s[BR_ASC_STORE + (PB(0) & 0x7F)] = 0;
      else s[BR_ASC_STORE + PB(0)] = (uint8_t)(s[BR_ASC_STORE + PB(0)] + PB(1));
      *pp = (int)p + 1;
      return 0;
    case FXOP_BEAM: battleFxLine(h, PB(0), PB(1)); *pp = (int)p + 1; return 0;  // CD/19B1
    case FXOP_PALETTE_ANIM_TIMEOUT:                                // CD/1834: a 256-frame timeout on the records
      if (++s[BR_FX_REC_TIMEOUT] == 0) { s[BR_OBJSLOT_REC + 0x84] = 0; s[BR_OBJSLOT_REC + 0x78] = 0; s[BR_OBJSLOT_REC + 0x6C] = 0; s[BR_OBJSLOT_REC + 0x60] = 0; }
      *pp = (int)p - 1;                                            // DEY: no operand
      return 0;
    case FXOP_LOOP_START:                                          // CD/2EA2: count = operand + 1, remember the
      s[BR_FX_PROG_LOOP_COUNT + X] = (uint8_t)(PB(0) + 1);                        //   address of the count byte
      s[BR_FX_PROG_LOOP_HEAD + X] = (uint8_t)p; s[BR_FX_PROG_LOOP_HEAD + 1 + X] = (uint8_t)(p >> 8);
      break;
    case FXOP_LOOP_END:                                            // CD/2EB5: DEC; back to the count byte (the
      if (--s[BR_FX_PROG_LOOP_COUNT + X]) *pp = s[BR_FX_PROG_LOOP_HEAD + X] | (s[BR_FX_PROG_LOOP_HEAD + 1 + X] << 8);   //   post-INY steps over it) or DEY so
      else *pp = (int)p - 1;                                       //   the post-INY lands right after the 84
      return 0;
    case FXOP_PALETTE_ANIM: {                                      // CD/29E3: an objslot spawn, 7 operands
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
    case FXOP_MOSAIC: {                                            // CD/2EF7: the MOSAIC shadow $BE9A
      int v = PB(0), lo = (v >> 4) & 0x0F, hi = (s[BR_MOSAIC] >> 4) & 0x0F;   // D2EF7-2F10: the new low nibble, the old high
      if (!(v & 0x80)) { hi += v & 0x0F; if (hi & 0xF0) hi = 0x0F; }       // D2F05-2F1F: add, saturate at F
      else             { hi -= v & 0x0F; if (hi & 0xF0) hi = 0; }          // D2F29-2F42: subtract, floor at 0
      s[BR_MOSAIC] = (uint8_t)((hi << 4) | lo);                              // D2F44-2F4A
      break; }
    case FXOP_SOUND:                                               // CD/1923: `$CD24 = [$40] / $CD25 = 0080 / INC $CD23`
      s[BR_SFX_STAGED + 1] = PB(0); s[BR_SFX_STAGED + 2] = 0x80; s[BR_SFX_STAGED + 3] = 0x00; s[BR_SFX_STAGED]++;
      break;
    case FXOP_EFFECT_LOCK: s[BR_EFFECT_LOCK] = PB(0); break;               // CD/18C2
    case FXOP_FREEZE_SPRITES: *pp = (int)battleFxOpDE(h, rom, p); break;  // CD/1918 $CD29 (-> $A028)
    case FXOP_BLOCK_QUADRANT: *pp = (int)battleFxOpB7(h, rom, p); break;  // CD/1F4D $CA16
    case FXOP_LINE_WAVE: *pp = (int)battleFxOp8F(h, rom, p); break;  // CD/253B the line wave
    case FXOP_HALF_PLANE: *pp = (int)battleFxOp97(h, rom, X, p); break;  // CD/30BE the rotating half-plane
    case FXOP_FLIP_SPRITE_PALETTES: *pp = (int)battleFxOpC9(h, p); break;  // CD/1B78 OBJ palettes n <-> n^4
    case FXOP_OFFSET_Y_TO_ENEMY: {                                 // CD/1B9F `LDA #6F / SEC / SBC $1D26 / TAX / STX $45 /
      unsigned d = (0x6F - s[BR_FOOT_Y + 3]) & 0xFF;                      //   JMP CD/2E13`: the slot's word `$CA60,X` += 6F - the
      unsigned w = (s[BR_FX_PROG_OFFSET_Y + X] | (s[BR_FX_PROG_OFFSET_Y + 1 + X] << 8)) + d;     //   first enemy's Y (`LDX $43 / REP #21 / ADC $45`); one
      s[BR_FX_PROG_OFFSET_Y + X] = (uint8_t)w; s[BR_FX_PROG_OFFSET_Y + 1 + X] = (uint8_t)(w >> 8);   // operand byte passed over (no `DEC $40`)
      break; }
    case FXOP_OBJECT_Y_TO_ENEMY: {                                 // CD/1BAB: `LDA [$40] / TAX`, `$CAD6,X -= 6F - $1D26` (8 bits)
      int x = PB(0);
      s[BR_FX3D_Y + x] = (uint8_t)(s[BR_FX3D_Y + x] - ((0x6F - s[BR_FOOT_Y + 3]) & 0xFF));
      break; }
    case FXOP_OBJECT_ROCK: {                                       // CD/1BCE `C6 x a b c d e f` ($40 += 6, then the operand's own)
      // `$CAE4,X += a / $CAE6,X += b / $CAE8,X += c` (the three angles, 8 bits), then each one's CD/3C00 product with the
      // amplitude 20 / 20 / 24 (CD/1BC0: `LDY $45 / JSR CD/3C00`) plus d / e / f into `$CAF6,X / $CAF8,X / $CAFA,X`.
      int x = PB(0);
      s[BR_FX3D_VERTEX_ANGLE + x] = (uint8_t)(s[BR_FX3D_VERTEX_ANGLE + x] + PB(1));
      s[BR_FX3D_VERTEX_ANGLE + 2 + x] = (uint8_t)(s[BR_FX3D_VERTEX_ANGLE + 2 + x] + PB(2));
      s[BR_FX3D_VERTEX_ANGLE + 4 + x] = (uint8_t)(s[BR_FX3D_VERTEX_ANGLE + 4 + x] + PB(3));
      s[BR_FX3D_ROTATION + x] = (uint8_t)(battleFxTrig(rom, s[BR_FX3D_VERTEX_ANGLE + x], 0x20) + PB(4));
      s[BR_FX3D_ROTATION + 2 + x] = (uint8_t)(battleFxTrig(rom, s[BR_FX3D_VERTEX_ANGLE + 2 + x], 0x20) + PB(5));
      s[BR_FX3D_ROTATION + 4 + x] = (uint8_t)(battleFxTrig(rom, s[BR_FX3D_VERTEX_ANGLE + 4 + x], 0x24) + PB(6));
      *pp = (int)p + 6; break; }
    case FXOP_LINE_WAIT_OFF: s[BR_FX_LINE_WAIT_OFF] = PB(0); break;             // CD/1907 `LDA [$40] / STA $CD2E`
    case FXOP_SCROLL_SINES_LINE_BASE: case FXOP_SCROLL_SINES_BY_VISIT: battleFxScrollSines(s, op, PB(0)); break;  // CD/1855 `JSL D1EEC4`, CD/184B `JSL D1EFD0`
    case FXOP_SCROLL_RAMP: {                                       // CD/185A `JSL D1EEA5`: `C0 - $CD3A`, times 4 = Y; words
      int y = ((0xC0 - s[0xCD3A]) & 0xFF) << 2, v = 0;             //   0, 1, 2.. into $C15F,Y downwards (Y -= 4 to 0), then
      for (; y >= 0; y -= 4, v++) { s[0xC15F + y] = (uint8_t)v; s[0xC160 + y] = (uint8_t)(v >> 8); }   // `INC $CD3A` (16-bit)
      int w = ((s[0xCD3A] | (s[0xCD3B] << 8)) + 1) & 0xFFFF; s[0xCD3A] = (uint8_t)w; s[0xCD3B] = (uint8_t)(w >> 8);
      break; }
    case FXOP_LASTFORM_STAGE: s[BR_LASTFORM_STAGE_FORCE] = PB(0); break;            // CD/17DF `LDA [$40] / STA $CE0E`: the last form's stage
    case FXOP_LAYER_MASK: s[BR_FX_PPU_MASK] = PB(0); break;                // CD/17FF `LDA [$40] / STA $CD46`
    case FXOP_LOOP_UNTIL_RELEASE:                                  // CD/17E5 `LDA $CE10 / BNE`, else `$40 -= [$40]`; `STZ $CE10`
      if (!s[BR_FX_OP_F6_RELEASE]) *pp = (int)((p - PB(0)) & 0xFFFFu);
      s[BR_FX_OP_F6_RELEASE] = 0;
      break;
    case FXOP_BG_SWAP: s[BR_BG_SWAP_ID] = PB(0); s[BR_BG_SWAP_REQ]++; break;      // CD/180A `LDA [$40] / STA $CD45 / INC $CD44`: the era
                                                                   //   background asked of the main thread (CD/04C7)
    case FXOP_LOOP_WHILE_BG_SWAP:                                  // CD/1813 `LDA $CD44 / BEQ ->RTS`, else `$40 -= [$40]`
      if (s[BR_BG_SWAP_REQ]) *pp = (int)((p - PB(0)) & 0xFFFFu);           //   (16-bit): back while the main thread has not served it
      break;
    case FXOP_SWAP_SPRITE_COLOURS: *pp = (int)battleFxOpE1(h, p); break;  // CD/1B9A -> D1/E70A OBJ rows 1-3 <-> 5-7
    case FXOP_BLOCK_LOOP_START: case FXOP_BLOCK_LOOP_END: case FXOP_TRIANGLE_FILL: case FXOP_OBJECT_STEP: case FXOP_OBJECT_VERTICES:
    case FXOP_BEAM_ROTATED: case FXOP_SHAPE_KIND: case FXOP_INC_STORE_0F: case FXOP_PALETTE_FROM_STORE: case FXOP_CONE:
    case FXOP_KEEP_SPRITES:
      return battleFxOpsQuadTri(h, X, op, PBP(7), pp);             // (above: CD/2EC8 2EDE 2952 2717 26E0 2460 1E36 1D4D 1AB2 1937 190D)
    case FXOP_WOBBLE_AT_CENTRE: battleFxOpC4(h, X, PB(0)); break;  // CD/1C7B: the anchor wobble around (80, 87)
    case FXOP_WOBBLE_AT_POINT: battleFxOpC5(h, X, PB(0)); break;   // CD/1C63: the anchor wobble around point 0
    case FXOP_OBJECT_INIT: battleFxOpA2(s, PB(0), PB(1), PB(2), PB(3)); *pp = (int)p + 3; break;  // CD/278E, CD/27C2-27C7 $40 += 3
    case FXOP_OBJECTS_SAVE: battleFxObjBlock(s, rom, PB(0), 0); break;  // CD/2690: save the 3-D object block
    case FXOP_OBJECTS_RESTORE: battleFxObjBlock(s, rom, PB(0), 1); break;  // CD/26C0: restore it
    case FXOP_OBJECT_ROTATION_SET: battleFxOpA7(s, PB(0), PB(1), PB(2), PB(3)); *pp = (int)p + 3; break;  // CD/2660, CD/267F-2684 $40 += 3
    case FXOP_OBJECT_SCALE_STEP: s[BR_FX3D_SCALE + PB(0)] = (uint8_t)(s[BR_FX3D_SCALE + PB(0)] + PB(1)); *pp = (int)p + 1; break;  // CD/20D8 CLC/ADC, $40 += 1
    case FXOP_PALETTE: s[BR_FX_PALETTE_ID] = s[BR_FX_PALETTE_ID + 1] = PB(0); battleFxPalReload(h); break;  // CD/1F3C `STA $CA95 / $CA96 / JMP CD/1004`
    case FXOP_RANDOM_DRIFT: battleFxOpD7(h, X, PB(0)); break;      // CD/19E5: step the point by the slot's random steps
    case FXOP_OBJECT_STEP_3D: battleFxOpA8(h, PBP(9)); *pp = (int)p + 8; break;  // CD/27CA: object stepped + rotated, CD/283F $40 += 8
    case FXOP_OBJECT_ROTATION_STEP: battleFxOpBC(s, PBP(4)); *pp = (int)p + 4; break;  // CD/1E45: rotation steps, CD/1E73-1E79 $40 += 4
    case FXOP_MODEL_SPIN: battleFxOpBA(h, PB(0)); break;           // CD/1E91: spin model o<<4, drawn into window o&1
    case FXOP_MODEL_DRAW: {                                        // CD/1E7C: object o&1 around model o<<4 (`ASL` x4 -> $4F),
      int o = PB(0);                                               //   `$51 := $CAD8,X`, no rotation step; JMP CD/1EAA (the spin)
      s[0x4F] = (uint8_t)(o << 4); s[0x51] = s[BR_FX3D_Z + (o & 1)];
      battleFxSpin(h, o & 1, o);
      break; }
    case FXOP_MODEL_DRAW_20: battleFxOpBE(h, PB(0)); break;        // CD/1E27: spin model 20, drawn into window o&1
    case FXOP_BACKDROP_COLOUR:                                     // CD/1864 `REP #20 / LDA [$40] / STA $2000 / STA $2200 /
      s[BR_CGRAM_BASE] = s[BR_CGRAM_LIVE] = PB(0); s[BR_CGRAM_BASE + 1] = s[BR_CGRAM_LIVE + 1] = PB(1);   //   INC $40`: colour 0 of both pages := the word
      *pp = (int)p + 1; break;
    case FXOP_COPY_COLOUR: {                                       // CD/17BE `F8 a b`: colour b := colour a, each page its own
      int from = PB(0) * 2, to = PB(1) * 2;                        //   ($2000,X -> $2000,Y; $2200,X -> $2200,Y), `INC $40`
      for (int k = 0; k < 2; k++) { s[BR_CGRAM_BASE + to + k] = s[BR_CGRAM_BASE + from + k]; s[BR_CGRAM_LIVE + to + k] = s[BR_CGRAM_LIVE + from + k]; }
      *pp = (int)p + 1; break; }
    case FXOP_TRIANGLE_CENTRE: battleFxOpAD(s, PB(0)); break;      // CD/21C0: object b's centre, its scale := FF
    case FXOP_TRIANGLE_FILL_SCALED: battleFxTriScaled(h, PB(0)); break;  // CD/2173: object b&1's triangle about its centre, filled
    case FXOP_TRIANGLE_FROM_POINTS_2: battleFxOpDD(s, PB(0)); break;  // CD/191E: object b's triangle := the script's three points
    case FXOP_TRIANGLE_FROM_PARTY: battleFxOpAF(h, PB(0)); break;  // CD/20F3: object b's triangle := the three PC feet
    case FXOP_TRIANGLE_FROM_POINTS: battleFxTriFrom(s, PB(0), 0x5DA0, 0x5DA2, 0x5DA4, 0x5DA1, 0x5DA3, 0x5DA5); break;  // CD/18DF
    case FXOP_WEDGE_FILL: battleFxOpB8(h, PB(0)); break;           // CD/1F47 -> CD/3924: the wedge fill of object b
    case FXOP_SCROLL_WAVE_TABLE: battleFxOpB3(h); break;           // CD/1FC8: the per-line BG3 scroll table
    case FXOP_JUMP_TABLE_LOW: case FXOP_JUMP_TABLE_HIGH: case FXOP_RADIUS_GROW: case FXOP_RADIUS_SHRINK:
    case FXOP_LOOP_UNTIL_RADIUS_ZERO: case FXOP_LOOP_UNTIL_RADIUS_FULL: case FXOP_ANCHOR_JITTER: case FXOP_BG3_SPLIT_SHIFT:
    case FXOP_BAND_GROW: case FXOP_BAND_INSET: case FXOP_SCROLL_SINES_BY_FRAME: case FXOP_POINT_BAND_GROW:
    case FXOP_RADIUS_FROM_STORE: case FXOP_SWAYING_BEAM:
      return battleFxOpsMisc(h, X, op, pp);                        // (above: CD/1ACB 1ABE 1A9C 1A8B 1A7A 1A66 1913 187E 1874 1879 185F 1850 182A 1805)
    default: return 1;
  }
  #undef PB
  #undef PBP
  return 0;
}

// A line of the arena past the screen (a mod: the display's picture, field_tall.c fieldTallRows; the lines a held picture shows
// above the SNES's first, field_bcompose.c), W wide, the view's column 0 at x0: `line` < 0 above, >= 224 below, counted on from
// the arena row nearest that edge; a line of the screen is the sides' (CtBattleFxWideLine). 0 when the frame has no effect
// layer, no row is the arena's or the line's registers leave the arena as it is.
int CtBattleFxBandLine(CtBattleFxLine* c, int W, const CtFrameFight* F, const CtBattleHost* h, int x0, int line) {
  if (!h || !F->fx) return 0;
  if (line >= 0 && line < CT_FIGHT_LINES) return CtBattleFxWideLine(c, W, F, h, x0, line);
  const int edge = line >= 0, past = edge ? line - CT_FIGHT_LINES : -1 - line, k = past < CT_FIGHT_PAST ? past : CT_FIGHT_PAST - 1;
  if (!F->edgeOn[edge]) return 0;
  const CtFrameFightRegs* R = edge ? &F->under[k] : &F->over[k];   // (`c` keeps it)
  if (btFxAloneNone(R) || !btFxLineOf(c, h, W, x0, 1, line, R, 1)) return 0;
  memset(c->have, 0, sizeof c->have); return 1;
}
