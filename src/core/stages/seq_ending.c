// seq_ending.c -- the ending's $C3 stage (sequence entries 10, 11, 14, 15: `FF 2A` / `FF 2B` / `FF 2E` / `FF 2F`).
//
// $7E:3043's table points all four entries at one setup, $7E:8538 (disasm/notes/sequence_table.md sec. 13). It loads the
// world's picture and the staff credits, hands the two script pages their programs (by `$0384 & 0F`) and lets them run:
// `FF 2B` (Leene's Square, scene 81) plays the credits over the world and ENDs on its own fade ($7E:34E3); `FF 2E` / `FF 2F`
// (scene 90) end on "The End" for good (page A stops on a jump-to-self with $0396 = 0; only the soft reset leaves).
// The scripts keep time with the song: `F5 n` (C3/0C2A) waits until the sound processor's port 2 shows marker n.
//
// This file is the logic (the scripts, the waits, the brightness tasks that decide the END, the setup's WRAM the logic
// reads). The picture (the mode-7 world, the credits text, the HDMA, the hooks, the render tasks, the main thread's $8930)
// is seq_endingpic.c; the inline calls (`F0 xxxx`) that only draw are handed to it.
#include "seq_ending.h"
#include "seq_endingpic.h"   // the picture, when the host draws it (io->pic)
#include "seq_racepic.h"
#include "seq_entry7.h"      // the overlay's palette fade $6439
#include "seq_entry7pic.h"   // the overlay's text drawer $64CA (the credits' pages)
#include "seq_entry6pic.h"   // the overlay's sprite lists $3A97 (the last planet)
#include "seq_entry13.h"     // entry 13, handed over
#include "seq_entry4.h"      // the overlay's stars $5777 / $579B (the star screen)
#include "ct_vm.h"           // C3/0EFA, the quad window (CtPolyQuadImage)
#include "objslot.h"
#include <string.h>
#include <stdio.h>
#include "seq_wram.h"   // CT_SEQ_W16 / CT_SEQ_W16_PUT: the WRAM word helpers
#include "seq_ram.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "field_vm.h"   // FV_QUAD_*: C3/0EFA's arguments

// The frames a song's post is still inside C3/09A4's JSL C7/0004 (`$0388` set; the NMIs run on over it: CtSeqStageSongTick).
static int s_songHold;
static int s_entry13;                       // the open stage is entry 13 (its `$0384` is 0 once "The End" stands)

static unsigned rd(const uint8_t* w, unsigned a) { return CT_SEQ_W16(w, a); }
static void wr(uint8_t* w, unsigned a, unsigned v) { CT_SEQ_W16_PUT(w, a, v); }

int CtEndingStageHas(uint8_t operand) {
  unsigned e = operand & 0x1F;
  return !(operand & 0x40) && (e == 10 || e == 11 || e == 13 || e == 14 || e == 15);
}

// The scripts' inline calls (op `F0`, C3/0C51 -> JSL $7E:37F3 -> JSR ($00F0)). Most only draw: 8790 / 87CC load the world
// (87CC is page A's first op in `FF 2B`), 9919 copies $0064 into the HDMA table ($64D6 / $64DA), 9FC8 / 9FEA set two colour
// animations ($052C.. / $0538..), 98F6 / 98FB / 9900 a palette transfer ($0360-$0366), 8DF3 / 96FB / 9702 / 9F8A the last
// screens' palettes and layers. The backdrop reloads of the last screens also reset the stage's lists, and that is logic:
// $7E:7EF8 copies 32 bytes of $D2:0000 (zeros) over the task list $0920 and $7E:7F05 16 over the hooks $0940 -- the script
// re-adds what it wants right after (`gosub $9325`) -- and they set $038C. 8CD0 is where entry 15 leaves entry 14's path.
static void endingClearTasks(uint8_t* w) { memset(w + SR_TASKS, 0, 0x20); }   // $7E:7EF8 `MVN $7E,$D2` (LDA #001F)
static void endingClearHooks(uint8_t* w) { memset(w + SR_VBLANK_HOOKS, 0, 0x10); }   // $7E:7F05 `MVN $7E,$D2` (LDA #000F)

static void endingCopies(uint8_t* w, unsigned src) {                 // 9903 (M = 16): the palette fade's request ($6439)
  wr(w, SR_PALFADE_SOURCE, src); wr(w, SR_PALFADE_DEST, 0x2200); wr(w, SR_PALFADE_STEPS_LEFT, 0x0020); wr(w, SR_PALFADE_COLOURS, 0x0070);
}
static int endingCall(uint8_t* w, unsigned page, unsigned tgt, const CtRaceIo* io) {
  CtSeqStagePic* pic = io ? io->pic : NULL;
  switch (tgt) {
    case 0x87CC: case 0x8790: if (pic) CtEndingPicCall(pic, w, page, tgt, io); return 0;   // the world's loads (the picture's)
    case 0x9702: memmove(w + BR_CGRAM_LIVE, w + SR_END_PALETTES, 0x0101); return 0;   // 9702 LDX #C995 / LDY #2200 / LDA #0100 / MVN $7E,$7E
    case 0x96FB: wr(w, SR_OVL_THREAD_CALL_OPERAND, 0x3176); return 0;   // 96FB: the main loop's call back to the RTS
    case 0x9F8A:                                                        // 9F8A (16-bit X): colour animation $0520, the last fade
      wr(w, BR_OBJSLOT_REC + 7, 0xFF00); wr(w, BR_OBJSLOT_REC, 0x0050); wr(w, BR_OBJSLOT_REC + 1, 0x0FE1); wr(w, BR_OBJSLOT_REC + 3, 0x0001); wr(w, BR_OBJSLOT_REC + 5, 0x0001); return 0;
    case 0x9919: w[SR_OVL_TEXT_PEN_X_OPERAND] = w[SR_END_CREDITS_PEN]; w[SR_OVL_TEXT_PEN_Y_OPERAND] = w[SR_END_CREDITS_PEN + 1]; return 0;   // 991B: the credits' pen, into $64CA's operands
    case 0x9FC8:                                                        // 9FC8 (8-bit A): colour animation $052C, a fade
      wr(w, BR_OBJSLOT_REC + 0xC + 7, 0xFF00); w[BR_OBJSLOT_REC + 0xC] = 0x50; wr(w, BR_OBJSLOT_REC + 0xC + 1, 0x4001); wr(w, BR_OBJSLOT_REC + 0xC + 3, 0x0001); wr(w, BR_OBJSLOT_REC + 0xC + 5, 0x0002); return 0;
    case 0x9FEA:                                                        // 9FEA: colour animation $0538
      wr(w, BR_OBJSLOT_REC + 0x18 + 7, 0xFF00); w[BR_OBJSLOT_REC + 0x18] = 0x50; wr(w, BR_OBJSLOT_REC + 0x18 + 1, 0x3F41); wr(w, BR_OBJSLOT_REC + 0x18 + 3, 0x0001); wr(w, BR_OBJSLOT_REC + 0x18 + 5, 0x0002); return 0;
    case 0x98F6: endingCopies(w, SR_END_PALETTES); return 0;
    case 0x98FB: endingCopies(w, SR_END_PALETTES + 0x100); return 0;
    case 0x9900: endingCopies(w, SR_END_PALETTES + 0x200); return 0;
  }
  switch (tgt) {
    case 0x8A01: endingClearTasks(w); endingClearHooks(w); w[SR_HDMAEN_SHADOW] = 0x01;            // 8A02 / 8A05, 8AD0 LDA #01 / STA $038C
      if (pic) CtEndingPicCall(pic, w, page, tgt, io);
      return 0;
    case 0x8AF5: endingClearTasks(w); endingClearHooks(w); w[SR_HDMAEN_SHADOW] = 0x0F;            // 8AF6 / 8AF9, 8B15 LDA #0F / STA $038C
      if (pic) CtEndingPicCall(pic, w, page, tgt, io);
      return 0;
    case 0x8BAF: endingClearTasks(w); endingClearHooks(w); w[SR_HDMAEN_SHADOW] = 0x00;            // 8BB0 / 8BB3, 8BC3 (A = $0000, TCD)
      CtSeqStars5777(w, 0x80, 0);                              // 8BCB JSR $5777: A = $80 (8BC6), the carry the `F0` op's
      if (pic) CtEndingPicCall(pic, w, page, tgt, io);         //   dispatch left clear (C3/0B6F ASL of op & 0F)
      return 0;
    case 0x8C14: endingClearTasks(w); endingClearHooks(w); w[SR_HDMAEN_SHADOW] = 0x00;            // 8C15 / 8C18, 8C28 (A = $0000, TCD)
      if (pic) CtEndingPicCall(pic, w, page, tgt, io);
      return 0;
    case 0x8CD0:                                                                         // 8CD1 JSR $7EF8 (the tasks only)
      endingClearTasks(w);
      if ((w[FR_SEQUENCE_ENTRY] & 0x0F) == 0x0F) { wr(w, SR_PAGE_A_IP, 0x9315); return 0; }   // 8CE0 LDA $0384 / AND #0F / CMP #0F / BNE: entry
      if (pic) CtEndingPicCall(pic, w, page, tgt, io);                     //   15's end (8CE9 LDX #9315 / STX $0A20 -- the IP the
      return 0;                                                            //   call returns to)
    case 0x8DF3:                                                                         // the last screen's planet:
      if (pic) CtEndingPicCall(pic, w, page, tgt, io);                                   //   (8DFA-8E17: its palettes, the picture's)
      memset(w + BR_CGRAM_LIVE + 0x1C0, 0, 0x20);                     //   8E26 MVN $7E,$D2 (a palette row)
      wr(w, 0x71, 0x00E0); wr(w, 0x73, 0x0080); wr(w, 0x75, 0x0080);                    //   8E2C .. 8E3E: the pan that
      wr(w, 0x77, 0x0080); wr(w, 0x79, 0x0080);                                          //   task $9A0C runs out
      return 0;
    default:
      return -1;
  }
}

// ---- The two tasks that write the script pages' registers ----
// (Everything else the scripts' registers hold comes from the scripts themselves; these two tasks are why page A's r2 and
// page B's r1 / r2 move on frames no script op runs.)

// $7E:90C1 -- page A's r2 turns by page B's r8: `LDA $0A04 / CLC / ADC $0B10 / AND #03FF / STA $0A04` (an angle, 0-$3FF).
static void task90C1(uint8_t* w) { wr(w, SR_PAGE_A_REG + 2 * 2, (rd(w, SR_PAGE_A_REG + 2 * 2) + rd(w, SR_PAGE_B_REG + 2 * 8)) & 0x03FF); }

// $7E:3465 / $7E:3461 -- the overlay's sine and cosine (seq_race.h CtSeqSine).
static unsigned sine3465(const CtRaceIo* io, unsigned a) { return CtSeqSine(io, a); }

// $7E:33D6 -- the signed product $F0 * $F2 into $F4-$F7 (D = the page): the sign of $F0 ^ $F2 kept, both made positive, then
// $7E:31BF's unsigned 16 x 16 (seq_race.h CtSeqMul31BF), and the 32-bit result negated if the sign was set.
void CtSeqMul33D6(uint8_t* w, unsigned d) {
  unsigned f0 = rd(w, d + 0xF0), f2 = rd(w, d + 0xF2);
  int negr = ((f0 ^ f2) & 0x8000) != 0;
  if (f0 & 0x8000) f0 = ((f0 ^ 0xFFFF) + 1) & 0xFFFF;
  if (f2 & 0x8000) f2 = ((f2 ^ 0xFFFF) + 1) & 0xFFFF;
  wr(w, d + 0xF0, f0); wr(w, d + 0xF2, f2);
  CtSeqMul31BF(w, d);                                                 // 31BF
  if (negr) {                                                         // 33F6 CLC / EOR #FFFF / ADC #0001 ...
    unsigned lo = (rd(w, d + 0xF4) ^ 0xFFFF) + 1, c = lo > 0xFFFF;
    wr(w, d + 0xF4, lo);
    wr(w, d + 0xF6, (rd(w, d + 0xF6) ^ 0xFFFF) + c);                  // ... EOR #FFFF / ADC #0000
  }
}

// $7E:992A -- page B's orbit (D = $0B00): r1 = (sin r5 * r8)'s bits 12-27 + $80, r2 = (cos r5 * r8)'s bits 13-28 + $70, and
// the main thread's $004E from -r5 (8921: the world's angle, the picture's). The carries are the ROM's: `SBC #0300` takes the
// one `ADC #0070` left, 8921's `ADC #1200` the last `ASL`'s.
static void task992A(uint8_t* w, const CtRaceIo* io) {
  const unsigned d = 0x0B00;
  wr(w, d + 0xF0, sine3465(io, rd(w, d + 0x0A)));                     // 992E LDA $0A / JSR $3465 / STA $F0
  wr(w, d + 0xF2, rd(w, d + 0x10));                                   // 9935 LDA $10 / STA $F2
  CtSeqMul33D6(w, d);
  wr(w, d + 0x02, ((rd(w, d + 0xF5) >> 4) + 0x0080) & 0xFFFF);        // 993C LDA $F5 / LSR x4 / CLC / ADC #0080 / STA $02
  wr(w, d + 0xF0, sine3465(io, rd(w, d + 0x0A) + 0x0100));            // 9948 LDA $0A / JSR $3461 / STA $F0
  wr(w, d + 0xF2, rd(w, d + 0x10));
  CtSeqMul33D6(w, d);
  unsigned s = (rd(w, d + 0xF5) >> 5) + 0x0070;                       // 9956 LDA $F5 / LSR x5 / CLC / ADC #0070
  unsigned c = s > 0xFFFF;
  wr(w, d + 0x04, s & 0xFFFF);                                        // 9961 STA $04
  unsigned a = ((rd(w, d + 0x0A) ^ 0xFFFF) + 1) & 0xFFFF;             // 9963 LDA $0A / EOR #FFFF / INC A
  a = (a - 0x0300 - (1 - c)) & 0xFFFF;                                // 9969 SBC #0300
  a &= 0x03E0;                                                        // 8921 AND #03E0
  for (int k = 0; k < 5; k++) { c = (a >> 15) & 1; a = (a << 1) & 0xFFFF; }   // ASL x5
  wr(w, SR_END_SHIP_PICTURE_PTR, (a + 0x1200 + c) & 0xFFFF);          // 8929 ADC #1200 / STA $004E
}

// $7E:99B5 (D = 0) -- `$6D` / `$6F` = sin / cos of `$08` x 4 / x 2 times `$6B` (|sine| x `$6B` by $31BF, its bits 8-23, the
// sign put back).
static void task99B5(uint8_t* w, const CtRaceIo* io) {
  unsigned fe = (rd(w, SR_FRAME_COUNT) << 1) & 0xFFFF; wr(w, 0xFE, fe);   // 99B5 LDA $08 / ASL / STA $FE
  for (int k = 0; k < 2; k++) {
    unsigned s = k ? sine3465(io, fe + 0x0100) : sine3465(io, (fe << 1) & 0xFFFF);   // 99BA ASL / JSR $3465; 99D9 JSR $3461
    int neg = (s & 0x8000) != 0;
    wr(w, 0xF0, neg ? ((s ^ 0xFFFF) + 1) & 0xFFFF : s); wr(w, 0xF2, rd(w, 0x6B));
    CtSeqMul31BF(w, 0);
    unsigned a = rd(w, 0xF5); if (neg) a = ((a ^ 0xFFFF) + 1) & 0xFFFF;
    wr(w, k ? 0x6F : 0x6D, a);
  }
}
// $7E:9D48 (the data bank $7E) -- every 8th frame the twinkle: four pairs of colours swapped in the CGRAM shadow ($2228/$222A,
// $2222/$2224, $221A/$225A, $221C/$225C) and the same four in the palette's copy at $2000.
static void task9D48(uint8_t* w) {
  static const uint16_t pr[8][2] = { { 0x2228, 0x222A }, { 0x2222, 0x2224 }, { 0x221A, 0x225A }, { 0x221C, 0x225C },
                                     { 0x2028, 0x202A }, { 0x2022, 0x2024 }, { 0x201A, 0x205A }, { 0x201C, 0x205C } };
  if (rd(w, SR_FRAME_COUNT) & 0x0007) return;                         // 9D48 LDA $08 / AND #0007 / BNE
  for (int i = 0; i < 8; i++) { unsigned a = rd(w, pr[i][0]); wr(w, pr[i][0], rd(w, pr[i][1])); wr(w, pr[i][1], a); }
}
// $7E:9C58 (D = 0) -- entry 10's sprite: its frame anew when `$A3` changed (`$A5`, the hook $9CE2 added, C3's $3974); at x =
// -(page B's r1 + `$6D`), y = -(r2 + `$6F`), the window's HDMA bytes from them and the size `$AB` / `$AC`; every 4th frame
// (`$A9`) the next of three tiles (`$A7`) written into the list's own bytes $A0F6 / $A0FA; then the list $9D27 + ($A3 & 3) x 8
// through $A03D (the picture's).
static void task9C58(uint8_t* w, const CtRaceIo* io) {
  wr(w, SR_SPRITE_ORIGIN_X, 0); wr(w, SR_SPRITE_ORIGIN_Y, 0);         // 9C58 STZ $15 / STZ $17 (16-bit)
  if (w[0xA3] != w[0xA5]) {                                           // 9C5E LDA $A3 / CMP $A5 / BEQ
    w[0xA5] = w[0xA3];
    unsigned x = 0; while (x < 0x10 && rd(w, SR_VBLANK_HOOKS + x)) x += 2;   // 9C66 LDX #9CE2 / JSR $3974
    if (x < 0x10) wr(w, SR_VBLANK_HOOKS + x, 0x9CE2);
  }
  unsigned t = (unsigned)w[SR_PAGE_B_REG + 2] + w[0x6D];                         // 9C6C CLC / ADC $6D
  uint8_t a = (uint8_t)(((t & 0xFF) ^ 0xFF) + 1);                     // EOR #FF / INC A
  w[SR_SPRITE_ORIGIN_X] = a; w[SR_OVL_ENDING_WINDOW_HDMA + 7] = w[SR_OVL_ENDING_WINDOW_HDMA + 0xA] = a;
  t = (unsigned)a + w[0xAB];                                          // 9C7F CLC / ADC $AB
  w[SR_OVL_ENDING_WINDOW_HDMA + 8] = w[SR_OVL_ENDING_WINDOW_HDMA + 0xB] = (uint8_t)t;
  t = (unsigned)w[SR_PAGE_B_REG + 4] + w[0x6F];                                  // 9C8A CLC / ADC $6F
  a = (uint8_t)(((t & 0xFF) ^ 0xFF) + 1); w[SR_SPRITE_ORIGIN_Y] = a;
  int c = a & 1; a >>= 1; w[SR_OVL_ENDING_WINDOW_HDMA] = a; w[SR_OVL_ENDING_WINDOW_HDMA + 3] = (uint8_t)(a + c);   // 9C95 LSR A / ADC #00
  a = w[0xAC]; c = a & 1; a >>= 1; w[SR_OVL_ENDING_WINDOW_HDMA + 6] = a; w[SR_OVL_ENDING_WINDOW_HDMA + 9] = (uint8_t)(a + c);   // 9CA0
  if (++w[0xA9] == 4) {                                               // 9CAD INC $A9 / CMP #04
    w[0xA9] = 0;
    uint8_t n = (uint8_t)(w[0xA7] + 1); if (!((uint8_t)(n - 3) & 0x80)) n = 0;   // 9CB7 INC A / CMP #03 / BMI
    w[0xA7] = n;
    w[SR_OVL_ENTRY10_ANIM_TILE] = (uint8_t)((n << 2) | 0xE0); w[SR_OVL_ENTRY10_ANIM_TILE + 4] = (uint8_t)(w[SR_OVL_ENTRY10_ANIM_TILE] + 2);   // 9CC2 ASL / ASL / ORA #E0, INC / INC
  }
  if (io && io->pic) CtEndingPicListA03D(w, rd(w, SR_OVL_ENTRY10_LIST_PTR + ((unsigned)(w[0xA3] & 3) << 3)));   // 9CDB LDA $9D27,X / JMP $A03D
}
// $7E:891B -- the main thread's `$004E` from page A's r5: ((r5 + $10) & $3E0) << 5, + $1200 (the dispatcher's carry clear).
static void task891B(uint8_t* w) { wr(w, SR_END_SHIP_PICTURE_PTR, ((((rd(w, SR_PAGE_A_REG + 2 * 5) + 0x0010) & 0x03E0) << 5) + 0x1200) & 0xFFFF); }
// $7E:37FA -- the object slots' service (FD/FFF7: the colour animations $0520..), `LDX $4202 / STX $F0` the open bus around it.
void CtEndingTask37FA(uint8_t* w, const CtRaceIo* io) {
  wr(w, SR_OPEN_BUS_WORD, 0x4242);
  CtObjSlotIo o; memset(&o, 0, sizeof o);
  o.s = w; o.colourModes = 1; o.rom = io ? io->rom : NULL; o.romLen = io ? io->romLen : 0;
  CtObjSlotService(&o);
}
// $7E:999C -- the star screen's frame: once, the first 64 sprites kept for the stars (`$11` < $100: $3870's high-table byte, `$11`
// = $100, `$13` = $0910), then entry 4's $579B -- X = 4 after $3870 (else the task's slot), the carry set (3870's `CPX #0004`, or
// `CMP #0100`).
static void task999C(uint8_t* w, unsigned slot) {
  unsigned x = slot;
  if ((rd(w, SR_OAM_CURSOR) - 0x0100) & 0x8000) {                     // 999C LDA $11 / CMP #0100 / BPL
    CtSeqPicOamHigh3870(w); x = 4;                                    // 99A3 JSR $3870
    wr(w, SR_OAM_CURSOR, 0x0100); wr(w, SR_OAM_HIGH_PTR, 0x0910);
  }
  CtSeqStars579B(w, x, 1);                                            // 99B2 JMP $579B
}
// $7E:997D -- the last screens' page B (D = $0B00): r2 = sin r5 >> 6, r0 = cos r5 >> 6 (logical shifts of the 16-bit value).
static void task997D(uint8_t* w, const CtRaceIo* io) {
  wr(w, SR_PAGE_B_REG + 2 * 2, sine3465(io, rd(w, SR_PAGE_B_REG + 2 * 5)) >> 6);   // 9981 LDA $0A / JSR $3465 / LSR x6 / STA $04
  wr(w, SR_PAGE_B_REG, sine3465(io, rd(w, SR_PAGE_B_REG + 2 * 5) + 0x0100) >> 6);   // 998E LDA $0A / JSR $3461 / LSR x6 / STA $00
}

// $7E:64CA's walk over one credits page (D = 0, DB = $7E): from X, a byte at a time -- `00 x y` places the pen (two bytes
// more), `2F` is a new line, `20` a space, anything else a glyph (drawn: the picture's) -- to the `40` that ends the page.
// Returns X past the `40`, as 64C5 leaves it.
static unsigned creditsPageEnd(const uint8_t* w, unsigned x) {
  for (int guard = 0; guard < 0x10000; guard++) {
    uint8_t b = w[x & 0xFFFF]; x = (x + 1) & 0xFFFF;                  // 64DD LDA $0000,X / INX
    if (b == 0x40) return x;                                          // 64E1 CMP #40 / BEQ -> 64C5
    if (b == 0x00) x = (x + 2) & 0xFFFF;                              // 64E5 .. 64F5: the pen's x and y
  }
  return x;
}

// $7E:9B4F -- the credits' pager (M = 16): $85 pages left, $83 the phase (odd: a page up; even: the gap), $81 the frames
// left in it, $7D / $7F the two lengths. On an odd phase it draws the page at $0382 (64CA) every frame and, once the screen is
// fully lit ($038D = $0F), counts $81 down (at $20 the page's fade-out colours, 9B99); at 0 the next phase, and the page's
// end becomes $0382 -- or, past the last page ($AB1A), the task removes itself. On an even phase it counts the gap and
// starts the next page's fade-in colours (9B94). The colour animation slot it writes is $0520-$0528.
static void creditsColours(uint8_t* w, unsigned x) {                 // 9B9C .. 9BB4 (16-bit stores, in this order)
  wr(w, BR_OBJSLOT_REC + 7, x); wr(w, BR_OBJSLOT_REC, 0x0050); wr(w, BR_OBJSLOT_REC + 1, 0x04F0); wr(w, BR_OBJSLOT_REC + 3, 0x0008); wr(w, BR_OBJSLOT_REC + 5, 0x0001);
}
static unsigned task9B4F(uint8_t* w, unsigned t, const CtRaceIo* io) {
  if (!rd(w, 0x85)) return t;                                         // 9B4F LDA $85 / BNE / RTS
  if (rd(w, 0x83) & 1) {                                              // 9B54 LDA $83 / LSR A / BCC
    unsigned x = creditsPageEnd(w, rd(w, SR_END_CREDITS_PTR));        // 9B59 LDX $0382 / JSR $64CA
    if (io && io->pic) CtSeqPicText64CA(w, rd(w, SR_END_CREDITS_PTR));   //   (its sprites: the picture's)
    if ((rd(w, SR_INIDISP_SHADOW) & 0x000F) != 0x000F) return t;      // 9B5F AND #000F / CMP #000F / BNE
    wr(w, 0x81, rd(w, 0x81) - 1);                                     // 9B6A DEC $81
    if (rd(w, 0x81)) {                                                // 9B6C BNE -> 9B82
      if (rd(w, 0x81) == 0x0020) creditsColours(w, 0x00FF);          // 9B84 CMP #0020 / BEQ -> 9B99
      return t;
    }
    wr(w, 0x85, rd(w, 0x85) - 1);                                     // 9B6E DEC $85
    wr(w, 0x83, rd(w, 0x83) + 1);                                     // 9B70 INC $83
    wr(w, 0x81, rd(w, 0x7D));                                         // 9B72 LDA $7D / STA $81
    if (!(((x - 0xAB1A) & 0xFFFF) & 0x8000)) return 0;                // 9B76 CPX #AB1A / BMI -> 9B7E, else JMP $39A7
    wr(w, SR_END_CREDITS_PTR, x);                                     // 9B7E STX $0382
    return t;
  }
  wr(w, 0x81, rd(w, 0x81) - 1);                                       // 9B8A DEC $81 / BNE -> RTS
  if (rd(w, 0x81)) return t;
  wr(w, 0x81, rd(w, 0x7F));                                           // 9B8E LDA $7F / STA $81
  wr(w, 0x83, rd(w, 0x83) + 1);                                       // 9B92 INC $83
  creditsColours(w, 0xFF00);                                          // 9B94 LDX #FF00 / BRA 9B9C
  return t;
}

// $7E:9E7B -- "The End"'s rolling text (M = 16, D = 0): every 16th frame (or every frame while $AD is set) it clears the line
// buffer $1414-$1433 and copies the next line of the text at $4A into $141C.. through the WRAM port (`20` a blank, `00 a b`
// skipped, each code less $40), to the `/` that ends it -- $4A past it, $48 the next tilemap row (+$20, in $4800-$4BE0). At
// the `\` that ends the text: `INC $6A`, the hook $9EFC out ($3949), the task out ($39A7). The scroll $46 (9ED6: +8 with
// $AD, else +1 on frames the PPU's field bit `$213F` bit 7 is set) is the picture's.
static void scroll9ED6(uint8_t* w, const CtRaceIo* io) {
  if (w[0xAD]) wr(w, 0x46, rd(w, 0x46) + 0x0008);                     // 9ED8 LDA $AD / AND #00FF / BNE; 9EE8 CLC / ADC #0008
  else if (io && io->field && io->field(io->ctx)) wr(w, 0x46, rd(w, 0x46) + 1);   // 9EDF LDA $213E (16-bit) / ASL A / BCC / INC $46
}
unsigned CtEndingTask9E7B(uint8_t* w, unsigned t, const CtRaceIo* io) {
  if (!rd(w, 0xAD) && (rd(w, SR_FRAME_COUNT) & 0x000F)) { scroll9ED6(w, io); return t; }   // 9E7B LDA $AD / BNE; LDA $08 / AND #000F / BNE
  memset(w + SR_END_TEXT_LINE, 0, 0x20);                              // 9E86 MVN $00,$D2: 32 zeros into $1414
  unsigned x = rd(w, 0x4A), o = 0x141C;                               // 9E99 $2181 = $141C, 9E9F LDX $4A
  for (int guard = 0; guard < 0x10000; guard++) {
    uint8_t b = w[x & 0xFFFF]; x = (x + 1) & 0xFFFF;                  // 9EA1 LDA $7E0000,X / INX
    if (b == 0x2F) {                                                  // 9EA6 CMP #2F -> 9EC4
      wr(w, 0x4A, x);                                                 // 9EC4 STX $4A
      wr(w, 0x48, (((rd(w, 0x48) + 0x0020) & 0x03E0) + 0x4800) & 0xFFFF);   // 9EC6 REP #21 / ADC #0020 / AND #03E0 / ADC #4800
      scroll9ED6(w, io);                                              // (on into 9ED6)
      return t;
    }
    if (b == 0x5C) {                                                  // 9EAA CMP #5C -> 9EF1
      w[0x6A]++;                                                      // 9EF1 INC $6A
      for (unsigned i = 0; i < 0x1000; i += 2) if (rd(w, SR_VBLANK_HOOKS + i) == 0x9EFC) { wr(w, SR_VBLANK_HOOKS + i, 0); break; }   // 3949
      return 0;                                                       // 9EF9 JMP $39A7
    }
    if (b == 0x00) { x = (x + 2) & 0xFFFF; continue; }                // 9EB2 INX / INX
    if (b == 0x20) b = 0x40;                                          // 9EB6 CMP #20 / LDA #40
    w[o & 0x1FFFF] = (uint8_t)(b - 0x40); o++;                        // 9EBC SEC / SBC #40 / STA $2180
  }
  return t;
}

// $7E:9A0C -- the last screen's planet (M = 16, D = 0). Its palette window ($0350-$0367, C3/0EFA) and the sprite it draws
// (7E:3A97) are the picture; what runs it out: $71 falls by 2 a frame from $E0 (with $73 = $79 += 4), then $73 climbs by 1
// and $79 by 3 up to $390; every frame $75 climbs by 1 and $77 by 3, and once $75 reaches $390 the task ends (9A9B `STZ
// $2132 / JMP $39A7`). And on the frames the PPU's field bit is set (9AB1 `SEP #20 / LDA $213F / ASL A`) it turns the planet,
// `DEC $0A04` -- eight bits, page A's r2.
static unsigned task9A0C(uint8_t* w, unsigned t, const CtRaceIo* io) {
  unsigned a;
  // 9A0C-9A4F: the window's quad, C3/0EFA into $7E:E000 -- (`$71`, `$73` / 4 + 8), (`$71`, `$79` / 4 + 9), ($FF, `$77` / 4), ($FF,
  // `$75` / 4); the 16-bit stores in the ROM's order, the 8-bit ones after.
  wr(w, FV_QUAD_LINES_PTR + 1, 0x7E00); wr(w, FV_QUAD_LINES_PTR, 0xE000);
  wr(w, FV_QUAD_CORNERS + 2 * 3 + 1, rd(w, 0x75) >> 2); wr(w, FV_QUAD_CORNERS + 2 * 2 + 1, rd(w, 0x77) >> 2);
  wr(w, FV_QUAD_CORNERS + 2 * 1 + 1, (rd(w, 0x79) >> 2) + 0x0009); wr(w, FV_QUAD_CORNERS + 1, (rd(w, 0x73) >> 2) + 0x0008);
  w[FV_QUAD_CORNERS + 2 * 2] = 0xFF; w[FV_QUAD_CORNERS + 2 * 3] = 0xFF; w[FV_QUAD_CORNERS] = w[0x71]; w[FV_QUAD_CORNERS + 2 * 1] = w[0x71];
  CtPolyQuadImage(w);                                                 // 9A4F JSL C3/0EFA
  if (rd(w, 0x71)) {                                                  // 9A55 LDA $71 / BEQ -> 9A7E
    wr(w, SR_SPRITE_ORIGIN_X, rd(w, 0x71) - 0x000C); wr(w, SR_SPRITE_ORIGIN_Y, rd(w, 0x73) >> 2);   // 9A59 SEC / SBC #000C, 9A61 LSR / LSR
    if (io && io->pic) CtSeqPicList3A97(w, 0xA1E2);                   // 9A67 JSL $7E3A97 (the planet's sprite: the picture's)
    wr(w, 0x71, rd(w, 0x71) - 2);                                     // 9A6E DEC $71 / DEC $71
    a = (rd(w, 0x73) + 4) & 0xFFFF; wr(w, 0x73, a); wr(w, 0x79, a);  // 9A72 .. 9A7A, BRA 9A94
  } else {
    a = rd(w, 0x73); if (((a - 0x0390) & 0xFFFF) & 0x8000) wr(w, 0x73, a + 1);   // 9A7E CMP #0390 / BPL
    a = rd(w, 0x79); if (((a - 0x0390) & 0xFFFF) & 0x8000) wr(w, 0x79, a + 3);   // 9A88 CMP #0390 / BPL
  }
  a = rd(w, 0x75);
  if (!(((a - 0x0390) & 0xFFFF) & 0x8000)) return 0;                  // 9A96 CMP #0390 / BMI, else STZ $2132 / JMP $39A7
  wr(w, 0x75, a + 1);                                                 // 9AA2 INC A / STA $75
  a = rd(w, 0x77); if (((a - 0x0390) & 0xFFFF) & 0x8000) wr(w, 0x77, a + 3);     // 9AA5 CMP #0390 / BPL
  if (io && io->field && io->field(io->ctx)) w[SR_PAGE_A_REG + 4]--;             // 9AB3 LDA $213F / ASL A / BCC / DEC $0A04
  return t;
}

// The vblank hooks' logic. They draw (the DMAs, the PPU, the HDMA tables); what the stage's logic reads from them:
// $7E:8D56 (the last screen's text, added by page A at `F5 08`) points the rolling text at its start -- 8DB7 `$4A = $B099`,
// `$48 = $FFE0` -- sets $038C = 1 (8DB2) and removes itself (8DF0 JMP $39DE).
static unsigned endingHook(uint8_t* w, unsigned slot, unsigned h, const CtRaceIo* io) {
  CtSeqStagePic* pic = io ? io->pic : NULL;
  switch (h) {
    case 0x8D56:
      if (pic) CtEndingPicHook(pic, w, slot, h, io);                  // its VRAM, HDMA and layers (the picture's)
      w[SR_HDMAEN_SHADOW] = 0x01; wr(w, 0x4A, 0xB099); wr(w, 0x48, 0xFFE0); return 0;
    case 0x8C05: memset(w + BR_OAM_HIGH_TABLE, 0, 0x20); return h;    // 8C05 MVN $00,$D2: the OAM's high table cleared (the stars')
    case 0x9CE2:                                                      // entry 10's sprite frame: its DMA the picture's; the
      if (pic) CtEndingPicHook(pic, w, slot, h, io);                  //   sprite's width / height for $9C58 from the table
      { unsigned x = (unsigned)(w[0xA3] & 3) << 3; w[0xAB] = w[SR_OVL_ENTRY10_FRAME_WIDTH + x]; w[0xAC] = w[SR_OVL_ENTRY10_FRAME_HEIGHT + x]; }   // 9D09 / 9D0F
      return 0;                                                       //   9D22 JMP $39DE
    case 0x8E44:                                                      // the last screen's layers (the picture's), HDMA on:
      if (pic) CtEndingPicHook(pic, w, slot, h, io);
      w[SR_HDMAEN_SHADOW] = 0x01; return 0;                                     //   8E80 LDA #01 / STA $038C, 8E85 JMP $39DE
    case 0x9F2B: case 0x9F39: case 0x9F47: case 0x9F73:               // one VRAM transfer each (the picture's), then out ($39DE)
      if (pic) CtEndingPicHook(pic, w, slot, h, io);
      return 0;
    default: return (io && io->pic) ? CtEndingPicHook(io->pic, w, slot, h, io) : h;
  }
}

// The ending's tasks: the two script pages, the overlay's brightness fades and the tasks above. The rest draw (9ABD,
// 9BF9 -- the shooting stars, on the RNG $039B -- 8850, 99FA: seq_endingpic.c).
static unsigned endingTask(uint8_t* w, unsigned slot, unsigned t, const CtRaceIo* io) {
  switch (t) {
    case 0x3749: CtSeqScript(w, SR_PAGE_A_REG, io, endingCall); return t;
    case 0x3754: CtSeqScript(w, SR_PAGE_B_REG, io, endingCall); return t;
    case 0x347A: case 0x3495: case 0x34E3: return CtSeqTaskFade(w, slot, t, io);
    case 0x90C1: task90C1(w); return t;
    case 0x992A: task992A(w, io); return t;
    case 0x997D: task997D(w, io); return t;
    case 0x9B4F: return task9B4F(w, t, io);
    case 0x9E7B: return CtEndingTask9E7B(w, t, io);
    case 0x9A0C: return task9A0C(w, t, io);
    case 0x37FA: CtEndingTask37FA(w, io); return t;
    case 0x6439: CtSeqPalFade6439(w); return t;
    case 0x99B5: task99B5(w, io); return t;
    case 0x9D48: task9D48(w); return t;
    case 0x891B: task891B(w); return t;
    case 0x999C: task999C(w, slot); return t;
    case 0x9D45: wr(w, SR_PAGE_A_REG + 2 * 5, rd(w, SR_PAGE_A_REG + 2 * 5) - 1); task9D48(w); return t;   // 9D45 DEC $0A0A, then $9D48
    case 0x9C58: task9C58(w, io); return t;
    default:                                                          // 9ABD 9BF9 8850 99FA: the picture's
      if (io && io->pic) CtEndingPicTask(io->pic, w, slot, t, io);
      return t;
  }
}

long CtEndingStageSetupCycles(uint8_t operand) {
  if (!CtEndingStageHas(operand)) return 0;
  switch (operand & 0x0F) {
    case 0x0D: return CtEntry13StageSetupCycles();
    case 0x0A: return 9736808L;                                       // entry 10: its own backdrop, page A's `F0 8A01`..
    case 0x0B: return 10986252L;                                      // entry 11: page A's `F0 87CC` loads the world
    default:   return 12460664L;                                      // entries 14 / 15: page A's `F0 8790`, `F0 9702`
  }
}

int CtEndingStageOpen(uint8_t* w, uint8_t operand, const CtRaceIo* io) {
  if (!CtEndingStageHas(operand)) return -1;
  s_entry13 = CtEntry13StageHas(operand);                             // (entry 13 has a setup of its own, $7E:8EA8)
  if (s_entry13) return CtEntry13StageOpen(w, operand, io);
  s_songHold = 0;
  if (CtSeqStageBegin(w, operand, io) < 0) return -1;
  unsigned e = operand & 0x0F;                                        // 85D4 / 86B5 LDA $0384 / AND #0F
  // $7E:8538 -- the setup. Its picture (the VRAM packets $3691, the WRAM tables $36AA / $38E7 / C3/09E9, the DMAs, the PPU) is
  // seq_endingpic.c's; what the logic reads follows, in the setup's order.
  if (io && io->pic) { CtEndingPicReset(); CtEndingPicSetupA(io->pic, w, io); }   // 8538-86A1: the picture's loads
  w[SR_OVL_TEXT_ATTR_OPERAND] = 0x3F;                                                   // 8552 LDA #3F / STA $7E6525 (a byte of the overlay)
  if (e == 0x0A) {                                                    // 864F LDX #9CE2 / JSR $3974: entry 10's own hook, in
    unsigned x = 0; while (rd(w, SR_VBLANK_HOOKS + x)) x += 2;        //   the first free slot of $0940
    wr(w, SR_VBLANK_HOOKS + x, 0x9CE2);
  }
  memset(w + BR_CGRAM_LIVE, 0, 0xEF + 1);                             // 86A1 STZ $2200 / MVN: the CGRAM shadow's first 240 bytes
  unsigned a = 0x9613, b = 0x970F;                                    // 86AF entries 14 and 15
  if (e == 0x0A) { wr(w, SR_END_CREDITS_PTR, 0xA651); a = 0x90CF; b = 0x9341; }   // 86BF entry 10
  else if (e == 0x0B) { wr(w, SR_END_CREDITS_PTR, 0xA651); a = 0x9450; b = 0x97A6; }   // 86D1 entry 11
  wr(w, SR_PAGE_A_IP, a); wr(w, SR_PAGE_B_IP, b);                     // 86DD STX $0A20 / STY $0B20
  if (CtSeqScript(w, SR_PAGE_A_REG, io, endingCall) < 0) return -1;   // 86E6 JSR $3749 -- page A runs once in the setup
  wr(w, SR_OVL_357B_PRE_CALL_OPERAND, 0x9B46);                        // 86E9 LDA #9B46 / STA $35FD (a word of the overlay)
  for (unsigned y = 0; y < 0x90; y += 0x0C) w[BR_OBJSLOT_REC + y] = 0;        // 86F2 JSL $FD:FFEE -> FD/E275: the colour animations off
  wr(w, 0x81, 0x0001); wr(w, 0x7D, 0x0040); wr(w, 0x7F, 0x0140);     // 86FA .. 8707 (16-bit stores: $81-$82, $7D-$7E, $7F-$80)
  w[SR_SOFT_RESET_LOCK] = 1;                                                      // 8709 LDA #01 / STA $0396: no soft reset while it plays
  if (io && io->pic) CtEndingPicSetupB(io->pic, w, io);              // 870E-8714, 8722-874E: the stars, HDMA, the layers
  w[SR_HDMAEN_SHADOW] = 0x1F;                                                   // 8717
  wr(w, FR_SEQUENCE_FADE_PERIOD, 0x0101);                             // 871C LDX #0101 / STX $038E: a fade step every frame
  // $7E:300D .. 301E: $388B (CGRAM), $31B0 (the vblank), JSL C3/08D0 (one NMI, run here), NMI on, STZ $00, STZ $0392
  if (io && io->pic) CtRacePicCgram(io->pic, w);                      // 300D JSR $388B
  g_ctRaceOpenNmi = 1;   // (the setup's last NMI: its posts wait for the opening's black frames, seq_race.h)
  CtSeqStageNmiHooks(w, 0, io, endingHook, endingTask);
  g_ctRaceOpenNmi = 0;
  wr(w, SR_STAGE_END, 0); wr(w, SR_PAUSED, 0);
  if (io && io->pic) CtEndingPicThread(io->pic, w);                   // 3023: the main loop's first pass
  return 0;
}

int CtEndingStageFrame(uint8_t* w, uint16_t joy, const CtRaceIo* io) {
  if (s_entry13) return CtEntry13StageFrame(w, joy, io);
  int st = CtSeqStageNmiHooks(w, joy, io, endingHook, endingTask);   // (the NMIs run on over a song's post: CtSeqStageSongTick)
  if (st != 2) s_songHold = CtSeqStageSongTick(w, io, s_songHold);
  if (st != 2 && io && io->pic) CtEndingPicThread(io->pic, w);        // the main loop's pass after the NMI
  return st;
}

void CtEndingStageClose(uint8_t* w, const CtRaceIo* io) { CtSeqStageEnd(w, io); }
