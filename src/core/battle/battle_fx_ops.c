// battle_fx_ops.c -- the effect program (bank CD): what each of its instructions does, and the backgrounds it swaps.
#include <stdlib.h>
#include <string.h>
#include "fx_ops.h"
#include "battle_ram.h"
#include "romview.h"
#include "battle_fxwide.h"
#include "lz.h"          // ct_lz_decompress: the effect sheets and the swapped backgrounds
#include "battle_module.h"
#include "battle_fx_priv.h"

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
  long b = ((s[BR_NMI_FRAME_COUNT] & 1) ? BR_FX_LINE_BUFFER_B : BR_FX_LINE_BUFFER_A) + pair * 2;
  for (long x = 0; x < 0x380; x += 4) { s[b + x] = 0xFF; s[b + x + 1] = 0x00; }
  btFxSidesDrop(s, pair, 0);
}
// Program op 88 03 (CD/29DA -> D1/FBD2[3] = D1/FBDA): FC38's twin with `LDA #FF00`, the W1 pair of the buffer being
// drawn set to `00 FF` on lines 0-223 (window 1 covering the whole line). No PC action's program reaches it; ct
// --sweepfxops grades it against the ROM routine on seeded WRAM.
static void battleFxWinPairFull(uint8_t* s) {
  long b = (s[BR_NMI_FRAME_COUNT] & 1) ? BR_FX_LINE_BUFFER_B : BR_FX_LINE_BUFFER_A;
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
  if (!(s[BR_NMI_FRAME_COUNT] & 3)) s[BR_FX_WOBBLE_STEP]++;                                 // CD/1C83-1C89
  int c = s[BR_FX_WOBBLE_STEP];                                               // CD/1C8C-1C96
  s[0x49] = s[0x4A] = s[0x4C] = (uint8_t)c; s[0x4B] = (uint8_t)(c << 1);
  if (b == 0) {                                                    // CD/1C98 LDA [$40] / BNE
    int t = ROM_FX_WOBBLE_ROWS;                                              // CD/1C9C JSR CD/1CBF (row 0)
    s[0x49] = CtRomByte(rom, 0x400000L, (long)(t)); s[0x4A] = CtRomByte(rom, 0x400000L, (long)(t + 1)); s[0x4B] = CtRomByte(rom, 0x400000L, (long)(t + 2)); s[0x4C] = CtRomByte(rom, 0x400000L, (long)(t + 3));
  }
  battleFxWobbleBody(s, rom, X, s[0x49], s[0x4A], s[0x4B], s[0x4C], 0x80, 0x87);   // CD/1CA1 JSR CD/1CD5
  if (s[BR_NMI_FRAME_COUNT] & 1) {                                               // CD/1CA4-1CBB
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
      int t = a + s[BR_NMI_FRAME_COUNT] + c; c = t >> 8;                         // CD/0B16 ADC $7C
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
      s[0x47] = (uint8_t)(s[BR_NMI_FRAME_COUNT] << 1); s[0x48] = 0;              // D1/EFE3-EFE7 LDA $7C / ASL A / TAX / STX $47
      s[0x45] = (uint8_t)(s[BR_NMI_FRAME_COUNT] << 2); s[0x46] = 0;              // D1/EFE9-EFEB ASL A / TAX / STX $45
      s[BR_FX_LINES_STEP] = (uint8_t)(s[BR_FX_LINES_STEP] + MB(0));                    // D1/EFED-EFF3 CLC / ADC [$40]
      r = (0x60 - s[BR_FX_LINES_STEP]) & 0xFF; s[0x4B] = s[0x4D] = (uint8_t)r;   // D1/EFF6-EFFE
      unsigned cx = (unsigned)(s[BR_FX_PROG_ANCHOR_X] | (s[BR_FX_PROG_ANCHOR_X + 1] << 8)) + (unsigned)(s[BR_FX_PROG_OFFSET_X] | (s[BR_FX_PROG_OFFSET_X + 1] << 8));   // D1/F002-F009
      unsigned cy = (unsigned)(s[BR_FX_PROG_ANCHOR_Y] | (s[BR_FX_PROG_ANCHOR_Y + 1] << 8)) + (unsigned)(s[BR_FX_PROG_OFFSET_Y] | (s[BR_FX_PROG_OFFSET_Y + 1] << 8));   // D1/F00B-F012
      s[0x4F] = (uint8_t)cx; s[0x50] = (uint8_t)(cx >> 8); s[0x51] = (uint8_t)cy; s[0x52] = (uint8_t)(cy >> 8);
      for (unsigned y = 0; y != 0x350; y += 8) {                   // D1/F017 TAY .. F078 CPY #0350 / BNE
        for (int k = 0; k < 2; k++) {                              // x from $47 (F019-F05D -> F07E), y from $45 (-> F0E9)
          int ang = k ? s[0x45] : s[0x47];
          int hi = ((unsigned)CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + ang)) * (unsigned)r) >> 8;   // STA $4202 / $4203 / LDA $4217
          if (ang & 0x80) hi = (-hi) & 0xFF;                       // EOR #FF / INC A
          unsigned v = (unsigned)((hi & 0x80) ? (0xFF00 | hi) : hi) + (k ? cy : cx);   // BPL / ORA #FF00 / ADC $4F|$51
          long o = BR_FX_LINE_ABOVE_A + (long)y + (k ? 2 : 0);                 // STA $C15D,Y / $C161,Y (x), $C15F,Y / $C163,Y (y)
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
      long base = (s[BR_NMI_FRAME_COUNT] & 1) ? BR_FX_LINE_BUFFER_B : BR_FX_LINE_BUFFER_A;                 // D1/FBA4-FBA9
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
      int t = b2 + s[BR_NMI_FRAME_COUNT] + 1;                                    // D1/F483 -> F474
      int a = (CtRomByte(rom, 0x400000L, (long)(ROM_FIELD_RNG_TBL + (t & 0xFF))) & b2) + b0;        // D1/F486-F489
      s[0x45] = (uint8_t)a;
      t = (a & 0xFF) + s[BR_NMI_FRAME_COUNT] + (a >> 8);                         // D1/F490 -> F474, the carry of F489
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
      long odd = s[BR_NMI_FRAME_COUNT] & 1;
      btFxSidesForget(s, MB(0) != 0);
      if (MB(0) == 0) {
        int l = s[BR_ASC_BOUND_POINT] - s[BR_FX_LINES_STEP], r = s[BR_ASC_BOUND_POINT] + s[BR_FX_LINES_STEP];  // D1/EDD1-EDE8
        if (l < 0) l = 0;
        if (r > 0xFF) r = 0xFF;
        s[0x45] = (uint8_t)l; s[0x46] = (uint8_t)r;
        if (s[BR_FX_LINES_STEP] < 8) s[BR_FX_LINES_STEP]++;                            // D1/EDEA-EDF1
        long base = odd ? BR_FX_LINE_BUFFER_B : BR_FX_LINE_BUFFER_A;                         // D1/EDFF-EE2D
        for (int k = 0; k < 4; k++)
          for (int x = 0; x < 0xD4; x += 4) { s[base + k * 0xD4 + x] = (uint8_t)l; s[base + k * 0xD4 + x + 1] = (uint8_t)r; }
      } else {
        int l = s[BR_ASC_BOUND_POINT + 1] - s[BR_FX_LINES_STEP_2], r = s[BR_ASC_BOUND_POINT + 1] + s[BR_FX_LINES_STEP_2];  // D1/EE33-EE4E
        if (l < 0) l = 0;
        if (r > 0xFF || r >= 0xD4) r = 0xD4;
        if (s[BR_FX_LINES_STEP_2] < 9) s[BR_FX_LINES_STEP_2]++;                            // D1/EE50-EE57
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
      int n = MB(0), c = s[BR_NMI_FRAME_COUNT];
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
    memset(s + BR_FX_LINE_ABOVE_A, 0, 0x380);                                  // CD/2CDC-2CED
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
// A scroll word, byte `at` of its record, on the two lines of a pass: buffer A's records, from the line above its first.
#define TWO_LINES(at, w) do { \
    s[BR_FX_LINE_ABOVE_A + (at)] = s[BR_FX_LINE_BUFFER_A + (at)] = (uint8_t)(w); \
    s[BR_FX_LINE_ABOVE_A + 1 + (at)] = s[BR_FX_LINE_BUFFER_A + 1 + (at)] = (uint8_t)((w) >> 8); } while (0)
// Program op B3 b (CD/1FC8): a per-line scroll table in buffer A's records ($C15D.. / $C161.., 106 passes of two
// lines), two sines of CE:F48E from $7C around slot 0's anchor y; the operand is read and lost. HDMA channel 3
// ($2111/$2112) reads it under preset 87 0A. battle_fx_program_census.md, source notes.
static void battleFxOpB3(CtBattleHost* h) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  unsigned b49 = ((unsigned)(s[BR_FX_PROG_ANCHOR_Y] | (s[BR_FX_PROG_ANCHOR_Y + 1] << 8)) + (unsigned)(s[BR_FX_PROG_OFFSET_Y] | (s[BR_FX_PROG_OFFSET_Y + 1] << 8))) & 0xFFFF;   // CD/1FCC-1FD5
  s[0x49] = (uint8_t)b49; s[0x4A] = (uint8_t)(b49 >> 8);
  int a45 = s[BR_NMI_FRAME_COUNT], a47 = (s[BR_NMI_FRAME_COUNT] << 2) & 0xFF;                  // CD/1FDA-1FE2
  s[0x46] = 0; s[0x48] = 0;                                        // (the 16-bit STX $45 / STX $47)
  for (unsigned y = 0; y != 0x350; y += 8) {                       // CD/1FE6-2048
    int a = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + a47)) * 0x32) >> 8;              // CD/1FEB-1FFC / 2015-2026
    if (a47 & 0x80) a = (0 - a) & 0xFF;                            // CD/2000-2002
    unsigned w = (a & 0x80) ? (0xFF00u | (unsigned)a) : (unsigned)a;   // CD/204B-2052 / 2081-2083
    TWO_LINES(y, w);      // X
    int c = (CtRomByte(rom, 0x400000L, (long)(ROM_FX_TRIG_TBL + a45)) * 0x0F) >> 8;              // CD/205B-206A / 208B-209A
    if (a45 & 0x80) c = (0 - c) & 0xFF;                            // CD/2008-200E
    int d = (c + 0x20) & 0xFF;                                     // CD/20B1-20B2
    w = (((d & 0x80) ? (0xFF00u | (unsigned)d) : (unsigned)d) + b49) & 0xFFFF;   // CD/20B6-20BB / 20C6-20C8
    TWO_LINES(2 + y, w);  // Y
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
    if (gBgSwap.st[gBgSwap.step].off == 0) memcpy(s + BR_FX_PAGES, gBgSwapPkt[k], k < 4 ? 0x1000 : 0x800);   // C3/0002 -> $7E:D000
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
  if (s[BR_LASTFORM_BG2_STILL]) memset(s + BR_LASTFORM_BG2_SCROLL_REC, 0, 0x80);                      // CE/E193-E19F
  else { int o = ((s[BR_LASTFORM_BG2_STEP] >> 2) & 0x1F) * 4; s[BR_LASTFORM_BG2_STEP]++;       // CE/E1A6-E1BF
    for (int k = 0; k < 0x80; k++) s[BR_LASTFORM_BG2_SCROLL_REC + k] = RB1(ROM_LASTFORM_TABLE_0EE08E + o + k); }
  if (s[BR_NMI_FRAME_COUNT] & s[BR_LASTFORM_FRAME_MASK]) return;                                 // CD/097E-0983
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
  memcpy(s + BR_LASTFORM_FADE_COLOURS_AGAIN, s + BR_LASTFORM_FADE_COLOURS, 0x1C);                            // D1/EB06-EB15
  for (int k = 0; k < 3; k++) {                                    // D1/EB1A-EB48
    int v = RB1(ROM_LASTFORM_COLOUR_ROTATE + k * 14 + s[BR_LASTFORM_ROW_PHASE]);
    int a = s[BR_FX_OP_F6_RELEASE] ? v : (0x0E - v) & 0xFF;
    for (int i = 0; i < 0x1C; i++) s[BR_CGRAM_BASE + 0xA2 + k * 0x20 + i] = s[BR_CGRAM_LIVE + 0xA2 + k * 0x20 + i] = s[(BR_LASTFORM_FADE_COLOURS + a * 2 + i) & 0xFFFF];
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
  int odd = s[BR_NMI_FRAME_COUNT] & 1;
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
  if (op == FXOP_SCROLL_SINES_BY_VISIT) { i47 = ((s[BR_FX_LINES_STEP_2] + 0xA8) << 1) & 0xFF; i45 = (i47 << 1) & 0xFF; s[BR_FX_LINES_STEP_2]++; }
  else if (op == FXOP_SCROLL_SINES_BY_FRAME) { i47 = (s[BR_NMI_FRAME_COUNT] << 1) & 0xFF; i45 = (i47 << 1) & 0xFF; }
  else { i45 = (s[BR_NMI_FRAME_COUNT] << 2) & 0xFF; i47 = (s[BR_NMI_FRAME_COUNT] << 1) & 0xFF; }
  s[BR_FX_LINES_STEP] = (uint8_t)(s[BR_FX_LINES_STEP] + arg);
  int a4b = (0x60 - s[BR_FX_LINES_STEP]) & 0xFF, a4d = op == FXOP_SCROLL_SINES_LINE_BASE ? a4b >> 1 : a4b;
  int b4f = ((s[BR_FX_PROG_ANCHOR_X] | (s[BR_FX_PROG_ANCHOR_X + 1] << 8)) + (s[BR_FX_PROG_OFFSET_X] | (s[BR_FX_PROG_OFFSET_X + 1] << 8))) & 0xFFFF;
  int b51 = ((s[BR_FX_PROG_ANCHOR_Y] | (s[BR_FX_PROG_ANCHOR_Y + 1] << 8)) + (s[BR_FX_PROG_OFFSET_Y] | (s[BR_FX_PROG_OFFSET_Y + 1] << 8))) & 0xFFFF;
  for (int y = 0; y < 0x350; y += 8) {                             // D1/EF63: a line's sign-extended store
    int v = (CtRomByte(rom, 0x400000L, (long)((int)ROM_FX_TRIG_TBL + i47)) * a4b) >> 8;
    if (i47 & 0x80) v = (-v) & 0xFF;
    int base = op == FXOP_SCROLL_SINES_LINE_BASE ? (s[BR_FX_LINE_BASE + y] | (s[BR_FX_LINE_BASE + 1 + y] << 8)) : b4f;
    int w = ((v & 0x80 ? v | 0xFF00 : v) + base) & 0xFFFF;
    TWO_LINES(y, w);      // X
    v = (CtRomByte(rom, 0x400000L, (long)((int)ROM_FX_TRIG_TBL + i45)) * a4d) >> 8;
    if (i45 & 0x80) v = (-v) & 0xFF;
    w = ((v & 0x80 ? v | 0xFF00 : v) + b51) & 0xFFFF;
    TWO_LINES(2 + y, w);  // Y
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
          int x = CtRomByte(rom, 0x400000L, (long)(ROM_FIELD_RNG_TBL + s[BR_FX_LINES_STEP_2])) << 2; s[BR_FX_LINES_STEP_2]++;   // picked line's $E500,X -= 0010
          int w = ((s[BR_FX_LINE_PICKS + x] | (s[BR_FX_LINE_PICKS + 1 + x] << 8)) + 1) & 0xFFFF; s[BR_FX_LINE_PICKS + x] = (uint8_t)w; s[BR_FX_LINE_PICKS + 1 + x] = (uint8_t)(w >> 8);
        }
        for (int x = 0; x < 0x350; x += 4)
          if (s[BR_FX_LINE_PICKS + x] | s[BR_FX_LINE_PICKS + 1 + x]) {
            int w = ((s[BR_FX_LINE_BASE + x] | (s[BR_FX_LINE_BASE + 1 + x] << 8)) - 0x10) & 0xFFFF; s[BR_FX_LINE_BASE + x] = (uint8_t)w; s[BR_FX_LINE_BASE + 1 + x] = (uint8_t)(w >> 8);
          }
        break; }
      if (PB(0) == FXOP_MISC_WHITEN_BG_AND_SPRITES) {              // CD/2A9C `JSL D1E899`: the words $2040-$20FF, $2120-$217F
        for (int x = 0; x < 0xC0; x += 2) { s[BR_CGRAM_BASE + 0x40 + x] = s[BR_CGRAM_LIVE + 0x40 + x] = 0xFF; s[BR_CGRAM_BASE + 0x41 + x] = s[BR_CGRAM_LIVE + 0x41 + x] = 0x7F; }   // and
        for (int x = 0; x < 0x60; x += 2) { s[BR_CGRAM_BASE + 0x120 + x] = s[BR_CGRAM_LIVE + 0x120 + x] = 0xFF; s[BR_CGRAM_BASE + 0x121 + x] = s[BR_CGRAM_LIVE + 0x121 + x] = 0x7F; }   // their
        break; }                                                   //   live copies := 7FFF
      if (PB(0) == FXOP_MISC_WHITEN_SPRITES) {                     // CD/2A97 `JSL D1E8C1`: $21A0-$21FF and $23A0.. := 7FFF
        for (int x = 0; x < 0x60; x += 2) { s[BR_CGRAM_BASE + 0x1A0 + x] = s[BR_CGRAM_LIVE + 0x1A0 + x] = 0xFF; s[BR_CGRAM_BASE + 0x1A1 + x] = s[BR_CGRAM_LIVE + 0x1A1 + x] = 0x7F; }
        break; }
      if (PB(0) == FXOP_MISC_BG_ROWS_MOVE) {                       // CD/2AA5 `JSL D1E91A`: rows $2040.. move to $20A0 / $22A0 and
        for (int x = 0; x < 0x60; x++) { s[BR_CGRAM_BASE + 0xA0 + x] = s[BR_CGRAM_LIVE + 0xA0 + x] = s[BR_CGRAM_BASE + 0x40 + x]; s[BR_CGRAM_BASE + 0x40 + x] = s[BR_CGRAM_LIVE + 0x40 + x] = 0; }   // clear;
        for (int x = 0; x < 0x24; x++) s[BR_OBJSLOT_REC + x] = s[BR_OBJSLOT_REC + 0x24 + x];   // the records $0544.. back to $0520.., dst + 30, mode 30
        s[BR_OBJSLOT_REC + 1] = (uint8_t)(s[BR_OBJSLOT_REC + 1] + 0x30); s[BR_OBJSLOT_REC + 0xD] = (uint8_t)(s[BR_OBJSLOT_REC + 0xD] + 0x30); s[BR_OBJSLOT_REC + 0x19] = (uint8_t)(s[BR_OBJSLOT_REC + 0x19] + 0x30);
        s[BR_OBJSLOT_REC] = s[BR_OBJSLOT_REC + 0xC] = s[BR_OBJSLOT_REC + 0x18] = s[BR_OBJSLOT_MODE_SAVED] = s[BR_OBJSLOT_MODE_SAVED + 1] = s[BR_OBJSLOT_MODE_SAVED + 2] = 0x30;
        s[BR_OBJSLOT_MODE_SAVED + 3] = s[BR_OBJSLOT_MODE_SAVED + 4] = s[BR_OBJSLOT_MODE_SAVED + 5] = 0; s[BR_LASTFORM_BG2_STILL] = 0; s[BR_EFFECT_LOCK_LATCH]++;
        break; }
      if (PB(0) == FXOP_MISC_BG_ROWS_LOAD) {                       // CD/2AAA `JSL D1E984`: `INC $CDC8 / INC $CE0F`, D0:FD00's 0x60
        s[BR_LASTFORM_BG2_STILL]++; s[BR_VRAM_POST_WIDE]++;                                  //   bytes to $2040 / $2240, the records $0520.. to $0544.. with
        for (int x = 0; x < 0x60; x++) s[BR_CGRAM_BASE + 0x40 + x] = s[BR_CGRAM_LIVE + 0x40 + x] = CtRomByte(rom, 0x400000L, (long)(ROM_BG_COLOURS_10FD00 + x));   // dst - 30,
        for (int x = 0; x < 0x24; x++) s[BR_OBJSLOT_REC + 0x24 + x] = s[BR_OBJSLOT_REC + x];   // +4 := 0100, mode 30
        s[BR_OBJSLOT_REC + 0x25] = (uint8_t)(s[BR_OBJSLOT_REC + 0x25] - 0x30); s[BR_OBJSLOT_REC + 0x31] = (uint8_t)(s[BR_OBJSLOT_REC + 0x31] - 0x30); s[BR_OBJSLOT_REC + 0x3D] = (uint8_t)(s[BR_OBJSLOT_REC + 0x3D] - 0x30);
        s[BR_OBJSLOT_REC + 0x28] = s[BR_OBJSLOT_REC + 0x34] = s[BR_OBJSLOT_REC + 0x40] = 0x00; s[BR_OBJSLOT_REC + 0x29] = s[BR_OBJSLOT_REC + 0x35] = s[BR_OBJSLOT_REC + 0x41] = 0x01;
        s[BR_OBJSLOT_REC + 0x24] = s[BR_OBJSLOT_REC + 0x30] = s[BR_OBJSLOT_REC + 0x3C] = s[BR_OBJSLOT_MODE_SAVED + 3] = s[BR_OBJSLOT_MODE_SAVED + 4] = s[BR_OBJSLOT_MODE_SAVED + 5] = 0x30;
        s[BR_EFFECT_LOCK_LATCH]++;
        break; }
      if (PB(0) == FXOP_MISC_RELEASE) { s[BR_FX_OP_F6_RELEASE]++; break; }      // CD/2AA1 `INC $CE10`
      if (PB(0) == FXOP_MISC_LINE_BASES_CLEAR) { memset(s + BR_FX_LINE_BASE, 0, 0x6A0); break; }  // CD/2AEF: `STZ $E500,X / STZ $E502,X` to $06A0
      if (PB(0) == FXOP_MISC_SCROLL_SINES_RESET) { s[BR_FX_LINES_STEP] = 0x60; s[BR_FX_LINES_STEP_2] = 0; s[BR_NMI_FRAME_COUNT] = 0x40; s[BR_NMI_FRAME_COUNT + 1] = 0; break; }  // CD/2B05 `LDX #0060 / STX $CD3A / LDX #0040 / STX $7C`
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
        for (int k = 0; k <= 0x1AF; k++) s[BR_OAM_MIRROR + 128 * 4 - 1 - k] = s[BR_OAM_MIRROR + 112 * 4 - 1 - k];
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
      int y = ((0xC0 - s[BR_FX_LINES_STEP]) & 0xFF) << 2, v = 0;             //   0, 1, 2.. into $C15F,Y downwards (Y -= 4 to 0), then
      for (; y >= 0; y -= 4, v++) { s[BR_SCROLL_Y(BR_FX_LINE_ABOVE_A, 0) + y] = (uint8_t)v; s[BR_SCROLL_Y(BR_FX_LINE_ABOVE_A, 0) + y + 1] = (uint8_t)(v >> 8); }   // `INC $CD3A` (16-bit)
      int w = ((s[BR_FX_LINES_STEP] | (s[BR_FX_LINES_STEP_2] << 8)) + 1) & 0xFFFF; s[BR_FX_LINES_STEP] = (uint8_t)w; s[BR_FX_LINES_STEP_2] = (uint8_t)(w >> 8);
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
