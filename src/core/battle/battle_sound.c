// battle_sound.c - the sounds a fight posts.
#include "battle_ram.h"
#include <stdlib.h>
#include "battle_core_priv.h"

CtSoundPort gBattleSnd;
int gBattleSndOn = 0;
void CtBattleSetSoundSink(const CtSoundPort* sink) {
  if (sink && sink->post) { gBattleSnd = *sink; gBattleSndOn = 1; }
  else { gBattleSndOn = 0; }
}
// This frame's NMI as the main thread finds it (the sound port's CtSoundAt): the line the service's last raster wait
// releases (CD/09AA's `LDA #40 / JSR CD/3B82`, or op C1, CD/1D93) and whether it ran the pad latch (D1/E7DA `JSL
// CD/0C95`). oracle_logical_frames.md, "Source notes".
int gBattleNmiLine = 0, gBattleNmiPad = 0;
void battleNmiWaitLine(int b) { gBattleNmiLine = b > gBattleNmiLine + 1 ? b : gBattleNmiLine + 1; }
void battleSndPostJsl(CtBattleHost* h, uint8_t* s) {
  // Under the timing rule (docs/DECISIONS.md) the JSL costs its own SPC time from where this frame's NMI left
  // the beam; the frames it crosses stall the main thread (battleTickBody's sndStall gate). An SFX post
  // normally crosses none: the driver answers within one of its loops.
  CtSoundAt at = { gBattleNmiLine, gBattleNmiPad };
  int n = gBattleSnd.post(gBattleSnd.ctx, s, &at);   // (-1 from a port with no clock: nothing stalls)
  if (n > 0) {
    h->sndStall += n;
    if (getenv("CT_SNDTRACE"))
      fprintf(stderr, "[snd] battle f%d cmd=%02X p1=%02X: the JSL crossed %d vblank(s) -- the main thread stalls\n",
              h->frames, s[BR_SOUND_CMD], s[BR_SOUND_CMD + 1], n);
  }
}
// One panned SFX post, in the ROM's order (C1/619F-61B5): $1E01 (id), the command $1E00, $1E02 (pan), then
// `JSL C7/0004`. $1E03 is left alone: no handler in the family writes it.
int battleSfxPost(CtBattleHost* h, uint8_t cmd, uint8_t id, uint8_t pan) {
  if (!gBattleSndOn) return 0;                    // no host wire -> stage nothing (byte-identical headless)
  uint8_t* s = h->mem;
  s[BR_SOUND_CMD + 1] = id; s[BR_SOUND_CMD] = cmd; s[BR_SOUND_CMD + 2] = pan;
  int v0 = (gBattleSnd.voices) ? gBattleSnd.voices(gBattleSnd.ctx) : -1;
  battleSndPostJsl(h, s);
  // Did a sound come out? (the staging is traced elsewhere)
  if (getenv("CT_BATTLE_SFXVOICES")) {
    int v1 = (gBattleSnd.voices) ? gBattleSnd.voices(gBattleSnd.ctx) : -1;
    fprintf(stderr, "battlesfxout f%d cmd=%02X id=%02X pan=%02X voices %d -> %d\n",
            h->frames, cmd, id, pan, v0, v1);
  }
  return 1;
}
// The post made by the ACTION SCRIPT's sound ops (78-7D, C1/619E / 61C1 / 61EB / 61F5): the ROM runs them
// after the menu pass C1/10FA and its blip C1/1B55, so on an action's frames they wait here for the pass
// (battleTickBody, the `wasFrozen` branch). audio_commands.md.
static struct { uint8_t cmd, id, pan, nopan; } gScriptSfxQ[8];
int gScriptSfxN, gScriptSfxDefer;
int battleSfxPostScript(CtBattleHost* h, uint8_t cmd, uint8_t id, uint8_t pan) {
  if (!gBattleSndOn) return 0;
  if (gScriptSfxDefer && gScriptSfxN < 8) {
    gScriptSfxQ[gScriptSfxN].cmd = cmd; gScriptSfxQ[gScriptSfxN].id = id; gScriptSfxQ[gScriptSfxN].pan = pan;
    gScriptSfxQ[gScriptSfxN].nopan = 0; gScriptSfxN++;
    return 1;
  }
  return battleSfxPost(h, cmd, id, pan);
}
void battleScriptSfxFlush(CtBattleHost* h) {
  gScriptSfxDefer = 0;
  for (int k = 0; k < gScriptSfxN; k++)
    if (gScriptSfxQ[k].nopan) battleSfxPostNoPan(h, gScriptSfxQ[k].cmd, gScriptSfxQ[k].id);
    else battleSfxPost(h, gScriptSfxQ[k].cmd, gScriptSfxQ[k].id, gScriptSfxQ[k].pan);
  gScriptSfxN = 0;
}
CtDeathSfx gDeathSfxQ[8];
int gDeathSfxN;
void battleDeathSfxFlush(CtBattleHost* h) {
  for (int k = 0; k < gDeathSfxN; k++) battleSfxPost(h, 0x18, 0x95, gDeathSfxQ[k].pan);
  gDeathSfxN = 0;
}
// The same post without a pan write. C1/40D3-40DD is `LDA #FF / STA $1E01 / LDA #18 / STA $1E00 /
// JSL $C7:0004` with no $1E02 store, so the driver sees whatever pan the previous post left.
int battleSfxPostNoPan(CtBattleHost* h, uint8_t cmd, uint8_t id) {
  if (!gBattleSndOn) return 0;
  uint8_t* s = h->mem;
  s[BR_SOUND_CMD + 1] = id; s[BR_SOUND_CMD] = cmd;
  battleSndPostJsl(h, s);
  return 1;
}
// ...and C1/40D3's own: the action loop's exit is the script's thread too, so on an action's frame it comes after the
// frame's menu pass and its blip. MEASURED on the rule's cartridge, route leg 116 (the Ocean Palace, f52728): `$1E00` = 19
// by C1/1B5D, then `$1E01` = FF / `$1E00` = 18 by C1/40D8 / 40DD; the port posted the FF first.)
int battleSfxPostScriptNoPan(CtBattleHost* h, uint8_t cmd, uint8_t id) {
  if (!gBattleSndOn) return 0;
  if (gScriptSfxDefer && gScriptSfxN < 8) {
    gScriptSfxQ[gScriptSfxN].cmd = cmd; gScriptSfxQ[gScriptSfxN].id = id; gScriptSfxQ[gScriptSfxN].pan = 0;
    gScriptSfxQ[gScriptSfxN].nopan = 1; gScriptSfxN++;
    return 1;
  }
  return battleSfxPostNoPan(h, cmd, id);
}
// ---- Battle UI blip (battle_ui_sfx_sites.md). `C1/1B55: STZ $1E01 / LDA #19 / STA $1E00 / LDA #80 /
// STA $1E02 / JSL C7/0004` -- id 00, cmd $19, pan $80. It is the whole cursor/confirm/cancel sound of the
// battle menu (29 `JSR $1B55` sites, no other caller); bank C1 has no separate confirm, cancel or buzz id.
void battleUiBlip(CtBattleHost* h, const char* romSite, const char* pass) {
  if (battleSfxPost(h, 0x19, 0x00, 0x80) || !gBattleSndOn)
    if (getenv("CT_BATTLE_TRACE"))
      // `pass=` names the menu pass that posted it: `live` = the idle loop's C1/10C6, `frozen` = an action
      // loop's C1/10FA (battleMenuPass). $A013 alone cannot tell them apart.
      fprintf(stderr, "battlesfx f%d cursor-blip id=00 pan=80 (C1/%s) pass=%s A013=%d\n",
              h->frames, romSite, pass, h->mem[BR_ACTION_ACTIVE]);
}
// The blip dispatch, C1/115F: each of the 29 sites is a `JSR C1/1B55` right before the dispatcher's `JMP <handler>`, so
// the blip is on the button edge. Order: `$9609` -> C1/1561, `$95DB` -> C1/1320 tech / C1/143D item, else C1/118F.
// Called from battleMenuInput. battle_ui_sfx_sites.md.
void battleUiBlipDispatch(CtBattleHost* h, int aE, int bE, int upE, int dnE, int lE, int rE,
                                 const char* pass) {
  uint8_t* s = h->mem;
  const char* site = 0;
  if (s[BR_TARGET_SELECT_OPEN] != 0) {                              // --- target-select (C1/1561), dispatched first
    if      (aE)        site = "15EE";               //   A/X confirm   ($EE & C0)
    else if (bE)        site = "1574";               //   B cancel      ($EE & 08)
    else if (dnE || rE) site = "1602";               //   Right/Down -> next ($EF & 05)
    else if (upE || lE) site = "1611";               //   Left/Up    -> prev ($EF & 0A)
  } else if (h->techOpen) {                          // --- tech list (C1/1320)
    if      (aE)        site = "1334";               //   A confirm
    else if (bE)        site = "1340";               //   B cancel
    else if (upE || lE) site = "1350";               //   Up/Left  -> prev
    else if (dnE || rE) site = "1360";               //   Down/Right -> next
  } else if (h->itemOpen) {                          // --- item list (C1/143D)
    if      (aE)        site = "1443";
    else if (bE)        site = "144F";
    else if (upE)       site = "145F";               //   (Up and Left come in as up, Down and Right as down)
    else if (dnE)       site = "146F";
    else if (lE)        site = "147B";               //   L -> C1/151C
    else if (rE)        site = "1487";               //   R -> C1/1537
  } else {                                           // --- command level (C1/118F)
    if      (aE)        site = "11D8";               //   A -> C1/127B (the $A0A7 Tech/Item veto comes after)
    else if (upE)       site = "11B7";               //   Up   -> C1/1250
    else if (dnE)       site = "11C3";               //   Down -> C1/1264
    // The ready-PC switch is silent with a single enqueued PC: C1/11E1 / C1/1218 `LDA $A6DE / DEC A /
    // BEQ ->skip` skip only the JSR; the $A6DD head still cycles.
    else if (lE || rE) {
      site = (s[BR_READY_QUEUE_COUNT] > 1) ? (lE ? "11E7" : "121E") : 0;
      // The gate's decision is traced, so a check can see the silent case (regress.py matches substrings).
      if (getenv("CT_BATTLE_TRACE"))
        fprintf(stderr, "battlesfx f%d ready-switch A6DE=%d blip=%d pass=%s (C1/11E1)\n",
                h->frames, s[BR_READY_QUEUE_COUNT], site ? 1 : 0, pass);
    }
  }
  if (site) battleUiBlip(h, site, pass);
}
