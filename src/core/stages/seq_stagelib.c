// seq_stagelib.c -- the $C3 overlay's routines over the bare WRAM image that more than one entry runs: the RNG C3/02DD
// ($7E:3443: the curtain's seed, the stars' draws), the 128 stars $5777 and their frame $579B, and the mode-7 matrix $56B4.
// They sit in entry 4's part of the overlay (disasm/notes/sequence_table.md sec. 15: seq_entry4.c runs them every frame);
// the ending's star screen and its planet call them too (seq_ending.c, seq_endingpic.c), and the stage machine's curtain
// draws its seed from the RNG (seq_stage.c).
#include <string.h>
#include "stage_init.h"
#include "draw_list.h"   // CtDrawListClear
#include "seq_entry4.h"   // their declarations (and CtRaceIo, through seq_race.h)
#include "seq_wram.h"   // CT_SEQ_W16 / CT_SEQ_W16_PUT: the WRAM word helpers
#include "seq_ram.h"
#include "field_ram.h"
#include "field_vm.h"
#include "world_ram.h"

static unsigned rd(const uint8_t* w, unsigned a) { return CT_SEQ_W16(w, a); }
static void wr(uint8_t* w, unsigned a, unsigned v) { CT_SEQ_W16_PUT(w, a, v); }

// $7E:3443 -> C3/02DD, the overlay's RNG (M = 8): `ROL A / ADC $0386 / STA $0386 / TXA / ADC $0386 / ADC $0008 / CMP $2137 /
// ADC $213C / SBC $213D / ADC $0386 / ADC $00F0 / EOR $00F2 / ADC $00F4 / SBC $213D / STA $0386`, the carry threaded through.
// The beam counters are the timing rule's virtual beam on both sides (CLAUDE.md; snes/snes.c snes_readBBus): $213C = $0351, $213D =
// 00. `CMP $2137` latches the counters and reads the open bus -- the operand's last byte, 21 -- so it only sets the carry.
uint8_t CtSeqRng02DD8(uint8_t* w, uint8_t a, int* c, unsigned x) {
  unsigned t;
  int nc = a >> 7; a = (uint8_t)((a << 1) | *c); *c = nc;             // 02DD ROL A
  t = a + w[FR_C3_SEED] + *c; a = (uint8_t)t; *c = t > 0xFF;              // 02DE ADC $0386
  w[FR_C3_SEED] = a;                                                      // 02E1 STA $0386
  a = (uint8_t)x;                                                     // 02E4 TXA
  t = a + w[FR_C3_SEED] + *c; a = (uint8_t)t; *c = t > 0xFF;              // 02E5 ADC $0386
  t = a + w[SR_FRAME_COUNT] + *c; a = (uint8_t)t; *c = t > 0xFF;              // 02E8 ADC $0008
  *c = a >= 0x21;                                                     // 02EB CMP $2137
  t = a + w[FV_WIPE_STEP] + *c; a = (uint8_t)t; *c = t > 0xFF;              // 02EE ADC $213C
  if (!*c) { *c = a != 0; a--; }                                      // 02F1 SBC $213D (00)
  t = a + w[FR_C3_SEED] + *c; a = (uint8_t)t; *c = t > 0xFF;              // 02F4 ADC $0386
  t = a + w[FR_SEED_TERM_F0] + *c; a = (uint8_t)t; *c = t > 0xFF;              // 02F7 ADC $00F0
  a ^= w[FR_SEED_TERM_F2];                                                     // 02FA EOR $00F2
  t = a + w[FR_SEED_TERM_F4] + *c; a = (uint8_t)t; *c = t > 0xFF;              // 02FD ADC $00F4
  if (!*c) { *c = a != 0; a--; }                                      // 0300 SBC $213D (00)
  w[FR_C3_SEED] = a;                                                      // 0303 STA $0386
  return a;
}

// $7E:5777 -- the setup's 128 stars (X = 0..1FC by 4): $0C00,X / $0C01,X = two draws (the star's x / y), $0E00,X = a third
// & 7F (its depth), then `STX $00F2` -- which the next star's draws EOR in. A and the carry run on from draw to draw;
// `CPX #0200` clears the carry between stars. The first draw's A and carry are what page A's first visit left (`a`, `c`).
void CtSeqStars5777(uint8_t* w, uint8_t a, int c) {
  for (unsigned x = 0; x < 0x200; x += 4) {
    a = CtSeqRng02DD8(w, a, &c, x); w[SR_STAR_X + x] = a;                      // 577A JSR $3443 / STA $0C00,X
    a = CtSeqRng02DD8(w, a, &c, x); w[SR_STAR_Y + x] = a;                      // 5780 JSR $3443 / STA $0C01,X
    a = CtSeqRng02DD8(w, a, &c, x); a &= 0x7F; w[SR_STAR_DEPTH + x] = a;           // 5786 JSR $3443 / AND #7F / STA $0E00,X
    wr(w, FR_SEED_TERM_F2, x);                                                 // 578E STX $00F2: the next star's draws read it
    c = 0;                                                            // 5795 CPX #0200 (X < 200)
  }
}

// The hardware divider as LakeSnes has it ($4204 / $4206 -> $4214): a divisor of 0 gives FFFF.
static unsigned div16(unsigned n, unsigned d) { return d ? (n & 0xFFFF) / d : 0xFFFF; }

// One axis of a star on the screen (57DB-5845): the byte `v` (signed) * 256 / the depth, its low byte halved, the sign
// put back, then `ADC #centre` with the carry the PHP before the divide saved (`c`). Returns the coordinate; `*c` its carry.
static uint8_t starAxis(uint8_t v, uint8_t depth, unsigned centre, int* c) {
  unsigned n = (unsigned)v << 8;                                      // REP / XBA / AND #FF00
  if (n & 0x8000) n = ((n ^ 0xFFFF) + 1) & 0xFFFF;                    // BPL / EOR #FFFF / INC A
  uint8_t q = (uint8_t)(div16(n, depth) & 0xFF) >> 1;                 // STA $4204 / $44 -> $4206 / LDA $4214 / LSR A
  if (v & 0x80) q = (uint8_t)((q ^ 0xFF) + 1);                        // PLP / BPL / EOR #FF / INC A
  unsigned t = q + centre + *c;                                       // ADC #80 / ADC #70
  *c = t > 0xFF;
  return (uint8_t)t;
}

// $7E:579B -- the stars' frame (M = 8, Y = $11 .. 1FC by 4): each star's depth $0E00,Y moves by page B's r0 ($0B00, signed);
// one that leaves the field (past 7F forwards, below 0 backwards) is drawn again at a new place (two draws, X = the task's
// slot); its x / y ($0C00 / $0C01) move by page B's r1 / r2 ($0B02 / $0B04), and its sprite is written to the OAM shadow:
// x = $0C00 * 256 / depth + 80, y = $0C01 * 256 / depth + 70, the tile 60 + depth / 8, the attributes 32 for the far tiles
// (< 68) -- 02 once the call $5640 has made the `BMI` at $582E a `BRA` (`$582E = 0080`). The carry runs through the whole loop
// as the ROM threads it; X and the carry are the caller's (entry 4's task: its slot, clear -- the dispatcher's `CPX #0020`).
void CtSeqStars579B(uint8_t* w, unsigned slot, int c) {
  unsigned y = rd(w, SR_OAM_CURSOR);                                         // 579D LDY $11
  for (unsigned guard = 0; guard < 0x4000; guard++) {
    uint8_t a = w[SR_PAGE_B_REG];                                            // 579F LDA $0B00
    unsigned t = a + w[SR_STAR_DEPTH + y] + c;                               // 57A4 / 57AD ADC $0E00,Y
    int respawn;
    if (!(a & 0x80)) {                                                // 57A2 BMI
      a = (uint8_t)t;
      c = a >= 0x7F; respawn = !(((a - 0x7F) & 0x80));                // 57A7 CMP #7F / BMI -> 57C0
    } else {
      a = (uint8_t)t; c = t > 0xFF; respawn = (a & 0x80) != 0;        // 57B0 BPL -> 57C0
    }
    if (respawn) {                                                    // 57B2 PHA
      uint8_t r = CtSeqRng02DD8(w, a, &c, slot); w[SR_STAR_X + y] = r;         // 57B3 JSR $3443 / STA $0C00,Y
      r = CtSeqRng02DD8(w, r, &c, slot); w[SR_STAR_Y + y] = r;                 // 57B9 JSR $3443 / STA $0C01,Y
    }                                                                 // 57BF PLA
    a &= 0x7F; w[SR_STAR_DEPTH + y] = a;                                     // 57C0 AND #7F / STA $0E00,Y
    t = a + 0x80 + c; uint8_t depth = (uint8_t)t; c = t > 0xFF;       // 57C5 ADC #80
    w[SR_STAR_DIVISOR] = depth;                                                // 57C7 STA $44
    t = w[SR_PAGE_B_REG + 2] + w[SR_STAR_X + y] + c; w[SR_STAR_X + y] = (uint8_t)t; c = t > 0xFF;   // 57C9 LDA $0B02 / ADC $0C00,Y
    t = w[SR_PAGE_B_REG + 4] + w[SR_STAR_Y + y] + c; w[SR_STAR_Y + y] = (uint8_t)t; c = t > 0xFF;   // 57D2 LDA $0B04 / ADC $0C01,Y
    w[WR_OAM_SHADOW + 2 + y] = (uint8_t)(0x60 + ((depth >> 3) & 0x0F));          // 57F0 LDA $44 / LSR x3 / AND #0F / ADC #60
    w[WR_OAM_SHADOW + y] = starAxis(w[SR_STAR_X + y], depth, 0x80, &c);         // 57DB .. 580C
    int c2 = c;                                                       // 5812 PHP (the carry of 580A's ADC)
    int far = w[SR_OVL_STARS_FAR_BRANCH_OP] == 0x30 && ((w[WR_OAM_SHADOW + 2 + y] - 0x68) & 0x80);   // 5829 CMP #68 / 582E BMI (or BRA)
    w[WR_OAM_SHADOW + 3 + y] = far ? 0x32 : 0x02;                                // 5830 / 5834 / 5836 STA $0703,Y
    w[WR_OAM_SHADOW + 1 + y] = starAxis(w[SR_STAR_Y + y], depth, 0x70, &c2);        // 5839 .. 5845
    c = c2;
    y = (y + 4) & 0xFFFF;                                             // 5848 INY x4
    c = y >= 0x0200;                                                  // 584C CPY #0200 / BEQ -> RTS
    if (y == 0x0200) break;
  }
}

// $7E:56D1 (M = 16, D = $0A00): |v| * page A's r0 through $7E:31BF, the high word's middle ($F5) with v's sign put back.
static unsigned spin56D1(uint8_t* w, unsigned v) {
  const unsigned d = 0x0A00;
  int neg = (v & 0x8000) != 0;                                        // 56D1 PHP / BPL
  if (neg) v = ((v ^ 0xFFFF) + 1) & 0xFFFF;                           // 56D4 EOR #FFFF / INC A
  wr(w, d + 0xF0, v);                                                 // 56D8 STA $F0
  wr(w, d + 0xF2, rd(w, d + 0x00));                                   // 56DA LDA $00 / STA $F2
  CtSeqMul31BF(w, d);                                                 // 56DE JSR $31BF
  unsigned a = rd(w, d + 0xF5);                                       // 56E1 LDA $F5
  return neg ? ((a ^ 0xFFFF) + 1) & 0xFFFF : a;                       // 56E3 PLP / BPL / EOR #FFFF / INC A
}

// $7E:56B4 (D = $0A00) -- the mode-7 matrix from page A's r5 scaled by r0: r10 = r13 = cos r5 * r0, r11 = sin r5 * r0, r12 =
// -r11 (the hook $5654 writes them).
void CtSeqMatrix56B4(uint8_t* w, const CtRaceIo* io) {
  const unsigned d = 0x0A00;
  unsigned a = spin56D1(w, CtSeqSine(io, rd(w, d + 0x0A) + 0x0100));  // 56B4 LDA $0A / JSR $3461 / JSR $56D1
  wr(w, d + 0x14, a); wr(w, d + 0x1A, a);                             // 56BC STA $14 / STA $1A
  a = spin56D1(w, CtSeqSine(io, rd(w, d + 0x0A)));                    // 56C0 LDA $0A / JSR $3465 / JSR $56D1
  wr(w, d + 0x16, a);                                                 // 56C8 STA $16
  wr(w, d + 0x18, ((a ^ 0xFFFF) + 1) & 0xFFFF);                       // 56CA EOR #FFFF / INC A / STA $18
}

// The sequence overlay's common init ($7E:3063, the first JSR of every `JML $C3:0000`), its WRAM half: the stores and
// fills of 3063 / 3092 / 30BD / 30E9 / 30F6 / 30F9, for the native entries (the title, the credits). It clears $1BF6,
// whose fade-out bit world 7's `28 00` leaves set (C2/20D1) and the next world's `29 01` tests (C2/2116). $3177's four
// sound commands are the title's sound model's (title_intro.c, audio.c). disasm/notes/sequence_table.md.
void seqCommonInitWram(uint8_t* w, uint8_t seq) {
  if (!w) return;
  static const uint16_t Z[] = { 0x0380, 0x0381, 0x0390, 0x0392, 0x0394, 0x0391, 0x0393, 0x0395, 0x0396, 0x0388, 0x038D, 0x038C, 0x0366 };
  w[FR_SEQUENCE_FADE_PERIOD] = 0x04; w[FR_SEQUENCE_FADE_TIMER] = 0x04;
  for (size_t i = 0; i < sizeof Z / sizeof Z[0]; i++) w[Z[i]] = 0;
  memset(w, 0, 0x0100);
  CtDrawListClear();                    // (either clear below takes the field's list page $0E00)
  if (seq & 0x80) { memset(w + SR_TASKS, 0, 0x14E0); return; }
  memset(w + WR_OAM_SHADOW + 0x200, 0, 0x1500);
  if (!(seq & 0x20)) w[FR_SEQUENCE_SONG] = 0;
  memset(w + WR_OAM_SHADOW, 0xE0, 0x0200);
  w[SR_OAM_HIGH_PTR] = 0x00; w[SR_OAM_HIGH_PTR + 1] = 0x09;
}

// The $C3 overlay NMI's direct-page counter: C3/08D0 sets D = 0 and every NMI does `REP #20 / INC $08` (C3/090F), a
// 16-bit frame count the native title/credits machine (title_intro.c) does not keep and the sequences never read. The
// field does: C3/02DD (the seed) folds $0008 into $0386, so the field's window wipes depend on what the last sequence
// left there (sequence_table.md sec. 11.13). seqCommonInitWram clears the direct page first, so the count starts at 0.
void seqNmiCount(uint8_t* w) {
  unsigned v = ((unsigned)(w[SR_FRAME_COUNT] | (w[SR_FRAME_COUNT + 1] << 8)) + 1u) & 0xFFFF;
  w[SR_FRAME_COUNT] = (uint8_t)v; w[SR_FRAME_COUNT + 1] = (uint8_t)(v >> 8);
}
