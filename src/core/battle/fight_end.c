// fight_end.c - the waits a fight ends with (fight_end.h).
#include "fight_end.h"
#include "bank7f_ram.h"
#include "battle.h"
#include "battle_ram.h"
#include "fight_return.h"
#include "field_ram.h"
#include "lz.h"
#include "menu_ram.h"
#include "room_map.h"
#include "timing_rule.h"

// A command to the sound driver; an argument of -1 keeps what the last one left there (they are sticky: C7 reads all four).
static void say(uint8_t* bs, const CtSoundSink* sink, const char* site, int cmd, int a1, int a2, int a3) {
  uint8_t* const c = bs + BR_SOUND_CMD;
  if (a1 >= 0) c[1] = (uint8_t)a1;
  if (a2 >= 0) c[2] = (uint8_t)a2;
  if (a3 >= 0) c[3] = (uint8_t)a3;
  c[0] = (uint8_t)cmd;
  sink->post(sink->ctx, bs, site);
}

// C0/1BE6, the driver mode back to the room's: three arms (C0/1BF2). audio_driver_mode.md.
void fightSoundsBack(uint8_t* bs, const CtSoundSink* sink) {
  const int lost = bs[B7_IMAGE(B7_BATTLE_OUTCOME)] == 1 && !(bs[BR_BATTLE_FLAGS_2] & 0x20);   // C0/1BF2-1C06
  if (!lost && (bs[BR_BATTLE_FLAGS_2] & 0x40)) {          // C0/1C09-1C0F: the attract's demo fight
    say(bs, sink, "C0/1C89", 0x70, 0x00, -1, -1);
    return;
  }
  bs[FR_SOUND_DRIVER_MODE] = 0;                            // C0/1C11, C0/1C92
  say(bs, sink, lost ? "C0/1CA9" : "C0/1C2A", 0x81, 0x00, 0x00, 0xFF);
  if (lost) say(bs, sink, "C0/1CB7", 0x14, 0x26, -1, -1);                       // song $26
  else      say(bs, sink, "C0/1C3A", 0x11, bs[MR_FIELD_SONG_ID], -1, -1);       // the room's own again
  say(bs, sink, lost ? "C0/1CCF" : "C0/1C52", 0x81, lost ? 0x80 : 0x40, 0xFF, 0xFF);
  say(bs, sink, lost ? "C0/1CE2" : "C0/1C65", 0x82, 0x00, 0xFF, -1);
  say(bs, sink, lost ? "C0/1CF5" : "C0/1C78", 0x83, 0x00, 0xFF, -1);
}

int fightReturnStart(CtFightEnd* e, CtScene* vm, int outcome, int gameOver, int* irqFirst, CtFightReturnPrice* out) {
  // ...and the reload is not free (sequence_table.md 11.10): C0/18C1 -> C0/0283 -> C0/0304 (C0/A33B, C0/09DD,
  // C0/0A14, C0/56D4, C0/0330, C0/A712 and three C0/00EB). The work is priced on the load's clock
  // (ct_lz_return_cost) plus four counted frames. Not ported on this (non-rule) path: the camera steps of the
  // C0/00EB ticks inside it.
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen); uint8_t* bs = CtSceneMem7E(vm);
  int loc = bs ? (bs[MR_FIELD_LOCATION] | (bs[MR_FIELD_LOCATION + 1] << 8)) : -1;
  long cyc = (rom && loc >= 0) ? ct_lz_return_cost(rom, (size_t)romLen, loc) : 0;
  int work = cpuFramesBegun(cyc);
  e->hold = work + 4;
  // Under the rule (NMI-on work never costs frames; docs/DECISIONS.md) what is left of the return is the
  // chain's own waits: C0/0304 calls C0/00EB four times (C0/0319, C0/0327, C0/0340 and the gate's C0/0365 /
  // C0/038C) and C0/18C1's tail a fifth (C0/18CA). The ack's frame carries the first and the VM stands still
  // four frames. C0/0283's other arms (C0/0298, C0/02CD) do not reach C0/0304 and keep the count above.
  // battle_end.md.
  const int ruleReturn = fieldRuleNmiOnHold() &&
                         (outcome == 1 ? (bs && (bs[BR_BATTLE_FLAGS_2] & 0x20)) : outcome != 2);
  // ...and the field's IRQ (C0/ECCC at line 211: FD/E022's tile step when $0153 bit 0 is set) lands before a
  // wait's C0/00DE flip in the three segments that carry the reload's heavy work and after it in the gate's and
  // C0/18CA's (fieldIrqPreFlip); under the infinitely fast CPU every flip lands before line 211. The ack
  // frame's C0/00EB ends in `BRL C0/EC60`, so it counts the idle counter $0158 too. battle_end.md.
  if (ruleReturn) { e->hold = 5 - 1; e->wait = 0; *irqFirst = !fieldRuleIfast();
                    if (vm) { CtSceneReturnWaitFrame(vm); fieldWaitEC60(CtSceneMem7E(vm)); } }
  // ...and a defeat owes none of it: C0/0289's dispatch sends `$7F01EC = 1` with `$2A1F` bit 5 clear straight to
  // C0/02A0 (no C0/0304 reload), whose first pass is C0/00EB on the next frame (the defeat).
  if (gameOver) e->hold = 0;
  out->loc = loc; out->cycles = cyc; out->frames = work;
  return ruleReturn;
}

int fightReturnSteps(const CtFightEnd* e, CtScene* vm) { return fieldRuleNmiOnHold() && vm && e->wait >= 0 && e->stall <= 0; }

void fightReturnFrame(CtFightEnd* e, CtWram* wram, CtScene* vm, int outcome, int frameNo, int* irqFirst) {
  e->hold--;
  if (fieldRuleNmiOnHold() && vm && e->wait >= 0) {
    if (e->stall > 0) {                     // in C7's poll: no C0/00EB ends this frame...
      if (--e->stall == 0) CtSceneReturnWaitFrame(vm);   // ...but the poll's last, where the segment's wait is
    } else {
      e->wait++;
      int stall = fieldBattleResume(wram, vm, outcome, e->wait, frameNo);   // C0/0304's leg after this C0/00EB (fieldBattleResume)
      *irqFirst = !fieldRuleIfast() && e->wait <= 2;   // C0/0327's and C0/0340's segments: the IRQ first (see the ack)
      if (stall > 0) { e->stall = stall; e->hold += stall; }   // its wait comes after the poll
      else CtSceneReturnWaitFrame(vm);
    }
    if (!e->hold) e->wait = -1;
  }
}
