// seq_entry13.c -- sequence entry 13 (`FF 2D`): the ending of the developers' room (scene 343 = loc 157). The staff's names
// roll up fast over the stars, then "The End", for good (the soft reset leaves). disasm/notes/entry13_fast_credits.md.
//
// The setup is $7E:8EA8, page A's script $93E3; there is no page B script: its registers are the stars' speed. The rolling
// text ($9E7B, the hook $9EFC) and the object slots ($37FA) are the last screens' of `FF 2E` (seq_ending.c), the stars entry
// 4's ($5777 / $579B). The picture's loads are seq_entry13pic.c.
#include "seq_entry13.h"
#include "seq_ending.h"      // $9E7B, $37FA
#include "seq_entry4.h"      // the stars $5777 / $579B
#include <string.h>
#include "seq_wram.h"        // CT_SEQ_W16 / CT_SEQ_W16_PUT: the WRAM word helpers
#include "seq_ram.h"
#include "field_ram.h"
#include "battle_ram.h"

static unsigned rd(const uint8_t* w, unsigned a) { return CT_SEQ_W16(w, a); }
static void wr(uint8_t* w, unsigned a, unsigned v) { CT_SEQ_W16_PUT(w, a, v); }
static int s_songHold;                      // the frames the last song's post is still inside its JSL C7/0004 (seq_ending.c)

int CtEntry13StageHas(uint8_t operand) { return (operand & 0x1F) == 13 && !(operand & 0x40); }

// The script's two inline calls (M = 16; D = the page).
static int entry13Call(uint8_t* w, unsigned page, unsigned tgt, const CtRaceIo* io) {
  (void)io;
  switch (tgt) {
    case 0x996F:                                                      // the text over (`$6A`): the IP past the wait's loop
      if (w[0x6A]) wr(w, page + 0x20, 0x9415);                        // 9977 LDA #9415 / STA $20 (+ 2, the op's own)
      return 0;
    case 0x9FA9:                                                      // colour animation $0520: "The End" from white
      wr(w, BR_OBJSLOT_REC + 7, 0x00E0); wr(w, BR_OBJSLOT_REC, 0x0040); wr(w, BR_OBJSLOT_REC + 1, 0x0F11); wr(w, BR_OBJSLOT_REC + 3, 0x0001); wr(w, BR_OBJSLOT_REC + 5, 0x0001); return 0;
    default: return -1;
  }
}

// $7E:98E3 (M = 16, D = 0) -- a draw: X = (C3/02DD & 7) - 4, the speed; A = (C3/02DD & 3FF) + 1, the frames it lasts. A, X and
// the carry run on from one draw to the next.
typedef struct { unsigned a, x; int c; } Draw;
static void draw98E3(uint8_t* w, Draw* d, const CtRaceIo* io) {
  CtSeqStagePic* pic = io ? io->pic : NULL;
  d->a = g_ctEntry13Pic.rng16(pic, w, d->a, &d->c, d->x) & 0x0007;          // 98E3 JSR $3443 / AND #0007
  d->c = d->a >= 4; d->x = d->a = (d->a - 4) & 0xFFFF;                // 98E9 SEC / SBC #0004 / TAX
  d->a = ((g_ctEntry13Pic.rng16(pic, w, d->a, &d->c, d->x) & 0x03FF) + 1) & 0xFFFF;   // 98EE JSR $3443 / AND #03FF / INC A
}
// $7E:9897, then $98AC in its slot -- the stars' speed drifts once "The End" stands: `$58` / `$5A` / `$5C` count down the frames of
// page B's r1 / r2 / r0, each drawn again at 0; never all three still. The dispatcher (398F) enters with A = the task's own
// address, X = its slot and the carry clear.
static unsigned task9897(uint8_t* w, unsigned slot, const CtRaceIo* io) {
  Draw d = { 0x9897, slot, 0 };
  for (unsigned a = 0x58; a <= 0x5C; a += 2) { draw98E3(w, &d, io); wr(w, a, d.a); }
  return 0x98AC;                                                      // 98A6 LDX #98AC / JMP $39B1
}
static void task98AC(uint8_t* w, unsigned slot, const CtRaceIo* io) {
  static const uint16_t r[3] = { SR_PAGE_B_REG + 2, SR_PAGE_B_REG + 4, SR_PAGE_B_REG };
  Draw d = { 0x98AC, slot, 0 };
  for (unsigned k = 0; k < 3; k++) {
    unsigned n = (rd(w, 0x58 + 2 * k) - 1) & 0xFFFF; wr(w, 0x58 + 2 * k, n);   // 98AC DEC $58 / BNE
    if (n) continue;
    draw98E3(w, &d, io);
    wr(w, r[k], d.x); wr(w, 0x58 + 2 * k, d.a);                       // 98B3 STX $0B02 / STA $58
  }
  if (!rd(w, SR_PAGE_B_REG + 2) && !rd(w, SR_PAGE_B_REG + 4) && !rd(w, SR_PAGE_B_REG)) wr(w, SR_PAGE_B_REG, 1);   // 98D0 .. 98DF INC $0B00
}

static unsigned entry13Hook(uint8_t* w, unsigned slot, unsigned h, const CtRaceIo* io) {
  if (h == 0x8C05) { memset(w + BR_OAM_HIGH_TABLE, 0, 0x20); return h; }   // 8C05 MVN $00,$D2: the OAM's high table cleared
  return io && io->pic ? g_ctEntry13Pic.hook(io->pic, w, slot, h, io) : h;   // 380B 3843 388B 9EFC: the picture's
}
static unsigned entry13Task(uint8_t* w, unsigned slot, unsigned t, const CtRaceIo* io) {
  switch (t) {
    case 0x3749: CtSeqScript(w, 0x0A00, io, entry13Call); return t;
    case 0x347A: return CtSeqTaskFade(w, slot, t, io);
    case 0x579B: CtSeqStars579B(w, slot, 0); return t;
    case 0x37FA: CtEndingTask37FA(w, io); return t;
    case 0x9E7B: return CtEndingTask9E7B(w, t, io);
    case 0x9897: return task9897(w, slot, io);
    case 0x98AC: task98AC(w, slot, io); return t;
    default: return t;
  }
}

// The setup's master cycles, $7E:8EA8 -> $7E:300D, taken in place on the oracle under the timing rule (`ct.exe --racepiccmp`
// RACEPICCMP_SPAN=7E8EA8,7E300D on the recipe lg_dev_room_ff2d_handoff). 67,712 of them are the song's upload ($8FE6's JSR $375F on).
long CtEntry13StageSetupCycles(void) { return 1154284L; }

int CtEntry13StageOpen(uint8_t* w, uint8_t operand, const CtRaceIo* io) {
  if (!CtEntry13StageHas(operand)) return -1;
  s_songHold = 0;
  if (CtSeqStageBegin(w, operand, io) < 0) return -1;
  // $7E:8EA8 -- the setup
  w[BR_SOUND_CMD] = 0xF6; w[BR_SOUND_CMD + 1] = 0x01;                 // 8EA8 .. 8EB2 JSR $377E
  if (io && io->sfx) io->sfx(io->ctx, 0xF6, 0x01, w[BR_SOUND_CMD + 2]);
  w[0xAD]++;                                                          // 8EB5 INC $00AD: the text a line a frame, 8 px a frame
  wr(w, SR_PAGE_B_REG, 0xFFF9);                                       // 8EB8: the stars' speed
  CtSeqStars5777(w, 0xF6, 1);                                         // 8EBE JSR $5777: A = the echo $377E compared, the carry its CMP's
  for (unsigned y = 0; y < 0x90; y += 0x0C) w[BR_OBJSLOT_REC + y] = 0;   // 8EC1 JSL $FD:FFEE -> FD/E275: the colour animations off
  if (io && io->pic) g_ctEntry13Pic.setupA(io->pic, w, io);              // 8EC5-8F7D: the picture's loads
  w[SR_HDMAEN_SHADOW] = 0x01;                                         // 8F80 LDA #01 / STA $038C
  wr(w, SR_OVL_STARS_FAR_BRANCH_OP, 0x0080);                          // 8F8B JSR $5640: the far stars' `BMI` a `BRA`
  wr(w, SR_PAGE_A_IP, 0x93E3);                                        // 8F8E LDX #93E3 / STX $0A20
  if (CtSeqScript(w, 0x0A00, io, entry13Call) < 0) return -1;         // 8F94 JSR $3749: page A's first visit
  w[SR_OVL_TEXT_SCROLL_REG_LO] = w[SR_OVL_TEXT_SCROLL_REG_HI] = 0x12; // 8F99 LDA #12: the hook $9EFC scrolls BG3, not BG2
  if (io && io->pic) g_ctEntry13Pic.setupB(io->pic);                     // 8FA2-8FD2: the layers
  wr(w, 0x4A, 0xAB1A); wr(w, 0x48, 0xFFE0);                           // 8FD8: the text, and the map's row before its first
  w[FR_SEQUENCE_SONG] = 0x1B; w[SR_SONG_POSTED] = 0x1B;               // 8FE4 LDA #1B / JSR $375F: the song
  w[BR_SOUND_CMD + 1] = 0x1B; w[BR_SOUND_CMD] = 0x10; w[BR_SOUND_CMD + 2] = 0xFF; w[BR_SOUND_CMD + 3] = 0xFF;
  g_ctRaceOpenNmi = 1;                                                // (sent at the stretch's end, with the last NMI's posts)
  if (io && io->post) io->post(io->ctx);
  // $7E:300D .. 301E, as every entry (seq_ending.c)
  if (io && io->pic) g_ctEntry13Pic.cgram(io->pic, w);                      // 300D JSR $388B
  CtSeqStageNmiHooks(w, 0, io, entry13Hook, entry13Task);
  g_ctRaceOpenNmi = 0;
  wr(w, SR_STAGE_END, 0); wr(w, SR_PAUSED, 0);
  return 0;
}

int CtEntry13StageFrame(uint8_t* w, uint16_t joy, const CtRaceIo* io) {
  int st = CtSeqStageNmiHooks(w, joy, io, entry13Hook, entry13Task);
  if (st != 2) s_songHold = CtSeqStageSongTick(w, io, s_songHold);    // (9441: $0384 = 0 and $038A = 3 post the last song)
  return st;
}
