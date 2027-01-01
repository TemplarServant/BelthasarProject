// battle_death.c - who died: the sweep of the dead flags and what it stages.
#include "battle_ram.h"
#include "romview.h"
#include <stdlib.h>
#include "battle_core_priv.h"

// C1/AC5E-AC73 (the death scan's head, C1/881C): with `$AEB2` set, each enemy slot whose death byte `$AEB3,X` is set
// gets `$AE85,X := 1`, the "killed" list FD/AAB0 hands to the field. Idempotent. battle_death_dissolve_order.md.
void battleKilledLatchAC5E(uint8_t* s) {
  if (!s[BR_DEATH_SCAN_REQ]) return;                                        // AC5E LDA $AEB2 / BEQ AC81
  for (int x = 0; x < 8; x++) if (s[BR_DYING_MARK + 3 + x]) s[BR_DEATH_LATCHED + 3 + x] = 1;   // AC63-AC73
}
// CF/FE2D-FE33, per dying combatant with `$9FF7,X` clear: `INC $A0A8,X / STZ $AEB0,X / STZ $98A4,X` -- the corpse's
// segment flag ($98A7 + slot), so the stepper CF/F978 never moves it again.
void battleDeathScanStores(CtBattleHost* h, int cmb) {
  uint8_t* s = h->mem;
  battleKilledLatchAC5E(s);                                      // C1/AC5E ran before CF/FE20's loop
  if (s[BR_HIDDEN + cmb]) return;                                   // CF/FE28-FE2B -> FE7B
  // CF/FE2D `INC $A0A8,X`: the corpse leaves the target lists (C1/1F79 skips a set $A0A8). The icon dispatch C1/308C
  // cleared it on the death's own state change (C1/30A4 `STZ $A0A8,X`), so this INC is what holds. MEASURED, the ending's
  // leg e13 (the 1D3 replicas, f3818): `$A0AB` 00 by C1:30A7, then 01 by CF:FE30; the port's stayed 0, the next PC's cursor
  // landed on the dead seat 3 and its attack re-rolled the target seven times on $26 (C1/D677).
  s[BR_TARGET_DELISTED + cmb]++;                                             // CF/FE2D
  s[BR_DYING_MARK + cmb] = 0;                                           // CF/FE30
  s[BR_SEGMENT_LIVE_BY_COMBATANT + cmb] = 0;                                           // CF/FE33
}
// CF/FE20 (C1/AC75 -> C1/006D, the post-action death scan): for each dying combatant, X = 10 down to 3, the palette
// step and then its death routine CD/0024, serially. FE4F-FE59 `$993C,X := 08`; FE5C-FE72 its own palette's colours
// 1-12 ($2302 + old $993C * 16) into the live page at $2382 and at $2182. Skipped (CF/FE28-FE4D) when `$9FF7,X` is
// set, `$99B5,X` is 0 or the record's byte +7 has bit 6. battle_death_dissolve_gate.md.
void battleDeathPalCopy(CtBattleHost* h, int slot) {
  uint8_t* s = h->mem;
  int cmb = 3 + slot;
  if (s[BR_HIDDEN + cmb] || !s[BR_OBJ_PRIORITY + cmb]) return;              // CF/FE28-FE2B, CF/FE36-FE39
  if (s[BR_ENEMY_STAGE_REC + 7 + slot * 12] & 0x40) return;                     // CF/FE3B-FE4D
  int y = (BT_OBJPAL(h, cmb) << 4) & 0xFF;                         // CF/FE4F-FE56: $993C,X * 16 (8-bit)
  BT_OBJPAL(h, cmb) = 0x08;                                        // CF/FE57-FE59
  h->deathPal[cmb] = 1;
  for (int x = 0; x < 0x18; x++) s[BR_CGRAM_LIVE + 386 + x] = s[BR_CGRAM_BASE + 386 + x] = s[BR_CGRAM_LIVE + 258 + y + x];   // CF/FE61-FE72
}
// The death-sound countdown (CD/0043's tail). CD/0052: `$99D2` in {0,2} -> CD/0083; CD/005B: `$2A21` bit 4 -> CD/0093;
// CD/0062: `$A08C,X` set -> the dissolve, #40 via CD/0E05; CD/0083: `$A01D,X` bit 0 -> #38 via CD/0E05; CD/0093, the
// plain death: id #95, pan `$1D0C,X` (CD/3B71). battle_boss_death_0e05.md.
void battleDeathSfxTick(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int slot = 0; slot < 8; slot++) {
    if (h->deathSfxDue[slot] <= 0) continue;
    // The death sound belongs to the death routine (CD/0043: the $CCEA wait, then the `LDA #95 / JSR CD/3B71` post),
    // and the routines run one at a time, highest combatant index first (battle_death_dissolve_order.md): a queued
    // corpse holds its countdown until its dissolve is the one running. A death with no dissolve (anim-set 2) never
    // sets dissolveActive.
    if (h->dissolveActive[slot] && h->dissolveRunning != slot) continue;
    // Each frame of the wait is one turn of D0046-D0050 `JSR CD/3E75 / JSL CD04AA / LDA $CCEA / BNE`: CD/04AA's CD/04DB
    // types a character after the packet's own CD/3E89 (playthrough leg 114, f65793: CD:3E89, CD:04AA, CD:04DB -- the
    // routine of the corpse after the one that dissolved, `--lifetrace`).
    if (h->dissolveActive[slot] && s[BR_MSG_DRAW_STATE]) battleTypewriterStep(h);
    // CD/0043's wait is on $CCEA, not on a frame count: `JSR CD/3E75 / JSL CD/04AA` until $CCEA == 0, then the #95 post and
    // CD/00A5's fade record. $CCEA is the effect program's flag (CD/1609 `INC $CCEA` when its program ends, CD/0497 `STZ
    // $CCEA` when CD/0453 has restored the colours), so a death a tech causes waits for the tech's own clean-up, whose
    // colour record (`50 10 10 10`) uses the same objslot record 10 ($0598).
    if (h->deathSfxDue[slot] == 1 && h->deathCceaSeen) continue;   // (the loop waits a frame, then reads $CCEA)
    if (--h->deathSfxDue[slot] > 0) continue;
    int cmb = 3 + slot;
    int q = s[BR_ARENA_KIND], arena = q != 0 && q != 2;                 // D0052-D0059
    int plain = arena && (s[BR_BATTLE_FLAGS_3] & 0x10);                     // D005B-D0060 -> D0093
    int sib40 = arena && !plain && s[BR_ARENA_PART + cmb] != 0;         // D0062-D0069 -> D006B
    int sib38 = !plain && !sib40 && (s[BR_DEATH_BITS_BY_COMBATANT + cmb] & 1);       // D0083-D008C -> D008E
    if (sib38) {                                                 // `LDA #38 / JMP CD/0E05`: no post, no dissolve
      h->deathFxSlot = slot; h->deathFxId = 0x38; h->deathFxT = 0; h->deathFxTd = 0;
      continue;
    }
    if (sib40) {                                                 // `JSL CD00A0` (the dissolve, no post; $99D2 != 0 skips
      h->deathFxAfter[slot] = 0x40;                              //   CD/00A5's record), then `LDA #40 / JSL CD0E05`
      continue;
    }
    uint8_t pan = h->mvInited ? (uint8_t)BT_LIVEX(h, cmb) : s[BR_FOOT_X + cmb];   // $1D0C[$CD00]
    if (gBattleSndOn && gDeathSfxN < 8) gDeathSfxQ[gDeathSfxN++].pan = pan;   // CD/3B71: $1E01=95, $1E00=$18, $1E02=pan --
                                                                 //   after this frame's menu pass (battleDeathSfxFlush)
    // CD/00A0 `$CD01 = 7`, then CD/00A5: with `$99D2 == 0` the death's fade record CE:EFE1-EFE9 into $CCD9..$CCE1 and
    // `$CCE5 |= 80`; the NMI's CD/0C4F makes it record 10 ($0598) and FD/E39C pulls every colour's red toward 31 over
    // 16 frames (FD:E989). battle_death_dissolve_gate.md. ($CD01 picks the dither's step: battleDissolveMatrix.)
    if (h->dissolveActive[slot]) s[BR_DISSOLVE_STEP_SEL] = 0x07;                // CD/00A0-00A2 `LDA #07 / STA $CD01`
    if (h->dissolveActive[slot] && !s[BR_ARENA_KIND]) {
      long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
      if (rom && rl > 0x0EEFE9) {
        for (int x = 9; x >= 1; x--) s[BR_PAL_STAGE_C_REC - 1 + x] = CtRomByte(rom, 0x400000L, (long)(ROM_DEATH_FADE_REC_M1 + x));   // CD/00AA-00B5
        s[BR_PAL_RECORD_COMMIT] |= 0x80;                                      // CD/00B7-00BC
      }
    }
    if (getenv("CT_BATTLE_TRACE"))
      fprintf(stderr, "battlesfx f%d death slot=%d cmb=%d cmd=18 id=95 pan=%02X\n", h->frames, slot, cmb, pan);
  }
}
// C1/4136-4146, the close's walk of the victims `$AC5C,X` up to the FF: an entry 0 / 1 / 2 -- a PC -- takes C1/4148
// (the doomed test, three more waits); none goes straight to `STZ $A013`. The port's list is the action's (the run-off's
// own, C1/895B, is the page's).
int battleClosePcVictim(const CtBattleHost* h) {
  const uint8_t* s = h->mem;
  if (h->actEndByScript) return (s[BR_CLOSE_VICTIMS] & 0x80) == 0 && s[BR_CLOSE_VICTIMS] < 3;
  for (int i = 0; i < h->actTgtN; i++) if (h->actTgtList[i] >= 0 && h->actTgtList[i] < 3) return 1;
  return 0;
}
// C1/41BE: for each seat k, `$A119,k` = 1 when the action's set-0 record shows damage (`$AD9E + 4k` = 3) with a value
// (`$AD9C + 4k`) on a living PC (`$5E30 + $80 k`) that the value fells -- HP - value zero or a borrow (C1/41E2-41EC);
// else 0 (C1/4202-420E store all three).
void battleCloseDoomed41BE(uint8_t* s) {
  for (int k = 0; k < 3; k++) {
    int kind = s[BR_POPUP_REC_KIND + 4 * k] | (s[BR_POPUP_REC_KIND + 1 + 4 * k] << 8), v = s[BR_POPUP_REC_VALUE + 4 * k] | (s[BR_POPUP_REC_VALUE + 1 + 4 * k] << 8);
    int hp = s[BR_CUR_HP + 0x80 * k] | (s[BR_CUR_HP + 1 + 0x80 * k] << 8);
    s[BR_PC_DOOMED + k] = (uint8_t)(kind == 3 && hp && v && v >= hp);
  }
}

int battleDeadFlagOne(uint8_t* s, int i, int lifeline) {
  if (s[BR_STAGED_ID + i] == 0xFF) return 0;                                      // B27C/B27E (stageAll fills it)
  int blk = battleBlock(i);
  s[blk + 0x1D] &= 0x7F;                                                    // B283-B288
  s[BR_ROSTER_ID + i] = s[BR_STAGED_ID + i];                                            // B28B-B28E
  s[0x24] = 0;                                                              // B291 STZ $24
  s[BR_ATB_FLAG + i] = (uint8_t)(s[BR_ATB_FLAG + i] | 0x01);                          // B293-B298
  int hidden = (i >= 3 && (s[BR_HIDDEN_FLAGS_BY_COMBATANT + i] & 0x80));                          // B2A0-B2A5: hidden -> B2B9
  if (!hidden) {
    if ((s[blk + 0x03] | (s[blk + 0x04] << 8)) != 0) return 1;              // B2A9/B2AE: alive -> B3B7
    s[blk + 0x1D] = 0x80;                                                   // B2B4-B2B6 (the hidden arm
  }                                                                         //   skips this -- B2A5 BNE
  s[BR_ATB_FLAG + i] = 0;                                                        // B2B9-B2BB
  s[BR_ROSTER_ID + i] = 0xFF;                                                     // B2BE-B2C0 -- the roster byte
  s[blk + 0x1E] = 0; s[blk + 0x1F] = 0;                                     // B2C3-B2CE: the four status
  s[blk + 0x20] = 0; s[blk + 0x21] = 0;                                     //   bytes $5E4B-$5E4E
  s[blk + 0x02] = (uint8_t)(s[blk + 0x02] & 0xFE);                          // B2D1-B2D6: $5E2F bit0
  if (i < 3) {                                                              // B2D9 BCC ->B2E1: the PC arm
    const uint8_t* rom = CtBattleRom(NULL);
    int rec = rom ? (CtRomByte(rom, 0x400000L, (long)(ROM_CMD_REC_TBL + 2 * i)) | (CtRomByte(rom, 0x400000L, (long)(ROM_CMD_REC_TBL + 2 * i + 1)) << 8)) : 0x93EE + 7 * i;   // B2E3-B2ED
    s[0x06] = (uint8_t)rec; s[0x07] = (uint8_t)(rec >> 8);                  // B2EE STA $06 (sixteen bits)
    if (s[(rec + 1) & 0xFFFF] & 0x10) {                                     // B2F3-B2FA
      s[BR_CURRENT_ACTOR] = (uint8_t)i;                                               // B2FC-B2FD (then JSR C1/BC60 = BRA ->BCE0: RTS)
      s[(rec + 1) & 0xFFFF] &= 0xEF;                                        // B303-B30A
    }
    if (s[blk + 0x22] & 0x80) {                                             // B30F-B314: lifeline
      if (!lifeline) return 5;
      s[blk + 0x22] &= 0x7F;                                                // B316-B318
      s[0x28] = s[blk + 0x39]; s[0x29] = 0; s[0x2A] = 5; s[0x2B] = 0;       // B31B-B327 ($5E66,X; TDC first: 16-bit 0 high)
      battleMul16(s, 0);                                                    // B329 JSR C1/C90B
      s[BR_STAGE_AMOUNT] = s[0x2C]; s[BR_STAGE_AMOUNT + 1] = s[0x2D];                             // B32C-B333
      s[BR_FORMULA_TARGET] = (uint8_t)i;                                               // B336-B338
      int x = battleRecIndexE89F(s, i);                                     // B33B JSR C1/E89F
      s[BR_POPUP_REC_VALUE + x] = s[BR_STAGE_AMOUNT]; s[BR_POPUP_REC_VALUE + 1 + x] = s[BR_STAGE_AMOUNT + 1];                 // B33E-B345 (16-bit)
      s[BR_POPUP_REC_KIND + x] = 1;                                                    // B34B-B34F
      s[BR_EFFECT_INDEX] = 0;                                                        // B352
      s[BR_DELTA_STAGE_FLAGS] = 0x80;                                                     // B355-B357
      battleStatusStageEBF8(s, i);                                          // B35A JSR C1/EBF8 (negates $AD89: a heal)
      s[BR_ACTION_ACTOR] = 0; s[BR_ACTION_KIND] = 2; s[BR_ACTION_ID] = 0x7A; s[BR_ACTION_HDR_FLAGS] = 0;        // B35D-B36A
      s[BR_TARGET_LIST] = s[BR_FORMULA_TARGET];                                                // B36D-B370
      battleTargetMask(s);                                                  // B373 JSR C1/AD09
      return 4;                                                             // B376 JSR C1/AC57: the host's (the action)
    }
    s[BR_ATB_BAR_MAX + i] = s[BR_ATB_GAUGE_TIMER + i] = s[BR_ATB_TIMER + i] = s[BR_ATB_RELOAD + i];          // B392-B39E
    return 2;
  }
  // C1/B3A0 -- the enemy tail, five instructions. A slot already flagged, or a hidden one,
  // is left alone; anything else marks its own death byte and the battle-wide one.
  if (s[BR_DEATH_LATCHED + i]) return 3;                                              // B3A3 LDA $AE82,Y / BNE
  if (s[BR_HIDDEN_FLAGS_BY_COMBATANT + i] & 0x80) return 3;                                       // B3A8-B3AD: hidden
  s[BR_DYING_MARK + i] = 1;                                                        // B3AF-B3B1
  s[BR_DEATH_SCAN_REQ] = 1;                                                            // B3B4
  return 3;
}
// The sweep, C1/B223: C1/B279 for each Y (the cursor $B2D3; X = Y * $80); B237: an enemy now off the roster ($AEFF =
// FF) whose move target $5E12,Y is off it too gets $B23F,Y = FF ($B242 + slot, the AI's re-eval mark) and $B2B3,Y = 0
// ($B2B6 + slot); B267: all three PCs fallen -> $24 = 1 (read by C1/8133 and C1/A455).
// `cont` names the caller, for the lifeline: on arm 4 the sweep stops at Y, waits for the revive (battleLifelineStage)
// and returns 1. `cont` 0 is the boot's early sweep: no revive there.
int battleDeadFlagSweep(CtBattleHost* h, int from, int cont) {
  uint8_t* s = h->mem;
  for (int y = from; y < 11; y++) {
    s[BR_DEAD_SWEEP_COMBATANT] = (uint8_t)y;                                                 // B224 / B25D INC $B2D3
    int arm = battleDeadFlagOne(s, y, cont != LL_CONT_BOOT);               // B227-B234
    if (arm == 4) { battleLifelineStage(h, y, cont); return 1; }            // B376 JSR C1/AC57: the sweep waits there
    if (y >= 3 && s[BR_ROSTER_ID + y] == 0xFF) {                                  // B23C-B246
      int x = s[BR_TARGET_REQ_BY_COMBATANT + y];                                                // B248-B24B
      if (s[BR_ROSTER_ID + x] == 0xFF) { s[BR_AI_REEVAL_MARK_BY_COMBATANT + y] = 0xFF; s[BR_AI_EVALUATED_BY_COMBATANT + y] = 0; }   // B24C-B25A
    }
  }
  s[BR_DEAD_SWEEP_COMBATANT] = 0x0B;                                                         // B260-B265
  for (int x = 0; x < 3; x++) if (!(s[BR_ROSTER_ID + x] & 0x80)) return 0;        // B267-B272 BPL -> RTS
  s[0x24] = 1;                                                              // B274-B276
  return 0;
}
// The ATB handler's tail, C1/860D-883C: `$B186 &= FFFE` unless a PC command record is pending ($B188 | $B189 | $B18A),
// JSR C1/B223, and -- the counter path aside (C1/864B `LDA $B2C0`) -- C1/881C: `LDA $24 / BNE / JSR C1/8C09`, the eval
// of every enemy whose $B2B6 is 0, on every pass. `slot` = the enemy whose turn ran (its C1/8E4A step goes first), -1
// for none. Returns 1 when the sweep stopped on a lifeline revive (battleLifelineResume). battle_ai_interp.md.
void battleH12TailRest(CtBattleHost* h, int slot) {
  if (h->ctrLoopDue == 2 || !battleCountersPending(h)) battleLoopSweepDue(h);   // C1/8809, before C1/881C
  if (slot >= 0) battleSpanEndArm(h, slot);                                 // C1/8E4A (the turn's) + C1/881C
  else if (slot == -1 && !battleCountersPending(h)) battleTail881C(h);   // C1/8822-8832 (-2: ran already)
}
int battleH12Tail(CtBattleHost* h, int cont, int slot) {
  uint8_t* s = h->mem;
  if (!(s[BR_CMD_PENDING] | s[BR_CMD_PENDING + 1] | s[BR_CMD_PENDING + 2])) s[BR_COUNTDOWN_DUE_MASK] &= (uint8_t)~0x01;   // C1/860D-8623
  if (battleDeadFlagSweep(h, 0, cont)) { h->llSlot = slot; return 1; }      // C1/8626 JSR C1/B223
  battleH12TailRest(h, slot);
  return 0;
}
// The sweep's entry point -- one combatant, as C1/A460/A469/A472 call it (the lifeline's stores included).
int CtBattleDeadFlagProbe(uint8_t* mem, int cmb) { return battleDeadFlagOne(mem, cmb, 1); }
