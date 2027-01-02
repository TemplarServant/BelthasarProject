// apu_tape.c - the cartridge's clock: a check's replay of every store the cartridge's CPU made to the sound processor's ports
// (CT_APUTAPE=<file>; docs/DEBUG_SURFACE.md). It hangs on the sound by c7_clock.h's C7Tape; the game never asks for it.
#include <stdio.h>
#include <stdlib.h>
#include "audio_inside.h"

// The tape is every store the cartridge's CPU made to $2140-$2143 over a run, in order, with the SPC's cycle count at
// the store (`ct.exe --peek` PEEK_APUTRACE, cut to `port value apuc` lines by tools/playthrough.py). With it the port's
// clocked JSLs make each store on the cartridge's SPC cycle. The CPU's own code costs nothing there (tapeCode): the
// cartridge's CPU time between two stores is what the tape already holds, and pricing it again only made the port late
// by its own error -- a hundred SPC cycles a store through an upload, which the SPC's echo keeps to the upload's end
// and which moved the fade's tick lattice (leg 20's first exit let go two frames early). What costs is a POLL of the
// SPC's ports (`waiting`: the token's C7/09E0, the counted C7/0635 / C7/0A71 -- they must time out where the
// cartridge's do --, the spins): the SPC's answer is the one thing the tape does not hold. Each store then waits for
// its cycle; one the port's clock reaches late is made at once (the SPC held at its cycle, tapeRoom below) and counted
// (`aputape: .. late` at the exit). The SPC so gets the cartridge's inputs at the cartridge's times and stays on its
// tick lattice, which the port's own C7 pricing cannot hold to the cycle (battle_exit_fade_poll.md: the timing class
// the game does not reproduce). A store the tape does not have next (another port or value) ends the mode with a
// report: the two sides no longer send the same commands.
static int g_tapeState;              // 0 untried, 1 on, 2 off
static int g_tapeBehind;             // the last store came late: the code is priced until the port waits again
static int g_tapeWatch;              // CT_APUTAPE_WATCH=1: the tape is only read against -- the port keeps its own clock
static int32_t g_tapeLast;           // the last store's lead
static long g_tapeOwed;              // the code run free since the last store (tapeOwedRun)
typedef struct { uint8_t port, val; uint32_t apuc; } ApuTapeE;
static ApuTapeE* g_tape; static long g_tapeN, g_tapePos, g_tapeLate, g_tapeLateMax, g_tapeLateSum;
static long g_tapeResendCart, g_tapeResendPort; static int g_tapeDup;
static long long g_tapeWaited, g_tapeCredited;   // CT_APUTAPE_TRACE: master cycles waited / credited inside the JSL
// A JSL that begins before the cartridge's did waits for its first store. That wait is the tape's alignment, not the
// JSL's own time: the vblanks it crosses stall nobody (a host parked for them would leave its NMI's counters running on
// -- a fight's menu pass a frame out of phase) and its cycles are not the JSL's cost.
static int g_tapeJslStored, g_tapeAlignNmis; static long g_tapeAlignMaster;
// The SPC never runs past a store the port has not made yet. Whatever asks it to run -- a frame's slice, a load's
// advance, the clock inside a JSL -- stops at the next store's cycle on the tape, so each store reaches the driver on the
// cartridge's cycle to the opcode, however late the port's own clock is with it: a load's song posted a frame of SPC
// late (leg 63's world exit, `10 45` 13,056 cycles behind) ran its whole upload behind and left the driver's loop on
// another phase against timer 0 -- the fade lattice a tick off 14,000 frames later. What the SPC is short of is owed by
// the slices after the store (cycleCarry). Not inside a poll: there the CPU waits for the SPC's answer, and an SPC
// stopped a few cycles short of it (leg 54's `10 16`, the echo due 160 cycles before the next store) never gave it --
// the counted poll resent the command. And the hold is two frames of SPC at most before any one store (TAPE_HOLD_MAX):
// a port whose game is a frame or more late with a command has a real difference, and an SPC stood still for it
// answered the scripts' own polls with a stale driver (leg 54: another sound chosen at the leg's head, then another
// game).
#define TAPE_SHORT 16             // ...and stops that far short of it (an opcode's overshoot); the store runs the rest
#define TAPE_HOLD_MAX 34400L      // two frames of SPC: a store later than that is the port's game off, not its place
                                  // (a not-walked load's posts come up to a frame and a line late: leg 54's 0E2, 17,354)
static int g_tapeAtStore;
static int tapeRoom(CtAudio* a, int cycles) {
  if (g_tapeState != 1 || g_tapeWatch || g_tapePos >= g_tapeN || !a) return cycles;
  uint32_t cur = CtAudioApuCycles(a);
  if (a->c7.waiting) return cycles;                          // the CPU is waiting for the SPC's answer: it runs
  int32_t room = (int32_t)(g_tape[g_tapePos].apuc - cur) - (g_tapeAtStore ? 0 : TAPE_SHORT);
  if (room >= cycles) return cycles;
  if (room < 0) room = 0;
  if (cycles - room > TAPE_HOLD_MAX) return cycles;       // (what is asked is all the SPC is short of: the clock's debt, a slice + its carry)
  return room;
}
static void tapeReport(void) {
  if (g_tapeN) fprintf(stderr, "aputape: %ld of %ld store(s) made, %ld late (max %ld, mean %.1f APU cycles), a counted poll's resend on one "
                       "side only: the cartridge %ld, the port %ld%s\n", g_tapePos, g_tapeN,
                       g_tapeLate, g_tapeLateMax, g_tapeLate ? (double)g_tapeLateSum / g_tapeLate : 0.0, g_tapeResendCart, g_tapeResendPort,
                       g_tapeState == 2 ? " -- OFF after a mismatch" : "");
}
// The four stores before `pos` are one command's ($2143, $2142, $2141, $2140).
static int tapeCmdBefore(long pos) {
  return pos >= 4 && g_tape[pos - 4].port == 3 && g_tape[pos - 3].port == 2 && g_tape[pos - 2].port == 1 && g_tape[pos - 1].port == 0;
}
static int tapeOn(void) {
  if (g_tapeState == 0) {
    const char* f = getenv("CT_APUTAPE"); g_tapeState = 2;
    FILE* fp = (f && *f) ? fopen(f, "r") : NULL;
    if (fp) {
      long cap = 1 << 16; g_tape = (ApuTapeE*)malloc((size_t)cap * sizeof *g_tape);
      unsigned pk, pv; unsigned long long pc;
      while (g_tape && fscanf(fp, "%u %x %llu", &pk, &pv, &pc) == 3) {
        if (g_tapeN == cap) { cap *= 2; g_tape = (ApuTapeE*)realloc(g_tape, (size_t)cap * sizeof *g_tape); if (!g_tape) break; }
        g_tape[g_tapeN].port = (uint8_t)pk; g_tape[g_tapeN].val = (uint8_t)pv; g_tape[g_tapeN].apuc = (uint32_t)pc; g_tapeN++;
      }
      fclose(fp);
      if (g_tape && g_tapeN) { g_tapeState = 1; atexit(tapeReport); g_tapeWatch = getenv("CT_APUTAPE_WATCH") ? 1 : 0; }
      fprintf(stderr, "aputape: %ld store(s) from %s\n", g_tapeN, f);
    }
  }
  return g_tapeState == 1;
}
static void tapeHold(CtAudio* a, int k, uint8_t v) {       // the SPC is level with the CPU (ldCatch) and the store is next
  if (g_tapePos >= g_tapeN) return;
  const ApuTapeE* e = &g_tape[g_tapePos];
  // A counted poll (C7/0635's and C7/0A71's 0x400) that times out sends the command again, and whether it does hangs on
  // where the SPC's driver stood when the store came -- its tick lattice, to the cycle. One side's resend is not another
  // command: the port's own (the command before, again) is made and not counted, the cartridge's (the same four stores
  // 0x400 polls after the first, ~3,340 APU cycles) is stepped over.
  if (g_tapeDup > 0) {
    const ApuTapeE* q = &g_tape[g_tapePos - g_tapeDup];
    if (q->port == k && q->val == v) { g_tapeDup--; return; }
    g_tapeDup = 0;
  }
  if ((e->port != k || e->val != v) && k == 3 && tapeCmdBefore(g_tapePos) && g_tape[g_tapePos - 4].val == v) {
    g_tapeDup = 3; g_tapeResendPort++; return;
  }
  // (...and the port's resend may show `j` stores in: a command whose first bytes are the next one's too -- `81 60 FF
  // FF` before `82 00 FF FF`, leg 54's 0E2 load -- matched them. The tape goes back to that command's head.)
  if ((e->port != k || e->val != v) && k < 3) {
    int j = 3 - k; long P = g_tapePos - j;
    if (P >= 4 && tapeCmdBefore(P) && g_tape[P - 4 + j].port == k && g_tape[P - 4 + j].val == v) {
      int head = 1;
      for (int t = 0; t < j; t++) if (g_tape[P + t].port != g_tape[P - 4 + t].port || g_tape[P + t].val != g_tape[P - 4 + t].val) head = 0;
      if (head) { g_tapePos = P; g_tapeDup = 3 - j; g_tapeResendPort++; return; }
    }
  }
  // (The port may be `j` stores into its next command when the cartridge's resend shows: a command that begins with
  // the same bytes -- $7E:377E's `F2 00 00 0D` again and again before `F2 01 00 0D`, leg 95 -- matched them.)
  // (...or at its first store of something that is no four-store command at all: the upload's `$2140 = 11` after a
  // song command the cartridge sent twice -- j = 0.)
  for (int pass = 0, j = 3 - k; (e->port != k || e->val != v) && pass < 64; pass++) {
    if (!(g_tapePos - j >= 4 && g_tapePos - j + 8 < g_tapeN)) { if (j) { j = 0; continue; } break; }
    const ApuTapeE* g = &g_tape[g_tapePos - j];
    if (!(tapeCmdBefore(g_tapePos - j) &&
          g[0].port == 3 && g[0].val == g[-4].val && g[1].port == 2 && g[1].val == g[-3].val &&
          g[2].port == 1 && g[2].val == g[-2].val && g[3].port == 0 && g[3].val == g[-1].val &&
          (uint32_t)(g[0].apuc - g[-1].apuc) < 4000u)) { if (j) { j = 0; continue; } break; }
    int head = 1;                                           // (...and what follows the resend begins with them too)
    for (int t = 0; t < j; t++) if (g[4 + t].port != g[t].port || g[4 + t].val != g[t].val) head = 0;
    if (!head) { if (j) { j = 0; continue; } break; }
    g_tapePos += 4; g_tapeResendCart++; e = &g_tape[g_tapePos];
  }
  if (e->port != k || (e->val != v && !a->c7.unlike)) {
    fprintf(stderr, "aputape: MISMATCH at store %ld of %ld: the cartridge's $214%d = %02X, the port's $214%d = %02X -- the tape is off from here\n",
            g_tapePos, g_tapeN, e->port, e->val, k, v);
    g_tapeState = 2; return;
  }
  g_tapePos++;
  if (!a->c7.active) return;                                   // a store outside a clocked JSL (CtAudioPortWrite): in order only
  if (g_tapeWatch) {                                        // (watch: the lead of each JSL's first store, nothing moved)
    uint32_t wc = CtAudioApuCycles(a);
    if (!g_tapeJslStored) fprintf(stderr, "aputape: f%d watch $214%d = %02X lead %d APU\n", g_ctAudioTraceFrame, k, v, (int32_t)(e->apuc - wc));
    g_tapeJslStored = 1; g_tapeLast = (int32_t)(e->apuc - wc); return;
  }
  uint32_t cur = CtAudioApuCycles(a);
  int32_t d = (int32_t)(e->apuc - cur);
  { static int t1 = -1; if (t1 < 0) t1 = getenv("CT_APUTAPE_TRACE") ? 1 : 0;
    if (t1 && !g_tapeJslStored) fprintf(stderr, "aputape: f%d first store $214%d = %02X lead %d APU (line %d h %d)\n", g_ctAudioTraceFrame, k, v, d,
                                        a->c7.active ? a->c7.vPos : -1, a->c7.active ? a->c7.hPos : -1); }
  { static int tt = -1; if (tt < 0) tt = getenv("CT_APUTAPE_TRACE") ? 1 : 0;      // CT_APUTAPE_TRACE=1: a command's lead / lag
    if (tt && k == 0 && (d > 4000 || d < -4000))
      fprintf(stderr, "aputape: f%d store %ld $2140 = %02X %s by %d APU cycles (line %d)\n", g_ctAudioTraceFrame, g_tapePos - 1, v,
              d > 0 ? "EARLY" : "late", d > 0 ? d : -d, a->c7.active ? a->c7.vPos : -1); }
  // The clock's own place is the SPC's less what the SPC ran past it (`c7.owed` < 0: an instruction's overshoot, which
  // ldCatch carries). The wait and the credit are measured from the clock, so the SPC's time and the clock's stay one:
  // a wait that ran the SPC to the tape's cycle and dropped the overshoot let the SPC lead the clock by a few cycles a
  // store -- two frames over a sound set's upload, and the fight after it found its first command "two frames early".
  double lead = (double)d - a->c7.owed;                        // APU cycles from the clock to the tape's cycle
  if (lead < 1.0 && d > 0) {                                // the clock is there and the SPC was held short of it (tapeRoom)
    g_tapeAtStore = 1; int ran = apuRun(a, d); g_tapeAtStore = 0; a->c7.owed -= (double)ran; a->c7.ran += ran; a->loadSpc += ran;
  }
  if (lead >= 1.0) {                                        // early: the CPU waits (nothing is stolen from a wait)
    long w = (long)(lead / LD_APU_PER_MASTER + 0.5);
    int n0 = a->c7.nmis;
    ldWalk(a, w); a->c7.stolen = 0; a->c7.irqPending = 0; g_tapeWaited += w;
    g_tapeAtStore = 1; ldCatch(a); g_tapeAtStore = 0;
    if (!g_tapeJslStored) { g_tapeAlignNmis += a->c7.nmis - n0; g_tapeAlignMaster += w; }
    g_tapeBehind = 0;
  } else if (lead <= -1.0) {                                // late: made at once, and the lateness is the CPU's to win back
    { long late = (long)(-lead); g_tapeLate++; g_tapeLateSum += late; if (late > g_tapeLateMax) g_tapeLateMax = late; }   // (by the clock)
    g_tapeCredited += (long)(-lead / LD_APU_PER_MASTER);    // (nothing to win back: the SPC's echo was late)
    g_tapeBehind = 1;
  } else g_tapeBehind = 0;
  g_tapeJslStored = 1; g_tapeOwed = 0;
}
// The code after a JSL's last store, at its exit: no store follows, so the tape holds none of its time, and it is C7's own --
// real under the rule. Free, a song whose last echo came just short of a vblank returned before it where the cartridge's RTL is
// past it (route leg 89's `10 48`: line 224 for the cartridge's 229; song_load_freeze.md sec. 12).
static void tapeOwedRun(CtAudio* a) {
  long c = g_tapeOwed; g_tapeOwed = 0;
  if (c > 0 && g_tapeState == 1 && !g_tapeWatch) { a->c7.waiting++; ldRun(a, c); a->c7.waiting--; }
}
// Code is free -- each store waits for its cycle -- and only a poll costs. Not while the port is BEHIND the
// tape: a late store is made at once, and with free code the next unit would follow at the SPC's echo with none of the
// protocol's settle -- the driver echoes a token before it reads ports 2-3, CLAUDE.md "EXCEPT THE CPU's SIDE OF THE APU
// PROTOCOL" -- and the upload's bytes went wrong: leg 55's `10 3D`, three frames behind, left a song whose marker never
// moved and the script's op 0xEE waited for ever. Behind, the code costs what it costs --
// ...and no more than it costs: the background it meets (refresh, HDMA, the IRQ's wait) is dropped, so the port's
// time from an echo to the next store is never longer than the cartridge's and a store a few cycles late is won
// back, where the port's mean background kept the rest of an upload behind (leg 43's `14 3E`: 4 cycles late at store
// 45,592, 50 by the end, the driver's loop 10 cycles off against timer 0 from there).
static int tapeCode(CtAudio* a, long cycles) {
  if (g_tapeState == 1 && !a->c7.waiting && !g_tapeWatch) {
    if (g_tapeBehind) { ldWalk(a, cycles); a->c7.stolen = 0; a->c7.irqPending = 0; }
    else g_tapeOwed += cycles;                             // (held by the next store's cycle; with none left, tapeOwedRun's)
    return 1;
  }
  if (a->c7.waiting && g_tapeOwed > 0) g_tapeOwed = g_tapeOwed > cycles ? g_tapeOwed - cycles : 0;   // (code before a poll: the SPC answered meanwhile)
  return 0;
}
// A JSL returns: what it waited for the tape's first store is not its own time.
static void tapeOver(CtAudio* a, uint8_t cmd) {
  if (tapeOn() && getenv("CT_APUTAPE_TRACE") && a->c7.nmis > 0)
    fprintf(stderr, "aputape: f%d JSL cmd=%02X clk %lld master (%d NMIs), SPC ran %ld APU = %.0f master; waited %lld, credited %lld\n", g_ctAudioTraceFrame, cmd,
            a->c7.clk - a->c7.clk0, a->c7.nmis, (long)a->c7.ran, (double)a->c7.ran / LD_APU_PER_MASTER, g_tapeWaited, g_tapeCredited);
  g_tapeWaited = g_tapeCredited = 0;
  if (g_tapeAlignNmis || g_tapeAlignMaster) {
    a->lastFrames -= g_tapeAlignNmis; if (a->lastFrames < 0) a->lastFrames = 0;
    a->lastCode -= g_tapeAlignMaster; if (a->lastCode < 0) a->lastCode = 0; }
  if (g_tapeWatch && g_tapeJslStored && a->c7.nmis > 0)
    fprintf(stderr, "aputape: f%d watch JSL cmd=%02X ends with lead %d APU (%d NMIs)\n", g_ctAudioTraceFrame, cmd, g_tapeLast, a->c7.nmis);
  g_tapeJslStored = 0; g_tapeAlignNmis = 0; g_tapeAlignMaster = 0;
}
static void tapeStore(CtAudio* a, int k, uint8_t v) { if (tapeOn()) tapeHold(a, k, v); }
static void tapeBegins(void) { g_tapeOwed = 0; }

void CtAudioPlayTape(CtAudio* a) {
  static const C7Tape tape = { tapeRoom, tapeCode, tapeStore, tapeBegins, tapeOwedRun, tapeOver };
  if (a) a->tape = &tape;
}
