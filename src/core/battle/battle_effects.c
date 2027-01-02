// battle_effects.c -- the battle's effects around their program: the sprites' sheets and frames, the load, the palettes, the
// screen shake and the per-line scroll records.
#include <stdlib.h>
#include <string.h>
#include "battle_ram.h"
#include "romview.h"
#include "lz.h"          // ct_lz_decompress: the effect sheets and the swapped backgrounds
#include "battle_module.h"
#include "battle_fx_priv.h"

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
void battleFxObjSheetBuild(CtBattleHost* h, int X) {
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
    memcpy(h->fxObjChr + vb, s + BR_FX_SHEET_BUFFER, 0x400);                   // CD/3ED2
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
  size_t n = ct_lz_decompress_bounded(rom, (size_t)rl, s + BR_FX_SHEET_BUFFER, 0x10000 - BR_FX_SHEET_BUFFER - 2, (size_t)ROM_BANK_D1 + (size_t)src);
  s[BR_LZ_OUTPUT_LENGTH] = (uint8_t)n; s[BR_LZ_OUTPUT_LENGTH + 1] = (uint8_t)(n >> 8);            // C3/08A6-08AA
  s[BR_FX_SHEET_BUFFER + n] = 0; s[BR_FX_SHEET_BUFFER + n + 1] = 0;                            // C1/4884-488A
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
    int hdr = s[(BR_FX_SHEET_BUFFER + a652) & 0xFFFF];
    if (!hdr) break;                                               // C1/4967 BNE / JMP C1/49FE
    int rows = hdr & 0x0F;
    a652++;
    for (int r = 0; r < rows; r++) s[BR_FX_FRAME_ROW_MASK + r] = s[(BR_FX_SHEET_BUFFER + a652++) & 0xFFFF];   // C1/497E-4988
    for (int r = 0; r < rows; r++)
      for (int c = 0; c < 8; c++) {
        int m = s[BR_FX_FRAME_ROW_MASK + r];
        s[BR_FX_FRAME_ROW_MASK + r] = (uint8_t)(m << 1);                         // C1/4997-499B
        if (!(m & 0x80)) continue;
        if (0x4503 + y < 0x10000) {
          s[BR_FX_FRAME_TABLE + 2 + y] = s[(BR_FX_SHEET_BUFFER + a652) & 0xFFFF];
          s[BR_FX_FRAME_TABLE + 3 + y] = (uint8_t)(s[(BR_FX_SHEET_BUFFER + a652 + 1) & 0xFFFF] | s[BR_OBJ_PRIORITY_BASE]);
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
    s[o + 1] = CtRomByte(rom, 0x400000L, (long)(ROM_FIELD_RNG_TBL + ((a + s[BR_NMI_FRAME_COUNT] + 1) & 0xFF)));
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
int gBattleFxBg3Placed;
int gBattleFxBg3At[2];                // ...and the program's own offset of the layer, x and y
void battleScrollFill(CtBattleHost* h) {
  uint8_t* s = h->mem;
  memcpy(gArenaFillWords, s + BR_BATTLE_SCROLL, sizeof gArenaFillWords); gArenaFillMem = s;
  #define W(a) ((unsigned)(s[a] | (s[(a) + 1] << 8)))
  int var = s[BR_SCROLL_REFILL_MODE] & 3;
  #define LAYER_X(k) (W(BR_SCROLL_X(BR_BATTLE_SCROLL, k)) + W(BR_SCROLL_X(BR_SHAKE_OFFSET, k)))   // BG1, BG2, BG3: the layer's place and the shake
  #define LAYER_Y(k) (W(BR_SCROLL_Y(BR_BATTLE_SCROLL, k)) + W(BR_SCROLL_Y(BR_SHAKE_OFFSET, k)))
  unsigned v45 = (LAYER_X(0) + W(BR_SCROLL_X(BR_BG1_EXTRA_SCROLL, 0))) & 0xFFFF, v47 = (LAYER_Y(0) + W(BR_SCROLL_Y(BR_BG1_EXTRA_SCROLL, 0))) & 0xFFFF;
  unsigned v49 = LAYER_X(1) & 0xFFFF, v4B = LAYER_Y(1) & 0xFFFF;
  unsigned v4D, v4F;
  if (var == 0) { v4D = LAYER_X(2) & 0xFFFF; v4F = LAYER_Y(2) & 0xFFFF; }   // CD/06F4-0704
  else { v4D = (W(BR_FX_PROG_ANCHOR_X) + W(BR_FX_PROG_OFFSET_X) + W(BR_SCROLL_X(BR_SHAKE_OFFSET, 2))) & 0xFFFF;
         v4F = (W(BR_FX_PROG_ANCHOR_Y) + W(BR_FX_PROG_OFFSET_Y) + W(BR_SCROLL_Y(BR_SHAKE_OFFSET, 2))) & 0xFFFF;      // CD/079C-07B4
         if (W(BR_FX_PROG_ANCHOR_X) || (W(BR_FX_PROG_OFFSET_X) & 0xFF)) gBattleFxBg3Placed = 1; }
  gBattleFxBg3At[0] = (int16_t)(v4D - W(BR_SCROLL_X(BR_SHAKE_OFFSET, 2))); gBattleFxBg3At[1] = (int16_t)(v4F - W(BR_SCROLL_Y(BR_SHAKE_OFFSET, 2)));
  #undef LAYER_X
  #undef LAYER_Y
  #define PUT(a, v) do { s[a] = (uint8_t)(v); s[(a) + 1] = (uint8_t)((v) >> 8); } while (0)
  // Note: every variant leaves the six words in the direct page ($45..$4F, 16-bit), and they outlive the NMI (D1/E7A9
  // saves and restores only $00-$2A): the program runner, later in the same service, meets $46 as the high byte of op
  // D7's 16-bit step.
  PUT(0x45, v45); PUT(0x47, v47); PUT(0x49, v49); PUT(0x4B, v4B); PUT(0x4D, v4D); PUT(0x4F, v4F);
  if (var < 2) {
    for (int X = 0; X < 4 * 32; X += 4) {                           // CD/0706-0764
      PUT(BR_SCROLL_X(BR_ARENA_BG1_SCROLL_REC, 0) + X, v45); PUT(BR_SCROLL_Y(BR_ARENA_BG1_SCROLL_REC, 0) + X, v47);
      PUT(BR_SCROLL_X(BR_ARENA_BG2_SCROLL_REC, 0) + X, v49); PUT(BR_SCROLL_Y(BR_ARENA_BG2_SCROLL_REC, 0) + X, v4B);
      PUT(BR_SCROLL_X(BR_ARENA_BG3_SCROLL_REC, 0) + X, v4D); PUT(BR_SCROLL_Y(BR_ARENA_BG3_SCROLL_REC, 0) + X, v4F);
    }
  } else {
    unsigned f1 = W(BR_FX_LINE_WAVE_LAYER), f2 = W(BR_FX_LINE_WAVE_LAYER + 2 * 1), f3 = W(BR_FX_LINE_WAVE_LAYER + 2 * 2);       // CD/082C-0839 -> $1A $1C $1E
    for (int X = 0; X < 4 * 32; X += 4) {                           // CD/083B-0885
      unsigned wv = W(BR_FX_LINE_WAVE + X);
      PUT(BR_SCROLL_X(BR_ARENA_BG1_SCROLL_REC, 0) + X, f1 ? (wv + v45) & 0xFFFF : v45);
      PUT(BR_SCROLL_X(BR_ARENA_BG2_SCROLL_REC, 0) + X, f2 ? (wv + v49) & 0xFFFF : v49);
      PUT(BR_SCROLL_X(BR_ARENA_BG3_SCROLL_REC, 0) + X, f3 ? (wv + v4D) & 0xFFFF : v4D);
      PUT(BR_SCROLL_Y(BR_ARENA_BG1_SCROLL_REC, 0) + X, v47); PUT(BR_SCROLL_Y(BR_ARENA_BG2_SCROLL_REC, 0) + X, v4B); PUT(BR_SCROLL_Y(BR_ARENA_BG3_SCROLL_REC, 0) + X, v4F);
    }
    if (var == 3)
      for (int X = 4 * 32; X < 4 * 64; X += 4) {                    // CD/07C0-07DA
        unsigned wv = W(BR_FX_LINE_WAVE + X);
        PUT(BR_SCROLL_X(BR_ARENA_BG3_SCROLL_REC, 0) + X, f3 ? (wv + v4D) & 0xFFFF : v4D); PUT(BR_SCROLL_Y(BR_ARENA_BG3_SCROLL_REC, 0) + X, v4F);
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
  FXH("A1A8", BR_FX_OBJ_ANIM_MODE, 8); FXH("A1B0", BR_FX_OBJ_DWELL, 8); FXH("A1B8", BR_FX_OBJ_FRAME_CURSOR, 8); FXH("A2C0", BR_FX_OBJ_FRAME, 8); FXH("A1D8", BR_FX_OBJ_SHOWN, 8);
  FXH("AB5F", BR_FX_OBJ_PRIORITY, 8); FXH("A230", BR_FX_OBJ_FACING, 8); FXH("A260", BR_FX_OBJ_FRAME_DX, 16); FXH("A270", BR_FX_OBJ_FRAME_DY, 16);
  FXH("A240", BR_FX_OBJ_X, 16); FXH("A250", BR_FX_OBJ_Y, 16);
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
  n += sprintf(b + n, " CA92=%02X 007C=%02X CA32=%02X CA35=%02X%02X", s[BR_SCROLL_REFILL_MODE], s[BR_NMI_FRAME_COUNT], s[BR_FX_PROG_ACTIVE], s[BR_FX_PROG_PTR], s[BR_FX_PROG_PTR + 1]);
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
  if (e & 0x80) { memmove(s + BR_OBJSLOT_REC + 10 * 12, s + BR_PAL_STAGE_C_REC, 0x0C); s[BR_PAL_RECORD_COMMIT] = (uint8_t)(e & 0x7F); }   // CD/0C4F-0C65 (`LDA #000B`: 12 bytes)
  else          { memmove(s + BR_OBJSLOT_REC + 8 * 12, s + BR_PAL_STAGE_A_REC, 0x18); s[BR_PAL_RECORD_COMMIT] = (uint8_t)((e & 0xFE) | held); }   // CD/0C69-0C7F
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
void battleFxPalReload(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  for (int k = 0; k < 2; k++) {
    int id = s[BR_FX_PALETTE_ID + k]; if (id == 0xFF) continue;              // CD/1009 / CD/1030 BEQ
    int base = k ? BR_CGRAM_BASE + 29 * 2 : BR_CGRAM_BASE + 25 * 2;
    for (int w = 0; w < 3; w++) {                                  // CD/1013-1024 / CD/103B-104C (Y = 0, 2, 4)
      long a = (long)ROM_FX_PAL_TBL + id * 8 + w * 2;
      s[base + w * 2] = s[base + (BR_CGRAM_LIVE - BR_CGRAM_BASE) + w * 2] = CtRomByte(rom, 0x400000L, (long)(a));
      s[base + w * 2 + 1] = s[base + (BR_CGRAM_LIVE - BR_CGRAM_BASE) + w * 2 + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));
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
  s[BR_FX_BAND_HALF_HEIGHT] = s[BR_FX_BAND_LEFT] = s[BR_FX_LINES_STEP] = s[BR_FX_LINES_STEP_2] = 0;               // CD/0EF2-0EF5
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
  if (i == 3) for (int x = 0; x < 0x20; x++) { s[BR_FX_SHEET_BUFFER + 46 * 16 + x] = 0; s[BR_FX_SHEET_BUFFER + 62 * 16 + x] = 0; }   // CD/0FB3-0FC3
  int va = CtRomByte(rom, 0x400000L, (long)(ROM_FX_SHEET_VRAM + i * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_FX_SHEET_VRAM + i * 2 + 1)) << 8);   // CD/0FC8
  long vb = (long)va * 2 - 0xA000;                                 // VRAM byte address, relative to fxBg3Chr
  if (vb >= 0 && vb + 0x400 <= (long)sizeof h->fxBg3Chr) memcpy(h->fxBg3Chr + vb, s + BR_FX_SHEET_BUFFER, 0x400);   // CD/0FDA
}
void battleFxLoadFill(CtBattleHost* h) {                    // f w+6
  uint8_t* s = h->mem;
  s[BR_FX_SHEETS_LOADED]++; s[BR_FX_SHEET_CURSOR]++;                                        // CD/0FDD / CD/0FE3 (sheet 3's), CD/0FE9 = 4
  for (long x = 0xD000; x < 0x10000; x += 2) { s[x] = 0xEE; s[x + 1] = 0x00; }   // CD/1052-107C
  memcpy(h->fxBg3Map, s + BR_FX_PAGES, 0x400);                          // CD/0FF0-0FFD: the first packet, $7E:D000 -> VRAM $7C00
}
void battleFxLoadMap2(CtBattleHost* h) {                    // f w+7: the second, $7E:D400 -> VRAM $7E00
  memcpy(h->fxBg3Map + 0x400, h->mem + BR_FX_PAGES + 2 * 0x200, 0x400);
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
            s[BR_FX_PALETTE_ID], s[BR_FX_PALETTE_ID + 1], s[BR_FX_PAGES], s[BR_FX_PAGES + 1]);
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
  memset(s + BR_FX_PROG_ACTIVE, 0, 0x60);                                     // CD/0D33-0D46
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
int battleFxTrig(const uint8_t* rom, int a, int w) {
  int t = CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + (a & 0xFF)));
  int wm = (w & 0x80) ? ((-w) & 0xFF) : (w & 0xFF);                // D3C0E-3C10 / D3C37-3C39 `EOR #FF / INC A`
  int p = (t * wm) >> 8;                                           // $4217
  int neg = ((a & 0x80) != 0) != ((w & 0x80) != 0);
  return (neg ? -p : p) & 0xFF;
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
