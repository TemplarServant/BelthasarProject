// battle_trace.c - what a fight prints for the checks (CT_BATTLE_TRACE).
#include "battle_ram.h"
#include <stdlib.h>
#include <string.h>
#include "battle_core_priv.h"

// ---- Per-event trace (env CT_BATTLE_TRACE -> stderr, like a --monitor line). Does not affect the engine;
// used to check the loop headlessly. ----
void battleTrace(CtBattleHost* h, const char* ev) {
  // Record first, print second: the event name and its frame are the anchor CT_BATTLESHOT_ON uses to take a
  // snapshot at a moment rather than at a frame number, so they are kept whether or not CT_BATTLE_TRACE is on.
  { size_t n = 0; while (n + 1 < sizeof h->lastEvent && ev[n]) { h->lastEvent[n] = ev[n]; n++; }
    h->lastEvent[n] = 0; h->lastEventFrame = h->frames; h->eventSeq++; }
  if (h->watchEv[0] && !strcmp(ev, h->watchEv)) { h->watchSeen++; h->watchFrame = h->frames; }
  static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
  if (!on) return;
  const uint8_t* s = h->mem;
  int crono = s[BR_CUR_HP] | (s[BR_CUR_HP + 1] << 8);
  int marle = (s[BR_PARTY_CHAR_ID + 1] & 0x80) ? -1 : (s[BR_CUR_HP + 128] | (s[BR_CUR_HP + 129] << 8));
  int gato  = s[BR_CUR_HP + 768] | (s[BR_CUR_HP + 769] << 8);
  fprintf(stderr, "battletrace f%d %-13s cur=%d A013=%d 9609=%d 95DB=%d 99E0=%02X/99E1=%02X $95DC=%d q[%u..%u] "
                  "AFAB(c%u,m%u,g%u) 9F22(c%u,m%u) cronoHP=%d marleHP=%d gatoHP=%d pcAtk=%d enAtk=%d "
                  "9877=%02X AE93=%02X AEE3=%02X,%02X,%02X span=%d anim(ptr=CD/%04X parsed=%d strike=%d "
                  "showdmg=%d pause=%d play=%d) atkPose=%d atkOff=(%d,%d) knock=(t%d,%d,%d) vhold=%d hoff=%d "
                  "9614=%d AF02=%02X%02X%02X%02X\n",
          h->frames, ev, (int)(int8_t)s[BR_CURRENT_CHOOSER], s[BR_ACTION_ACTIVE], s[BR_TARGET_SELECT_OPEN], s[BR_MENU_SUBMODE], s[BR_ATB_WAIT_FREEZE], s[BR_ATB_MODE],
          s[BR_CMD_CURSOR + (s[BR_CURRENT_CHOOSER] < 3 ? s[BR_CURRENT_CHOOSER] : 0)], s[BR_READY_QUEUE_HEAD], s[BR_READY_QUEUE_COUNT],   // the chooser's row ($95DC,X)
          s[BR_ATB_TIMER], s[BR_ATB_TIMER + 1], s[BR_ATB_TIMER + 6], s[BR_ATB_BAR_MAX], s[BR_ATB_BAR_MAX + 1],
          crono, marle, gato, h->pcAttacks, h->enemyAttacks,
          s[BR_ANIM_SELECTOR], s[BR_ACTION_ID], s[BR_ENEMY_TURN_OP], s[BR_ENEMY_TURN_P1], s[BR_ENEMY_TURN_P2],   // anim selector + the AI decode
          h->actSpan,
          h->animScriptPtr, h->animParsed, h->animHasStrike, h->animHasShowDmg, h->animPauseSum, h->animPlayAnims,
          h->fxAtkPose, h->fxAtkDX, h->fxAtkDY, h->fxKnockTarget, 0, 0, h->victoryHold, h->handoffLeft,
          s[BR_TARGET_CURSOR], s[BR_ENEMY_ALIVE_ID], s[BR_ENEMY_ALIVE_ID + 1], s[BR_ENEMY_ALIVE_ID + 2], s[BR_ENEMY_ALIVE_ID + 3]);   // selected slot + alive list
}

// ---- Tech-event trace (battle_tech_slice.md; env CT_BATTLE_TRACE -> stderr), a line of its own so the battletrace
// checks are unaffected: $95DB (submenu), $95DC (cursor), $9609/$960D (target-select + group), the 7-byte resolver
// record $9EE3-9, $9877/$AE93 (anim selector / tech id), $A013 (freeze), the seat's curMP, the enemy's curHP, the
// computed damage and span. ----
void battleTechTrace(CtBattleHost* h, const char* ev, int seat) {
  static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
  if (!on) return;
  const uint8_t* s = h->mem;
  int mb = (seat >= 0 && seat < 3) ? (0x5E2D + seat * 0x80) : 0x5E2D;
  int curMp = s[mb + 0x07] | (s[mb + 0x08] << 8);          // seat curMP = block+0x07 ($5E34 seat0)
  int gato  = s[BR_CUR_HP + 768] | (s[BR_CUR_HP + 769] << 8);
  fprintf(stderr, "techtrace f%d %-13s 95DB=%d 95DC=%d 9609=%d 960D=%02X 9EE3=%02X%02X%02X%02X%02X%02X%02X "
                  "A02A=%d 9877=%02X AE93=%02X A013=%d curMP=%d gatoHP=%d dmg=%d span=%d techId=%d\n",
          h->frames, ev, s[BR_MENU_SUBMODE], s[BR_CMD_CURSOR + (s[BR_CURRENT_CHOOSER] < 3 ? s[BR_CURRENT_CHOOSER] : 0)], s[BR_TARGET_SELECT_OPEN], s[BR_TARGET_GROUP],
          s[BR_TECH_CURSOR_REC], s[BR_TECH_CURSOR_REC + 1], s[BR_TECH_CURSOR_REC + 2], s[BR_TECH_CURSOR_REC + 3], s[BR_TECH_CURSOR_REC + 4], s[BR_TECH_CURSOR_REC + 5], s[BR_TECH_CURSOR_REC + 6],
          s[BR_TECH_LIST_COUNT], s[BR_ANIM_SELECTOR], s[BR_ACTION_ID], s[BR_ACTION_ACTIVE], curMp, gato, h->actValue, h->actSpan, h->actTechId);
}

// ---- Item-command trace (battle_item_slice.md; env CT_BATTLE_TRACE -> stderr), a line of its own: $95DB, $95E5,
// $9609/$960D, $9F35, $9F36, $93EF/$93F4, the $1580 staging and $1583, $9877/$AE93, $A013, $5E30, the item span and the
// staged heal delta. ----
void battleItemTrace(CtBattleHost* h, const char* ev) {
  static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
  if (!on) return;
  const uint8_t* s = h->mem;
  int slot = (h->pendItemSlot >= 0 && h->pendItemSlot < 0x100) ? h->pendItemSlot : 0;
  int cnt  = s[BR_ITEM_STAGE + 3 + slot * 5];                                  // the chosen slot's staging count ($1583,X)
  int cronoHP = s[BR_CUR_HP] | (s[BR_CUR_HP + 1] << 8);                       // seat-0 battle curHP (block $5E2D + 3)
  fprintf(stderr, "itemtrace f%d %-13s 95DB=%d 95E5=%d 9609=%d 960D=%02X 9F35=%02X 9F36=%02X 93EF=%02X 93F4=%02X "
                  "1580=%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X cnt=%d 9877=%02X AE93=%02X A013=%d cronoHP=%d "
                  "span=%d heal=%d itemId=%d\n",
          h->frames, ev, s[BR_MENU_SUBMODE], s[BR_ITEM_CURSOR], s[BR_TARGET_SELECT_OPEN], s[BR_TARGET_GROUP], s[BR_ITEM_PICKED_ID], s[BR_ITEM_PICKED_REC_OFS], s[BR_CMD_RECORD + 1], s[BR_CMD_RECORD + 6],
          s[BR_ITEM_STAGE], s[BR_ITEM_STAGE + 1], s[BR_ITEM_STAGE + 2], s[BR_ITEM_STAGE + 3], s[BR_ITEM_STAGE + 4], s[BR_ITEM_STAGE + 5], s[BR_ITEM_STAGE + 6], s[BR_ITEM_STAGE + 7], s[BR_ITEM_STAGE + 8], s[BR_ITEM_STAGE + 9],
          cnt, s[BR_ANIM_SELECTOR], s[BR_ACTION_ID], s[BR_ACTION_ACTIVE], cronoHP, h->actSpan, h->actValue, h->actItemId);
}
