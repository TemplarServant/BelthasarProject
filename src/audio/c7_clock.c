// c7_clock.c - the time a `JSL $C7:0004` takes (c7_clock.h; disasm/notes/song_load_freeze.md).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio_inside.h"
#include "field_ram.h"
#include "rom_tables.h"

// ---- The loader clock (disasm/notes/song_load_freeze.md sec. 6) ----
// `JSL $C7:0004` is synchronous: it returns only after the SPC has echoed the last unit, with the field's main loop
// parked throughout. This clock re-runs the JSL's time:
//   * the 65816 side is counted from the listing at LakeSnes's access costs (FastROM: C2/0026 writes $420D = 1);
//     a port write lands at the end of the STA's B-bus cycle and a poll reads at the end of the CMP's;
//   * the SPC is caught up before every port access (snes_catchupApu, whole-opcode overshoot carried), so the polls
//     a handshake takes are run, not modelled;
//   * the frame's background is stolen time at its raster position: DRAM refresh at hPos 536, HDMA at hPos 1104 on
//     lines 0-224, the NMI + IRQ handlers at line 225. The last two are per engine mode (LD_BG), measured on the
//     oracle; that is the one part not derived instruction by instruction.
// Out: the master cycles, the NMIs crossed (frames the field loses) and the return line.

// ---- The rule: the infinitely fast CPU (CLAUDE.md; disasm/notes/oracle_logical_frames.md sec. 7) ----
// With the NMI on, the beam, the timers and the APU advance only while the CPU waits, except inside bank C7 (the
// driver's side of the APU protocol), which runs at its real instruction cost: the transfer is only correct at the
// CPU's real speed. So this clock is the listing's for everything C7 does, and the rule changes the rest:
//   * the JSL starts where the CPU's last wait left the beam: the pad latch's auto-joypad wait (C2/84F7, 4224 master
//     cycles from vblank), or in the battle's action frames CD/09AA's line wait;
//   * an NMI met inside the JSL costs only its own waits (`nmiWait`); so does the field's V-IRQ wait for line 211's
//     H-blank (ldIrqWait, where the host arms one: CtAudioSetRuleIrq);
//   * NMI-off work (engine mode 2: a location's load, the reset, the title's setup) keeps the listing's clock.
// The caller says where in the frame the CPU stands (CtAudioSetRulePost); the SPC's progress into the frame's slice is
// the floor, so a second post of the same frame starts where the first returned.
static int g_audRule = -1;
int CtAudioRuleOn(void) {
  if (g_audRule < 0) { const char* h = getenv("CT_ORACLE_NMION_HOLD"), *f = getenv("CT_ORACLE_IFAST");
                       g_audRule = (!(h && *h == '0') && !(f && *f == '0')); }
  return g_audRule;
}
int ldTrace(void) { static int n = -1; if (n < 0) { const char* e = getenv("CT_AUDIO_LDTRACE"); n = (e && *e) ? 1 : 0; } return n; }
static const struct { long nmiBlock; double hdmaLine; } LD_BG[3] = {
  { 12097,        14310.0 / 225.0 },   // field: NMI+IRQ, no DMA; six HDMA channels
  { 27600 + 5434, 17904.0 / 225.0 },   // battle: NMI+IRQ + its DMA (4-frame mean); eight channels
  { 0,            0.0 },               // reset: FD:C000 wrote $4200 = 0 and $420C = 0, so no NMI and no HDMA
};

// ---- the field's channels (LdHdma prog 1): FD/C1EE's program, read from its own immediates ----
// snes_syncCycles' two alignments of one HDMA run: a mean measured on the rule's oracle (song_load_freeze.md, "The loader
// clock's HDMA, from the channels"). The phase behind it is the CPU-timing class, which the port does not model.
#define LD_HDMA_SYNC 8
static const uint8_t LD_HDMA_LEN[8] = { 1, 2, 2, 4, 4, 4, 2, 4 };   // snes/dma.c transferLength
static uint8_t ldRomFD(const CtAudio* a, unsigned off) {             // a byte of bank $FD
  long p = ROM_BANK_FD + (long)off;
  return (a && a->rom && p < a->romLen) ? a->rom[p] : 0;
}
// FD/C1EE's program as the clock needs it: channel i's DMAP, and its table in set A or set B -- the container's
// (CT_ASSET_SND_MISC 1) or the immediates read from the ROM.
uint8_t ldFdDmap(const CtAudio* a, int i) {
  uint32_t n = 0; const uint8_t* m = a && a->snd ? CtAssetGet(a->snd, CT_ASSET_SND_MISC, 1, &n) : NULL;
  if (m && n >= 40) return m[i];
  return ldRomFD(a, 0xC1F8 + 4 * (unsigned)i);
}
uint16_t ldFdTable(const CtAudio* a, int setB, int i) {
  uint32_t n = 0; const uint8_t* m = a && a->snd ? CtAssetGet(a->snd, CT_ASSET_SND_MISC, 1, &n) : NULL;
  if (m && n >= 40) { const uint8_t* t = m + 8 + (setB ? 16 : 0) + 2 * i; return (uint16_t)(t[0] | (t[1] << 8)); }
  unsigned at = setB ? 0xC298 + 5 * (unsigned)i : 0xC26E + 5 * (unsigned)i;   // FD/C26D / C297 `LDX #tbl / STX $x2`
  return (uint16_t)(ldRomFD(a, at) | (ldRomFD(a, at + 1) << 8));
}
// A table byte, by the channel's bank: the host's WRAM image ($7E / $7F). A table anywhere else reads 0 -- no stage has one.
static uint8_t ldHdTbl(const LdHdma* hd, const LdHdmaCh* c, unsigned adr) {
  if (!hd->wram) return 0;
  if (c->bank == 0x7F) return hd->wram[0x10000 + (adr & 0xFFFF)];
  if (c->bank == 0x7E) return hd->wram[adr & 0xFFFF];
  return 0;
}
// Line 0, h 16 (snes.c: `vPos == 0` -> hdmaInitRequested): FD/C1EE's channels at the set `$0153 & 0F` names, `$0128`'s
// enabled -- each loads its line count and, indirect, its address. 0 when none is enabled (dma_initHdma returns).
static long ldHdmaInit(LdHdma* hd, const CtAudio* a) {
  long cost = 0; int any = 0;
  uint8_t mask = hd->on ? (hd->prog == 2 ? hd->stEn : hd->wram ? hd->wram[FR_HDMAEN_SHADOW] : 0) : 0;
  int setB = hd->wram ? (hd->wram[FR_HDMA_BUILD_FLAGS] & 0x0F) != 0 : 0;       // FD/C264 LDA $0153 / AND #0F / BEQ ->C26D (set A)
  for (int i = 0; i < 8; i++) {
    LdHdmaCh* c = &hd->ch[i];
    c->enabled = (mask >> i) & 1; c->terminated = 0; c->doTransfer = 0;
    if (!c->enabled) continue;
    any = 1;
    uint8_t dmap = hd->prog == 2 ? hd->stDmap[i] : ldFdDmap(a, i);  // FD/C1F7 LDA #44 / STA $00 .. FD/C213 LDA #40 / STA $70
    c->tableAdr = hd->prog == 2 ? hd->stAdr[i] : ldFdTable(a, setB, i);   // FD/C26D / C297 `LDX #tbl / STX $x2`, eight of each
    c->bank = hd->prog == 2 ? hd->stBank[i] : 0x7F;                 // (the table bank: FD/C242 LDA #7F / STA $x4)
    c->indirect = (dmap & 0x40) != 0; c->len = LD_HDMA_LEN[dmap & 7];
    cost += 8;                                                      // the count byte
    c->repCount = ldHdTbl(hd, c, c->tableAdr++);
    if (c->repCount == 0) c->terminated = 1;
    if (c->indirect) { cost += 16; c->tableAdr += 2; }              // the indirect address, two bytes
    c->doTransfer = 1;
  }
  return any ? 8 + cost + LD_HDMA_SYNC : 0;                         // + the run's own overhead
}
// h 1104 of a visible line (hdmaRunRequested): the transfers, then each live channel's count and its next entry.
static long ldHdmaLine(LdHdma* hd) {
  int any = 0, lastActive = 0;
  for (int i = 0; i < 8; i++) if (hd->ch[i].enabled) { any = 1; if (!hd->ch[i].terminated) lastActive = i; }
  if (!any) return 0;
  long cost = 8 + LD_HDMA_SYNC;
  { static double x = -2, fr = 0; if (x == -2) { const char* e = getenv("CT_AUDIO_HDMASYNC"); x = (e && *e) ? atof(e) : -1; }
    if (x >= 0) { fr += x; long w = (long)fr; fr -= (double)w; cost += w - LD_HDMA_SYNC; } }   // (measurement: a mean, not the run's own)
  for (int i = 0; i < 8; i++) {
    LdHdmaCh* c = &hd->ch[i];
    if (!c->enabled || c->terminated || !c->doTransfer) continue;
    cost += 8L * c->len;
    if (!c->indirect) c->tableAdr = (uint16_t)(c->tableAdr + c->len);
  }
  for (int i = 0; i < 8; i++) {
    LdHdmaCh* c = &hd->ch[i];
    if (!c->enabled || c->terminated) continue;
    c->repCount--; c->doTransfer = (c->repCount & 0x80) != 0;
    cost += 8;
    uint8_t next = ldHdTbl(hd, c, c->tableAdr);
    if ((c->repCount & 0x7F) == 0) {
      c->repCount = next; c->tableAdr++;
      if (c->indirect) {
        if (c->repCount == 0 && i == lastActive) { cost += 8; c->tableAdr += 1; }   // only the high byte
        else { cost += 16; c->tableAdr += 2; }
      }
      if (c->repCount == 0) c->terminated = 1;
      c->doTransfer = 1;
    }
  }
  return cost;
}
void ldWalk(CtAudio* a, long cycles) {        // wall time passes: the raster walks and queues the background it meets
  while (cycles > 0) {
    int next = (a->c7.hPos < 16) ? 16 : (a->c7.hPos < 536) ? 536 : (a->c7.hPos < 1104) ? 1104 : LD_MASTER_PER_LINE;
    long stepc = next - a->c7.hPos; if (stepc > cycles) stepc = cycles;
    a->c7.clk += stepc; a->c7.hPos += (int)stepc; cycles -= stepc;
    if (a->c7.hPos == 16) {                                                  // line 0: the HDMA init (the program's)
      if (a->c7.hd && a->c7.vPos == 0) { long h = ldHdmaInit(a->c7.hd, a); a->c7.stolen += h; a->c7.dbgBg[1] += h; } }
    else if (a->c7.hPos == 536) { if (!a->c7.irqWaiting) { a->c7.stolen += 40; a->c7.dbgBg[0] += 40; } }     // DRAM refresh (a wait does not feel it)
    else if (a->c7.hPos == 1104) {                                           // HDMA run, visible lines only
      if (a->c7.vPos <= 224 && a->c7.hd) { long h = ldHdmaLine(a->c7.hd); a->c7.stolen += h; a->c7.dbgBg[1] += h;
        { static int hl = -1; if (hl < 0) { const char* e = getenv("CT_AUDIO_HDMALINES"); hl = (e && *e) ? 1 : 0; }   // (debug)
          if (hl) fprintf(stderr, "hdmaline nmi%d v=%d cost=%ld on=%d\n", a->c7.nmis, a->c7.vPos, h, a->c7.hd->on); } }
      else if (a->c7.vPos <= 224) { a->c7.hdmaFrac += LD_BG[a->c7.mode].hdmaLine + a->c7.hdmaOverLine; long h = (long)a->c7.hdmaFrac; a->c7.hdmaFrac -= (double)h; a->c7.stolen += h; a->c7.dbgBg[1] += h; } }
    else if (a->c7.hPos == LD_MASTER_PER_LINE) { a->c7.hPos = 0; a->c7.vPos++;
      if (a->c7.vPos == LD_LINES_PER_FRAME) a->c7.vPos = 0;
      if (a->c7.ifast && a->c7.vPos == a->c7.irqLine) a->c7.irqPending = 1;          // the rule: the V-IRQ (its wait, ldRun below)
      if (a->c7.hd && a->c7.vPos == a->c7.hd->cutLine) {                        // ...whose `STA $420C` = 0 (D1/FEB5) ends the HDMA
        a->c7.hd->on = 0; for (int i = 0; i < 8; i++) a->c7.hd->ch[i].enabled = 0; }
      if (a->c7.hd && a->c7.vPos == 225 && a->c7.hd->nmiOn) a->c7.hd->on = 1;      // the NMI, taken inside C7: `$0128` to $420C
      if (a->c7.vPos == 225) { a->c7.nmis++;                                    // vblank: the NMI is taken
        { static int lf = -1; if (lf < 0) { const char* e = getenv("CT_AUDIO_LDFRAMES"); lf = (e && *e) ? 1 : 0; }
          if (lf) { ldCatch(a); const uint8_t* aram = CtAudioAram(a);
            fprintf(stderr, "ldframe nmi%d $83=%02X $97=%02X%02X clk=%lld cpu=%lld refresh=%lld hdma=%lld irq=%lld polls=%ld\n", a->c7.nmis, aram[0x83], aram[0x98], aram[0x97], a->c7.clk, a->c7.dbgCpu, a->c7.dbgBg[0], a->c7.dbgBg[1], a->c7.dbgBg[3], a->c7.polls);
            a->c7.dbgCpu = 0; a->c7.dbgBg[0] = a->c7.dbgBg[1] = a->c7.dbgBg[3] = 0; } }
        if (a->c7.ifast) a->c7.stolen += a->c7.nmiWait;                          //   (the rule: its work free, its waits the beam's)
        else a->c7.stolen += LD_BG[a->c7.mode].nmiBlock; } }
  }
}
// The rule's V-IRQ (c7.irqLine, CtAudioSetRuleIrq): the field's C0/ECCC, VTIME = 211 (C0/0B44), re-armed by every field
// NMI (C0/EA70), takes the CPU out of C7 at line 211 and waits for that line's H-blank (C0/ECEB `LDA $4212 / BIT #40 /
// BEQ`, H-blank = h >= 1096). Its work around the wait is free, so C7 resumes at the H-blank
// (oracle_logical_frames.md sec. 7).
static void ldIrqWait(CtAudio* a) {
  a->c7.irqPending = 0;
  if (a->c7.vPos != a->c7.irqLine || a->c7.hPos >= 1096) return;
  a->c7.irqWaiting = 1; a->c7.dbgBg[3] += 1096 - a->c7.hPos; ldWalk(a, 1096 - a->c7.hPos); a->c7.irqWaiting = 0;
}
void ldRun(CtAudio* a, long cycles) {         // the loader's CPU spends `cycles` -- after sitting out whatever the raster queued
  if (!a->c7.active || cycles <= 0 || a->c7.clk > a->c7.budget) return;
  if (a->tape && a->tape->code(a, cycles)) return;
  while (cycles > 0) {
    if (a->c7.stolen > 0) { long b = a->c7.stolen; a->c7.stolen = 0; ldWalk(a, b); continue; }   // the background runs first (it may queue more)
    if (a->c7.irqPending) { ldIrqWait(a); continue; }
    int next = (a->c7.hPos < 536) ? 536 : (a->c7.hPos < 1104) ? 1104 : LD_MASTER_PER_LINE;
    long chunk = next - a->c7.hPos; if (chunk > cycles) chunk = cycles;
    a->c7.dbgCpu += chunk; a->c7.dbgCpuAll += chunk; ldWalk(a, chunk); cycles -= chunk;
  }
  if (a->c7.stolen > 0) { long b = a->c7.stolen; a->c7.stolen = 0; ldWalk(a, b); }   // an event met at the chunk's end
  if (a->c7.irqPending) ldIrqWait(a);                                         // (the rule only: irqPending is never set off it)
}
void ldCatch(CtAudio* a) {        // snes_catchupApu: run the SPC up to the CPU's clock before a port access
  if (!a->c7.active) return;
  a->c7.owed += (double)(a->c7.clk - a->c7.lastClk) * LD_APU_PER_MASTER; a->c7.lastClk = a->c7.clk;
  int n = (int)a->c7.owed;
  if (n > 0) { int ran = apuRun(a, n); a->c7.owed -= (double)ran; a->c7.ran += ran; a->loadSpc += ran; }
}
void    Wc(CtAudio* a, int k, uint8_t v) {   // snes_cpuWrite -> writeBBus $2140+k
  ldCatch(a);
  if (a->tape) a->tape->store(a, k, v);
  W(a, k, v);
  // CT_AUDIO_PORTTRACE=1: every CPU store to the ports with the SPC's cycle count and its PC -- the port's side of the
  // oracle's PEEK_APUTRACE (`aputrace fN CPU $2140 = ..  apuc=..`), to set the two processors' interleaving side by side
  { static int pt = -1; if (pt < 0) pt = getenv("CT_AUDIO_PORTTRACE") ? 1 : 0;
    if (pt) fprintf(stderr, "porttrace CPU $214%d = %02X apuc=%llu out=%02X%02X%02X%02X v=%d h=%d\n", k, v,
                              spcCycles(a),
                              R(a, 0), R(a, 1), R(a, 2), R(a, 3), a->c7.active ? a->c7.vPos : -1, a->c7.active ? a->c7.hPos : -1); }
}
uint8_t Rc(CtAudio* a, int k)            { ldCatch(a); return R(a, k); }   // snes_cpuRead  -> readBBus
void ldStart(CtAudio* a, int mode, int vPos) {
  memset(&a->c7, 0, sizeof a->c7); if (a->tape) a->tape->begins(); a->c7.active = 1; a->c7.mode = (mode >= 0 && mode <= 2) ? mode : 0;
  a->c7.vPos = (vPos >= 0 && vPos < LD_LINES_PER_FRAME) ? vPos : 12; a->c7.budget = 400LL * LD_MASTER_PER_LINE * LD_LINES_PER_FRAME;
}
// The rule's start (NMI on): the clock's origin is the SPC's progress into this frame's slice (master cycles past the
// vblank), and the beam stands there; if the caller's `postAt` (the NMI's own waits) is later, the SPC first runs up to
// it. Returns 1 when the rule's clock was set up.
int ldStartRule(CtAudio* a) {
  if (!CtAudioRuleOn() || a->ruleOff || a->engineMode == 2 || a->ruleNmiOff) return 0;
  long spcPos = a->cycleCarry < 0 ? (long)(-a->cycleCarry / LD_APU_PER_MASTER) : 0;   // master cycles past the vblank
  long frame = (long)LD_MASTER_PER_LINE * LD_LINES_PER_FRAME;
  memset(&a->c7, 0, sizeof a->c7); if (a->tape) a->tape->begins(); a->c7.active = 1; a->c7.mode = a->engineMode; a->c7.ifast = 1; a->c7.nmiWait = a->ruleNmiWait;
  a->c7.irqLine = a->ruleIrqLine;
  a->c7.hd = a->hdma.prog ? &a->hdma : NULL;
  a->c7.hdmaOverLine = (double)a->hdmaOver / 225.0;
  a->c7.budget = 400LL * frame;
  long at = spcPos % frame;                                          // a post past an earlier one's frames counts its own
  long pos = 225L * LD_MASTER_PER_LINE + at;                         // the vblank's line 225, h 0, + the offset
  pos %= frame; a->c7.vPos = (int)(pos / LD_MASTER_PER_LINE); a->c7.hPos = (int)(pos % LD_MASTER_PER_LINE);
  // The NMI's waits: the beam walks to postAt (the pad latch's line 228, the battle NMI's line-64 cut), postAt - at of
  // wall time. The CPU is waiting, so the refresh and HDMA it meets steal nothing from code (stolen is dropped).
  if (a->rulePostAt > at && a->rulePostAt < frame) { ldWalk(a, a->rulePostAt - at); a->c7.stolen = 0; a->c7.irqPending = 0; }
  a->lastRuleStart = at > a->rulePostAt ? at : a->rulePostAt;
  a->c7.clk0 = a->c7.clk; a->c7.cpu0 = a->c7.dbgCpuAll;
  return 1;
}
// the $400-poll loops the ROM uses outside the token (C7/0A6E, C7/0603, C7/062F): CMP $2140, BEQ, DEX, BNE
static int ldPoll400Body(CtAudio* a, uint8_t want);
int ldPoll400(CtAudio* a, uint8_t want) {
  int r; a->c7.waiting++; r = ldPoll400Body(a, want); a->c7.waiting--; return r;
}
static int ldPoll400Body(CtAudio* a, uint8_t want) {
  for (int px = 0; px < 0x400; px++) { ldRun(a, I_CMP_BB); if (Rc(a, 0) == want) {
      { static int pt = -1; if (pt < 0) pt = getenv("CT_AUDIO_PORTTRACE") ? 1 : 0;
        if (pt) fprintf(stderr, "porttrace ECHO %02X seen apuc=%llu after %d polls\n", want,
                                  spcCycles(a), px); }
      ldRun(a, I_BR_T); return 1; } ldRun(a, I_BR_NT + I_IMPL + I_BR_T); a->c7.polls++; }
  return 0;
}

// ---- What the host says of the frame a call is made in ----
void CtAudioSetPostLine(CtAudio* a, int vPos)   { if (a) a->postLine = vPos; }
void CtAudioSetRulePost(CtAudio* a, long postAt, long nmiWait) { if (a) { a->rulePostAt = postAt; a->ruleNmiWait = nmiWait; } }
void CtAudioSetRuleNmiOff(CtAudio* a, int off) { if (a) a->ruleNmiOff = off ? 1 : 0; }
void CtAudioSetRuleOff(CtAudio* a, int off) { if (a) a->ruleOff = off ? 1 : 0; }
void CtAudioSetRuleHdma(CtAudio* a, const uint8_t* wram128, int prog, int on, int nmiOn, int cutLine) {
  if (!a) return;
  memset(&a->hdma, 0, sizeof a->hdma);
  a->hdma.prog = wram128 ? prog : 0; a->hdma.wram = wram128; a->hdma.on = on; a->hdma.nmiOn = nmiOn;
  a->hdma.cutLine = (cutLine >= 0 && cutLine < LD_LINES_PER_FRAME) ? cutLine : -1;
}
// The field's mean HDMA (LD_BG[0]: 14,310 master a frame) is the six-channel program's -- 12,664 by the channels' rules
// (ldHdmaInit / ldHdmaLine less their alignments) and the alignments' mean. A room with other channels live spends its
// own figure: the mean plus what its program costs over that one, a frame (leg 84's Gate room: 21,300 on the cartridge).
#define LD_FIELD_PROGRAM 12664L
long CtAudioFieldHdmaOver(const CtAudio* a, const uint8_t* wram128) {
  if (!a || !wram128) return 0;
  LdHdma h; memset(&h, 0, sizeof h); h.prog = 1; h.wram = wram128; h.on = 1; h.cutLine = -1;
  long c = ldHdmaInit(&h, a), det = c ? c - LD_HDMA_SYNC : 0;
  for (int v = 0; v < 225; v++) { c = ldHdmaLine(&h); if (c) det += c - LD_HDMA_SYNC; }
  return det ? det - LD_FIELD_PROGRAM : 0;               // (no channel enabled: the mean stands, as it did)
}
void CtAudioSetRuleHdmaOver(CtAudio* a, long over) { if (a) a->hdmaOver = over; }
void CtAudioSetRuleHdmaStage(CtAudio* a, const uint8_t* wram128, uint8_t hdmaen, const uint8_t dmap[8],
                              const uint16_t adr[8], const uint8_t bank[8]) {
  if (!a) return;
  memset(&a->hdma, 0, sizeof a->hdma);
  if (!wram128) return;
  a->hdma.prog = 2; a->hdma.wram = wram128; a->hdma.on = 1; a->hdma.cutLine = -1;
  a->hdma.stEn = hdmaen;
  for (int i = 0; i < 8; i++) { a->hdma.stDmap[i] = dmap[i]; a->hdma.stAdr[i] = adr[i]; a->hdma.stBank[i] = bank[i]; }
}
void CtAudioSetRuleIrq(CtAudio* a, int line) { if (a) a->ruleIrqLine = (line >= 0 && line < LD_LINES_PER_FRAME) ? line : -1; }
long CtAudioRulePadWait(void) { return LD_PAD_WAIT; }
// The master cycles from the start of vblank (line 225, h 0) to line `line` (h 0) of the next picture: where a NMI's
// raster wait CD/3B82 for that line releases the CPU (the rule's post position after a battle NMI's line wait).
long CtAudioRuleLineAt(int line) { return (long)(LD_LINES_PER_FRAME - 225 + line) * LD_MASTER_PER_LINE; }
long long CtAudioLastPostCode(const CtAudio* a) { return a ? a->lastCode : 0; }
long long CtAudioLastPostRaster(const CtAudio* a, int* frames, int* endLine, long* polls) {
  if (!a) return 0;
  if (frames) *frames = a->lastFrames; if (endLine) *endLine = a->lastEndLine; if (polls) *polls = a->lastPolls;
  return a->lastMaster;
}
