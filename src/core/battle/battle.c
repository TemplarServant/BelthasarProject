// battle.c - the battle module's main loop: an iteration, a frame, the pause, the tests' run.
#include <stdio.h>
#include "battle_ram.h"
#include "bank7f_ram.h"
#include "romview.h"
#include <stdlib.h>
#include <string.h>
#include "player.h"      // CtJoypadHeldWord: the battle NMI's C2/84D2 (the pad latch CD/0340 reads $F8)
#include "field_ram.h"
#include "menu_ram.h"
#include "battle_core_priv.h"

// C1/8357: the controller-2 debug instant-end -- zero every enemy curHP ($5FB0,Y), set $5FCA,Y = 0x80
// (Y = slot*0x80), then store outcome 0 (TDC/STA $7F01EC). Eight slots (C1/8372 `CPY #0400`).
static void debugEnd(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int slot = 0; slot < 8; slot++) {
    uint32_t b = ENEMY_BLOCK(slot);
    s[b + 3] = 0; s[b + 4] = 0;                      // curHP := 0 ($5FB0,Y)
    s[b + 0x1D] = 0x80;                              // $5FCA,Y := 0x80
  }
  h->glb[B7_BATTLE_OUTCOME] = 0;                                 // outcome 0 (victory/normal end)
}

// ---- The step's place in the frame: before the menu pass, or after it ----
// CD/3E75 and C1/10C0 step, then pass; an action's loops C1/10FA pass, then step (`JSL CD0009`): a box the pass posts
// (C1/0E8D) gets its first character on the same frame there. gTypeStepDue: this frame's step waits for the action
// loop's pass (battleTickBody, the `wasFrozen` branch). battle_message_window.md.
int gTypeStepDue;
// The step around the main loop's effect teardown: CD/0009 = CD/04AA runs CD/0453 (CD/04B5-04C4) before CD/04DB's step,
// and CD/0453 waits through CD/3E75 (its tail CD/3E89 steps). The frame CD/0453 is entered makes no step; the frame its
// last wait returns in makes two. battle_message_window.md, "Source notes".
int gTdSkipStep;        // this tick entered CD/0453 from the main loop: its service makes no step
int gTdExtraStep;       // 2: CD/0453's last frame (this tick); 1: the frame it returns in owes CD/3E89's step
static void battleTypeStepAfterPass(CtBattleHost* h) {          // 11110 `JSL CD0009` -> CD/04DB -> CD/04DF `LDA $CD05 / BEQ`
  if (!gTypeStepDue) return;
  gTypeStepDue = 0;
  if (h->mem[BR_MSG_DRAW_STATE]) battleTypewriterStep(h);
}
// C1/4058's third frame: C1/40A0's wait returns into C1/40A3 `JSR C1/10FA` (the menu pass on `$993A`, then C1/1110 `JSL
// CD0009`) and only then C1/40A6 `INC $A013`. gOpenStepF: the frame whose service leaves its step to this pass;
// battleOpenPass40A3 is called at every C1/40A6 of the port. battle_message_window.md, "Source notes".
int gOpenStepF = -1;
void battleOpenPass40A3Pass(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (s[BR_MENU_PASS_REQ]) { s[BR_MENU_PASS_REQ] = 0; s[BR_GROUP_UPLOAD_REQ] = 0; battleMenuPass(h, 0, "frozen"); }   // C1/10FA-110D
}
void battleOpenPass40A3(CtBattleHost* h) {
  battleOpenPass40A3Pass(h);
  battleTypeStepAfterPass(h);                                  // C1/1110 JSL CD0009 -> CD/04DB -> CD/04DF
}
static void battleSysMsgFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // C1/4058's INC since this service last ran: any change of `$A0FD` but the head's STZ (C1/1073). Behind another action's
  // close the head has not run, so the INC takes it 01 -> 02 (leg 65: the close's C1/4116 returns into C1/41BA and a
  // counter's C1/4058 in one stretch).
  int opened = s[BR_WALKERS_HELD] && s[BR_WALKERS_HELD] != h->typeA0fd;
  h->typeA0fd = s[BR_WALKERS_HELD];
  int held = battleTypewriterHeld(h, opened);
  if (held && getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "typeheld f%d wait %d (rel %d, $CD05 %02X)\n", h->frames, held, h->frames - h->actStart, s[BR_MSG_DRAW_STATE]);
  if (s[BR_MSG_DWELL_ON]) {                                             // D1/E7EC
    if (--s[BR_MSG_DWELL_COUNT] == 0) {
      if (s[BR_NAME_BOX_UP]) s[BR_NAME_BOX_ID] = 0xFF;                           // D1/E7F6-E7FD: a name box's close forgets its id
      s[BR_NAME_BOX_UP] = 0; s[BR_MSG_WINDOW_PRESET] = 0; s[BR_MSG_DWELL_ON] = 0; s[BR_TILEMAP_UPLOAD_REQ]++; battleFleeTrace(h, "box-close"); }
  }
  gTypeStepDue = 0;
  if (gTdSkipStep) { gTdSkipStep = 0; return; }                // CD/0453 entered: CD/04DB is not reached this frame
  if (gTdExtraStep == 2) gTdExtraStep = 1;                     // (the teardown's last frame: its own step below)
  else if (gTdExtraStep == 1) { gTdExtraStep = 0; if (s[BR_MSG_DRAW_STATE]) battleTypewriterStep(h); }   // CD/3E89, then CD/04DB below
  // C1/405F's return (held 1) with the INC still to come: the next frame is C1/40A0's, whose step is C1/40A3's (above).
  if (opened && !s[BR_ACTION_ACTIVE]) gOpenStepF = (int)h->frames + 1;
  if (!held && h->frames == gOpenStepF) { gOpenStepF = -1; gTypeStepDue = 1; return; }   // (battleOpenPass40A3)
  if (!held && battleWaitIsC110FA(h)) { gTypeStepDue = 1; return; }   // (after this frame's pass: C1/10FA)
  if (s[BR_MSG_DRAW_STATE] && !held) battleTypewriterStep(h);
}
void battleTypewriterStep(CtBattleHost* h) {
  uint8_t* s = h->mem;
  {                                                            // CD/04DF-04FC, one typewriter step:
    // `LDA #01 / STA $0213 / JSL C2/0009` types one decoded character; `LDA $0215 / STA $CD05` = 10 while the string
    // goes on, 00 on the call that reads the terminator; then on every step `JSR CD/01A5 / STA $CCEB / INC $CCED` (the
    // dwell reloaded, so it only runs out after the last one). battle_top_message_box.md sec. 4.1/4.5.
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    int idx = (s[BR_CONFIG_CURSOR_MEMORY] >> 3) & 7;                            // CD/01A5
    h->sysMsgOpenT++;                                          // characters typed
    if (rom) {
      battleMsgVwfRun(h, 1);                                   // CD/04E4-04E9
      if (getenv("CT_BATTLE_TRACE") && (s[BR_MSG_ENGINE_ANSWER] != 0) != (h->sysMsgOpenT <= CtBattleMsgLen(s)))
        fprintf(stderr, "msgtype f%d step %d: the engine's $0215 = %02X, the count says %s (id %02X table %02X:%02X%02X)\n", h->frames,
                h->sysMsgOpenT, s[BR_MSG_ENGINE_ANSWER], h->sysMsgOpenT <= CtBattleMsgLen(s) ? "more" : "end", s[BR_MSG_ID], s[BR_MSG_TABLE_PTR + 2], s[BR_MSG_TABLE_PTR + 1], s[BR_MSG_TABLE_PTR]);
      s[BR_MSG_DRAW_STATE] = s[BR_MSG_ENGINE_ANSWER];                                   // CD/04ED-04F0
    } else { s[BR_MSG_CHAR_QUOTA] = 1; s[BR_MSG_DRAW_STATE] = (h->sysMsgOpenT <= CtBattleMsgLen(s)) ? 0x10 : 0x00; }   // (no text tables)
    s[BR_MSG_DWELL_COUNT] = (rom && rl > (long)(ROM_MSG_DWELL_TBL + idx)) ? CtRomByte(rom, 0x400000L, (long)(ROM_MSG_DWELL_TBL + idx)) : 0xA0;
    s[BR_MSG_DWELL_ON]++;
    if (!s[BR_MSG_DRAW_STATE]) battleFleeTrace(h, "box-open");
  }
}
// C1/106E-1099, the main-loop head: with a count (`$99CF | $99D0`) in a fight that cannot be fled (`$2989` bit 7) it
// clears the count and, once per hold (`$99D1`), posts `LDA #FF / JSL CD/0027 / LDA #75 / JSL CD/0027` ("Can't run
// away", CC:3A09[$75] -> CC:4386). `$A10E` skips it; `STZ $A0FD` is not modelled. battle_flee.md.
static void battleFleeConsumer(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (s[BR_DEFEAT_TEARDOWN]) return;                                       // 1106E
  if (!(s[BR_RUN_HOLD_FRAMES] | s[BR_RUN_HOLD_FRAMES + 1])) return;                        // 11076-1107C
  if (!(s[BR_BATTLE_FLAGS] & 0x80)) return;                             // 1107E-11081
  s[BR_RUN_HOLD_FRAMES] = 0; s[BR_RUN_HOLD_FRAMES + 1] = 0;                                // 11083-11086
  if (s[BR_CANT_FLEE_POSTED]) return;                                       // 11089-1108C
  s[BR_CANT_FLEE_POSTED]++;                                                 // 1108E
  battleSysMsgPost(h, 0xFF); battleSysMsgPost(h, 0x75);        // 11091-11099
  battleFleeTrace(h, "cantflee-post");
}

// The death routines hold the whole loop (battle_death_dissolve_order.md addendum), and so does the frame the scan returns
// on: the head runs there (battleAdvanceDissolves), the idle tick's first frame is the next one.
int battleDeathHold(const CtBattleHost* h) { return h->dissolveRunning >= 0 || h->deathHeadF == (int)h->frames; }
// The iteration's head, C1/8120-109C: `TDC / INC $0027 / STA $B2C7`, then the idle tick's C1/106E-109C (the flee
// consumer) up to its first wait. It runs on the combat start's frame, at the end of every frame B whose tail opened
// no action, and on the frame an action ends (the handler that ran it returns into the loop).
void battleIterHead(CtBattleHost* h) {
  // ...but not while a death routine runs: the action's handler reaches the head only once its post-action death scan
  // (C1/006D `JSL CF/FE20`, every corpse's CD/0043 inside the loop) returns, so the head -- and its `STZ $A0FD`, which
  // lets the NMI's stepper CF/F978 move the walkers again -- waits for the last corpse (battleAdvanceDissolves runs it),
  // so a living enemy's walk stays frozen through the dissolves.
  if (h->dissolveRunning >= 0) { h->headPend = 1; return; }
  h->mem[BR_MAIN_LOOP_ITERATION]++;                                         // C1/8121 INC $0027
  h->mem[BR_EFFECT_INDEX] = 0;                                         // C1/8124 STA $B2C7 (A = 0, C1/8120 TDC): the effect index
                                                              //   an item's delta slot (C1/EBF8) is indexed by
  if (!h->mem[BR_DEFEAT_TEARDOWN]) h->mem[BR_WALKERS_HELD] = 0;                    // C1/106E-1073: STZ $A0FD (outside the defeat's sequence)
  battleFleeConsumer(h);                                      // C1/1076-1099
}
void battleEndTeardown(CtBattleHost* h) {               // == C1/356D (victory) / C1/B7F2 (defeat/flee)
  if (h->endTeardownDone) return;                              // one-shot
  h->endTeardownDone = 1;
  for (int seat = 0; seat < 3; seat++) battleQueueRemoveTeardown(h, seat);
  h->mem[BR_CURRENT_CHOOSER] = 0xFF;                                       // C1/35A1-35A3, after the loop (C1/1BAA can
  battleTrace(h, "end-teardown");                              //   re-point $95D5 at another queued seat)
}
// C1/356D's teardown, one call per frame from the victory's frame V: C1/1BAA removes seats 0, 1, 2 in V, V+1, V+2
// (1358B-1359E); V+3 sets `$95D5 = FF`, repaints (C1/0C2D) and arms the pose ladder C1/35A9. `$2989` bit 0 (op D8's
// first operand, C0/3A91) returns at 35B0: no celebration. battle_end_ui_teardown.md, "Source notes".
static void battleVictoryTeardownFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int seat = h->victoryHold - 1;                               // 0, 1, 2 -- then 3 = the tail
  if (seat < 3) {
    s[BR_QUEUE_SEAT_ARG] = (uint8_t)seat;                                 // 13589 STZ $A1 / 13591, 13599 INC $A1
    battleQueueRemoveTeardown(h, seat);                        // 1358B / 13593 / 1359B JSR C1/1BAA
    return;                                                    // 1358E / 13596 / 1359E JSR C1/007E
  }
  h->endTeardownDone = 1;
  s[BR_CURRENT_CHOOSER] = 0xFF;                                            // 135A1-135A3
  battleTrace(h, "end-teardown");
  battleMenuPassHead(h);                                       // 135A6 JSR C1/0C2D: C1/0299's names and party rows, posted
  if (s[BR_BATTLE_FLAGS] & 0x01) return;                                // 135A9 LDA $2989 / AND #01 / BEQ, else 135B0 RTS
  CtBattlePcLadderArm(h, 0x28, 0);                             // 135B1-135DD, the copier's tail C1/367D
}

// ---- CT_BATTLE_SCRIPT test hook: "btn:frames,btn:frames,.." (btn in {a,u,d,n} = A/Up/Down/nothing;
// frames = hold ticks). Returns the button active at combat tick p (p = 0 is the first post-intro action
// tick), 'n' past the end or when unset. Headless test use only (like CT_BATTLE_MASHA).
char battleScriptBtn(int p) {
  static int parsed = 0, nseg = 0; static char seg[512]; static int len[512];
  if (!parsed) {
    parsed = 1; const char* q = getenv("CT_BATTLE_SCRIPT");
    while (q && *q && nseg < 512) {
      char b = *q++; if (b == ',') continue;
      if (*q == ':') { q++; int n = 0; while (*q >= '0' && *q <= '9') n = n * 10 + (*q++ - '0');
                       seg[nseg] = b; len[nseg] = n > 0 ? n : 1; nseg++; }
      while (*q && *q != ',') q++;                      // skip malformed remainder to the next comma
    }
  }
  if (nseg == 0 || p < 0) return 'n';
  int acc = 0;
  for (int i = 0; i < nseg; i++) { acc += len[i]; if (p < acc) return seg[i]; }
  return 'n';
}

static int battleTickBody(CtBattleHost* h, int endRequest);
// The fight's Start pause (disasm/notes/start_pause.md). The NMI's tail, D1/E80C-E83E, toggles $CD02 on a Start press
// ($4219 bit 4, raw; $CD03 the held latch) unless the fight is a demo ($CD27 bit 5) or no turn runs yet or any more
// ($CE16). The main thread meets it in its frame wait (CD/3E81 -> CD/3E44): it posts F5 F5, stops the play clock
// ($0407 = F5) and spins until $CD02 is 0 again, then STZ $0407, posts F5 00 and goes on where it stood. Meanwhile the
// NMI writes $BB00 >> 1 to $2100 (CD/0912), latches the pad (CD/091A, CD/0340: $EE keeps the presses for the resume)
// and leaves the scrolls, $7C, the uploads, the compose and the program runner alone (CD/08B2, CD/0921 RTS, D1/E7E1).
// So the press's frame is its NMI service without the main loop's iteration (battleTickBody stops at the compose:
// gBattleTickCut), and the iteration it owes is run by the frame the pause ends on (gBattleMainDue).
static int gBattleTickCut, gBattleMainDue, gBattleMainFxTd, gBattleMainFrozen, gBattleCutResult;
static int battleTickMain(CtBattleHost* h, int fxTd, int wasFrozen);
// Returns 1 for a frame the pause begins on or holds, 2 for the one it ends on.
static int battlePauseFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (h->frames < battleBootBandArm(h)) return 0;                  // `$7E` = 0 (CD/0399 makes it 1): D1/E80E
  const int was = s[BR_PAUSED];
  int now = was;
  if ((s[BR_BATTLE_FLAGS_BOOT_COPY] & 0x20) || s[BR_PAUSE_LOCK]) now = s[BR_PAUSE_KEY_LATCH] = 0;         // D1/E812-E81C -> E83B
  else if (!(h->joyAutoRead & 0x1000)) s[BR_PAUSE_KEY_LATCH] = 0;                                         // D1/E81E-E824 -> E83E
  else if (!s[BR_PAUSE_KEY_LATCH]) { now = (was + 1) & 1; s[BR_PAUSE_KEY_LATCH] = 1; }                    // D1/E826-E836
  if (!was && !now) { s[BR_PAUSED] = 0; return 0; }
  if (!was) {                                                      // the NMI's service, then the toggle at its tail
    gBattleTickCut = 1; gBattleMainDue = 0;
    gBattleCutResult = battleTickBody(h, 0);                       // (a tick that left before the cut is whole: its result waits)
    gBattleTickCut = 0;
    s[BR_PAUSED] = 1;
    if (gBattleSndOn) { s[BR_SOUND_CMD] = s[BR_SOUND_CMD + 1] = 0xF5; battleSndPostJsl(h, s); }
    s[FR_PLAY_CLOCK_PAUSE] = 0xF5;                                 // CD/3E49-3E54
    return 1;
  }
  battlePadLatch(h, CtJoypadHeldWord(s, battlePadWord(h, 0, 0)));  // CD/091A-091E, the paused NMI's only work
  h->padF8Prev = (uint16_t)(s[BR_JOYPAD_HELD_WORD] | (s[BR_JOYPAD_HELD_WORD + 1] << 8));
  s[BR_PAUSED] = (uint8_t)now;
  if (now) return 1;
  s[FR_PLAY_CLOCK_PAUSE] = 0;                                      // CD/3E65-3E70, and the main thread is out of its wait
  if (gBattleSndOn) { gBattleNmiLine = 0; s[BR_SOUND_CMD] = 0xF5; s[BR_SOUND_CMD + 1] = 0; battleSndPostJsl(h, s); }
  return 2;
}
int CtBattleTick(CtBattleHost* h, int endRequest) {
  const int pause = h && h->mem && h->glb ? battlePauseFrame(h) : 0;
  if (pause == 1) return 0;
  int r = pause ? (gBattleMainDue ? battleTickMain(h, gBattleMainFxTd, gBattleMainFrozen) : gBattleCutResult) : battleTickBody(h, endRequest);
  if (h && h->mem) battleTypeStepAfterPass(h);                 // (a frame that left before its pass: the step all the same)
  if (h && h->mem && gDeathSfxN) battleDeathSfxFlush(h);       // (...and a death's post: this frame's, pass or no pass)
  // The head (below) is the main thread's: it runs before the V-IRQ D1/FE97 of the same NMI-to-NMI interval, so a band the
  // head's flee consumer posts (C1/1099 -> CD/0332 `$CCEC = 10 / INC $CA24`) is installed by that interval's D1/FE4C when
  // `$7C` is even (leg 102's "Can't run away": C1/1099 at line 228, D1/FE6D at line 211 of the next interval).
  if (h && h->mem && h->iterHead) {                            // frame B's tail is done: the next head, unless the tail
    h->iterHead = 0;                                           //   is inside an action (the head then waits for its end)
    // ...not once the fight is over: C1/8133's defeat and C1/817A's victory leave the loop for good (C1/8143 / C1/8186),
    // so no C1/8120 follows them. Note: one more head would flip the iteration parity ($0027) of every later fight, and
    // the turn scanner (C1/82A2) runs on odd iterations only.
    // ...nor once the flee has triggered: C1/81F3 `LDA $99CD / BEQ` falls into the run-away chain C1/81F8-821E, which
    // ends `JMP C1/8423` -- the loop is left there too (leg 62: one head too many per fled fight, $0027's parity flipped).
    if (!h->mem[BR_ACTION_ACTIVE] && h->demoDispatchAt < 0 && !r && !battleThinkPending(h) && !h->victoryHold && !h->defeatT
        && !h->fleeTriggered)
      battleIterHead(h);
  }
  battleIrqFrame(h);                                           // D1/FE97, at the bottom of the frame's picture
  // (a frame whose path made no compose of its own -- the boot, a blocked exit, a stalled main thread: the service ran
  //  it all the same, with the state the frame leaves)
  battleOamComposeIfNone(h);
  { static int pt = -1; if (pt < 0) { const char* t = getenv("CT_BATTLE_POSTRACE"); pt = (t && *t) ? 1 : 0; }
    if (pt && h && h->mvInited) {                              // debug: every combatant's live foot ($1D0C/$1D23's
      fprintf(stderr, "bpos f%d", h->frames);                  //   counterpart) at the frame's end, for the oracle's
      for (int c = 0; c < 11; c++) fprintf(stderr, " %02X%02X", BT_LIVEX(h, c) & 0xFF, BT_LIVEY(h, c) & 0xFF);   //   --monitor
      fprintf(stderr, " pose");                                // ...and each enemy's pose: the published $990A,slot (idlePub)
      for (int c = 0; c < 8; c++) fprintf(stderr, " %02X/%02X", BT_IDLEPUB(h, c) & 0xFF,   //   / the action script's (FF none)
                                          (h->ascOn && h->ascPmPose[3 + c] >= 0) ? h->ascPmPose[3 + c] & 0xFF : 0xFF);
      fprintf(stderr, "\n"); } }
  if (h && h->mem) battleShakeTrace(h);                        // the frame's end (the script ran inside the body): --monitor's side
  if (h && h->mem) battleFxObjTrace(h);                        // the effect objects' animation state, the same side
  if (h && h->mem) {
    uint8_t* m = h->mem;
    // (The menu pass, C1/10C6 / C1/10FA consuming $993A, runs inside the body, where its loops are: battleMenuPass. The
    //  boot's loops before the first turn never test the request.)
    // The strip's VRAM: the next frame's NMI uploads what this tick posted (battleStripNmiUpload). The images themselves
    // are written only by the menu pass's ROM routines.
    battleStripNmiUpload(h);
    // CT_BATTLE_MEMMON="C861:6,BE89:4,...": the port's side of the oracle's `--monitor 7EC861:6,...` -- the named $7E
    // regions after every tick, one line per frame whose bytes changed (`*` marks the changed regions).
    // CT_BATTLE_FXDUMP="<path>,<frame>": at that tick, write the $7E page (64 KB) then the effect layer's VRAM window
    // (fxBg3Map 0x800 = VRAM $F800.., fxBg3Chr 0x1000 = VRAM $A000..) -- beside an oracle --peek's .wram/.vram.
    { static const char* fd = (const char*)1;
      if (fd == (const char*)1) fd = getenv("CT_BATTLE_FXDUMP");
      if (fd && *fd) {
        const char* comma = strrchr(fd, ',');
        if (comma && atoi(comma + 1) == h->frames) {
          char path[512]; size_t pl = (size_t)(comma - fd); if (pl >= sizeof path) pl = sizeof path - 1;
          memcpy(path, fd, pl); path[pl] = 0;
          FILE* fo = fopen(path, "wb");
          if (fo) { fwrite(m, 1, 0x10000, fo); fwrite(h->fxBg3Map, 1, sizeof h->fxBg3Map, fo);
                    fwrite(h->fxBg3Chr, 1, sizeof h->fxBg3Chr, fo); fclose(fo);
                    fprintf(stderr, "fxdump f%d -> %s\n", h->frames, path); }
        }
      } }
    static const char* mm = (const char*)1;
    if (mm == (const char*)1) mm = getenv("CT_BATTLE_MEMMON");
    if (mm && *mm) {
      static uint8_t prev[0x10000]; static int primed = 0;
      char line[4096]; int n = snprintf(line, sizeof line, "memmon f%d rel=%d", h->frames, h->actActive ? h->frames - h->actStart : -1);
      int changed = !primed;
      for (const char* q = mm; *q && n < (int)sizeof line - 64; ) {
        char* e; long a = strtol(q, &e, 16); long len = 1;
        if (*e == ':') len = strtol(e + 1, &e, 16);
        if (a < 0 || a > 0xFFFF) break;
        if (a + len > 0x10000) len = 0x10000 - a;
        int ch = !primed || memcmp(prev + a, m + a, (size_t)len) != 0;
        changed |= ch;
        n += snprintf(line + n, sizeof line - (size_t)n, "  %04lX=", a);
        for (long i = 0; i < len && n < (int)sizeof line - 8; i++) n += snprintf(line + n, sizeof line - (size_t)n, "%02X", m[a + i]);
        if (ch) n += snprintf(line + n, sizeof line - (size_t)n, "*");
        memcpy(prev + a, m + a, (size_t)len);
        q = e; while (*q == ',') q++;
      }
      primed = 1;
      if (changed) fprintf(stderr, "%s\n", line);
    }
  }
  return r;
}
// C1/8461, the ATB's handler (C1/B92D[12]), run by the dispatch (battleStatusDispatch) on $B186 bit 0, after the status
// handlers of the same pass, and after a status handler's action when one ran (battleStatusResume).
void battleTurnHandler12(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // The ready scanner (battle_ai_interp.md sec. 7, C1/847E-84E9): an enemy at ATB 0 sits ready until the cursor pass
  // (C1/82A2 + C1/847E, battleCursorPass12) lands on its entry of the boot-shuffled $B163 turn order, on an odd
  // iteration and at most once. A ready enemy opens an action window at once, independent of any open PC menu, but only
  // if no window is already animating (battle_actionfx.md item 1); battleOpenAction computes the damage now (applied at
  // the strike, battleAdvanceAction), and an enemy never owns $95D5. A lethal strike can kill a PC, so dead seats are
  // purged from the queue before the head is picked.
  int cmbSeen = -1, tookTurn = 0;                                       // (for the C1/860A exit's C1/883D, below)
  h->stSweepAtEnd = 0;
  if (!h->actActive && h->mvPendAtk < 0 && h->scanTotal > 0) {
    int cur = s[BR_COUNTDOWN_CURSOR + 12] ? s[BR_COUNTDOWN_CURSOR + 12] : s[BR_TURN_ORDER_COUNT];                        // C1/847E-8486
    int cmb = s[BR_TURN_ORDER + ((cur - 1) & 0xFF)];                           // C1/8489-848B: the entry at cursor - 1
    cmbSeen = cmb;
    { static int sg = -1; if (sg < 0) { const char* t = getenv("CT_BATTLE_SCANTRACE"); sg = (t && *t) ? 1 : 0; }
      if (sg) fprintf(stderr, "scan f%d cur=%d cmb=%d afab=%02X flag=%02X mode=%d arr=%d act=%d\n", h->frames,
                      cur - 1, cmb, cmb < 11 ? s[BR_ATB_TIMER + cmb] : 0xEE, cmb < 11 ? s[BR_ATB_FLAG + cmb] : 0xEE,
                      (cmb >= 3 && cmb < 11) ? BT_MVMODE(h, cmb - 3) : -1,
                      (cmb >= 3 && cmb < 11) ? BT_ENARRIVE(h, cmb - 3) : -1, h->actActive); }
    // The PC path (C1/8511): a ready PC's enqueue is scan-timed too. The cursor landing on his $B163 entry sets the $93EE
    // turn latch and enqueues (the C1/0003 mode-1 call). Ready is the flag's bit 7 (C1/8511 `LDA $B03A,X /
    // BMI`), which the timer pass sets when the countdown runs out.
    // C1/851B JSL FD/AB30 comes first, for any ready PC (a waiting one included: its `$93EE` test, C1/8541, is after): a
    // berserk or confused PC (+1E bit 2, chaos) takes no command; FD/AB30 draws a target and runs the physical on it,
    // and C1/852A-853E then run C1/B575, C1/BCE1 (the reload) and C1/860A.
    // Nothing here asks whether he is dead: poison (C1/88C5) can fell him on this very pass, and the sweep that takes
    // his flag, C1/B223, comes with the next head.
    int ready = (cmb >= 0 && cmb < 3 && (s[BR_ATB_FLAG + cmb] & 0x80));
    if (ready && battleCantActAB30(h, cmb)) {
      tookTurn = 1;
      if (h->stActOpenAt < 0) { battleAtbLoad(s, cmb); battleAtbRearm(s, cmb); }   // (no target drawn: C1/BCE1 at once)
    } else if (ready && s[BR_CMD_RECORD + cmb * 7]) {                 // C1/854F `LDA $93EE,X / BNE ->8570`: in its turn already
      battlePendingLatch8570(s);
    } else if (ready) {
      if (s[BR_BATTLE_FLAGS] & 0x20) {                                  // C1/8555 `LDA $2989 / BIT #20 / BEQ`: the demo
        if (!s[BR_CMD_RECORD + cmb * 7]) battleDemoTurn(h);           //   battle's arm (C1/854F's record gate first) --
                                                               //   no enqueue, no chime, C1/B725's commands
      } else {
        s[BR_CMD_RECORD + cmb * 7] = 0x01;                            // C1/8562-8564 `LDA #01 / STA $93EE,X` (C1/1B2B ORs 80: 81,
        battleEnqueue(s, cmb);                                 //   oracle C1:1B2E) -- the $93EE latch (C1/8562-856D)
        battlePendingLatch8570(s);                             // ...falling into C1/8570
        // The ready chime (disasm/notes/battle_ui_sfx_sites.md part 1/1.1): C1/856D `LDA #01 / JSR C1/0003` -> C1/0051
        // entry [1] = C1/1B19, the ready-enqueue routine, whose `INC $95DA` (C1/1B3E) falls through into C1/1B41's chime
        // post (`$1E01 = 42 / $1E00 = 19 / $1E02 = 80 / JSL C7/0004`). The enclosing `$93EE,X` = 0 is
        // C1/854F's `LDA $93EE,X / BNE` edge, and battleEnqueue's own `$A6D9,X != 0xFF -> return` is C1/1B1C's re-entry
        // bail.
        if (battleSfxPost(h, 0x19, 0x42, 0x80) || !gBattleSndOn)
          if (getenv("CT_BATTLE_TRACE"))
            fprintf(stderr, "battlesfx f%d ready-chime seat%d id=42 pan=80 (C1/1B41) A013=%d\n",
                    h->frames, cmb, s[BR_ACTION_ACTIVE]);
      }
    }
    if (cmb >= 3 && cmb < 11 && battleAlive(s, cmb) && s[BR_ATB_TIMER + cmb] == 0) {
      int slot = cmb - 3;
      // The turn gate, C1/84A3-84BD, on the requested mode ($5E0A,X = $5E0D+slot): modes 0, 4, 6 and 0x0A..0x10 take the
      // turn outright; every other mode (1 = approach among them) takes it only once the arrival latch $9826,X
      // ($9829+slot, enArrive) is set; otherwise the scan moves on. Either way the turn's first act is `STZ $9826,X`
      // (C1/84BD).
      int req = BT_MVREQ(h, slot) & 0xFF;
      int proceeds = (req == 0 || req == 4 || req == 6 || (req >= 0x0A && req < 0x11));   // C1/84A6-84B6
      // No mover test: C1/8461-84D6 reads the mode request and the arrival latch, never $98A7.
      if (!proceeds && !BT_ENARRIVE(h, slot)) {                    // C1/84B8 LDA $9826,X / BEQ -> skip the turn
        // not arrived: the scan passes over him (the $9826 gate) -- stays ready
      } else if (BT_ENARRIVE(h, slot) = 0, s[BR_AI_LAST_COMMIT_STATE_BY_COMBATANT + cmb]) {              // STZ $9826 (184BD), then C1/84C0 `LDA $B247,X /
        // BNE ->184EC`: $B247,X = $B24A + slot, the $AF24 its last walk left (C1/B025), 2 when no section of block 1
        // held. The enemy keeps its ready ATB (00) and the scan moves on, every pass, until an eval commits.
      } else {
        int idBefore = s[battleBlock(cmb) + 0];
        tookTurn = 1;                                                    // C1/84D6 JSR C1/8CF9 ... 184E9 JMP C1/860A
        battleOpenAction(h, cmb, 0);
        if (h->actActive) {
          char evbuf[32];
          snprintf(evbuf, sizeof evbuf, "enemy-act id%02X#%d op%02X", idBefore, slot, s[BR_ENEMY_TURN_OP]);
          battleTrace(h, evbuf);
        }
      }
    }
  }
  // C1/8570, a committed PC command's dispatch. Reached from a ready PC's entry that FD/AB30 did not take (C1/854F: in
  // its turn already, or enqueued just now) and from an enemy entry (or the FF one) that did not take its turn while a
  // PC is pending (C1/84EC: `$B188 | $B189 | $B18A` bit 7). `LDA $99D4 / BMI` (the confirm FIFO's head), then C1/B967
  // runs that command: C1/4058's `INC $A0FD` and its two waits, `$A013` rising on the second (battleThinkTick). A PC
  // entry that is not ready leaves by C1/8518 -> C1/860A, no dispatch.
  int pcCmd = 0;
  if (!tookTurn && h->schedN > 0 && !h->actActive && !battleThinkPending(h) && h->mvPendAtk < 0 && cmbSeen >= 0) {
    int pcEntry = (cmbSeen < 3);
    int readyPc = pcEntry && (s[BR_ATB_FLAG + cmbSeen] & 0x80);    // C1/8513: the flag alone, dead or not
    if ((pcEntry && readyPc) || !pcEntry) {
      // C1/B967 decodes the command on this frame (its checks, the target, the MP, `$AE91-$AE96`, the effect) and only
      // then calls C1/4058 (`INC $A0FD / JSL CC/F06B` and the two waits before C1/40A6's `INC $A013`); a command it drops
      // (C1/B9B8's cancel, C1/C1DD's dropped target, C1/D74F's tech) never reaches C1/4058 and returns into C1/85D1 at once.
      if (h->demoDispatchAt < 0) { h->schedDispatchDelay = 0; battleDispatchScheduled(h); }
      if (h->dispOpenPend || h->demoDispatchAt >= 0) {             // C1/4058: `INC $A0FD / JSL CC/F06B`, its two waits
        h->pcThinkDelay = CT_BATTLE_ENEMY_THINK; battleOpenWipe(h); }
      pcCmd = 1; }
  }
  // C1/860D-8620, the handler's tail: $B186 bit 0 stays set while any PC command record is pending (bit 7 of
  // $B188/$B189/$B18A, copied from $93EE/$93F5/$93FC at C1/8570), so the handler runs again on the next odd
  // iteration whether or not the cursor finds anyone; with none pending it is cleared.
  // C1/860A JSR C1/883D -- reached from a PC entry (C1/8518, C1/853E, the ready path's C1/8592), from an enemy's turn
  // (C1/84E9, after the action C1/8CF9 ran: here, when that action returns -- stSweepAtEnd, battleAdvanceAction), and from
  // an unready enemy entry while a PC turn is pending (C1/84F6 -> C1/8570); an unready enemy with none pending leaves by
  // C1/850E JMP C1/881C without it. (The pass that executes a committed command, C1/85CE, does not come here: seat 2's
  // alone reaches C1/860A, when the command has run -- battleTurnReturn85D1.)
  { int anyPending = s[BR_CMD_PENDING] | s[BR_CMD_PENDING + 1] | s[BR_CMD_PENDING + 2];
    if (tookTurn && (h->actActive || battleThinkPending(h) || h->mvPendAtk >= 0)) h->stSweepAtEnd = cmbSeen + 1;
    else if (!pcCmd && ((cmbSeen >= 0 && cmbSeen < 3) || tookTurn || anyPending)) battleDisabledSweep883D(h); }
  // C1/860D-8626: when the handler ran an action (the enemy's C1/84D6 JSR C1/8CF9, FD/AB30's forced physical), they come
  // after it (C1/84E9 / C1/853E JMP C1/860A is reached only once the action has returned), so they wait for its close
  // with the C1/883D sweep (stSweepAtEnd, battleH12Tail at the span end). So does the committed command C1/85CE's
  // C1/B967 runs: its C1/85D1 -> C1/860D comes when the command has run (h12TailPc: the command's close, or
  // battleThinkTick when C1/B967 ran no action).
  if (h->stSweepAtEnd) {}
  else if (pcCmd && h->pcThinkDelay > 0) h->h12TailPc = 1;
  else if (pcCmd) battleH12Tail(h, LL_CONT_DISPATCH, -1);        // C1/B967 ran no action: C1/85D1 -> C1/860D at once
  else if (!tookTurn && cmbSeen >= 3 && !((s[BR_CMD_PENDING] | s[BR_CMD_PENDING + 1] | s[BR_CMD_PENDING + 2]) & 0x80))
    // An enemy entry that took no turn (gone, ATB not 0, the C1/84B8 arrival gate, $B247) with no PC record pending:
    // C1/84EC-84F6 -> C1/850E JMP C1/881C, the eval only. C1/860D's `$B186 &= FFFE` and C1/8626's sweep are not on that
    // path, so the ATB's bit stays set and the next odd pass runs this handler again on the entry at the cursor - 1
    // ($AEC7 - 1 once the cursor pass has walked off the end).
    battleH12TailRest(h, -1);
  else battleH12Tail(h, LL_CONT_DISPATCH, tookTurn ? -2 : -1);   // (-2: a no-action turn ran its C1/881C already)
}
// battleTickBody's iteration after the dead-flag sweep (C1/8130 on): the defeat and victory tests, the status, ATB and
// cursor passes, the queue. Also where a lifeline revival's last message frame resumes. Moved out unchanged (D8).
static int battleIterAfterSweep(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // The end tests come right after the sweep (C1/8130 JSR C1/B223, then C1/8133 the defeat and C1/8167-818B the
  // victory), before C1/8195's status flags and the timer pass with its turn scanner (C1/8461): a turn that kills its
  // own actor (op 0A, C1/9CB3) opens its death action first, and only the iteration after it ends reaches the victory.
  // (G) end check each tick (C1/817A victory / C1/813F defeat).
  int anyEnemy = 0, anyPc = 0;
  for (int slot = 0; slot < 8; slot++)
    if (s[BR_ENEMY_ALIVE_ID + slot] != 0xFF && !(s[BR_ENEMY_HIDDEN_FLAGS + slot] & 0x40)) anyEnemy = 1;   // skip $AF15 bit6 hidden
  for (int seat = 0; seat < 3; seat++)
    if (!(s[BR_PARTY_CHAR_ID + seat] & 0x80) && !(s[BR_COMBATANT_BLOCK + seat * 0x80 + 0x1D] & 0x80)) anyPc = 1;
  // The defeat is tested first (C1/8133 `LDA $24 / BEQ -> 8167`, then C1/8167's enemy scan): a fight where the last PC
  // and the last enemy fall together is a defeat.
  // Defeat (C1/813F -> $7F01EC = 1): C1/8143 `JSR C1/B7F2` tears the command UI down too, dispatching C1/1BAA for
  // seats 0/1/2 as the victory path does (battle_end_ui_teardown.md (2)), at once, with no death-routine wait.
  if (!anyPc) {                                                 // C1/8133 `LDA $24 / BEQ`
    battleStatusClearEA9D(h);                                     // C1/8137 JSR C1/EA9D
    h->glb[B7_BATTLE_OUTCOME] = 1; h->endReason = 2;                          // C1/813D-8142 `STA $7F01EC` (1)
    battleEndTeardown(h);                                         // C1/8143 JSR C1/B7F2
    s[BR_DEFEAT_TEARDOWN] = 1;                                                // C1/8146-814B
    h->defeatT = 1;                                               // the sequence's frames (battleDefeatStageTick)
    battleTrace(h, "defeat");
    return 0;
  }
  if (!anyEnemy) {                                            // victory (C1/817A -> $7F01EC = 0): enter the hold
    h->glb[B7_BATTLE_OUTCOME] = 0; h->endReason = 1;
    s[BR_VICTORY_MARK] = 0xFF;                                         // C1/817E-8183
    battleStatusClearEA9D(h);                                 // C1/8183 JSR C1/EA9D
    // C1/8186 #08 -> C1/356D opens with `JSL CD0009` (CD/04AA), before any wait: when no program is to be taken down
    // (CD/04B5-04C2: `$CE11` = 0, `$CCEA` != 0 and `$A013` = 0 would enter CD/0453 first) it reaches CD/04DB `JSR
    // CD/04DF`, one more typewriter step after the main loop's own this frame. battle_message_window.md.
    if (s[BR_MSG_DRAW_STATE] && !(!s[BR_SHEET_UPLOAD_BUSY] && s[BR_FX_PROGRAM_ENDED] && !s[BR_ACTION_ACTIVE])) battleTypewriterStep(h);
    s[BR_OUTCOME_STAGED]++;                                              // C1/356D: INC $A0FE (C1:3574)
    for (int x = 7; x >= 0; x--) BT_MVACTIVE(h, x) = 0;       // C1/3574-357B `LDX #0007 / STZ $98A7,X / DEX / BPL`: every
                                                              //   segment in flight ends -- the NMI's stepper has nothing left
    // C1/357D-3587 `LDX #0002 / STX $94 / JSR C1/30B6 / DEC $94 / BPL`: the three seats' icon arms cleared and, for
    // each, its OBJ palette row put back from the base page ($2100 -> $2300, 26 bytes), which ends a status colour cycle
    // (CF/E7D7: Slow, Haste, Protect, Magic Wall) with the fight; the field keeps those words after the ack.
    for (int seat = 2; seat >= 0; seat--) battleIconClear(h, seat);
    // battle_end.md T1: enter the celebration hold rather than end at once. Any open action window (the killing swing)
    // is closed so the PC snaps to the victory pose; the killing-blow popup keeps aging out.
    h->victoryHold = 1;
    // C1/8186 `LDA #08 / JSR C1/0003` -> C1/0051[8] -> C1/356D, the victory stager. After the `JSL CD0009 / INC $A0FE /
    // STZ $98A7,X x8 / JSR C1/30B6 x3` above come three per-seat queue removals, each followed by a whole rendered frame
    // (`STZ $A1 / JSR C1/1BAA / JSR C1/007E`, `INC $A1` x2), and only then C1/35A1's `$95D5 = FF`, the C1/0C2D repaint
    // and the ladder's arm (window +0x28): battleVictoryTeardownFrame. Seat 0's removal is this frame's.
    battleVictoryTeardownFrame(h);
    battleBuildResults(h);                                     // battle_results_window.md sec. V2: the reward line sequence
    h->actActive = 0; h->actAttacker = -1; h->actTarget = -1; s[BR_ACTION_ACTIVE] = 0;   // ($A013 already 0 past the freeze gate)
    h->fxAtkPal = -1; h->fxAtkPose = -1; h->fxFlashPal = -1; h->flashTarget = -1; h->flashLeft = 0;
    h->fxKnockTarget = -1; h->fxEnemyRearup = 0;
    battleTrace(h, "victory"); return 0;                     // hold: render victory poses, dismiss on the A-edge above
  }
  // C1/8195-81C8: C1/B093 (the low-HP bit) + C1/B0B6 (the status flags' bit 0, sleep's ATB stop, lock, chaos, stop),
  // after the sweep and the end tests, before the Wait gate: they run on every iteration (battleStatusFlagsPass).
  battleStatusFlagsPass(h);
  // C1/81EC-81F6: `LDA $2989 / BIT #20 / BNE skip / LDA $99CD / BEQ skip` -> the flee end (battleFleeStageTick). The
  // trigger frame itself: `$7F01EC = 0` (C1/81F8), FD/AA98 (every enemy block's +$1D := $80), and the "Ran away!" post
  // CD/01B3 with id 8 (D1:EE99[8] = FF, no sound; the table $020D/E/F = CE:EF11; CD/025E's `$020C / STZ $CCED / STZ
  // $02A1 / STZ $0214`; CD/027C-027F `LDA #40 / STA $0213`). The window preset follows in the stage machine.
  // It runs before the timers (C1/81CA `LDA $99E0 / BEQ ->81EC`, the flee test, then C1/8221 ($AF25), C1/8231 the timer
  // pass, C1/8313 the turns), so a turn the timers would start on the trigger's iteration is never dispatched.
  if (!s[BR_ATB_WAIT_FREEZE] && !(s[BR_BATTLE_FLAGS] & 0x20) && s[BR_FLEE_TRIGGER] && !h->fleeTriggered) {
    h->fleeTriggered = 1; battleFleeTrace(h, "flee-trigger");
    h->glb[B7_BATTLE_OUTCOME] = 0;                                              // C1/81F8-81FA
    for (int slot = 0; slot < 8; slot++) s[ENEMY_BLOCK(slot) + 0x1D] = 0x80;   // FD/AA98-AAAC
    { long rl = 0; const uint8_t* rom = CtBattleRom(&rl);           // CD/01B6-01CF
      s[BR_MSG_TABLE_PTR] = 0x11; s[BR_MSG_TABLE_PTR + 1] = 0xEF; s[BR_MSG_TABLE_PTR + 2] = 0xCE;
      int snd = (rom && rl > (long)(ROM_FLEE_MSG_SND_TBL + 8)) ? CtRomByte(rom, 0x400000L, (long)(ROM_FLEE_MSG_SND_TBL + 8)) : 0xFF;
      if (snd != 0xFF) battleSfxPost(h, 0x18, (uint8_t)snd, 0x80); }
    s[BR_MSG_ID] = 0x08; s[BR_MSG_DWELL_ON] = 0; s[FR_TEXT_NUMBER_HEX] = 0; s[MR_VWF_MODE] = 0;  // CD/025E-0272
    s[BR_MSG_DEST_PTR] = 0x00; s[BR_MSG_DEST_PTR + 1] = 0xB4; s[BR_MSG_DEST_PTR + 2] = 0x7E;           // CD/0267-026F
    memset(s + BR_MSG_STRIP, 0, 0x400);                                   // CD/0275 JSR CD/0239
    battleMsgVwfBegin(h);                                           // CD/0278 JSL C2/0003
    battleMsgVwfRun(h, 0x40);                                       // CD/027C -> CD/027F: `STA $0213 / JSL C2/0009`
    h->fleeStage = 1; h->fleeT = 0;
    battleFleeTrace(h, "ranaway-post");
    return 0;
  }
  if (!s[BR_ATB_WAIT_FREEZE]) {                                              // C1/81CA LDA $99E0 / BEQ ->81EC
    battleTimerPass(s);                                          // C1/8231-828E, all thirteen arrays
    // C1/8290-829F: the gauges' copy, reached only by falling out of the timer pass (the Wait gate C1/81CA, the flee and
    // the fight's end leave before it). The boot's loops never run it: battle_loop.md, "The gauges' copy".
    for (int i = 0; i < 3; i++) s[BR_ATB_GAUGE_TIMER + i] = s[BR_ATB_TIMER + i];
    if (s[BR_MAIN_LOOP_ITERATION] & 1) {                                         // C1/82A2 / C1/8313: odd iterations only
      battleCursorPass(s);                                       // C1/82A2-8311, all thirteen arrays
      battleStatusDispatch(h, 0);                                // C1/8313-8340: the status handlers, then C1/8461
    }
  }
  battleRemoveDead(h);                                        // Target 2(a): drop dead PCs from queue+FIFO (Q2)
  // (battle_queue_death.md Q1, the hand re-resolving off a dead target, is the menu pass's own: battleEnemyTargetPass.)
  // (E) The PC turn is the ready scanner's (C1/8511, battleTurnHandler12): the cursor's $B163 walk sets the $93EE latch
  //     and enqueues (battle_atb_reload.md sec. D, battle_status_pipeline.md sec. 5b).
  // (F) No new turn dispatches while any window animates (battle_actionfx.md item 1: $95D5 reads FF through the whole
  //     action span); the head PC stays queued until the window closes (battleAdvanceAction).
  if (!h->actActive) {
    // (F) The chooser between passes: the command row's $95DB = 0. The keys are the menu pass's (battleMenuPass, C1/10C6
    //     above, before the timers, as C1/8129 runs the iteration first); `$95D5` is that pass's C1/0C4E rebuild's
    //     (battleMenuPassHead), not a per-frame copy of the queue head.
    int cur = battleQueueHead(s);
    if (cur >= 0 && !h->techOpen && !h->itemOpen) s[BR_MENU_SUBMODE] = 0;
  }
  // (F.5) The committed PC command is dispatched by the handler (C1/8461 -> C1/8570, battleTurnHandler12) on an odd
  // pass, then C1/4058's two waits (battleThinkTick).
  // (G0) The demo pass returns: its tail C1/83AE is `LDA $2989 / BIT #20 / BNE ->83B8` where every other fight `JMP
  // C1/8120`s. The demo ends instead: C1/83B8 JSR C1/B3D2 (each present, unhidden enemy slot's staging record +7 = `AND
  // #40 / ORA #40`) and C1/83D2's second bit-5 test skips to the common exit C1/8423 -- no kill, no victory, no rewards.
  // The max-HP words come back from $B316/$B318/$B31A at C1/83BB-83CF and C1/8425-8434 (battleMaxHpRestore).
  if (h->demoPass && !h->actActive && h->schedN == 0) { battleDemoEnd(h); return 0; }
  return 0;
}

// One module frame (CtBattleTick / battleTickBody, below), on the live field scene: the ATB scheduler after the intro,
// ended by victory ($7F01EC = 0, C1/817A), defeat ($7F01EC = 1, C1/813F) or the ROM's debug end C1/8357; returns 1 on
// the frame the battle ends. Timers $AFAB+idx count down at C1/8267; a ready PC enqueues into $A6D9 and the queue head
// is the actor $95D5. The HUD's ATB mirror C1/8290 ($AFAB.. -> $99DD.., read by the gauge builder
// C1/0700) follows the timer pass (battleIterAfterSweep). The idle-tick cursor walk ($9841, C1/10A9 -> C1/2D9F, C1/333D-3489) is
// battleIdleWalk. battle_loop.md, battle_facing_engine.md.
static int battleTickBody(CtBattleHost* h, int endRequest) {
  if (!h || !h->mem || !h->glb) return 1;
  uint8_t* s = h->mem;
  // No cap of the game's own: the ROM's fight runs until it resolves (a boss grind past 36000 frames, leg 122's Golem
  // Twins, ended here with no victory). A harness may still set one (maxFrames > 0).
  int cap = h->maxFrames > 0 ? h->maxFrames : 0x7FFFFFFF;
  h->frames++;
  battleOamPrioBefore(h);                                        // (the cells' priority as the frame before left it)
  // The rule's frame NMI, as the main thread will find it (battleSndPostJsl): the action frame's line wait CD/09AA (the
  // program's op C1 adds its own, battleFleeProgOp), and the pad latch from the band's arm on ($7E = 1/2).
  gBattleNmiLine = 0; gBattleNmiPad = battleFightNmiOn(h) && h->frames >= battleBootBandArm(h);
  if (!s[BR_FX_LINE_WAIT_OFF] && s[BR_ACTION_ACTIVE] && !s[BR_COMPOSE_HELD]) battleNmiWaitLine(0x40);
  // ...and a JSL C7/0004 the SPC kept past the vblank (sndStall, the rule only): this frame's NMI runs its service, the
  // main thread is still inside the JSL, so nothing of it runs (the frame A dispatch, the boot's loops, the turns).
  int sndStalled = 0;
  { static int at = -2, n = 0;                                   // CT_BATTLE_SNDSTALL=<battle frame>:<frames>: a stall of our own
    if (at == -2) { const char* e = getenv("CT_BATTLE_SNDSTALL"); if (!e || sscanf(e, "%d:%d", &at, &n) != 2) at = -1; }
    if (at >= 0 && h->frames == at) h->sndStall += n; }          //   (tools/battle_stall.py)
  if (h->sndStall > 0) { h->sndStall--; sndStalled = 1; battleActClockHold(h); }
  // ---- The HUD band (battle_hud_band_anim.md). The arm is the battle boot: C1/0038 `JSL CD/000C` -> CD/04FD
  // `LDA #$17 / STA $CA1F / LDA #$FF / STA $CA1E`, and C1/003C-0040 then block on CD/0012 until the 23 steps are done.
  // The arm frame is battleBootBandArm; CtBattleHudRender reads the band out of $CA1E/$CA1F.
  // The battle-start sound comes one frame before the seed: CD/04FD posts `LDA #08 / LDX #0080 / JSR CD/3B71` first and
  // seeds the band after it, and the post's APU handshake carries it over the frame boundary.
  if (h->frames == battleBootBandArm(h) - 1 && !h->hudLiveOpen && s[BR_HUD_BAND_MODE] == 0) {
    if (battleSfxPost(h, 0x18, 0x08, 0x80) || !gBattleSndOn)
      if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battlesfx f%d battle-start id=08 pan=80 (CD/04FD)\n", h->frames);
  }
  // (the seed itself is the main thread's, after this frame's NMI: below, past battleHudBandFrame)
  const int bandSeed = h->frames == battleBootBandArm(h) && !h->hudLiveOpen && s[BR_HUD_BAND_MODE] == 0;
  // ---- The $A4 group scheduler (battle_facing_engine.md): CF/E477 `INC $A4 / LDA $A4 / CMP #04 / BNE / STZ $A4`, the
  // tail of the NMI's upload service CF/E3F8-E481 (`LDA $A013 / BNE skip / LDA $E5 / BNE upload`), so it runs on every
  // NMI with no action open and $E5 set -- under the rule once per two-frame iteration, on its frame A. The walk
  // dispatch C1/10A9 is frame A's (battleIterFrameA); the teardown frames hold it, because CD/0453 runs inside the
  // CD/0009 that C1/10A0 calls between the wait and the dispatch.
  h->schedWalk = 0;
  // ...and it does not run before the main loop: the entrance loop's tail C1/3711 is `STZ $E5 / STZ $A4`
  // (battleCombatStart) and nothing sets $E5 again before the first iteration's C1/10C4.
  g_fxTeardownPreNmi = 1; g_fxTdPassDue = 0;                   // (battleFxPalCommit: its t 4 record waits a frame)
  int fxTd = (h->mvInited && h->frames > battleBootIntro(h) && !sndStalled) ? battleFxTeardown(h) : 0;
  g_fxTeardownPreNmi = 0;
  if (h->mvInited && h->frames > battleBootIntro(h)) {
    battleUploadService(h);                                    // the NMI's CF/E3F8, every frame from the main loop on
    if (!sndStalled) h->schedWalk = battleIterFrameA(h, fxTd); // frame A: C1/109D's wait has returned
  }
  // The boot NMI's step machine (`$98CA` 1 -> 4, CC/E000, one step an NMI from the resume): steps 1 and 2 ship the UI's
  // OBJ tiles (CC/E047-E0A1, CC/E0EB-E147 + CC/E22E) two and one frame before step 3's sheet (CtBattleBootSheetFrame).
  if (g_ctBattleObjUploadHook && h->frames >= battleBootResumeFrame(h) + 1 && h->frames <= battleBootResumeFrame(h) + 2)
    g_ctBattleObjUploadHook(s, -4, h->frames - battleBootResumeFrame(h));
  battleNmiHead(h);                                            // D1/E7AF + CD/08A4-08F1 (the effect layer's NMI head)
  if (g_fxShadowStageDue) { g_fxShadowStageDue = 0; battleShadowStage(h->mem); }   // (the teardown's CD/048F, above)
  // C0/0409, the tail of the field's staging C0/039B (C0/038F, in C0/024C): `LDX #2000 / LDY #2200 / LDA #01FF / MVN
  // $7E,$7E` -- the whole base page onto the live page, in the iteration that ends at C0/18A4 (tick 1 here), before its
  // C0/00DE steps the colour records. battle_boot.md.
  if (h->frames == 1) memcpy(h->mem + BR_CGRAM_LIVE, h->mem + BR_CGRAM_BASE, 0x200);   // (THE STAGING'S PAGE)
  // The NMI's pad: C2/84D2's decoded held word of the auto-read, then CD/0340's edge latch into $EE/$EF (battlePadLatch).
  static int masha = -1, script = -1, absMode = -1;
  if (masha  < 0) { const char* m = getenv("CT_BATTLE_MASHA");  masha  = (m && *m) ? 1 : 0; }
  if (script < 0) { const char* q = getenv("CT_BATTLE_SCRIPT"); script = (q && *q) ? 1 : 0; }
  // CT_BATTLE_SCRIPT counts from the first post-intro render frame, or with CT_BATTLE_SCRIPT_ABS=1 from the battle's own
  // frame 0, so a harness can replay the cartridge's input frames (field frame - the `battlephase: begins at field fN`).
  if (absMode < 0) { const char* e = getenv("CT_BATTLE_SCRIPT_ABS"); absMode = (e && *e == '1'); }
  const int padOn = h->frames >= battleBootBandArm(h);           // (`$7E` = 0: CD/09F1 has neither, nor CD/092F's side)
  if (padOn)
    battlePadLatch(h, CtJoypadHeldWord(s, battlePadWord(h, script, absMode)));
  // The OAM compose (CF/E8AF) reads $993C as the previous main loop's script left it, and the next NMI uploads what it
  // wrote. It is gated on $A028 (CF/E764 `LDA $A028 / BNE ->E77B` over CF/E775 `DEC $A012` and CF/E778 `JSR CF/E83A`)
  // and runs in CD/0997's `JSL C1/000C` -> CF/E58A, ahead of the runner and CD/09B2's `$A028 := $CD29`: it reads the
  // value the previous frame left, and while it is set (program op DE 01) the OAM shadow keeps what the last compose
  // wrote. battle_picture_lags.md.
  h->composeHeld = h->mem[BR_COMPOSE_HELD];
  if (!h->composeHeld) memcpy(h->objPalCmp, &BT_OBJPAL(h, 0), sizeof h->objPalCmp);
  if (!h->composeHeld) h->shadowAttrCmp = (uint8_t)(h->mem[BR_OBJ_PRIORITY_BASE] | h->mem[BR_OAM_PALETTE_BITS]);   // CF/EA8A's attribute
  // ...and the always-front flags the same CF/E83A builds its draw list from (CF/E855 `LDA $A5C1,Y / STA $1D39,Y / BEQ`,
  // $A5C1 + object = $A5CD + cmb, after CF/E84A took the sort key from `$1D17,Y`, the foot the movers left this frame).
  // Ops 27/28 write them from the script, so the list sees a write one frame later, while it sorts the feet of its own
  // frame: fight_figures.c battleObjOrder draws the live feet and these flags.
  if (!h->composeHeld) memcpy(h->frontCmp, h->mem + BR_FRONT_ENTRY, sizeof h->frontCmp);
  // ...and the presence bytes it gates each combatant on (CF/E845 `LDA $96E9,Y / BEQ`, Y = $0C + cmb: $96F5 + cmb): a
  // combatant the main loop makes present is in the list of the next frame's compose and on the picture after its
  // upload. battle_picture_lags.md.
  if (!h->composeHeld) memcpy(h->presCmp, h->mem + BR_PRESENT, sizeof h->presCmp);
  if (!h->composeHeld) { const uint8_t* m = h->mem;                // ...and the effect objects' cells (CF/EDB8-EEEB)
    for (int o = 0; o < 8; o++) {
      h->fxObjCmp[o].on = (uint8_t)(m[BR_FX_OBJ_SHOWN + o] && m[BR_FX_OBJ_DWELL + o]);   // CF/EDDF `LDA $A1D8,X` + CF/EF13 `LDA $A1B0,X`
      h->fxObjCmp[o].frame = (uint8_t)(m[BR_FX_OBJ_FRAME + o] & 0x3F);          // CF/EF1B-EF1E
      h->fxObjCmp[o].attr = m[BR_FX_OBJ_PRIORITY + o];                             // CF/EEF8
      h->fxObjCmp[o].ox = (int16_t)(m[BR_FX_OBJ_FRAME_DX + 2 * o] | (m[BR_FX_OBJ_FRAME_DX + 1 + 2 * o] << 8));   // the record's offsets, as the
      h->fxObjCmp[o].oy = (int16_t)(m[BR_FX_OBJ_FRAME_DY + 2 * o] | (m[BR_FX_OBJ_FRAME_DY + 1 + 2 * o] << 8));   //   previous iteration left them
      h->fxObjCmp[o].x = (int16_t)(((m[BR_FX_OBJ_X + 2 * o] | (m[BR_FX_OBJ_X + 1 + 2 * o] << 8)) + h->fxObjCmp[o].ox) & 0xFFFF);
      h->fxObjCmp[o].y = (int16_t)(((m[BR_FX_OBJ_Y + 2 * o] | (m[BR_FX_OBJ_Y + 1 + 2 * o] << 8)) + h->fxObjCmp[o].oy) & 0xFFFF);
    }
    memcpy(h->fxObjMatCmp, m + BR_FX_OBJ_ORDER, sizeof h->fxObjMatCmp);
    h->fxObjGateCmp = (uint8_t)(((!m[BR_SHOWDAMAGE_STATE] && (m[BR_ACTION_ACTIVE] || m[BR_OUTCOME_STAGED])) ? 1 : 0)      // CF/EDB8-EDCA
                              | ((m[BR_ACTION_ACTIVE] && !m[BR_SHOWDAMAGE_STATE]) ? 2 : 0)); }                  // CF/EDF7-EDFF
  battleHudBandFrame(h);                                       // CD/08F5 + CD/08F8, every frame
  // CD/04FD whole: `LDA #08 / LDX #0080 / JSR CD/3B71` (the post), `JSR CD/3E7D` (a frame's wait), `LDA #17 / STA $CA1F
  // / LDA #FF / STA $CA1E` (the seed), `JSR CD/3E7D`, `RTL`. The seed is written by the main thread when its wait
  // returns -- after that frame's NMI has made its two animator calls on an idle band -- so the animator first meets it
  // in the NEXT frame's NMI (FF -> 01 on the first call, one step on the second). battle_hud_band_anim.md.
  if (bandSeed) battleWindowSideFrame(h);        // (CD/092F, this NMI's: the seed is the main thread's, after it -- Party held)
  if (bandSeed) { s[BR_HUD_BAND_STEPS] = 0x17; s[BR_HUD_BAND_MODE] = 0xFF; }        // CD/0507-050F
  // ---- The entrance pose ladder, the last thing the boot does ----
  // C1/0023's boot ends `JSL CD/000C / JSL CD/0012 / BNE ->1003C / JMP C1/34DB`: the entry-fade loop blocks until the
  // band's steps are done, and the fall-through arms the ladder with window 0x30 (C1/34F7 `LDA #30 / STA $5DF1,Y`; per
  // seat on `$A09B,X`: non-zero -> window 0). The copier's loop (the only caller of C1/369A) begins on the frame after
  // the arm and blocks the boot or the end-of-fight code, so it is placed ahead of every gate below. The stepper is the
  // main thread's (C1/3686-3693, publishing through C1/1C66): its pose is in the NEXT frame's mirror
  // (battleOamPosesBefore / battleOamPosesKeep). battle_boot_turns.md.
  if (h->pcLadderLoop > 0) battleOamPosesBefore(h);
  CtBattlePcLadderTick(h);                                     // C1/3686-3693: frame-wait / service / C1/369A
  int cfPass = h->frames >= battleBootBandArm(h);              // the bank-CF frame-service pass, from the band's arm on
  battleDemoAbortFrame(h, cfPass);                             // CF/E6D9-E705: the demo battle's button -> RESET
  if (h->resetReq) return 0;                                   //   ...and nothing after the JML runs (the host reboots)
  battleFleeCounterFrame(h, cfPass);                           // CF/E706-E73A: the run-away counter, every pass, !$A013
  if (cfPass) {                                                // the same pass:
    battleRebuildReqFrame(h);                                  //   CF/E73B-E745: $9931 -> the $993A rebuild request
    battlePulseFrame(h);                                       //   CF/E5AA-E5DB: $A4EF -> the bracket's grey
    battleFxPalRotateFrame(h);                                 //   CF/E602: op 6B's rotation, right after it
    // CF/E6AA-E6D3, every pass (both of E5AA's paths reach it, FE607 / FE60F / FE637 / the fall-through): OAM entries
    // 0-3's attribute `LDA $0703 / AND #F1 / ORA $9F46 / STA $0703` (and $0707 / $070B / $070F) -- the palette field
    // follows `$9F46` (op C9's EOR #08 sets palette 5) whatever the four entries hold, the bracket or the hand. The main
    // loop's own writes (C1/1115's bracket, C1/1992's 32 for the hand) come after it in the frame.
    // battle_multitarget_cursor.md.
    for (int k = 0; k < 4; k++) {
      h->brkOam[k].attr = (uint8_t)((h->brkOam[k].attr & 0xF1) | s[BR_OAM_PALETTE_BITS]);
      h->handOam[k].attr = (uint8_t)((h->handOam[k].attr & 0xF1) | s[BR_OAM_PALETTE_BITS]);
    }
  }
  battleSysMsgFrame(h);                                        // D1/E7EC + CD/04DF: a posted system box's open and close
  battleIconBuildFrame(h);                                     // CF/EDC0 -> CF/EE2C: the status icons' timer/cursor
  if (!h->mem[BR_PAUSED]) {                                       // CD/0902-0905: a system box's NMI skips both (CD/0907-0921)
    battleScrollFill(h);                                       // CD/0929 JSR CD/06B4: the per-line scroll records, shaken
    battleFxPalCommit(h);                                      // CD/092C JSR CD/0B51 -> CD/0C48: the shake, then staged fade records go live
    if (padOn)
      battleWindowSideFrame(h);                                  // CD/092F-0972: Y moves the battle windows to the other side
  }
  h->padF8Prev = (uint16_t)(h->mem[BR_JOYPAD_HELD_WORD] | (h->mem[BR_JOYPAD_HELD_WORD + 1] << 8));   // CD/09C6 / CD/091A: the NMI's pad latch, for the next frame
  // The bank-CD frame service's tail, in its order (CD/09AF-09BF): the background-program runner CD/1609, the effect
  // lock D1/F426, the objslot service FD/E39C (JSL FD/FFF7). The runner is gated on $5D9B (a script's op 34) and $CCEA,
  // the lock on $CFFF (ops 2D/2E, program op E6); the objslot records tick every frame of every fight.
  // CD/099B-09AC: during an action ($CD2E == 0, $A013 != 0, $A028 == 0) the NMI waits for line 64 (CD/3B82) before the
  // service below, and under the rule its writes land on line 64 (see docs/DECISIONS.md, 2026-09-30): the lines above
  // keep the per-line tables as they stand here, and the compositor reads this copy for them.
  if (battleFightNmiOn(h) && h->frames >= battleBootBandArm(h) && !h->mem[BR_PAUSED])   // (the service CD/088D: `$7E` 1 / 2)
    battleLastFormNmi(h->mem);                                 // CD/0973-0985
  { static int on = -1; if (on < 0) { const char* e = getenv("CT_ORACLE_LINE64"); on = !(e && *e == '0'); }
    gBattleFxCutN = 0; gBattleLineAt = 0; gBattleLineCutOn = on;
    if (on && !h->mem[BR_FX_LINE_WAIT_OFF] && h->mem[BR_ACTION_ACTIVE] && !h->mem[BR_COMPOSE_HELD]) battleLineCut(h, 0x40); }   // CD/09AA `LDA #40`
  battleFleeProgramFrame(h);                                   // (op C1 cuts again: battleFleeProgOp)
  gBattleLineCutOn = 0;
  h->mem[BR_COMPOSE_HELD] = h->mem[BR_FX_FREEZE_REQ];                             // CD/09B2 `LDA $CD29 / STA $A028` (program op DE)
  battleFxPalClamp(h);                                         // CD/09B8 JSR CD/0B1E
  battleObjSlotPark(h);
  if (h->frames != 2) battleObjSlotFrame(h);                   // (tick 1: C0/00DE's FD/E39C; tick 2 runs none, battleNmiTail)
  if (battleFightNmiOn(h) && !h->mem[BR_PAUSED] && !h->mem[BR_OBJSLOT_REC + 4]) { h->mem[BR_LASTFORM_ROW_PHASE]--; if (h->mem[BR_LASTFORM_ROW_PHASE] & 0x80) h->mem[BR_LASTFORM_ROW_PHASE] = 0x0D; }   // CD/09C3 JSR CD/0ADE
  battleNmiTail(h);                                            // D1/E7DE-E7EA: $7C++
  if (g_fxTdTailDue) { g_fxTdTailDue = 0; battleFxTeardownTail(h->mem); }   // (the teardown's CD/0497-04A1, above)
  battleBgSwapFrame(h);                                        // CD/04C7 (the main thread, after the NMI)
  // (THE STAGER'S PALETTES) The boot's main thread goes on from the song's upload after this frame's NMI -- the colour
  // records above have stepped -- and its stager and CC/ED87 run before the next wait: battleBootPalettes.
  if (h->frames == battleBootResumeFrame(h)) battleBootPalettes(h);
  // C1/003C-0042: `JSL CD/0012 / BNE ->003C / JMP C1/34DB`, and CD/0012 is `JMP CD/0534` = `LDA $CA1F / BEQ / LDA #01`:
  // the boot waits on the band's step count, which the last open step zeroes; $CA1E only clears on the animator's next
  // call (CD/05BC), a frame later.
  { int band = h->mem[BR_HUD_BAND_STEPS];
    if (!h->pcEntranceArmed && h->pcBandPrev && !band) {         // the BNE's exit edge
      h->pcEntranceArmed = 1;
      CtBattlePcLadderArm(h, 0x30, 0);                           // C1/0042 JMP C1/34DB
    }
    h->pcBandPrev = band; }
  // (A) debug/instant-end has absolute priority (F8 / DEBUGEND / cap -> C1/8357).
  int end = 0;
  if (endRequest) end = 1;
  if (h->debugEndAfter >= 0 && h->frames >= h->debugEndAfter) end = 1;
  if (h->frames >= cap) {
    fprintf(stderr, "[battle] frame cap (%d) reached with no resolution -- forcing C1/8357 exit\n", cap);
    end = 1;
  }
  if (end) { debugEnd(h); h->endReason = 0; battleTrace(h, "end-debug"); battleModuleTail(h, 2); return 1; }   // C1/83AB -> 8443
  // Under the rule the main thread may still be inside a `JSL C7/0004` the SPC kept past this vblank (battleSndPostJsl):
  // only the frame service above ran. (Its writes after the JSL were made on the posting frame: the port's iteration is
  // not split at the JSL.)
  if (sndStalled && h->frames > battleBootIntro(h)) return 0;
  // C1/81EC-821E is a blocking sequence: from the trigger to the module exit the ROM's main loop is inside it (its waits
  // run only the frame service above), so nothing of the turn machinery below runs until it hands back.
  if (h->fleeStage) return battleFleeStageTick(h);
  { int r = battleExitFbe5Tick(h); if (r >= 0) return r; }        // CF/FBE5-FCE9 (the defeat, the demo), then CD/03B4
  if (h->defeatT) return battleDefeatStageTick(h);               // C1/813F-8164, the same: blocking
  // ...and the same while the dead-flag sweep waits in CD/01B3 for a lifeline revive's message (battleLifelineMsgTick):
  // only the frame service above and C1/10E3's menu pass run. On its last frame the sweep goes on and, when the iteration
  // was its caller (C1/8130), the iteration with it -- from C1/8133 on, below.
  // Every message's dwell takes Confirm from the held copy (CD/01F2 `LDA $F8 / BPL`, $00F8 bit 7), not a new press: this
  // frame's $F8 as CD/0348 latched it into $CC99 (battlePadLatch), whatever drives the pad. CT_BATTLE_MASHA counts as
  // held (a continuous masher; its toggle is tick-level).
  const int confirm = (s[BR_PAD_HELD] & CT_PAD_CONFIRM) != 0 || masha;
  if (h->llMsgT >= 0) {
    int r = battleLifelineMsgTick(h, confirm);
    if (r != 2) return 0;
    h->iterHead = 1;                                           // (this frame is the iteration's, its head closes it)
    return battleIterAfterSweep(h);
  }
  // ...and while a PC tech's command waits in CD/01B3 for the charm's message (C1/BC21, battleCmdMsgBC21): on its last
  // frame the command's close runs, and the next head with it.
  if (h->cmdMsgT >= 0) {
    if (!battleCmdMsgTick(h, confirm)) return 0;
    if (!battleDeathHold(h)) battleReactiveCounterTick(h, 1);     // the close's counter loop (C1/8671), as at any close
    if (h->llSeat < 0 && !battleCounterPhase(h) && !gEarlyScan) { // (a lifeline revive in the tail: battleLifelineResume's head)
      h->iterPh = 0; s[BR_GROUP_UPLOAD_REQ] = 0; battleIterHead(h);            // the handler returns: the next head (C1/83AE JMP C1/8120)
    }
    return 0;
  }
  // (B) the intro: combat has not started, and the HUD shows the enemy-name phase with empty ATB bars (CtBattleBegin).
  //     At the intro boundary the combat-start reset runs once (battleCombatStart), and combat begins on the next tick.
  if (h->frames < battleBootIntro(h)) return 0;
  if (h->frames == battleBootIntro(h)) {
    // The main loop's start (C1/8030-8127: the shuffles, the AI init C1/8C09, the demo arm C1/80EB, then `C1/8120 INC
    // $0027` and the first idle tick). The battle-start sound is the band's (above).
    battleCombatStart(h); battleIterHead(h); return 0;           // ...and the first head: C1/8121, C1/1076-1099
  }

  // The input is the NMI's latch above ($EE/$EF), taken by the menu pass (battleMenuPass): C1/10FA in the action loops
  // (the freeze below), C1/10C6 in the idle loop's frame B. wasFrozen = $A013 at the frame's top, before
  // battleAdvanceAction can clear it at a span end: that frame is still the action loop's.
  int wasFrozen = s[BR_ACTION_ACTIVE];
  if (!wasFrozen) h->menuPassHold = 0;                          // (the action tail's no-pass stretch ends with $A013)

  // ===== Action feedback (battle_actionfx.md item 1 and part 2): the action window (skeleton offset, strike apply,
  // popup, flash, window-end reload) and the popups/flash advance every render frame, ahead of the logic-tick gate below:
  // the dossier's timings are in render frames, independent of the scheduler's cadence.
  if (h->demoOpenAt == h->frames) { s[BR_WALKERS_HELD]++; CtBattlePcLadderWipe(h); }   // C1/4058-405B (battleCommitDemoTech)
  if (h->demoOpenAt >= 0 && h->frames == h->demoOpenAt + 1) s[BR_GROUP_UPLOAD_REQ] = 0;   // C1/4062 STZ $E5, after C1/405F's wait
  if (h->demoDispatchAt == h->frames) {                             // C1/40A6: the command opens now, not a queue
    h->demoOpenAt = h->demoDispatchAt = -1;                         //   latency later -- battleDispatchScheduled
    h->schedDispatchDelay = 0; battleDispatchScheduled(h);          //   with its delay already spent, and C1/40A6
    battleDispatchOpen(h);                                          //   at once (the waits were the demo's own)
  }
  // A status timer's action 7F (battleStatusActStage): C1/4058's second frame (`STZ $E5`, C1/4062, and CC/F102's latch
  // clobber, C1/409C), then C1/40A6 on the third.
  if (h->stActOpenAt >= 0 && h->frames == h->stActOpenAt - 1) { s[BR_GROUP_UPLOAD_REQ] = 0; battleOpen409C(h); }
  if (h->stActOpenAt >= 0 && h->frames == h->stActOpenAt) {
    h->stActOpenAt = -1;
    if (h->stActKind == 1) battleForcedPhysicalOpen(h);            // FD/AB30's physical (C1/BFAA -> C1/AC57)
    else battleStatusActOpen(h);                                   // a status timer's action 7F (C1/895B)
    h->stActKind = 0;
  }
  battleOamPosesBefore(h);                                         // (the action's script is the main loop's: below)
  if (gScriptSfxN) battleScriptSfxFlush(h);                        // (a frame that left before its pass)
  if (gDeathSfxN) battleDeathSfxFlush(h);
  gScriptSfxDefer = wasFrozen ? 1 : 0;                             // an action's frame: the script's sounds after C1/10FA
  battleAdvanceAction(h);
  if (!wasFrozen) battleScriptSfxFlush(h);
  if (!battleDeathHold(h)) {
    battleReactiveCounterTick(h, 1);   // the close's counter loop, before C1/881C's scan (below)
    // C1/881C -> C1/AC75 -> CF/FE20: the deaths with no routine, after the loop -- after each counter's whole action
    // (C1/8780 `JSR C1/8CF9` plays it), not at its decode (`$A0AB` by CF/FE30, `$AEB3` by CF/FE33).
    // battle_counter_gating.md.
    if (!battleCounterPhase(h))                                   // (the counters' actions over: C1/881C)
      for (int c = 3; c < 11; c++)
        if (gDeathScanPend[c]) { gDeathScanPend[c] = 0; battleDeathScanStores(h, c); }
  }
  battleAdvanceDissolves(h);   // battle_dissolve.md part 2: the dying enemy's corpse dither-clears (paced per render
                                //   frame like the popups). Runs first of the simulation ticks because it owns the
                                //   death freeze below.
  // The death-routine freeze (battle_death_dissolve_order.md addendum): while a corpse is still running its routine the
  // ROM holds the battle's whole simulation -- the enemy walk, the deferred think dispatch and the reactive counter
  // stall with the ATB; the dissolve and the action-window FX go on.
  // The idle tick's walk (C1/10A9 -> C1/2D9F) visits the $A4 group on a dispatch frame, but not while the demo's C1/B967
  // is between its turn and C1/40A6. The NMI's stepper comes first (a frame is its NMI, then the main loop's iteration
  // up to the next wait), so the walk dispatch finds the feet this frame's CF/F978 wrote; a PC's re-aim reads them
  // (C1/2F54 -> C1/2986 and C1/0222 over $1D0C / $1D23). battle_facing_engine.md.
  if (!wasFrozen) battleMoveStepper(h);                            // CF/EFAF: the NMI's, whatever the main loop is doing
  battleLinkParts(h);                                              // CF/E75C -> CF/F9D3, every frame
  // ...and the compose, the service's last step (CF/E778 JSR CF/E83A): everything above this line is the service's in
  // the ROM too -- the action's engines CF/EC78 / CF/ECC2 / CF/E781 (battleAdvanceAction), the stepper, the link --
  // and what follows is the main loop's iteration, whose poses the next frame's compose reads.
  if (!h->composeHeld) { battleOamCompose(h); battleOamPosesKeep(h); }   // CF/E778 JSR CF/E83A: the service's last step
  if (gBattleTickCut) { gBattleMainDue = 1; gBattleMainFxTd = fxTd; gBattleMainFrozen = wasFrozen; return 0; }   // (Start: battlePauseFrame)
  return battleTickMain(h, fxTd, wasFrozen);
}
// The tick's second half: the main loop's iteration, from the service's end to the next wait.
static int battleTickMain(CtBattleHost* h, int fxTd, int wasFrozen) {
  uint8_t* s = h->mem;
  int mvDefer = -1;                                               // the frame-B C1/3714 kept for after the menu pass (below)
  static int masha = -1;
  if (masha < 0) { const char* m = getenv("CT_BATTLE_MASHA"); masha = (m && *m) ? 1 : 0; }
  const int confirm = (s[BR_PAD_HELD] & CT_PAD_CONFIRM) != 0 || masha;   // (as above)
  if (h->schedWalk && !battleDeathHold(h) && h->demoDispatchAt < 0) battleWalkDispatch(h);
  // C1/106E-1099 is the main loop's iteration head: it runs in the same frame as the previous iteration's tail, after
  // that frame's service (the INC) and its walk dispatch, before `JSR C1/007E` waits for the next NMI (the port's marker
  // is schedWalk). The stall also holds while the main loop's CD/0009 is inside the effect teardown: C1/3714 runs from
  // the idle state (C1/10B5 / C1/10DC), behind it.
  // The idle loop's two frames call C1/3714 at different places: frame A after the walk dispatch (C1/10A9 -> C1/10B5),
  // frame B AFTER the menu pass (C1/10C4 INC $E5, C1/10C6-10DA, then C1/10DC), which can confirm a command ($99E0 back
  // to 0, C1/3714's own `LDA $99E0 / BNE`). So a frame that will be a frame B (iterPh odd now) keeps its C1/3714 for
  // after the menu pass; every return before that runs it where it stood (mvDefer). `handlers` is read here, before the
  // confirm. battle_loop.md.
#define BT_MV_FLUSH() do { if (mvDefer >= 0) { battleMoveTick(h, mvDefer); mvDefer = -1; } } while (0)
  if (!battleDeathHold(h) && !fxTd) {
    if (!wasFrozen && !h->victoryHold) {  // (the victory is C1/8186's blocking chain: no idle tick, no C1/3714)
                               // (the action's last frame: the NMI's CF/F978 saw $A013 = 1; inside it, $A0FD (C1/4058)
                               //   stops the walkers and a turn inside its handler the C1/3714 pass)
      int mvHandlers = !battleThinkPending(h);
      if (h->iterPh & 1) mvDefer = mvHandlers;                     // frame B: C1/10DC, after the menu pass (below)
      else battleMoveTick(h, mvHandlers);   // battle_enemy_move_target.md sec. A: advance any enemy walk (approach /
                                //   return), paced per render frame, self-gated outside the action span ($A013 == 0).
                                //   Fires the deferred walk-in dispatch on arrival; inert until a walk is armed.
    }
    battleThinkTick(h);        // battle_pacing_v2.md fix B: drain the enemy think handshake (arrival/ready -> window
                                //   open); fires battleArrive on expiry.
    battleReactiveCounterTick(h, 0); // battle_counter_gating.md fix C: drain and dispatch the reactive when-hit counter
                                //   (attack-B, ~4f after a qualifying hit, cond-1F gated); inert when none is armed.
  }

  // ===== Victory celebration and handoff (sec. K), paced per render frame (the $993A clock is not the victory clock),
  //       so advanced before the freeze/tick gates. victoryHold counts render frames since the win; the handoff after
  //       the A-dismiss then ends the battle (return 1 -> fieldBattleFinish). The scheduler stays frozen throughout
  //       (the tick-gated victory check returns 0 while victoryHold != 0), so step G cannot re-enter victory.
  if (h->victoryHold > 0) h->victoryHold++;                    // celebration/handoff elapsed real frames
  // battle_end_ui_teardown.md (2): the queue/command-menu teardown (C1/1BAA x3 + the C1/35A3 $95D5 force). The ROM
  // reaches it from the victory scan (C1/8167 -> C1/8186 -> C1/356D) and runs it at once; the gap between the $AF02
  // delist and the teardown is the scan waiting for the dying enemy's death routine (CD/0043's 43 frames,
  // battleAdvanceDissolves), which the death-routine freeze models. So the gap depends on the enemy: an enemy whose
  // death stands instead of dissolving (GATO, battle_death_dissolve_gate.md) freezes nothing.
  if (h->victoryHold > 1 && !h->endTeardownDone) battleVictoryTeardownFrame(h);   // V+1..V+3 (V's is step G's)
  if (h->handoffLeft > 0 && battleFbe5Step(h)) {               // CF/FBE5's waits done: CF/FCE9 JSL CD/0006 -> CD/03B4
    h->handoffLeft = 0;
    battleTrace(h, "victory-handoff");
    // CD/03B4 is one routine for every exit, and the victory takes all of it (the run-off's machine below, stage 2/3):
    // CD/03C1 the effect teardown CD/0453 when $CD0C, CD/03C9 `STZ $CD23 / JSR CD/039E` (the sound, then fifteen
    // waits), CD/0516 (`$CE16 = 1`, a wait, `$CA25 = 0C`, a wait, the 23-step close), the band's poll, `$CA25 = 0E`,
    // `$CA25 = 08`, the APU handshake.
    h->fleeStage = 2; h->fleeExitT = 5; h->exitCd0c = 0;         // e == 5: CD/03B4's first frame (CF/FCCF's)
    BT_MV_FLUSH(); return battleFleeStageTick(h);
  }
  // The results message machine (CD/01B3), paced per render frame here beside victoryHold, because CD/3E75 spins on the
  // NMI's $CA20 and not on the $993A logic tick.
  if (h->victoryHold > 0) battleResultsTick(h, confirm);

  // ===== $A013 action freeze (battle_loop.md addendum sec. E-H and part 2). While an action animates ($A013 = 1) the
  // ROM's action routine C1/4090 owns the frame: CF/E745 does not run, $993A is never produced and the battle tick
  // C1/10E3 (`LDA $993A / BEQ`) never fires -- the whole post-intro scheduler freezes, in Active and Wait mode alike.
  // Only the scheduler: the action loops call the menu pass themselves (C1/10FA from the pre-roll's C1/4943 x8, C1/40A3,
  // the script loop's C1/40B6 and the $5D9B wait's C1/40E4), so a request raised in an action frame is consumed on that
  // frame; from C1/4116 on (the close's CC/F06B, C1/305C, the waits at C1/414B / 41B4 / 41B7) there is none and a
  // request waits for the idle loop's frame B. A confirm made here is queued; the dispatch runs it after.
  if (wasFrozen) {
    if (!h->menuPassHold && s[BR_MENU_PASS_REQ]) {                         // C1/10FA
      s[BR_MENU_PASS_REQ] = 0; s[BR_GROUP_UPLOAD_REQ] = 0;
      // ...at C1/40B6, before this frame's tracks: it reads the feet of the tracks' entry (gPassFeet).
      uint8_t now[22]; int pre = gPassFeetHost == h && gPassFeetFrame == h->frames;
      if (pre) { memcpy(now, s + BR_FOOT_X, 11); memcpy(now + 11, s + BR_FOOT_Y, 11);
                 memcpy(s + BR_FOOT_X, gPassFeet, 11); memcpy(s + BR_FOOT_Y, gPassFeet + 11, 11); }
      battleMenuPass(h, 0, "frozen");
      if (pre) { memcpy(s + BR_FOOT_X, now, 11); memcpy(s + BR_FOOT_Y, now + 11, 11); }
    }
    battleTypeStepAfterPass(h);                                  // 11110 `JSL CD0009`: the step, after the pass
    battleScriptSfxFlush(h);                                     // ...and the script goes on: its sound ops (above)
    battleDeathSfxFlush(h);                                      // ...and CD/0043's post, after its wait's pass
    if (!s[BR_ACTION_ACTIVE]) {                                           // C1/41BA STZ $A013 ran this frame: the handler returns,
      h->iterPh = 0; s[BR_GROUP_UPLOAD_REQ] = 0;                             //   the next head runs here ($E5 still C1/4062's 0)
      // ...into a status timer's handler, whose dispatch loop (C1/8339 INX) goes on with the next arrays and the ATB's
      // C1/8461 in the same frame; the head waits if one of them opened an action of its own. (While the handler's tail
      // sweep is stopped on a lifeline revive, nothing returns yet: battleLifelineResume runs the head.)
      if (h->llSeat >= 0) { /* inside C1/B223 */ }
      else if (h->cmdMsgT >= 0) { /* inside the command's message (C1/BC21): battleCmdMsgTick runs the head */ }
      else if (h->demoPass && h->schedN == 0) battleDemoEnd(h);  // the demo's pass returns: C1/85D1 -> C1/83AE (G0)
      // (While C1/B762's scan runs the handler stands ahead of C1/8640: its counter loop and C1/881C are still to come, so
      // the action's return into C1/8120 is too -- ONE head, after the last counter's end. battle_counter_gating.md.)
      else if (h->stResumeX < 0) { if (!battleCounterPhase(h) && !gEarlyScan) battleIterHead(h); }   // (a counter the action provoked
                                                                  //   plays first: C1/881C, then the head -- below)
      else {
        battleStatusResume(h);
        if (!s[BR_ACTION_ACTIVE] && !battleThinkPending(h) && h->demoDispatchAt < 0) battleIterHead(h);
      }
    }
    BT_MV_FLUSH(); return 0;
  }  // sec. C.3: wasFrozen (frame-top), not live s[BR_ACTION_ACTIVE]: it owns the span-end frame's confirm

  // ===== The death-routine freeze (disasm/notes/battle_death_dissolve_order.md addendum). While any corpse is still
  //       running its death routine the ROM's whole battle tick is held: $993A is not produced, so the ATB, the
  //       scheduler, the dispatch and the end check all stall, the same shape as the $A013 freeze above with a
  //       different owner. It is per death, not per kill event: the tick resumes the frame after the last $96F5
  //       clears. dissolveRunning is held while corpses are queued (battleAdvanceDissolves), so this one test covers
  //       the whole sequence, and the victory entry lands where the ROM's scan does. The render-frame work above goes on.
  if (battleDeathHold(h)) { BT_MV_FLUSH(); return 0; }
  // ...and the same hold while the demo's C1/B967 is on its way to C1/40A6 (battleCommitDemoTech): the main loop that
  // would run the next pass is the caller of that call. The logic-tick accumulator holds, as in the freeze above.
  if (h->demoDispatchAt >= 0) { BT_MV_FLUSH(); return 0; }
  // ...and while the main loop's CD/0009 is inside the effect teardown CD/0453 (battleFxTeardown): no iteration at all.
  if (fxTd) {
    if (g_fxTdPassDue && s[BR_MENU_PASS_REQ]) { s[BR_MENU_PASS_REQ] = 0; s[BR_GROUP_UPLOAD_REQ] = 0; battleMenuPass(h, 0, "frozen"); }   // CD/3E78 -> C1/10E3
    g_fxTdPassDue = 0;
    BT_MV_FLUSH(); return 0;
  }

  // ===== The iteration gate. On a frame with no iteration the post-intro scheduler is frozen (the ROM's `LDA $993A /
  //       BEQ` skip) and the HUD holds the previous state; h->frames still advances, so the render-frame clocks go on.
  if (s[BR_ACTION_ACTIVE] || battleThinkPending(h)) { BT_MV_FLUSH(); return 0; }             // the handler is inside C1/4058 / C1/4090: no iteration
  if (h->msgHoldEndF == h->frames) { BT_MV_FLUSH(); return 0; }                    // ...or its message box returned this frame (the head ran)
  // The victory is a blocking chain (C1/8186 #08 -> C1/356D's copier -> C1/83BB -> FD/AD17's messages -> C1/83F9 ->
  // CF/FBE5): no idle tick runs in it; its $E5 is the copier's (C1/369A) and then CF/FBE5's.
  if (h->victoryHold) { BT_MV_FLUSH(); return 0; }
  h->iterPh++;
  if (h->iterPh & 1) { s[BR_GROUP_UPLOAD_REQ] = 0; BT_MV_FLUSH(); return 0; }               // frame A ends: C1/10BB STZ $E5 / C1/10BD's wait
  s[BR_GROUP_UPLOAD_REQ]++;                                                  // frame B: C1/10C4 INC $E5, then the tail below
  h->iterHead = 1;                                              //   ...and the next head closes the frame (CtBattleTick)

  // ===== The victory sequence. Once combat is won (step G below set victoryHold) the surviving PCs hold the victory
  //       pose (the host battleEndPoseRender) and the battle stays running (return 0) while the render-frame machinery
  //       above runs the ROM's sequence: the 3+64+7 hold (CT_BATTLE_VICTORY_CELEBRATE), battleResultsTick walking the
  //       reward lines (CD/01B3), then the handoff (return 1 -> fieldBattleFinish). None of it is input-gated: C1/356D
  //       reads no joypad and CD/01B3 only lets a held A cut the dwell (battle_results_box_timing.md trap 1). A bare
  //       debug end (step A) skips the sequence. The scheduler (steps C0..G) is frozen throughout.
  if (h->victoryHold) { BT_MV_FLUSH(); return 0; }
  // C1/10C6-10DA, the idle loop's menu pass: frame B, right after C1/10C4 INC $E5, before C1/8130's sweep and the
  // timers (C1/8129 `JSR C1/0003` runs the iteration first). Consumes the $993A the NMI raised, on this frame or on the
  // frame A before it, then `STZ $EE`.
  if (s[BR_MENU_PASS_REQ]) { s[BR_MENU_PASS_REQ] = 0; battleMenuPass(h, masha, "live"); s[BR_MENU_PAD] = 0; }
  battleDeathSfxFlush(h);                                        // (CD/0043's post, after the frame's pass)
  BT_MV_FLUSH();                                                // C1/10DC JSR C1/3714 / C1/10DF JSR C1/283D (frame B)
#undef BT_MV_FLUSH

  // (C0) The Wait-mode freeze (battle_atbmode.md part 2, ROM C1/1167 -> C1/81CA): $99E0 = $99E1 while a PC Tech/Item
  // submenu is open ($95DB in {1,2}), else 0; while $99E0 != 0 the whole pass below is skipped, cursors included.
  // (C) The iteration's timers and cursors (battleTimerPass / battleCursorPass12, C1/8130-8311). The parity the cursor
  // pass tests is the one `C1/8121 INC $0027` wrote at this iteration's head. The ATB counts on its flag; a dead
  // combatant stops because its flag is 0 (C1/B2BB, by the dead-flag sweep C1/8130 JSR C1/B223 on every iteration).
  // Before it, C1/812C JSL FD/ACFD: the delta slots $B328..$B3AB := 0 at every iteration, so what a status handler
  // stages below (C1/EBF8) is all C1/EC7F finds. battle_loop.md.
  memset(s + BR_DELTA_SLOT_VALUE, 0, 0x84);
  // (A fallen PC with a lifeline is revived inside this sweep: its action and message run first, and the iteration goes
  //  on from here when they are done: battleLifelineMsgTick's last frame jumps back to iterAfterSweep.)
  if (battleDeadFlagSweep(h, 0, LL_CONT_ITER)) return 0;
  return battleIterAfterSweep(h);
}

// Synchronous convenience (headless): Begin, then a Tick loop. Input comes from the CT_BATTLE_MASHA / CT_BATTLE_SCRIPT
// env hooks read inside CtBattleTick. With no hook and no debug end, a stalled battle ends on the cap.
int CtBattleRun(CtBattleHost* h) {
  if (!h || !h->mem || !h->glb) return 0;
  CtBattleBegin(h);
  for (;;) {
    int req = h->frame ? h->frame(h->ctx) : 0;
    int done = CtBattleTick(h, req);
    // Under the rule (the sink's frameSpc, installed only then) a headless fight runs inside one host frame, but its SPC
    // runs a frame per battle frame like the game's: the slice after the tick, as the host loop runs it.
    if (gBattleSndOn && gBattleSnd.frameSpc) gBattleSnd.frameSpc(gBattleSnd.ctx);
    if (done) break;
  }
  return h->glb[B7_BATTLE_OUTCOME];
}
