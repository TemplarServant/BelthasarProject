// seq_race.c -- the motorcycle race's logic (sequence entry 0: `FF 00` / `FF 09` / the attract's `FF 60`), on the $C3
// stage machine every entry shares (seq_stage.c; disasm/notes/sequence_table.md sec. 12).
//
// The race runs in the $C3 overlay's tasks; its script only waits (`FD 07 40` at $7E:4007) until a task points it at the
// finish. The tasks are transliterated from the overlay as it sits in WRAM ($7E:3000.., decompressed from C3:1313;
// `tools/wdis.py` lists them) and work on the WRAM image itself (D = $0000), so a frame can be compared with the oracle
// byte for byte (tools/race_step_cmp.py, `ct.exe --callrom 7E485D --writes`).
//
// Note: the carry is state. The code relies on it across instructions (`ADC` with no `CLC` at 4AF9, 4CD2, 4A3A; `SBC` after
// an `ADC` at 4C76; `SBC $F2` after a `ROR` at 4AE9; a callee ending on `SBC` at 4B7B -> 4C3F -> 4CD0), so it is one
// variable threaded in program order. N is derived where a branch reads it (bit 15 of the result, M = 16).
#include "seq_race.h"
#include "romview.h"   // the ROM's tables from ct_assets.dat (CT_ASSET_TABLE)
#include <stddef.h>   // NULL
#include "seq_racepic.h"   // the picture, when the host draws it (io->pic)
#include "seq_stage_int.h"   // R, rd / wr / neg, the task-list library, pgw16 (shared with seq_stage.c)
#include "seq_ram.h"
#include "field_ram.h"
#include "field_vm.h"   // FV_WIPE_*: C3/01E4's arguments
#include "battle_ram.h"

static unsigned adc(R* r, unsigned a, unsigned v) { unsigned s = (a & 0xFFFF) + (v & 0xFFFF) + (unsigned)r->c; r->c = s > 0xFFFF; return s & 0xFFFF; }
static unsigned sbc(R* r, unsigned a, unsigned v) { int s = (int)(a & 0xFFFF) - (int)(v & 0xFFFF) - (1 - r->c); r->c = s >= 0; return (unsigned)s & 0xFFFF; }
static int cmpn(R* r, unsigned a, unsigned v) { r->c = (a & 0xFFFF) >= (v & 0xFFFF); return (((a - v) & 0xFFFF) & 0x8000) != 0; }   // -> N
static unsigned lsr(R* r, unsigned a) { r->c = (int)(a & 1); return (a & 0xFFFF) >> 1; }
static unsigned ror(R* r, unsigned a) { int nc = (int)(a & 1); a = ((a & 0xFFFF) >> 1) | ((unsigned)r->c << 15); r->c = nc; return a; }
static unsigned asl(R* r, unsigned a) { r->c = (int)((a >> 15) & 1); return (a << 1) & 0xFFFF; }

// $4C3F / $4C84: a bump from behind / ahead -- the two positions pushed apart, then $4CC7 swaps the speeds.
static void bumpSwap(R* r) { unsigned x = rd(r, 0x4A); wr(r, 0x4A, rd(r, 0x6F)); wr(r, 0x6F, x); }   // 4CC7 LDX $4A / LDA $6F / STA $4A / STX $6F
static void bump4C3F(R* r) {
  r->c = 1; wr(r, 0xF0, sbc(r, rd(r, 0x51), 0x0100));                 // 4C3F LDA $51 / SEC / SBC #0100 / STA $F0
  wr(r, 0xF2, sbc(r, rd(r, 0x53), 0));                                // 4C47 LDA $53 / SBC #0000 / STA $F2
  r->c = 0; wr(r, 0xF6, adc(r, rd(r, 0x76), 0x00C0));                 // 4C4E LDA $76 / CLC / ADC #00C0 / STA $F6
  wr(r, 0xF8, adc(r, rd(r, 0x78), 0));                                // 4C56
  r->c = 1; wr(r, 0xF6, sbc(r, rd(r, 0xF6), rd(r, 0xF0)));            // 4C5D LDA $F6 / SEC / SBC $F0
  wr(r, 0xF8, sbc(r, rd(r, 0xF8), rd(r, 0xF2)));                      // 4C64 LDA $F8 / SBC $F2
  wr(r, 0x51, adc(r, rd(r, 0x51), rd(r, 0xF6)));                      // 4C6A LDA $51 / ADC $F6 (the SBC's carry)
  wr(r, 0x53, adc(r, rd(r, 0x53), rd(r, 0xF8)));                      // 4C70
  wr(r, 0x76, sbc(r, rd(r, 0x76), rd(r, 0xF8)));                      // 4C76 LDA $76 / SBC $F8 -- $F8, as the ROM has it
  wr(r, 0x78, sbc(r, rd(r, 0x78), rd(r, 0xF8)));                      // 4C7C
  bumpSwap(r);                                                        // 4C82 BRA ->4CC7
}
static void bump4C84(R* r) {
  r->c = 1; wr(r, 0xF0, sbc(r, rd(r, 0x76), 0x00C0));                 // 4C84 LDA $76 / SEC / SBC #00C0
  wr(r, 0xF2, sbc(r, rd(r, 0x78), 0));
  r->c = 0; wr(r, 0xF6, adc(r, rd(r, 0x51), 0x0100));                 // 4C93 LDA $51 / CLC / ADC #0100
  wr(r, 0xF8, adc(r, rd(r, 0x53), 0));
  r->c = 1; wr(r, 0xF6, sbc(r, rd(r, 0xF6), rd(r, 0xF0)));            // 4CA2
  wr(r, 0xF8, sbc(r, rd(r, 0xF8), rd(r, 0xF2)));
  wr(r, 0x76, adc(r, rd(r, 0x76), rd(r, 0xF6)));                      // 4CAF LDA $76 / ADC $F6
  wr(r, 0x78, adc(r, rd(r, 0x78), rd(r, 0xF8)));
  wr(r, 0x51, sbc(r, rd(r, 0x51), rd(r, 0xF8)));                      // 4CBB LDA $51 / SBC $F8
  wr(r, 0x53, sbc(r, rd(r, 0x53), rd(r, 0xF8)));
  bumpSwap(r);
}
// $4CD0 / $4CE7: a bump from the side -- the lateral positions pushed apart, then $4CFC swaps the lateral speeds.
static void sideSwap(R* r) {
  unsigned x = rd(r, 0x67); wr(r, 0x67, rd(r, 0x8C)); wr(r, 0x8C, x);  // 4CFC LDX $67 / LDA $8C / STA $67 / STX $8C
  x = rd(r, 0x65); wr(r, 0x65, rd(r, 0x8A)); wr(r, 0x8A, x);           // 4D04 LDX $65 / LDA $8A / STA $65 / STX $8A
}
static void side4CD0(R* r) {
  unsigned f = adc(r, rd(r, 0x4E), 0x1000); f = sbc(r, f, rd(r, 0x73)); wr(r, 0xF0, f);   // 4CD0 LDA $4E / ADC #1000 / SBC $73
  wr(r, 0x4E, sbc(r, rd(r, 0x4E), rd(r, 0xF0)));                      // 4CD9 LDA $4E / SBC $F0
  wr(r, 0x73, adc(r, rd(r, 0x73), rd(r, 0xF0)));                      // 4CDF LDA $73 / ADC $F0
  sideSwap(r);
}
static void side4CE7(R* r) {
  unsigned f = adc(r, rd(r, 0x73), 0x1000); f = sbc(r, f, rd(r, 0x4E)); wr(r, 0xF0, f);   // 4CE7 LDA $73 / ADC #1000 / SBC $4E
  wr(r, 0x4E, adc(r, rd(r, 0x4E), rd(r, 0xF0)));                      // 4CF0 LDA $4E / ADC $F0
  wr(r, 0x73, sbc(r, rd(r, 0x73), rd(r, 0xF0)));                      // 4CF6 LDA $73 / SBC $F0
  sideSwap(r);
}

// $7E:4788 -- the player crossed the line first ($53 == 8). Returns the task that replaces this one (39B1).
static unsigned win4788(R* r) {
  wr(r, SR_RACE_WINNER, 1);                                           // 4788 LDA #0001 / STA $0380
  wr(r, 0xB2, rd(r, 0x8E) & 0x00FF);                                  // 478E
  if ((r->w[FR_SEQUENCE_ENTRY] & 0x0F) == 0) { wr(r, 0x55, 0x7000); wr(r, 0x59, 0x7000); }   // 4795 ... the attract's call
  else { wr(r, 0x7A, 0x4000); wr(r, 0x7E, 0x4000); }                  // 47A6 the story's: Johnny slows
  wr(r, SR_PAGE_B_REG + 2 * 6, 0x0FFF);                               // 47B0
  wr(r, FR_SEQUENCE_FADE_PERIOD, 0x0505);                             // 47B6
  unsigned a = lsr(r, rd(r, 0x69));                                   // 47BC LDA $69 / LSR A / STA $0382
  wr(r, SR_RACE_POINTS, a);
  int rank = 0;                                                       // 47C2..: the jackpots
  if (a == 0x0309) rank = 2;
  else if (a == 0x007B || a == 0x04D2) rank = 3;
  else if (a == 0x03E8 || a == 0x07D0 || a == 0x0BB8) rank = 4;
  else {                                                              // 47EF LDX #0016 / CMP $7E4770,X / DEX DEX / BNE
    for (unsigned x = 0x16; x; x -= 2) if (rd(r, SR_OVL_RACE_PRIZE1_POINTS + x) == a) { rank = 1; break; }
  }
  if (rank) r->w[SR_RACE_PRIZE] = (uint8_t)rank;                             // 4801 SEP #20 / STA $0381
  r->w[FR_SEQUENCE_SONG] = 0x1B;                                                // 4806 LDA #1B / STA $038A
  unsigned t = rd(r, SR_RACE_POINTS); uint8_t bits = 0;               // 480D TDC / LDX $0382 / CPX ...
  if (!neg(t - 0x0514)) { bits = 0x20; if (!neg(t - 0x05DC)) { bits |= 0x40; if (!neg(t - 0x07D0)) bits |= 0x80; } }
  r->w[SR_RACE_PRIZE] |= bits;                                               // 4826 TSB $0381
  taskDel(r, 0x4339);                                                 // 482B the steering task
  taskAdd(r, 0x4755);                                                 // 4831
  wr(r, 0xA2, rd(r, 0xA2) + 1);                                       // 4837 INC $A2
  wr(r, 0xB0, rd(r, 0xB0) + 1);                                       // 4839 INC $00B0
  wr(r, SR_PAUSE_ALLOWED, 0); wr(r, 0x65, 0); wr(r, 0x67, 0);         // 483C-4841
  if (!cmpn(r, rd(r, 0x4E), rd(r, 0x73))) {                           // 4843 LDA $4E / CMP $73 / BMI
    wr(r, SR_OVL_RACE_LANE1_GOAL_OPERAND, 0x6000); wr(r, SR_OVL_RACE_LANE2_GOAL_OPERAND, 0x2000);   // 4849 the follow-up task's own operands
  }
  return 0x4677;                                                      // 4857 LDX #4677 / JMP $39B1
}

static void raceTail48FD(R* r);

unsigned CtRaceStep485D(uint8_t* w, const CtRaceIo* io) {
  R rr = { w, 0, io }, *r = &rr;
  wr(r, 0xBC, rd(r, 0xBC) + 1);                                       // 485D INC $BC -- the race clock
  if (rd(r, 0x53) == 0x0008) { r->c = 1; return win4788(r); }         // 485F LDA $53 / CMP #0008 / BNE / JMP $4788
  if (rd(r, 0x78) == 0x0008) {                                        // 4869 LDA $78 / CMP #0008 -- Johnny first
    r->c = 1;                                                         //   (CMP equal: C = 1, kept across $3934's PHP/PLP)
    wr(r, SR_RACE_WINNER, 2);                                         // 4870
    taskDel(r, 0x4339);                                               // 4876
    w[SR_OVL_RACE_MARKER_TAIL_OP] = 0x60;                                                 // 487C SEP #20 / LDA #60 / STA $7E510D
    unsigned a = adc(r, rd(r, 0x4A), rd(r, 0x6F));                    // 4886 LDA $4A / ADC $6F (C = 1)
    a = ((a >> 8) & 0xFF) >> 3;                                       // XBA / AND #00FF / LSR x3
    wr(r, SR_PAGE_A_REG + 2 * 9, a);                                  // 4891
    vblAdd(r, 0x449C);                                                // 4894
    taskAdd(r, 0x44CE);                                               // 489A
    wr(r, SR_PAGE_A_IP, 0x4211);                                      // 48A0 the script, at the finish
    return 0;                                                         // 48A6 JMP $39A7 -- this task ends
  }
  // 48A9 the HUD's two markers on the camera's middle point ($9C/$9E)
  if (!rd(r, 0x9E) && !cmpn(r, rd(r, 0x9C), 0x1000) && rd(r, 0xA2)) { wr(r, 0xA2, 0); vblAdd(r, 0x464D); }
  if (rd(r, 0x9E) == 7) {                                             // 48C0 LDA $9E / CMP #0007 / BNE
    r->c = 1;
    sbc(r, rd(r, 0x9C), 0xF200);                                      // 48C7 LDA $9C / SBC #F200 / BCC
    if (r->c && !rd(r, 0xA2)) { wr(r, 0xA2, rd(r, 0xA2) + 1); vblAdd(r, 0x4643); }
  } else cmpn(r, rd(r, 0x9E), 7);
  // 48DA the lead: $63 = $88 = 1 when the player is $1000 or more ahead
  wr(r, 0x88, 0); wr(r, 0x63, 0);
  r->c = 1; wr(r, 0xF0, sbc(r, rd(r, 0x51), rd(r, 0x76)));
  wr(r, 0xF2, sbc(r, rd(r, 0x53), rd(r, 0x78)));
  if (!cmpn(r, rd(r, 0xF2), 0) && !cmpn(r, rd(r, 0xF0), 0x1000)) { wr(r, 0x63, rd(r, 0x63) + 1); wr(r, 0x88, rd(r, 0x88) + 1); }
  raceTail48FD(r);
  return 0x485D;                                                      // 4C3E RTS: the task stays
}

// $7E:48FD .. 4C3E -- the race step from the speeds on: what $485D falls into, and what the win's task $4677 jumps to
// (`JMP $48FD` at 46AD / 4752). It opens on `LDA $4A / SEC / SBC`: no flag comes in.
static void raceTail48FD(R* r) {
  uint8_t* w = r->w;
  // 48FD the speeds: drag $80 a frame, then the engine
  { r->c = 1; unsigned a = sbc(r, rd(r, 0x4A), 0x80); if (neg(a)) a = 0; wr(r, 0x4A, a); }
  { r->c = 1; unsigned a = sbc(r, rd(r, 0x6F), 0x80); if (neg(a)) a = 0; wr(r, 0x6F, a); }
  r->c = 0; wr(r, 0x4A, adc(r, rd(r, 0x4A), rd(r, 0x4C)));            // 4913 LDA $4A / CLC / ADC $4C
  if (rd(r, 0x98) & 0x8000) { r->c = 0; wr(r, 0x6F, adc(r, rd(r, 0x6F), rd(r, 0x71))); }   // 491A Johnny once started
  wr(r, 0x4C, 0x0100); wr(r, 0x71, 0x00F8);                           // 4928
  if (cmpn(r, rd(r, 0x57), rd(r, 0x4A))) wr(r, 0x4C, 0);              // 4932 LDA $57 / CMP $4A / BPL
  if (cmpn(r, rd(r, 0x7C), rd(r, 0x6F))) wr(r, 0x71, 0);              // 493A
  // 4942 the boost (B), only once the race runs ($B0 == 0)
  if (!rd(r, 0xB0)) {
    if (rd(r, 0xBA)) {                                                // 4946 a boost is burning
      if (rd(r, 0x9A) && !(rd(r, 0xBA) & 7)) {                        // 494A ... every eighth frame, the flash
        uint8_t v = w[SR_RACE_TILE_UPLOAD + 0x11]; r->c = 1; v = (uint8_t)((v >> 1) | 0x80);   // 495B LDA $E111 / SEC / ROR A (8-bit)
        r->c = w[SR_RACE_TILE_UPLOAD + 0x11] & 1; w[SR_RACE_TILE_UPLOAD + 0x11] = v; w[SR_RACE_TILE_UPLOAD + 0x13] = v;
        uint8_t u = w[SR_RACE_TILE_UPLOAD + 0x31]; int nc = u & 1; u = (uint8_t)((u >> 1) | (r->c << 7)); r->c = nc;   // 4966 LDA $E131 / ROR A
        w[SR_RACE_TILE_UPLOAD + 0x31] = u; w[SR_RACE_TILE_UPLOAD + 0x33] = u;
      }
      wr(r, 0xBA, rd(r, 0xBA) - 1);                                   // 4973 DEC $BA
    } else if (rd(r, SR_RACE_PAD) & 0x8000) {                         // 4977 LDA $06 / BIT #8000 -- B
      if (!rd(r, 0xA0)) {                                             // 497E the press's edge
        wr(r, 0xA0, rd(r, 0xA0) + 1);
        if (rd(r, 0x9A)) {                                            // 4984 a boost left
          wr(r, 0x9A, rd(r, 0x9A) - 1);
          wr(r, 0xBA, 0x0080);                                        // 498B 128 frames
          w[SR_RACE_TILE_UPLOAD + 0x11] = 0; w[SR_RACE_TILE_UPLOAD + 0x13] = 0; w[SR_RACE_TILE_UPLOAD + 0x31] = 0; w[SR_RACE_TILE_UPLOAD + 0x33] = 0;   // 4996 the flash's start
          unsigned a = adc(r, rd(r, 0x4A), 0x1700);                   // 49A5 LDA $4A / ADC #1700 (the carry as it stands)
          if (neg(a)) a = 0x7FFF;
          wr(r, 0x4A, a);
        }
      }
    } else wr(r, 0xA0, 0);                                            // 49B3 STZ $A0
  }
  // 49B5 the top speeds: whoever is behind ($8E's sign) gets the higher one
  wr(r, 0x57, rd(r, 0x55)); wr(r, 0x7C, rd(r, 0x7A));
  if (!neg(rd(r, 0x8E))) wr(r, 0x7C, rd(r, 0x7E)); else wr(r, 0x57, rd(r, 0x59));
  // 49CB the camera: the middle of the two positions, and BG's $0A02 from it
  r->c = 0; wr(r, 0x9C, adc(r, rd(r, 0x51), rd(r, 0x76)));
  { unsigned hi = adc(r, rd(r, 0x53), rd(r, 0x78)); hi = lsr(r, hi); wr(r, 0x9E, hi); }
  { unsigned a = ror(r, rd(r, 0x9C)); wr(r, 0x9C, a);
    a = lsr(r, a); a = lsr(r, a); a = lsr(r, a); a = lsr(r, a);
    r->c = 1; a = adc(r, a, 0x0374); wr(r, SR_PAGE_A_REG + 2 * 1, a & 0x03FF); }
  // 49EC Johnny's steering ($98: bit 15 = he runs, $0100 / $0200 = steer one way / the other) and $69 (the "W.P.")
  wr(r, 0x98, 0);
  if (!rd(r, 0xB0)) {
    wr(r, 0x98, 0x8000);
    unsigned steer = 0;
    unsigned e8 = rd(r, 0x8E);
    if (e8 && !neg(e8)) {                                             // 49F7 the player ahead
      wr(r, 0x69, rd(r, 0x69) + 2);                                   // 49FD INC $69 x2
      r->c = 1; unsigned d = sbc(r, rd(r, 0x4F), rd(r, 0x74));
      if (neg(d)) { r->c = 1; d = sbc(r, rd(r, 0x74), rd(r, 0x4F)); }
      if (cmpn(r, d, 0x0020)) {                                       // 4A0D CMP #0020 / BPL -- close sideways
        steer = cmpn(r, rd(r, 0x4F), 0x0040) ? 0x0200 : 0x0100;       // 4A12
      }
    } else {
      wr(r, 0x69, rd(r, 0x69) - 1);                                   // 4A1E DEC $69
      steer = cmpn(r, rd(r, 0x4E), rd(r, 0x73)) ? 0x0100 : 0x0200;    // 4A20 LDA $4E / CMP $73 / BMI ->4A19
    }
    if (steer) wr(r, 0x98, rd(r, 0x98) | steer);                      // 4A29 TSB $98
  }
  // 4A2B the player's steering: the pad against the camera's two masks $B8 / $B6 (task $4339)
  wr(r, 0xAE, 0);
  if (rd(r, SR_RACE_PAD) & rd(r, SR_RACE_PAD_LANE_UP)) {
    wr(r, 0xAE, 1);
    unsigned a = adc(r, rd(r, 0x65), 0x0028); if (!cmpn(r, a, 0x0210)) a = 0x0210; wr(r, 0x65, a);
  }
  { unsigned a = sbc(r, rd(r, 0x65), 0x0010); if (neg(a)) a = 0; wr(r, 0x65, a); }
  if (rd(r, SR_RACE_PAD) & rd(r, SR_RACE_PAD_LANE_DOWN)) {
    wr(r, 0xAE, 2);
    unsigned a = adc(r, rd(r, 0x67), 0x0028); if (!cmpn(r, a, 0x0210)) a = 0x0210; wr(r, 0x67, a);
  }
  { unsigned a = sbc(r, rd(r, 0x67), 0x0010); if (neg(a)) a = 0; wr(r, 0x67, a); }
  if (rd(r, 0x98) & 0x0200) { unsigned a = adc(r, rd(r, 0x8A), 0x0018); if (!cmpn(r, a, 0x0210)) a = 0x0210; wr(r, 0x8A, a); }
  { unsigned a = sbc(r, rd(r, 0x8A), 0x0010); if (neg(a)) a = 0; wr(r, 0x8A, a); }
  if (rd(r, 0x98) & 0x0100) { unsigned a = adc(r, rd(r, 0x8C), 0x0018); if (!cmpn(r, a, 0x0210)) a = 0x0210; wr(r, 0x8C, a); }
  { unsigned a = sbc(r, rd(r, 0x8C), 0x0010); if (neg(a)) a = 0; wr(r, 0x8C, a); }
  // 4ABD $8E = (player - Johnny) >> 5, through $F0 / $F2
  { wr(r, 0xF0, rd(r, 0x78)); unsigned a = rd(r, 0x76);
    for (int k = 0; k < 5; k++) { wr(r, 0xF0, lsr(r, rd(r, 0xF0))); a = ror(r, a); }
    wr(r, 0xF2, a);
    wr(r, 0xF0, rd(r, 0x53)); a = rd(r, 0x51);
    for (int k = 0; k < 5; k++) { wr(r, 0xF0, lsr(r, rd(r, 0xF0))); a = ror(r, a); }
    wr(r, 0x8E, sbc(r, a, rd(r, 0xF2))); }                           // 4AE9 SBC $F2 -- the last ROR's carry
  if (!rd(r, 0xB0)) {
    // 4AF4 the collision: $A4 = (sideways relation << 4) | (lengthwise relation); 0 = touching on both axes
    wr(r, 0xA4, 0);
    wr(r, 0xF0, adc(r, 0x0100, rd(r, 0x51)));
    wr(r, 0xF2, adc(r, 0x00C0, rd(r, 0x76)));
    { unsigned a = adc(r, rd(r, 0xF2), 0x0200);
      if (!cmpn(r, a, rd(r, 0xF0))) {
        a = sbc(r, rd(r, 0xF2), 0x0180);
        if (!cmpn(r, a, rd(r, 0xF0))) { wr(r, 0xA4, rd(r, 0xA4) + 1); wr(r, 0xA4, rd(r, 0xA4) + 1); }
      } else wr(r, 0xA4, rd(r, 0xA4) + 1); }
    wr(r, 0xA6, 0);
    { r->c = 1; unsigned a = sbc(r, rd(r, 0x73), 0x1000);
      if (!cmpn(r, a, rd(r, 0x4E))) wr(r, 0xA6, rd(r, 0xA6) + 1);    // 4B22 BPL ->4B31
      else { a = adc(r, rd(r, 0x73), 0x1000); int n = cmpn(r, a, rd(r, 0x4E));
             if (!(a == rd(r, 0x4E)) && n) wr(r, 0xA6, rd(r, 0xA6) + 2); } }   // 4B2B BEQ / BPL -> none, else INC x2
    { unsigned a = rd(r, 0xA6); a = asl(r, a); a = asl(r, a); a = asl(r, a); a = asl(r, a);
      a |= rd(r, 0xA4); wr(r, 0xA4, a);
      int doSnd = 0;
      if (a) { wr(r, 0xA8, a); }                                      // 4B3F the side they came from
      else {                                                          // 4B46 touching: bump by $A8
        unsigned s = rd(r, 0xA8);
        if (s == 0x01) { cmpn(r, s, 1); bump4C3F(r); r->c = 0; wr(r, 0x69, adc(r, rd(r, 0x69), 0x0014)); }
        else if (s == 0x02) { cmpn(r, s, 2); bump4C84(r); r->c = 1; wr(r, 0x69, sbc(r, rd(r, 0x69), 0x000A)); }
        else if (s == 0x10) { cmpn(r, s, 0x10); side4CD0(r); }
        else if (s == 0x11) { cmpn(r, s, 0x11); bump4C3F(r); side4CD0(r); }
        else if (s == 0x12) { cmpn(r, s, 0x12); side4CD0(r); bump4C84(r); }
        else if (s == 0x20) { cmpn(r, s, 0x20); side4CE7(r); }
        else if (s == 0x21) { cmpn(r, s, 0x21); bump4C3F(r); side4CE7(r); }
        else if (s == 0x22) { cmpn(r, s, 0x22); side4CE7(r); bump4C84(r); }
        else cmpn(r, s, 0x22);
        doSnd = 1;
      }
      if (doSnd && !w[SR_SONG_POST_BUSY]) {                                      // 4BB2 the bump's sound: $1E02 = 80, $1E01 = 98, $1E00 = 19
        w[BR_SOUND_CMD + 2] = 0x80; w[BR_SOUND_CMD + 1] = 0x98; w[BR_SOUND_CMD] = 0x19;           //   and JSR $377E (the mailbox to $2140-$2143)
        if (r->io && r->io->sfx) r->io->sfx(r->io->ctx, 0x19, 0x98, 0x80);
      }
    }
    if (!w[SR_SONG_POST_BUSY] && r->io && r->io->apu) r->io->apu(r->io->ctx, w[0x4B]);    // 4BCB $2141 = $4B, $2140 = $89: the engine
  }
  // 4BDE the positions: speed >> 6 a frame (and the lateral ones, clamped to 0..$7000)
  r->c = 0; wr(r, 0x51, adc(r, rd(r, 0x51), (rd(r, 0x4A) >> 6) & 0x01FF));
  wr(r, 0x53, adc(r, rd(r, 0x53), 0));
  r->c = 0; wr(r, 0x76, adc(r, rd(r, 0x76), (rd(r, 0x6F) >> 6) & 0x01FF));
  wr(r, 0x78, adc(r, rd(r, 0x78), 0));
  { r->c = 0; unsigned a = adc(r, rd(r, 0x4E), rd(r, 0x65)); if (!cmpn(r, a, 0x7000)) a = 0x7000; wr(r, 0x4E, a);
    r->c = 1; a = sbc(r, rd(r, 0x4E), rd(r, 0x67)); if (neg(a)) a = 0; wr(r, 0x4E, a); }
  { r->c = 0; unsigned a = adc(r, rd(r, 0x73), rd(r, 0x8A)); if (!cmpn(r, a, 0x7000)) a = 0x7000; wr(r, 0x73, a);
    r->c = 1; a = sbc(r, rd(r, 0x73), rd(r, 0x8C)); if (neg(a)) a = 0; wr(r, 0x73, a); }
}                                                                     // 4C3E RTS

// 46CB / 46E1 / 4711 -- a lane brought to its goal, $80 a frame: `LDA lane / CMP #goal / BEQ / BMI -> ADC #0080, else SBC
// #0080 / AND #FF80 / STA lane` (the CMP's carry is the ADC's and the SBC's).
static void lane46CB(R* r, unsigned a, unsigned goal) {
  unsigned v = rd(r, a);
  int n = cmpn(r, v, goal);
  if ((v & 0xFFFF) == (goal & 0xFFFF)) return;
  v = n ? adc(r, v, 0x0080) : sbc(r, v, 0x0080);
  wr(r, a, v & 0xFF80);
}

// $7E:4677 -- the race step once the player has won (win4788 puts it in $485D's slot): the run-out.
//   4677  A (`$06` bit 7), once (`$BE`): task $34E3, the fade that ENDs the stage
//   468A  the HUD's marker hook $464D again once the camera's point passes $08:0400 (`$A2`, set by the win)
//   46A4  `STZ $06`: the step's tail reads no pad -- no steering, no boost
//   46A6  `$B0` == 1: `$98` = $8000 on the story's call (`$44`), so Johnny's engine stays on in the tail; then, by the
//         operand's low nibble (`$0384` & $0F): the re-race (`FF 09`) brings both lanes to the goals win4788 left in the
//         operands at $46CE / $46E4; the first race sets the lead `$88` at $1000 ahead and brings the player to $4000 --
//         each only while no song's post is open (`$0388`, the fanfare's). `$B2` (the lead at the line, 8-bit) counts to
//         0; then, `$88` set and the player on $4000: `$B0` = 2 and `$1444` + 1.
//   46AD / 4752  `JMP $48FD`
unsigned CtRaceTask4677(uint8_t* w, const CtRaceIo* io) {
  R rr = { w, 0, io }, *r = &rr;
  if (!rd(r, 0xBE) && (rd(r, SR_RACE_PAD) & 0x0080)) {                // 4677 LDA $BE / BNE; 467B LDA $06 / BIT #0080 / BEQ
    wr(r, 0xBE, rd(r, 0xBE) + 1);                                     // 4682 INC $BE
    taskAdd(r, 0x34E3);                                               // 4684 LDX #34E3 / JSR $395E
  }
  if (rd(r, 0xA2) && rd(r, 0x9E) == 0x0008) {                         // 468A LDA $A2 / BEQ; 468E LDA $9E / CMP #0008 / BNE
    r->c = 1; sbc(r, rd(r, 0x9C), 0x0400);                            // 4695 LDA $9C / SBC #0400 (the CMP's carry) / BCC
    if (r->c) { wr(r, 0xA2, 0); vblAdd(r, 0x464D); }                  // 469C STZ $A2 / LDX #464D / JSR $3974
  }
  wr(r, SR_RACE_PAD, 0);                                              // 46A4 STZ $06
  if (rd(r, 0xB0) == 0x0001) {                                        // 46A6 LDA $B0 / CMP #0001 / BEQ
    int tail = 0;                                                     //   (-> 46AD / 4752: straight to $48FD)
    r->c = 1;
    wr(r, 0x98, 0);                                                   // 46B0 STZ $98
    if (rd(r, SR_RACE_STORY)) wr(r, 0x98, 0x8000);                    // 46B2 LDA $44 / BEQ / LDA #8000 / STA $98
    if (rd(r, FR_SEQUENCE_ENTRY) & 0x000F) {                          // 46BB LDA $0384 / AND #000F / BEQ ->46F9
      if (rd(r, SR_SONG_POST_BUSY) & 0x00FF) tail = 1;                // 46C3 LDA $0388 / AND #00FF / BNE ->46AD
      else {
        lane46CB(r, 0x4E, rd(r, SR_OVL_RACE_LANE1_GOAL_OPERAND));     // 46CB (the operand win4788 may rewrite)
        lane46CB(r, 0x73, rd(r, SR_OVL_RACE_LANE2_GOAL_OPERAND));     // 46E1
      }
    } else {
      wr(r, 0x63, 0);                                                 // 46F9 STZ $63
      unsigned d = sbc(r, rd(r, 0x51), rd(r, 0x76));                  // 46FB LDA $51 / SBC $76 (46A8's carry: set)
      if (!cmpn(r, d, 0x1000)) wr(r, 0x88, 0x0001);                   // 46FF CMP #1000 / BMI; 4704 LDA #0001 / STA $88
      if (rd(r, SR_SONG_POST_BUSY) & 0x00FF) tail = 1;                // 4709 LDA $0388 / AND #00FF / BNE ->4752
      else lane46CB(r, 0x4E, 0x4000);                                 // 4711 LDA $4E / CMP #4000 ...
    }
    if (!tail) {
      uint8_t b = w[0xB2];                                            // 4727 SEP #20 / LDA $B2 / BEQ
      if (b) { b = (b & 0x80) ? (uint8_t)(b + 1) : (uint8_t)(b - 1); w[0xB2] = b; }   // 472D BPL -> DEC A, else INC A / STA $B2
      if (!rd(r, 0xB2) && rd(r, 0x88) && (rd(r, 0x4E) & 0xFFFE) == 0x4000) {   // 4735 REP #20 / LDA $B2 / BNE; 473B; 473F
        wr(r, 0x65, 0); wr(r, 0x67, 0);                               // 4749 STZ $65 / STZ $67
        wr(r, 0xB0, rd(r, 0xB0) + 1); wr(r, SR_RACE_BIKE2_UNPLACED, rd(r, SR_RACE_BIKE2_UNPLACED) + 1);   // 474D INC $B0 / INC $1444
      }
    }
  }
  raceTail48FD(r);                                                    // 46AD / 4752 JMP $48FD
  return 0x4677;
}

// $7E:4755 -- the win's wait (win4788 puts it in $4339's slot, 8-bit): once the fanfare's post is done (`$0388` clear) and
// the sound processor reports music tracks playing (`$2143` & $0F: the driver's status, audio_spc_driver.md), the frame
// counter `$08` = 0, page A's script goes to $41A6 (the camera's run-out, to the END) and this slot becomes $416D.
unsigned CtRaceTask4755(uint8_t* w, const CtRaceIo* io) {
  R rr = { w, 0, io }, *r = &rr;
  if (w[SR_SONG_POST_BUSY]) return 0x4755;                                       // 4757 LDA $0388 / BNE -> RTS
  if (!io || !io->port) return 0x4755;                                //   (no sound processor: no status, as a script's F5)
  if (!(io->port(io->ctx, 3) & 0x0F)) return 0x4755;                  // 475C LDA $2143 / AND #0F / BEQ -> RTS
  w[SR_FRAME_COUNT] = 0;                                              // 4763 STZ $08
  wr(r, SR_PAGE_A_IP, 0x41A6);                                        // 4765 LDX #41A6 / STX $0A20
  return 0x416D;                                                      // 476B LDX #416D / JMP $39B1
}

// $7E:416D -- the win's camera: two frames in four (`LDA $08 / LSR A / LSR A / BCC`: bit 1 clear), page A's r0 (`$0A00`)
// steps to $00A0, r6 (`$0A0C`) to $0038 and r2 (`$0A04`) to $0090, one each (`CMP / BEQ / BMI -> INC, else DEC`). The
// script removes it at $41AB.
void CtRaceTask416D(uint8_t* w) {
  static const struct { unsigned a, goal; } g[3] = { { SR_PAGE_A_REG, 0x00A0 }, { SR_PAGE_A_REG + 2 * 6, 0x0038 }, { SR_PAGE_A_REG + 2 * 2, 0x0090 } };
  R rr = { w, 0, NULL }, *r = &rr;
  if (rd(r, SR_FRAME_COUNT) & 0x0002) return;                         // 416D LDA $08 / LSR A / LSR A / BCC, else RTS
  for (int i = 0; i < 3; i++) {                                       // 4178 / 4187 / 4196
    unsigned v = rd(r, g[i].a);
    int n = cmpn(r, v, g[i].goal);
    if (v == g[i].goal) continue;
    wr(r, g[i].a, n ? v + 1 : v - 1);
  }
}

// $7E:4339 -- the camera and the steering masks (D = $0A00, set by the task itself: `LDA #0A00 / TCD`).
//   4339  on the story's call (`$0044` != 0, `FF 09`'s INC / the attract leaves it 0): the pad `$0006` through $43B8 (R,
//         bit 4: $0A3A up to 12, else down to 0) and $43D5 (L, bit 5: $0A3C), then the angle `$0A0A += ($3A >> 2) - ($3C >> 2)`
//   4361  the masks: X = (($0A0A + $40) >> 6) & $0E; `$00B6 = $7E:4319,X`, `$00B8 = $7E:4329,X` -- which d-pad bit steers
//         which way for the camera's quarter (the tables are the overlay's own words)
//   4380  every second frame (`$0008` bit 0): X (bit 6) raises `$0A00/$0A04/$0A0C` while `$0A00 < $7F`; else A (bit 7)
//         lowers them while `$0A00 >= $60` -- the camera's height, which nothing in the race reads
enum { TMP_TURN_RIGHT = 0x0AF0, TMP_TURN_LEFT = 0x0AF2 };   // (what R and L held turn the camera by this frame)
void CtRaceTask4339(uint8_t* w) {
  R rr = { w, 0, 0 }, *r = &rr;
  if (rd(r, SR_RACE_STORY)) {
    unsigned pad = rd(r, SR_RACE_PAD);
    { unsigned x = rd(r, SR_RACE_CAMERA_R);                           // 43B8
      if (pad & 0x0010) { x++; if (!(x < 0x000C)) x = 0x000C; } else if (x) x--;
      wr(r, SR_RACE_CAMERA_R, x); }
    { unsigned x = rd(r, SR_RACE_CAMERA_L);                           // 43D5
      if (pad & 0x0020) { x++; if (!(x < 0x000C)) x = 0x000C; } else if (x) x--;
      wr(r, SR_RACE_CAMERA_L, x); }
    unsigned a = lsr(r, rd(r, SR_RACE_CAMERA_R)); a = lsr(r, a); wr(r, TMP_TURN_RIGHT, a);   // 434B LDA $3A / LSR / LSR / STA $F0
    a = lsr(r, rd(r, SR_RACE_CAMERA_L)); a = lsr(r, a); wr(r, TMP_TURN_LEFT, a);
    r->c = 0; a = adc(r, rd(r, SR_PAGE_A_REG + 2 * 5), rd(r, TMP_TURN_RIGHT));   // 4357 LDA $0A / CLC / ADC $F0
    r->c = 1; a = sbc(r, a, rd(r, TMP_TURN_LEFT));                            //      SEC / SBC $F2
    wr(r, SR_PAGE_A_REG + 2 * 5, a);
  }
  { r->c = 0; unsigned a = adc(r, rd(r, SR_PAGE_A_REG + 2 * 5), 0x0040);   // 4361
    for (int k = 0; k < 6; k++) a = lsr(r, a);
    unsigned x = a & 0x000E;
    wr(r, SR_RACE_PAD_LANE_DOWN, rd(r, SR_OVL_RACE_PAD_DOWN_MASKS + x)); wr(r, SR_RACE_PAD_LANE_UP, rd(r, SR_OVL_RACE_PAD_UP_MASKS + x)); }
  unsigned pad = rd(r, SR_RACE_PAD);
  if (pad & 0x0040) {                                                 // 4380 BIT #0040 -- X
    if (rd(r, SR_FRAME_COUNT) & 1) {                                  // LDA $0008 / LSR / BCC
      if (!cmpn(r, rd(r, SR_PAGE_A_REG), 0x007F)) return;             // CMP #007F / BPL -> RTS
      wr(r, SR_PAGE_A_REG + 2 * 2, rd(r, SR_PAGE_A_REG + 2 * 2) + 1); wr(r, SR_PAGE_A_REG, rd(r, SR_PAGE_A_REG) + 1); wr(r, SR_PAGE_A_REG + 2 * 6, rd(r, SR_PAGE_A_REG + 2 * 6) + 1);
      return;
    }
  }
  if (pad & 0x0080) {                                                 // 439C BIT #0080 -- A
    if (rd(r, SR_FRAME_COUNT) & 1) {
      if (cmpn(r, rd(r, SR_PAGE_A_REG), 0x0060)) return;              // CMP #0060 / BMI -> RTS
      wr(r, SR_PAGE_A_REG + 2 * 2, rd(r, SR_PAGE_A_REG + 2 * 2) - 1); wr(r, SR_PAGE_A_REG, rd(r, SR_PAGE_A_REG) - 1); wr(r, SR_PAGE_A_REG + 2 * 6, rd(r, SR_PAGE_A_REG + 2 * 6) - 1);
    }
  }
}

// The script interpreter is the stage machine's (CtSeqScript, seq_stage.c); the race's one inline call sets the page's IP
// (pgw16, seq_stage_int.h).

// $7E:3F59 -- the race's one inline call: `JSR $3448 / AND #0002 / TAX / LDA $3F66,X / STA $20 / RTS`. $3448 is the overlay's
// RNG: `$039B` + 1 (8-bit), then the byte at $C0:FE00 + it. Which camera intro page A plays.
static void call3F59(R* r, unsigned page, const CtRaceIo* io) {
  uint8_t c = (uint8_t)(r->w[SR_OVERLAY_RNG_INDEX] + 1);
  r->w[SR_OVERLAY_RNG_INDEX] = c;
  unsigned v = io ? CtRomByte(io->rom, io->romLen, 0xFE00 + c) : 0;
  unsigned x = v & 0x0002;
  pgw16(r, page, 0x20, rd(r, SR_OVL_RACE_CAMERA_INTROS + x));
}

static int raceCall(uint8_t* w, unsigned page, unsigned tgt, const CtRaceIo* io) {
  R rr = { w, 0, io };
  if (tgt == 0x3F59) { call3F59(&rr, page, io); return 0; }
  return -1;
}

int CtRaceScript(uint8_t* w, unsigned page, const CtRaceIo* io) { return CtSeqScript(w, page, io, raceCall); }

// $7E:42BD -- the pad's three words, rotated once a frame (D = $0000): `LDA $02 / STA $F0 / LDA $04 / STA $02 / LDA $06 /
// STA $04 / LDA $F0 / STA $06`. The NMI (C3/0A8E) puts the pad in $02; after this task, $06 is it -- what $4339 and $485D
// read -- and $02/$04 hold the two before. ($F0 keeps the word, as the ROM leaves it.)
void CtRaceTask42BD(uint8_t* w) {
  R rr = { w, 0, 0 }, *r = &rr;
  unsigned t = rd(r, 0x02);
  wr(r, 0xF0, t); wr(r, 0x02, rd(r, 0x04)); wr(r, 0x04, rd(r, SR_RACE_PAD)); wr(r, SR_RACE_PAD, t);
}

// ---- the race: entries 0 and 9, $7E:3B48 ----

static unsigned raceTask(uint8_t* w, unsigned slot, unsigned t, const CtRaceIo* io);
// The frames a song's post is still inside C3/09A4's JSL C7/0004 (`$0388` set; the NMIs run on over it: CtSeqStageSongTick).
// The win's fanfare (`$038A` = 1B, win4788) is the race's one post of this kind; $4677 and $4755 read `$0388`.
static int s_songHold;
static unsigned raceHook(uint8_t* w, unsigned slot, unsigned h, const CtRaceIo* io) { (void)slot; return CtRacePicHook(io->pic, w, h, io); }

// The setup $7E:3B48's own master cycles, NMI off, by its arm: the story's from `--callrom 7E3B48` (CT_CALLROM_NONMI=1,
// $0384 = 20, the song's post left to the host's SPC; sequence_table.md sec. 12), the attract's (`FF 60`) from
// `ct.exe --racepiccmp` with RACEPICCMP_SPAN=7E3B48,7E300D.
long CtRaceStageSetupCycles(uint8_t operand) { return (operand & 0x40) ? 10205558L : 9521394L; }

int CtRaceStageOpen(uint8_t* w, uint8_t operand, const CtRaceIo* io) {
  R rr = { w, 0, io }, *r = &rr;
  if (CtSeqStageBegin(w, operand, io) < 0) return -1;
  if ((operand & 0x1F) != 0 && (operand & 0x1F) != 9) return -1;      // entries 0 and 9: $7E:3B48
  s_songHold = 0;
  // $7E:3B48 -- the race's setup, its logic
  if (operand & 0x0F) w[SR_RACE_STORY]++;                             // 3B48 LDA $0384 / AND #0F / BEQ / INC $44
  if (!(operand & 0x20)) {                                            // 3B51 BIT #20 / BNE / LDA #2C / JSR $375F: the song
    w[FR_SEQUENCE_SONG] = 0x2C; w[SR_SONG_POSTED] = 0x2C;
    w[BR_SOUND_CMD + 1] = 0x2C; w[BR_SOUND_CMD] = 0x10; w[BR_SOUND_CMD + 2] = 0xFF; w[BR_SOUND_CMD + 3] = 0xFF;
    if (io && io->post) io->post(io->ctx);
  }
  if (io && io->pic) CtRacePicSetupA(io->pic, w, io);                 // 3B5D-3C4E: the picture's loads
  // $7E:45D6 (JSR at 3C51): the start values
  if (w[SR_RACE_STORY]) {                                             // the story's call: six bytes of the overlay's own code
    w[SR_OVL_RACE_PANEL_LIST + 0xB] = 0xD8; w[SR_OVL_RACE_MARKER_SPAN_OPERAND] = 0xD8; w[SR_OVL_RACE_MARKER_Y_OPERAND] = 0xD8; w[SR_OVL_RACE_PANEL_LIST + 0xF] = 0xE8; w[SR_OVL_RACE_PANEL_LIST] = 0x06; w[SR_OVL_RACE_LABEL_LIST] = 0x01;
  } else { w[0xBA] = 0x80; w[0x9A] = 0x03; }
  wr(r, 0x55, 0x4000); wr(r, 0x59, 0x4000); wr(r, 0x7A, 0x3000); wr(r, 0x7E, 0x5000);
  wr(r, 0xAE, 0); wr(r, 0x4E, 0x6000); wr(r, 0x73, 0x2000); wr(r, 0xA8, 0x0020);
  wr(r, 0xA2, 1); wr(r, 0xA0, 1); wr(r, SR_RACE_BIKE2_UNPLACED, 0);
  wr(r, SR_RACE_PAD_LANE_DOWN, rd(r, SR_OVL_RACE_PAD_DOWN_MASKS)); wr(r, SR_RACE_PAD_LANE_UP, rd(r, SR_OVL_RACE_PAD_UP_MASKS));
  if (io && io->pic) CtRacePicTables(w);                              // 4640 JMP $4309: the picture's tables
  w[SR_HDMAEN_SHADOW] = 0x3F;                                                   // 3C4C (then 3C70's $3E on the story's branch)
  if (!(operand & 0x40)) {                                            // 3C54 BIT #0040 / BNE: the story's scripts
    wr(r, SR_PAGE_A_IP, 0x3F14); wr(r, SR_PAGE_B_IP, 0x400A);
    wr(r, FR_SEQUENCE_FADE_PERIOD, 0x0808); w[SR_HDMAEN_SHADOW] = 0x3E; wr(r, SR_RACE_POINTS, 0);
  } else {                                                            // 3C7C the attract's: the curtain and its window
    wr(r, FR_SEQUENCE_FADE_PERIOD, 0x0808);
    wr(r, FV_WIPE_TABLE_PTR + 2, 0x007E); wr(r, FV_WIPE_TABLE_PTR, 0xE000); wr(r, FV_WIPE_STEP, 0);   // 3C82-3C8E (`STZ $0351` 16-bit: $0352's low byte too)
    w[SR_OVL_ABORT_CURTAIN_OPERAND] = 0x02;                                                 // 3C93 STA $7E4259: $424D's `LDA #imm` -- the close
    if (io && io->pic) {                                              // 3C9B-3CB0, 16-bit stores: each writes the next register
      static const uint8_t wr16[][2] = { { 0x23, 0x22 }, { 0x24, 0x00 }, { 0x24, 0x22 }, { 0x25, 0x00 }, { 0x25, 0x22 },
                                         { 0x26, 0x00 }, { 0x27, 0xFF }, { 0x28, 0x00 }, { 0x2E, 0x17 }, { 0x2F, 0x04 } };
      for (unsigned k = 0; k < sizeof wr16 / sizeof wr16[0]; k++) CtSeqPicWrite(&io->pic->p, wr16[k][0], wr16[k][1], 0);
    }
    wr(r, SR_RACE_DEMO_VISITS, rd(r, SR_RACE_DEMO_VISITS) + 1);       // 3CB3 LDA $0397 / INC A / STA $0397 -- kept across visits
    if (!(rd(r, SR_RACE_DEMO_VISITS) & 1)) { wr(r, SR_PAGE_A_IP, 0x404D); wr(r, SR_PAGE_B_IP, 0x415E); }   // 3CBA LSR / BCS: the two camera runs in turn
    else { wr(r, SR_PAGE_A_IP, 0x40C3); wr(r, SR_PAGE_B_IP, 0x415E); }
  }
  if (CtRaceScript(w, SR_PAGE_A_REG, io) < 0) return -1;              // 3CD8 JSR $3749 -- page A runs once in the setup
  wr(r, SR_OVL_357B_PRE_CALL_OPERAND, 0x45B0); wr(r, SR_OVL_THREAD_CALL_OPERAND, 0x51D1);   // 3CDB / 3CE1: two words of the overlay
  if (io && io->pic) { CtRacePicSetupB(io->pic, w, io); CtRacePicCgram(io->pic, w); }   // 3CEA-3D44, then $7E:300D's $388B
  // $7E:300D .. 301E: $388B (CGRAM), $31B0 (the vblank), JSL C3/08D0 (one NMI, run here), NMI on, STZ $00, STZ $0392
  g_ctRaceOpenNmi = 1;
  CtSeqStageNmiHooks(w, 0, io, (io && io->pic) ? raceHook : NULL, raceTask);
  g_ctRaceOpenNmi = 0;
  wr(r, SR_STAGE_END, 0); wr(r, SR_PAUSED, 0);
  if (io && io->pic) CtRacePicThread(io->pic, w);                    // 3023: the main loop's first pass
  return 0;
}

// The race's tasks (the logic ones; the picture's are in seq_racepic.c).
static unsigned raceTask(uint8_t* w, unsigned slot, unsigned t, const CtRaceIo* io) {
  switch (t) {
    case 0x3749: CtRaceScript(w, SR_PAGE_A_REG, io); return t;
    case 0x3754: CtRaceScript(w, SR_PAGE_B_REG, io); return t;
    case 0x42BD: CtRaceTask42BD(w); return t;
    case 0x4F54:                                                      // the HUD and the sprites; its logic, the score's floor
      if (io && io->pic) CtRacePicTask(io->pic, w, slot, t, io); else CtRaceTask4F54(w);
      return t;
    case 0x4339: CtRaceTask4339(w); return t;
    case 0x44CE: return CtRaceTask44CE(w) ? t : 0;
    case 0x485D: return CtRaceStep485D(w, io);
    case 0x4677: return CtRaceTask4677(w, io);                        // the win's: the run-out, the wait, the camera
    case 0x4755: return CtRaceTask4755(w, io);
    case 0x416D: CtRaceTask416D(w); return t;
    case 0x347A: case 0x3495: case 0x34E3: return CtSeqTaskFade(w, slot, t, io);   // the brightness (the overlay's own)
    case 0x424D: case 0x4283: return CtSeqTaskAbort(w, t, io);        // the attract's button
    case 0x3D72:                                                      // the attract's curtain: C3/01E4, then HDMA channel 0's
      CtSeqCurtain01E4(w, slot, io);                                  //   table by the call's parity (3D78 LDA $0351 / LSR A)
      if (io && io->pic) io->pic->ch[0].aAdr = (w[FV_WIPE_STEP] & 1) ? 0x3D64 : 0x3D6B;   // STX $4302
      return t;
    default:                                                          // the picture's tasks
      if (io && io->pic) CtRacePicTask(io->pic, w, slot, t, io);
      return t;
  }
}

int CtRaceStageFrame(uint8_t* w, uint16_t joy, const CtRaceIo* io) {
  int st = CtSeqStageNmiHooks(w, joy, io, (io && io->pic) ? raceHook : NULL, raceTask);
  if (st != 2) s_songHold = CtSeqStageSongTick(w, io, s_songHold);    // the win's fanfare (`$038A` = 1B)
  // $7E:3023 the main loop's pass -- but not under a song's post: C3/09A4's JSL sits in the NMI that interrupted the loop,
  // which goes on only once that NMI returns (the win's fanfare: twenty frames with the bikes' frame requests unserved).
  if (st != 2 && io && io->pic && !s_songHold) CtRacePicThread(io->pic, w);
  // The END is the main loop's: `3023 JSR $51D1 / 3026 LDA $00 / BEQ` reads `$00` only once the pass returns, and a pass
  // parked at 5211 (waiting on `$39` for the hook $5221) returns NMIs later; the NMIs run on meanwhile.
  if (st == 1 && io && io->pic && io->pic->thread) return 0;
  return st;
}

// $7E:302A -- the teardown after the END: NMI and HDMA off, forced blank, the driver reset, `JML $C0:0000` (the host's reboot).
void CtRaceStageClose(uint8_t* w, const CtRaceIo* io) { CtSeqStageEnd(w, io); }

// $7E:4F54 -- the HUD's task, its one piece of logic. Everything else in it draws (the minimap's markers, the boost icons,
// REST, BEST, the score), but on the story's call it reaches `$5116` every frame (4F8A-4F90 or 4FA1-4FA7, `$0384` bit 6
// clear), and that routine floors the score before drawing it: 51A2 `LDA $69 / BPL / LDA #0000 / STA $69`. $485D runs
// after it, so a trailing player's `DEC $69` leaves FFFF until the next frame. The win's jackpots read $69.
void CtRaceTask4F54(uint8_t* w) {
  if (w[FR_SEQUENCE_ENTRY] & 0x40) return;                                       // 4F85 / 4F9C BIT #0040: the attract's arm draws less
  if (w[0x6A] & 0x80) { w[0x69] = 0; w[0x6A] = 0; }                   // 51A2
}

// $7E:44CE -- the score counted down after the finish (485D puts it in $4339's slot): every 4th frame (`$08` & 3 = 0) `$69`
// loses 2000, else 200, else 20, else 2 -- the first that fits (`SEC / SBC / BCS`, the `ADC` putting it back); under 2 the
// task removes itself (44F8 JMP $39A7). Returns 0 then.
int CtRaceTask44CE(uint8_t* w) {
  static const unsigned step[4] = { 2000, 200, 20, 2 };
  if (w[SR_FRAME_COUNT] & 3) return 1;                                // 44CE LDA $08 / AND #0003 / BNE
  unsigned a = (unsigned)(w[0x69] | (w[0x6A] << 8));
  for (int i = 0; i < 4; i++)
    if (a >= step[i]) { a -= step[i]; w[0x69] = (uint8_t)a; w[0x6A] = (uint8_t)(a >> 8); return 1; }
  return 0;
}
