// battle_exit.c - a fight's end: fleeing, defeat, the last forms and the module's tail.
#include "fx_ops.h"
#include "battle_ram.h"
#include "bank7f_ram.h"
#include "romview.h"
#include <stdlib.h>
#include <string.h>
#include "move.h"       // ctVmC1Gate: C1/D005, the drops' AddItem
#include "battle_core_priv.h"

// How many times a program slot has been killed by an opcode this port has not derived, over the whole run. It rides
// the `fleeprog ... done` line so a regression check can pin it at zero.
static int g_fxProgStops;
int CtBattleFxProgStops(void) { return g_fxProgStops; }
int battleFleeProgTraceOn(void) {
  static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
  return on;
}
// C1/EA9D: for each of the three seats (C1/E9A3 -> the block base): block+$1E..+$26 := 0 (the nine status bytes),
// block+$1D &= $80 (only the dead bit survives), block+$02 &= $FE, $AE51,seat := 0.
void battleStatusClearEA9D(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int seat = 0; seat < 3; seat++) {
    int b = battleBlock(seat);
    for (int k = 0x1E; k <= 0x26; k++) s[b + k] = 0;               // 1EAAD-1EAC5
    s[b + 0x1D] &= 0x80;                                           // 1EAC8-1EACD
    s[b + 0x02] &= 0xFE;                                           // 1EAD0-1EAD5
    s[0xAE51 + seat] = 0;                                          // 1EADB-1EADC
  }
}
// path: 0 = the victory's C1/83F9, 1 = C1/8423 (the defeat, the demo), 2 = C1/8443 alone (the debug end C1/8357 ->
// C1/83AB), 3 = the flee's C1/8212-821B (EAE8, B442, B4E9) and then its C1/8423.
void battleModuleTail(CtBattleHost* h, int path) {
  uint8_t* s = h->mem;
  if (h->moduleTailDone) return;
  h->moduleTailDone = 1;
  if (path == 1 || path == 3) battleMaxHpRestore(s);             // C1/8423-8434
  if (path == 1 || path == 3) battleStatusClearEA9D(h);          // C1/843A JSR C1/EA9D (the flee: the second time)
  if (path != 2) {
    // C1/EAE8: the dead flag is cleared at battle end for every seat (`TDC / STA $5E4A,X`, the whole block+0x1D byte),
    // right before the writeback, which carries it out. The rewards (C1/F93E) ran before this, so a PC dead at the end
    // gets no rewards and leaves the fight with the flag clear (the field re-derives "down" from curHP == 0).
    for (int seat = 0; seat < 3; seat++) {
      uint32_t db = 0x5E2D + (uint32_t)seat * 0x80;
      uint8_t was = s[db + 0x1D];
      s[db + 0x1D] = 0;                                           // C1/EB01-EB02 TDC / STA $5E4A,X
      if (was && getenv("CT_BATTLE_TRACE"))
        fprintf(stderr, "battle-deadclear seat%d +0x1D %02X -> %02X (C1/EAE8)\n", seat, was, s[db + 0x1D]);
    }
    // C1/B442, the reverse of the boot's copy (FD/AE7D): each present PC's 0x50-byte block $5E2D+seat*0x80 back to its
    // sheet $2600+id*0x50.
    for (int seat = 0; seat < 3; seat++) {
      uint8_t id = s[BR_PARTY_CHAR_ID + seat];
      if (id == 0xFF || id >= 8) continue;                        // C1/B446 BEQ on 0xFF
      memcpy(s + BR_CHAR_SHEET + (size_t)id * 0x50, s + BR_COMBATANT_BLOCK + (size_t)seat * 0x80, 0x50);
    }
  }
  if (path == 0 || path == 3) {
    // C1/B4E9 (the victory's C1/83FF, the flee's C1/8218) -> C1/B6D1 per seat: a seat whose queued command is still an
    // item ($93EF + seat*7 bit 6) gets it back: the bit cleared and the count (+3) of the $1580 record holding the id
    // ($93F4 + seat*7) incremented. The consume happened at the confirm, so an item still queued was never used.
    for (int seat = 0; seat < 3; seat++) {
      uint8_t* q = s + BR_CMD_RECORD + seat * 7;
      if (!(q[1] & 0x40)) continue;                               // 1B6DF BIT #40
      q[1] &= 0xBF;                                               // 1B6E3-1B6E5
      uint8_t iid = q[6];                                         // $93F4,X
      for (int rec = 0; rec < 0x100; rec++)                       // 1B6F0-1B702: the 256 records (a `< 8` lost a refund past the eighth)
        if (s[BR_ITEM_STAGE + rec * 5] == iid) { s[BR_ITEM_STAGE + 3 + rec * 5]++; break; }   // 1B704-1B708
      if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-itemrefund seat%d item%02X (C1/B6D1)\n", seat, iid);
    }
    // C1/B4FE-B574: the battle's item list goes back to the bag. Each of the 256 five-byte records $1580 + 5k with an id
    // (+0) finds that id in $2400[0..FF]: its count $2500,X := the record's +3, the id cleared too when that is 0
    // (B522-B52E); an id the bag lacks takes the bag's first empty slot (B533-B557), and a full bag ends the pass (B542).
    for (int rec = 0; rec < 0x500; rec += 5) {
      uint8_t iid = s[BR_ITEM_STAGE + rec], cnt = s[BR_ITEM_STAGE + 3 + rec];
      if (!iid) continue;                                         // B509 BNE / B50B JMP B55A
      int x = 0;
      while (x < 0x100 && s[BR_INVENTORY_ID + x] != iid) x++;              // B50E-B51A
      if (x < 0x100) {
        if (!cnt) s[BR_INVENTORY_ID + x] = 0;                              // B525 BNE / B529 STA $2400,X (A = 0)
        s[BR_INVENTORY_COUNT + x] = cnt;                                      // B52E
        continue;
      }
      x = 0;
      while (x < 0x100 && s[BR_INVENTORY_ID + x] != 0) x++;                // B533-B540
      if (x >= 0x100) break;                                      // B542 BRA ->B570
      s[BR_INVENTORY_ID + x] = iid; s[BR_INVENTORY_COUNT + x] = cnt;                   // B544-B557
      if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-itemback f%d new id %02X x%d at bag %02X (rec %d)\n", h->frames, iid, cnt, x, rec / 5);
    }
  }
  if (path == 0) {
    // C1/8402-841F: the drops, after the writeback.
    for (int d = 0; d < h->rewDropN; d++) {            // 8406 LDA $B2A7,X / BEQ: one per drop id
      if (!h->rewDrops[d]) continue;
      (void)ctVmC1Gate(s, 1, h->rewDrops[d]);          // 840D TAY / JSR C1/D005 (move.c's literal AddItem)
      s[BR_RESULT_LINE_FLAGS] |= 0x20;                               // 8411 LDA $B2AF / ORA #20 / STA $B2AF
    }
  }
  // C1/8443-8445 `LDA $26 / STA $29AD`: the epilogue hands the advanced cursor to the byte the next battle's boot reads
  // (C1/800A). Nothing in bank C0 writes $29AD.
  s[BR_RNG_CURSOR_KEPT] = s[0x26];
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-rng-cursor handback $29AD=%02X (the final $26)\n", s[BR_RNG_CURSOR_KEPT]);
  // C1/845A JSL FD/AAB0: `$7F01EE` := the mask of the eight enemy slots whose `$AE85,X` is set (bit X), the killed list
  // the field keeps after the fight.
  battleKilledLatchAC5E(s);
  if (h->glb) {
    uint8_t m = 0;
    for (int x = 0; x < 8; x++) if (s[BR_DEATH_LATCHED + 3 + x]) m |= (uint8_t)(1 << x);   // FD/AAB0-AACE
    h->glb[B7_BATTLE_KILLED_SLOTS] = m;
  }
  CtBattleStagerRecords(h);                                       // C1/845E -> CF/FBE5: CF/FC08-FC71
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-module-tail f%d path=%d\n", h->frames, path);
}
// CD/1654: one program slot's frame. Ops run until one costs the frame (a block request, the 7F idle) or the FF end;
// the pointer is committed to $CA35 only by those.
static void battleFleeProgSlotRun(CtBattleHost* h, int X) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int tr = battleFleeProgTraceOn();
  int p = s[BR_FX_PROG_PTR + X] | (s[BR_FX_PROG_PTR + 1 + X] << 8);                    // D1655-165D ($40/$41; $42 = $CA37 = D1)
  for (int guard = 0; guard < 256; guard++) {
    int op = CtRomByte(rom, 0x400000L, (long)(ROM_BANK_D1 + (p & 0xFFFF)));                       // D165F LDA [$40]
    if (op < FXOP_MISC) {
      if (op == FXOP_IDLE) {                                       // D1663-1672: idle -- one byte, the frame is spent
        p++; s[BR_FX_PROG_PTR + X] = (uint8_t)p; s[BR_FX_PROG_PTR + 1 + X] = (uint8_t)(p >> 8);
        if (tr) fprintf(stderr, "fleeprog f%d slot%d idle ptr=%04X BE9A=%02X CFFF=%02X 9FFA=%02X loop=%d\n",
                        h->frames, X >> 4, p, s[BR_MOSAIC], s[BR_EFFECT_LOCK], s[BR_HIDDEN + 3], s[BR_FX_PROG_LOOP_COUNT + X]);
        return;
      }
      int n = (op + s[BR_FX_PROG_BLOCK_OFFSET + X]) & 0xFF;                          // D1674-1680: a BG3 tile-block request (CD/0607 uploads it)
      int a = (0xD000 + (n << 9)) & 0xFFFF;
      s[BR_FX_BLOCK_UPLOAD_SRC] = (uint8_t)a; s[BR_FX_BLOCK_UPLOAD_SRC + 1] = (uint8_t)(a >> 8);
      p++; s[BR_FX_PROG_PTR + X] = (uint8_t)p; s[BR_FX_PROG_PTR + 1 + X] = (uint8_t)(p >> 8);   // D1683-1686
      s[BR_FX_BLOCK_UPLOAD_REQ]++;                                                 // D168C
      if (tr) fprintf(stderr, "fleeprog f%d slot%d hdma=%02X ptr=%04X\n", h->frames, X >> 4, op, p);
      return;
    }
    if (op == FXOP_END) {                                          // D1691-16A5: the slot goes inactive
      s[BR_FX_PROG_ACTIVE + X] = 0;
      if (tr) fprintf(stderr, "fleeprog f%d slot%d end ptr=%04X BE9A=%02X CFFF=%02X 9FFA=%02X\n", h->frames, X >> 4, p, s[BR_MOSAIC], s[BR_EFFECT_LOCK], s[BR_HIDDEN + 3]);
      return;
    }
    int at = p;
    p++;                                                           // D16AA-16AD: past the opcode
    if (battleFleeProgOp(h, X, op, &p)) {                          // JSR ($16B5,X)
      s[BR_FX_PROG_ACTIVE + X] = 0;
      g_fxProgStops++;   // (the count rides the run's `done` line, so a check can pin it at zero)
      if (tr) fprintf(stderr, "fleeprog f%d slot%d STOP unknown op %02X at D1/%04X\n", h->frames, X >> 4, op, at);
      return;
    }
    p++;                                                           // D1698-169B: the post-handler INY
    if (tr) fprintf(stderr, "fleeprog f%d slot%d op=%02X at=%04X next=%04X BE9A=%02X CFFF=%02X 9FFA=%02X loop=%d\n",
                    h->frames, X >> 4, op, at, p, s[BR_MOSAIC], s[BR_EFFECT_LOCK], s[BR_HIDDEN + 3], s[BR_FX_PROG_LOOP_COUNT + X]);
  }
}
// CD/1609, in the frame service (CD/09AF), every frame: gated on $CCEA == 0 and $5D9B != 0; `$CA92 = CD/0E9D`
// (0 for $CCA2 in {86, 7B..7F}, else 1); each active slot's divider $CA39 counts down to its run; when both slots
// are idle `STZ $5D9B / INC $CCEA`. The sound the DC op staged is posted by the same service (CD/3B5F -> CD/3B71).
void battleFleeProgramFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (s[BR_FX_PROGRAM_ENDED]) return;                                           // D1609
  if (!s[BR_FX_PROGRAM_RUNNING]) return;                                          // D160E
  { int a = s[BR_FX_PROGRAM_ID];                                             // CD/0E9D
    s[BR_SCROLL_REFILL_MODE] = (a == 0x86 || (a >= 0x7B && a <= 0x7F)) ? 0 : 1; }
  int idle = 0;
  for (int X = 0; X < 0x20; X += 0x10) {                           // D161D-1646: the two slots
    if (!s[BR_FX_PROG_ACTIVE + X]) { idle++; continue; }                      // D1620-1623 -> D1637 INY
    if (--s[BR_FX_PROG_DIVIDER_COUNT + X]) continue;                                 // D1625-1628
    s[BR_FX_PROG_DIVIDER_COUNT + X] = s[BR_FX_PROG_DIVIDER + X];                                 // D162A-162D
    battleFleeProgSlotRun(h, X);                                   // D1631
  }
  if (idle == 2) {                                                 // D1648-1650
    s[BR_FX_PROGRAM_RUNNING] = 0; s[BR_FX_PROGRAM_ENDED]++;
    if (battleFleeProgTraceOn()) fprintf(stderr, "fleeprog f%d done 5D9B=0 CCEA=%d stops=%d\n", h->frames, s[BR_FX_PROGRAM_ENDED], g_fxProgStops);
  }
  if (s[BR_SFX_STAGED] && !gBgSwapGate) {                                 // CD/3B5F-3B6D: the staged sound (the exit's loop posts its own)
    s[BR_SFX_STAGED] = 0;
    if (battleSfxPost(h, 0x18, s[BR_SFX_STAGED + 1], s[BR_SFX_STAGED + 2]) || !gBattleSndOn)
      if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battlesfx f%d program id=%02X pan=%02X (CD/1923 -> CD/3B71)\n", h->frames, s[BR_SFX_STAGED + 1], s[BR_SFX_STAGED + 2]);
  }
}
// (G0)'s end, C1/85D1 -> C1/83AE -> 83B8 -> 8423 -> 8443 -> CF/FBE5, on the frame the demo's action drops `$A013` (the
// pass returns there: C1/B967 contains the action, and no wait stands between C1/41BA and CF/FBE5's first). The idle
// tick C1/0003 #03 does not run first: the demo's pass never runs it.
void battleDemoEnd(CtBattleHost* h) {
  uint8_t* s = h->mem;
  s[BR_CMD_PENDING + h->demoSeat] = 0; s[BR_CMD_RECORD + h->demoSeat * 7] = 0;                    // C1/85D1-85D5
  for (int slot = 0; slot < 8; slot++)                                             // C1/B3D2-B3F6
    if (s[BR_ENEMY_ID + slot] != 0xFF && !(s[BR_ENEMY_HIDDEN_FLAGS + slot] & 0x80)) {
      uint8_t* f = s + BR_ENEMY_STAGE_CLASS + slot * 12;
      *f = (uint8_t)((*f & 0x40) | 0x40);
    }
  h->demoPass = 0; h->endReason = 4; h->exitDemo = 1;
  battleEndTeardown(h);
  battleTrace(h, "demo-end");
  battleModuleTail(h, 1);                                          // C1/83D2 -> C1/8423
  battleFbe5Begin(h);                                              // C1/845E -> CF/FBE5 (battleExitFbe5Tick)
}
// CF/FBE5's waits for the exits that block the main loop outside the victory (the defeat, the demo), then CD/03B4 (the
// run-off's stage 2 from its CF/FCCF frame). Returns -1 while not in CF/FBE5, else the tick's result.
int battleExitFbe5Tick(CtBattleHost* h) {
  if (!h->fbe5St || h->victoryHold) return -1;
  if (!battleFbe5Step(h)) return 0;
  h->handoffLeft = 0; h->defeatT = 0;
  battleTrace(h, h->exitDemo ? "demo-handoff" : h->endReason == 2 ? "defeat-handoff" : "flee-handoff");
  h->fleeStage = 2; h->fleeExitT = 5; h->exitCd0c = 0;            // e == 5: CD/03B4's first frame (CF/FCCF's)
  return battleFleeStageTick(h);
}
// The stage machine: one frame of C1/81EC-821E's blocked main loop. The defeat sequence C1/813F-8164 blocks like the
// flee's (the frame service and the ladder copier run, the turn machinery does not): `$7F01EC = 1`, C1/B7F2, `$A10E =
// 1` on the check's frame D; eight C1/106E idle ticks (D+1 .. D+16); C1/354D and the copier C1/35DD, 64 frames (D+17
// .. D+81); JMP C1/8423. battle_defeat_flow.md.
int battleDefeatStageTick(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int t = h->defeatT++;
  battleMoveStepper(h);                                            // the NMI's CF/EFAF runs through the whole sequence
  if (!h->composeHeld) { battleOamCompose(h); battleOamPosesKeep(h); }   // CF/E778 JSR CF/E83A (the ladder's poses: the main thread's)
  // The eight idle ticks are whole ones (C1/106E with $A10E set: C1/1071 skips the head): frame A (the walk dispatch
  // C1/10A9, C1/3714 + C1/283D, `STZ $E5`) and frame B (`INC $E5`, the menu pass, C1/3714 + C1/283D), so the walkers
  // keep moving.
  if (t <= 16) {
    if (t & 1) {
      battleWalkDispatch(h);                                       // C1/10A4-10B3
      battleMoveTick(h, !battleThinkPending(h));                   // C1/10B5 JSR C1/3714 / C1/10B8 JSR C1/283D
      s[BR_GROUP_UPLOAD_REQ] = 0;                                               // C1/10BB STZ $E5 (then C1/10BD's wait)
    } else {
      s[BR_GROUP_UPLOAD_REQ]++;                                                 // C1/10C4 INC $E5
      if (s[BR_MENU_PASS_REQ]) { s[BR_MENU_PASS_REQ] = 0; battleMenuPass(h, 0, "defeat"); s[BR_MENU_PAD] = 0; }   // C1/10C6-10DA
      battleMoveTick(h, !battleThinkPending(h));                   // C1/10DC JSR C1/3714 / C1/10DF JSR C1/283D
    }
  }
  if (t == 16) {
    s[BR_DEFEAT_TEARDOWN] = 0;                                                 // C1/815C
    s[BR_OUTCOME_STAGED]++;                                                   // C1/354D JSL CD/0009 / C1/3551 INC $A0FE
  }
  if (t == 17) {                                                   // C1/3557-356B, after C1/3554's wait
    for (int k = 0; k < 3; k++) { s[BR_PC_LADDER_WINDOW + 2 * k] = 0x20; s[BR_PC_LADDER_WINDOW + 1 + 2 * k] = 0x00; }
    s[BR_PC_LADDER_ENTRANCE] = 0; s[BR_PC_LADDER_DEFEAT] = 1;
    CtBattlePcLadderArm(h, 0x20, 1);                               // BRA C1/35DD: the copier, from the next frame
  }
  if (t >= 17 + 0x40) {                                            // C1/368D's 64 frames done, C1/8164 JMP C1/8423
    battleTrace(h, "defeat-end");
    battleModuleTail(h, 1);                                       // C1/8423 -> 8443 -> C1/0006 -> JML CF/FBE5
    battleFbe5Begin(h);                                           // CF/FBE5's waits, the victory's (battleFbe5Step)
  }
  return 0;
}
// CD/03EE-040A, in the exit after CD/03EB's wait: `$2A21 & 11` -- bit 0 with `$7F01EC` 0 -> CD/0DB1, the last form's
// end; either bit with `$7F01EC` set -> CD/0D93 (both through CD/039E, CD/0D62's effect load and CD/0DD8's `JSL
// CD04AA` waits). Returns 1 while it runs. battle_module_tail.md.
static int battleExitLastForm(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (gLastEnd.on == 2) return 0;
  if (!gLastEnd.on) {
    int f = s[BR_BATTLE_FLAGS_3] & 0x11, ec = h->glb ? h->glb[B7_BATTLE_OUTCOME] : 0;
    int which = !f ? 0 : ec ? 2 : (f & 1) ? 1 : 0;
    if (!which) { gLastEnd.on = 2; return 0; }
    gLastEnd.on = 1; gLastEnd.which = which; gLastEnd.ph = 0; gLastEnd.t = 0; gLastEnd.tdw = 0;
    if (which == 2) s[BR_ARENA_KIND] = 0;                                 // CD/0D93
    battleSfxPost(h, 0x81, 0x10, 0x00);                            // CD/039E
    if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "exit-last-form f%d CD/%s\n", h->frames, which == 1 ? "0DB1" : "0D93");
    return 1;
  }
  int t = ++gLastEnd.t;
  switch (gLastEnd.ph) {
    case 0:                                                        // CD/039E's fifteen waits, then one, then the poll
      if (t < 16) return 1;
      if (gBattleSnd.port && gBattleSnd.port(gBattleSnd.ctx, 1)) return 1;
      if (gLastEnd.which == 2) { gLastEnd.ph = 3; gLastEnd.t = 0; goto post80; }
      s[BR_LASTFORM_FRAME_MASK] = 0x03; s[BR_LASTFORM_STAGE_FORCE] = 0x80;                          // CD/0DBD-0DC4
      gLastEnd.ph = 1; gLastEnd.t = 0; gBgSwapGate = 1;
      return 1;
    case 1: case 5:                                                // CD/0DD8
      if (gBgSwap.on) { gLastEnd.t--; gLastEnd.sw = 1; return 1; } // (inside CD/04AA's D1/ECF3)
      if (gLastEnd.sw) gLastEnd.sw = 0;                            // D1/ECF3 returned in this frame: the loop's test, its waits
      else if (gLastEnd.tdw) gLastEnd.tdw = 0;                     // CD/04A2's wait returned: on to CD/0DE2's test
      // CD/0453 ends `CD/0497-04A1 / CD/04A2 JSR CD/3E75 / RTS`: the frame of its tail ends in that wait, and CD/0DE2's
      // test (and CD/040D's `$CA25` = 08, the exit tail's install) comes after it, on the next frame.
      // battle_module_tail.md.
      else if (h->fxTeardownT) { gLastEnd.t--; battleFxTeardownStep(h); if (!h->fxTeardownT) gLastEnd.tdw = 1; return 1; }
      else {
        if (t < 2) return 1;
        if (s[BR_SFX_STAGED]) { s[BR_SFX_STAGED] = 0; battleSfxPost(h, 0x18, s[BR_SFX_STAGED + 1], s[BR_SFX_STAGED + 2]); }   // CD/04AF JSR CD/3B5F: the staged sound
        if (!s[BR_SHEET_UPLOAD_BUSY] && s[BR_FX_PROGRAM_ENDED] && !s[BR_ACTION_ACTIVE]) {               // CD/04B5-04C4 JSR CD/0453
          gLastEnd.t = 0; battleFxTeardownEnter(h); battleFxTeardownStep(h); if (h->fxTeardownT) return 1; }
        gBgSwapGate = 2; battleBgSwapFrame(h); gBgSwapGate = 1;    // CD/04C7-04D8
        if (gBgSwap.on) { gLastEnd.t = 0; gLastEnd.sw = 1; return 1; }
      }
      gLastEnd.t = 0;
      if (s[BR_LASTFORM_STAGE_TARGET] >= 2 || (s[BR_LASTFORM_FADE_ON] | s[BR_FX_PROGRAM_ENDED] | s[BR_ACTION_ACTIVE] | s[BR_FX_PROGRAM_RUNNING])) return 1;
      if (gLastEnd.ph == 5) { gBgSwapGate = 0; gLastEnd.on = 2; return 0; }
      gLastEnd.ph = 2;
      return 1;
    case 2:                                                        // CD/0DCA-0DD0: 0x80 waits
      if (t < 0x80) return 1;
      gLastEnd.ph = 3; gLastEnd.t = 0;
    post80:
      battleSfxPost(h, 0x80, 0x00, 0xFF);                          // CD/0D63-0D70, then CD/0D74's wait
      return 1;
    case 3: {                                                      // CD/0D77-0D8F
      // (The song's `JSL C7/0004` stalls the main thread for the frames it crosses: the load goes on from the tick after.
      //  MEASURED on the rule's cartridge, the last form's end: `$1E00` = 10 from f104478 to f104482, `$CCA2` = 84 on f104483.)
      if (t == 1) { battleSfxPostNoPan(h, 0x10, 0x3A); if (h->sndStall > 0) { h->sndStall--; return 1; } gLastEnd.t = t = 2; }   // (the JSL returns inside the last frame it crosses)
      int fx = gLastEnd.which == 1 ? 0x84 : 0x87, f = t - 2;
      int gfx = battleFxHasGraphics(battleFxLoadRemap(s, fx));
      int w = !gfx ? 0 : (s[BR_BATTLE_FLAGS_3] & 0x01) ? 31 : ((s[BR_FIELD_TM] | s[BR_FIELD_TM + 1]) & 0x04) ? 15 : 0;
      if (!gfx) { battleFxLoadBegin(h, fx); battleFxLoadHead(h, fx); battleFxArmSlots(h, fx); s[BR_FX_PROGRAM_RUNNING]++; }
      else {
        if (f == 0) { battleFxLoadBegin(h, fx); if (w) battleFxLoadPalArm(s); }
        if (f == w) battleFxLoadRegs(h);
        if (f == w + 1) battleFxLoadRegs2(h);
        if (f == w + 2) battleFxLoadHead(h, fx);
        if (f >= w + 2 && f <= w + 5) battleFxLoadSheet(h, f - w - 2);
        if (f == w + 6) battleFxLoadFill(h);
        if (f == w + 7) battleFxLoadMap2(h);
        if (f < w + 8) return 1;
        battleFxLoadEnd(h); battleFxArmSlots(h, fx); s[BR_FX_PROGRAM_RUNNING]++;
      }
      gLastEnd.ph = gLastEnd.which == 1 ? 5 : 4; gLastEnd.t = 0;
      return 1; }
    case 4:                                                        // CD/0DA8-0DAE: a wait while `$5D9B`
      if (s[BR_FX_PROGRAM_RUNNING]) return 1;
      gLastEnd.on = 2; return 0;
  }
  return 0;
}
int battleFleeStageTick(CtBattleHost* h) {
  uint8_t* s = h->mem;
  h->fleeT++;
  int t = h->fleeT;
  // The frame service's walk stepper and part link run under the blocked main loop as under any other (CF/EFAF-EFBA, its
  // own gate `$A013 | $A0FD`; CF/E75C -> CF/F9D3): the segments in flight at the trigger walk on to their ends under the
  // "Ran away" box, until C1/4058 counts `$A0FD` up (the cartridge's forest flee: the post f849, CF:F9CE's feet stepping
  // on to f881, the last segment's end). No new segment starts -- C1/3714 is main-loop work.
  battleMoveStepper(h); battleLinkParts(h);                        // (the frame service's, under the flee's waits)
  if (!h->composeHeld) { battleOamCompose(h); battleOamPosesKeep(h); }   // CF/E778 JSR CF/E83A (the ladder's poses: the main thread's)
  if (h->fleeStage == 1) {
    // The offsets from the post at t 0 (C1/8201 `JSL CD/0021`, `$020D` := 11 EF CE) are the rule's: the box at +2
    // (CD/3E7D x2, then CD/028C-0291; C2/0009's render is NMI-on CPU work, free under the rule), its close at +78, the
    // run-off's C1/895B at +94 and `$A013` at +96 (disasm/notes/battle_flee.md sec. 7).
    if (t == 2)  { s[BR_MSG_WINDOW_PRESET] = 0x10; s[BR_TILEMAP_UPLOAD_REQ]++; battleFleeTrace(h, "ranaway-open"); }          // CD/028C-0291
    // CD/01B3's waits from its third frame are CD/3E75 (`JSL C1/0012` -> C1/10E3): the menu pass on the frame service's
    // `$993A`, whose `STZ $E5` stops the NMI's `$A4` steps the blocked main loop left running (battleLifelineMsgTick's
    // rule; the cartridge's forest flee: the post f849, $A4 steps f850-f852, C1/10ED f852).
    if (t >= 3 && t < 94 && s[BR_MENU_PASS_REQ]) { s[BR_MENU_PASS_REQ] = 0; s[BR_GROUP_UPLOAD_REQ] = 0; battleMenuPass(h, 0, "frozen"); }
    if (t == 78) { s[BR_MSG_WINDOW_PRESET] = 0; s[BR_MSG_DWELL_ON] = 0; s[BR_TILEMAP_UPLOAD_REQ]++; battleFleeTrace(h, "ranaway-close"); }   // CD/01FD-0203
    if (t == 94) {
      battleStatusClearEA9D(h);                                        // C1/8207 JSR C1/EA9D
      battleEndTeardown(h);                                        // C1/820A JSR C1/B7F2
      s[BR_ACTION_ID] = 0x79; s[BR_ACTION_ACTOR] = 0; s[BR_ACTION_KIND] = 2;              // C1/895B
      s[BR_ACTION_HDR_FLAGS] = 0; s[BR_PRIMARY_TARGET_MASK] = 0; s[BR_PRIMARY_TARGET_MASK + 1] = 0x80;
      s[BR_WALKERS_HELD]++;                                                 // C1/4058 INC $A0FD
      CtBattlePcLadderWipe(h);                                     // C1/405B JSL CC/F06B
      battleFleeTrace(h, "run-off-dispatch");
    }
    if (t == 95) battleOpen409C(h);                        // C1/409C JSL CC/F102 (after the first C1/007E)
    if (t == 96) battleFleeOpenAction(h);                          // C1/40A6 INC $A013 + CC/F156 + C1/4310
    if (t == 96 + CT_FLEE_FX_ARM) battleFxActionLoad(h, h->mem[BR_ANIM_FX_PROGRAM]);   // C1/4833: sheets, CD/0F2C/CD/15D5, frames
  }
  battleAdvanceAction(h);                                          // C1/40B0-40CE: the pose engine, the interpreter, the close
  // The run-off is an action like any other: its loops call the menu pass themselves (C1/10FA at C1/40A3, after the
  // pre-roll's waits and in the script loop's C1/40B6 / C1/40E4), so a request the frame service raises under it is
  // consumed on its frame -- and with `$95D5` = FF from C1/820A's teardown the pass repaints the strip with no chooser:
  // the command menu comes down four frames into the run-off. (From C1/4116 on there is none: menuPassHold.)
  if (h->fleeStage == 1 && t >= 96 && !h->menuPassHold && s[BR_MENU_PASS_REQ]) { s[BR_MENU_PASS_REQ] = 0; s[BR_GROUP_UPLOAD_REQ] = 0; battleMenuPass(h, 0, "frozen"); }
  if (h->fleeStage == 1 && t > 96 && !h->actActive) {
    battleFleeTrace(h, "run-off-end");
    battleModuleTail(h, 3);                                        // C1/8212-821E -> C1/8423
    // C1/845E -> CF/FBE5: the waits until the NMI has stepped $A4 to 3 (battleFbe5Step, as the defeat and the demo):
    // as many frames as $A4's phase asks, not a fixed count. CD/03B4 follows from CF/FCCF's frame (fleeExitT 5).
    h->fleeStage = 0; battleFbe5Begin(h);
    return 0;
  }
  if (h->fleeStage == 2) {
    int e = h->fleeExitT++;
    // CD/03B4 (romdis.py D03B4), in its order: `LDA $CD0C / BEQ / JSR CD/0453`, the effect layer's teardown, only when an
    // effect load put sheets up (CD/0FDD `INC $CD0C`): 21 frames (the four packets, one, fifteen, CD/0E23 + one), and
    // `STZ $CD0C`; then `STZ $CD23`, CD/039E's sound only with $2A1F bit 6 clear (its wait is 15 frames), then CD/0516.
    // CD/0453 runs whole here, not only its frames: the effect's colours 24-31 come back from $CCEE at its t 20
    // (CD/0E23), the shadows at t 5, `$CCEA` clears, so an effect that ended the battle does not leave its palette in
    // the field.
    if (e == 4) { s[BR_OAM_HIGH_TABLE] = 0xFF; h->brkOn = 0; h->handVis = 0; }   // CF/FCC7-FCC9 (then CF/FCCC's wait): entries 0-3 off
    if (e == 5) battleFbe5HpFloor(h);                             // CF/FCCF-FCE4, then FCE9 JSL CD/0006 -> CD/03B4
    // CD/03B4's head: `LDA $2A21 / BPL ->03C1 / LDA $2A1F / AND #BF / STA $2A1F` -- a fight with $2A21 bit 7 gives up
    // $2A1F bit 6 (the field's music kept through the fight) as it ends, so its exit posts CD/039E's fade, waits its
    // fifteen frames and polls the driver's fade count (CD/042B) like any other. battle_exit_fade_poll.md.
    if (e == 5 && (s[BR_BATTLE_FLAGS_3] & 0x80)) s[BR_BATTLE_FLAGS_2] &= 0xBF;
    if (e == 5 && s[BR_FX_SHEETS_LOADED]) { h->fxTeardownT = 1; h->fxTeardownLong = 1; h->exitCd0c = 21; }   // CD/03C1-03C6 -> CD/0453
    if (h->exitCd0c && h->fxTeardownT && e >= 5) {
      battleFxTeardownStep(h);                                     //   ($CD0C cleared at its t 4, CD/0463)
      if (!h->fxTeardownLong) h->exitCd0c = 5;                     //   the short arm: CD/0497 at t 4
    }
    if (e == 5 + h->exitCd0c) {                                    // CD/03C9-03D3
      s[BR_SFX_STAGED] = 0;
      if (!(s[BR_BATTLE_FLAGS_2] & 0x40)) {
        if (battleSfxPost(h, 0x81, 0x10, 0x00 /* CD/039E */) || !gBattleSndOn)
          if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battlesfx f%d %s id=10 cmd=81 pan=00 (CD/039E)\n", h->frames,
                                                 h->endReason == 1 ? "victory" : h->endReason == 2 ? "defeat" : "flee-exit");
      }
      battleFleeTrace(h, "exit-sound");
    }
    int b = 5 + h->exitCd0c + ((s[BR_BATTLE_FLAGS_2] & 0x40) ? 0 : 15);       // CD/0516's frame
    // CD/039E is the post and `LDA #0F / JMP CD/3E3B`: its fifteen waits are CD/3E75's, each the NMI and then `JSL
    // C1/0012` = C1/10E3 -- the menu pass on the request the frame service goes on raising every fourth frame. CF/FBE5's
    // waits before it (CF/FCFB) and CD/0516's after it (CD/3E7D) have none. battle_picture_lags.md.
    if (e > b - 15 && e <= b && !(s[BR_BATTLE_FLAGS_2] & 0x40) && s[BR_MENU_PASS_REQ]) { s[BR_MENU_PASS_REQ] = 0; s[BR_GROUP_UPLOAD_REQ] = 0; battleMenuPass(h, 0, "frozen"); }
    if (e == b) s[BR_PAUSE_LOCK] = 1;                                     // CD/0516-0518 (then CD/3E7D)
    if (e == b + 1) { s[BR_HDMA_PRESET_BASE] = 0x0C; s[BR_TILEMAP_UPLOAD_REQ]++; }             // CD/051E-0523 (then CD/3E7D)
    if (e == b + 2) { s[BR_HUD_BAND_STEPS] = 0x17; s[BR_HUD_BAND_MODE] = 0x80; h->hudClosePosted = 1; battleFleeTrace(h, "hud-close-arm"); }   // CD/0529-0530
    if (e > b + 2 && h->hudClosePosted && s[BR_HUD_BAND_MODE] == 0) {        // CD/03DA-03E1: CD/0534 reports the band shut
      h->hudClosePosted = 0;
      s[BR_HDMA_PRESET_BASE] = 0x0E; s[BR_TILEMAP_UPLOAD_REQ]++;                               // CD/03E3-03E8
      h->fleeStage = 3; battleFleeTrace(h, "hud-closed");
    }
    return 0;
  }
  if (h->fleeStage == 3) {                                         // CD/03EB's wait, then CD/040D-0412
    if (battleExitLastForm(h)) return 0;                           // CD/03EE-040A
    s[BR_HDMA_PRESET_BASE] = 0x08; s[BR_TILEMAP_UPLOAD_REQ]++;
    h->fleeStage = 4;                                              // CD/0415 JSR CD/3E7D: the frame's wait
    return 0;
  }
  if (h->fleeStage == 4) {
    // CD/0418-0428 (romdis.py D0418), on the frame after: `$0503 = D1 / $0501 = F4C0` (the exit's NMI D1/F4C0, which the
    // host runs from the next frame on, CtBattleTailFrame), `LDA $BB00 / STA $45` (its INIDISP), then `JSR CD/044A`:
    // `$47 = 1` and a wait. The poll that follows is CtBattleExitPoll's, one per frame.
    s[0x45] = s[BR_INIDISP];
    h->fleeStage = 0; if (h->endReason != 1 && h->endReason != 2) h->endReason = h->exitDemo ? 4 : 3; h->exitDemo = 0; h->exitCd0c = 0;
    battleFleeTrace(h, "module-exit");
    return 1;                                                      // the host: CtBattleExitPoll, then C0/1BE6's chain
  }
  return 0;
}
// CD/042B-0438, one frame after each CD/044A wait (D1/F4C0's NMI has run, CtBattleTailFrame): a fight whose location
// set $2A1F bit 6 (the attract's demos) goes straight on; else the SPC's port 1 (`LDA $002141 / BNE ->0428`) until it
// reads 0 (CD/039E's `81 10 00`, the battle song's fade, counting down), each round another CD/044A wait. Then
// `STZ $2A21` and CD/043E `JSL C0/000B` (the host's C0/1BE6 chain). disasm/notes/battle_exit_fade_poll.md.
int CtBattleExitPoll(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!(s[BR_BATTLE_FLAGS_2] & 0x40) && gBattleSndOn && gBattleSnd.port) {
    int p1 = gBattleSnd.port(gBattleSnd.ctx, 1);
    if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "exitpoll f%d $2141=%02X" CT_BATTLE_NL, h->frames, p1 & 0xFF);   // CD/0432's read
    if (p1) return 0;
  }
  s[BR_BATTLE_FLAGS_3] = 0;                                                   // CD/0438
  return 1;
}
