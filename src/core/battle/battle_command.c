// battle_command.c - the player's command in a fight: the target select and its commit, the Tech and Item menus, the pad latch and the menu pass.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "rom_tables.h"
#include "battle_ram.h"
#include "romview.h"
#include "battle.h"
#include "battle_module.h"

// ---- The target-select confirm is an immediate commit (C1/1626-1735, battle_confirm_queue.md sec. C.2). ----
// The demo battle's turn ($2989 bit 5, sequence_table.md 9.28): C1/8555 takes C1/B70E + C1/B725 instead of the menu
// enqueue C1/8562. Below, C1/C830-C8F6 for a PC actor ($B18B < 3): the target $B2AE if present, else the first present
// from 3 up (the demo, C883-C89B) or a random one (C861-C876); -1 for $AF23 = 1. battle_confirm_queue.md, "Source
// notes".
int battleTechC82D(int group) {                                          // C1/C423-C437 / C1/C4E8-C506
  int g = group & 0x7F;
  return g == 0x07 || (g >= 0x0B && g <= 0x0F) || g == 0x12 || g == 0x1A;
}
int battlePcRetarget(CtBattleHost* h, int tgt) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int any = 0;
  for (int x = 3; x < 11; x++) if (s[BR_ROSTER_ID + x] != 0xFF) { any = 1; break; }   // C83B-C849
  if (!any) { s[BR_ACTION_NO_TARGET] = 1; return -1; }                                       // C84B -> C8F1
  if (tgt >= 0 && tgt < 11 && s[BR_ROSTER_ID + tgt] != 0xFF) { s[BR_ACTION_NO_TARGET] = 0; return tgt; }   // C84F-C858 -> C880
  int pick = -1;
  if (s[BR_BATTLE_FLAGS] & 0x20) {                                                       // C85A-C85F -> C883
    for (int x = 3; x < 11; x++) if (s[BR_ROSTER_ID + x] != 0xFF) { pick = x; break; }   // C887-C895
  } else {
    for (int guard = 0; guard < 256 && pick < 0; guard++) {                    // C861-C870
      int x = battleRngBase(s, rom, 0x0B - 1, 3);
      if (x >= 0 && x < 11 && s[BR_ROSTER_ID + x] != 0xFF) pick = x;
    }
  }
  if (pick >= 0) { s[BR_ACTION_TARGET] = (uint8_t)pick; s[BR_RESOLVED_TARGETS] = (uint8_t)pick; s[BR_RESOLVED_TARGET_COUNT] = 1; }   // C898-C8A0 / C873-C87B
  s[BR_ACTION_NO_TARGET] = 0;                                                                // C8EC
  return pick;
}
void battleDemoTurn(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  s[BR_CMD_PENDING] = s[BR_CMD_PENDING + 1] = s[BR_CMD_PENDING + 2] = 0x81;                                     // C1/B70E-B716
  s[BR_CMD_RECORD] = s[BR_CMD_RECORD + 7] = s[BR_CMD_RECORD + 0xE] = 0x41;                                     // C1/B719-B721
  s[BR_CONFIRM_FIFO] = 0x00; s[BR_CONFIRM_FIFO_DEPTH] = 0x01;                                           // C1/B725-B72A
  s[BR_ATB_GAUGE_TIMER] = s[BR_ATB_GAUGE_TIMER + 1] = s[BR_ATB_GAUGE_TIMER + 2] = 0x00;                                     // C1/B72D-B735
  s[BR_ATB_BAR_MAX] = s[BR_ATB_BAR_MAX + 1] = s[BR_ATB_BAR_MAX + 2] = 0x30;                                     // C1/B738-B740
  { int ti = s[BR_DEMO_BATTLE_INDEX] * 2;                                                     // C1/B743-B74E
    long src = ROM_BANK_FD | (CtRomByte(rom, 0x400000L, (long)(ROM_DEMO_COMMAND_PTRS + ti)) | (CtRomByte(rom, 0x400000L, (long)(ROM_DEMO_COMMAND_PTRS + ti + 1)) << 8));
    for (int y = 0; y < 0x15 && src + y < rl; y++) s[BR_CMD_RECORD + y] = CtRomByte(rom, 0x400000L, (long)(src + y)); }   // C1/B752-B75F
  // C1/8592-85B1: pop the confirm FIFO ($99D4 BMI = empty).
  if (s[BR_CONFIRM_FIFO] & 0x80) return;
  int seat = s[BR_CONFIRM_FIFO];
  s[BR_CURRENT_ACTOR] = (uint8_t)seat;
  s[BR_CONFIRM_FIFO] = s[BR_CONFIRM_FIFO + 1]; s[BR_CONFIRM_FIFO + 1] = s[BR_CONFIRM_FIFO + 2]; s[BR_CONFIRM_FIFO + 2] = 0xFF; s[BR_CONFIRM_FIFO_DEPTH]--;
  if (seat > 2) return;                                                         // C1/85C0 BRA ->860A
  if (!((s[BR_CMD_RECORD + seat * 7] ^ s[BR_CMD_PENDING + seat]) & 0x80)) return;             // C1/85C2-85C8 EOR / BPL
  // C1/B967: $AF22 = 1, then the first record from $B18B on (wrapping) whose byte 0 has bit 6 set.
  s[BR_PC_ACTION_OPEN] = 1;
  int who = -1;
  for (int k = 0; k < 3 && who < 0; k++) {
    int q = (seat + k) % 3;
    if (s[BR_CMD_RECORD + q * 7] & 0x40) who = q;
  }
  if (who < 0) return;                                                          // (the ROM spins here forever)
  s[BR_CMD_RECORD + who * 7] &= (uint8_t)~0x40;                                        // C1/B983-B988 AND #BF
  s[BR_CURRENT_ACTOR] = (uint8_t)who;
  s[BR_CMD_PARTICIPANT_MARK] = s[BR_CMD_PARTICIPANT_MARK + 1] = s[BR_CMD_PARTICIPANT_MARK + 2] = 0; s[BR_CMD_OWNER_SEAT] = (uint8_t)who;              // C1/B9B8-B9C4
  s[BR_CMD_PARTICIPANT_MARK + who]++;                                                            // C1/B9C8
  { int n5 = s[BR_CMD_RECORD + 5 + who * 7];                                               // C1/B9D7 the record's +5
    if ((n5 & 0x0F) != 0x0F && (n5 & 0x0F) < 3)        s[BR_CMD_PARTICIPANT_MARK + (n5 & 0x0F)] = 1;          // C1/B9DC-B9E5
    if (((n5 >> 4) & 0x0F) != 0x0F && ((n5 >> 4) & 0x0F) < 3) s[BR_CMD_PARTICIPANT_MARK + ((n5 >> 4) & 0x0F)] = 1; }   // B9E8-B9F7
  // (Not ported: C1/B9FA-BA2A, which runs FD/A8A5 on every marked seat and cancels through C1/BD6B if one cannot
  //  act; the status blocks are all clear in the only fight that takes this path.)
  // C1/BA33: the record is FD:A849[seat] = $93EE + seat*7; byte +1 is the command class ($B3C9).
  const uint8_t* rec = s + BR_CMD_RECORD + who * 7;
  s[0xAE4C] = 0; s[BR_CMD_CLASS] = rec[1];
  int cls = rec[1];
  if ((cls & 0x80) || (cls & 0x40) || !(cls & 0x20)) {                          // C1/BA51-BA65: only the tech
    battleTrace(h, "demo-command-class-unported");                              //   arm (bit 5, C1/BB49) is
    return;                                                                     //   ported
  }
  // C1/BB49: (+1 bit 4 -> C1/BC60 not taken by this record) +2 must be 01 or 03, else C1/BCE1.
  if (rec[2] != 0x01 && rec[2] != 0x03) return;
  s[BR_FORMULA_FLAGS] &= (uint8_t)~0x02; s[BR_RESOLVED_TARGET_COUNT] = 1;                                   // C1/BB66-BB71
  s[BR_RESOLVED_TARGETS] = rec[3]; s[BR_ACTION_REC_INDEX] = rec[6]; s[BR_ACTION_TARGET] = rec[3];                   // C1/BB74-BB85
  int tgt = battlePcRetarget(h, rec[3]);                                        // C1/BB88 JSR C1/C1DD -> C1/C830
  // Note: C1/B967 does not return until the action it decodes has run to its end (the executor, the action loop
  // C1/4090 and the span all sit inside that call), so C1/85D1-85D5's `STA $B188 / STA $93EE` (seat 0's pair)
  // lands at the action's end and is made there (battleDemoPassEnd), not here.
  h->demoSeat = seat;
  if (tgt < 0) return;                                                          // $AF23 -> C1/BC5A
  h->demoPass = 1;
  battleCommitDemoTech(h, who, rec[6], tgt);
}

// A target group whose handler walks the PC side (C1/1FF8[grp & 7F]: 00 -> C1/203A one alive PC, the caster first;
// 01 -> C1/209A every alive PC; 03 -> C1/20E0 one fallen PC -- battle_tech_effects_census.md sec. 6). Bit 7 only
// moves the cursor's first side (C1/1F9D); the set is the handler's.
int battleGroupPcSide(int grp) { int g = grp & 0x7F; return g == 0x00 || g == 0x01 || g == 0x03 || g == 0x04; }
static int battleGroupAll(int grp) { int g = grp & 0x7F; return g == 0x01 || g == 0x04; }   // $960C = 80: no cursor
// The select's side, C1/1F79 -> C1/1FF8[grp & 7F]: the radius handlers [11] C1/224B, [13] / [14] C1/22A4, [1B] C1/22D3
// (C1/2701, C1/27E8 `$960C = 80`, `$A62D := $99C0`); C1/1F80 / C1/1FCC-1FD9 `$9613`; and `$960A`, the one-hand flag
// (C1/1F86 `STZ`, `INC` in the lists one hand walks). battle_target_select_pc_side.md, "Source notes".
static void battleSelectOneHand(uint8_t* s) {
  static const uint8_t none[] = { 0x01, 0x02, 0x04, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0F, 0x11, 0x12, 0x13, 0x14, 0x18, 0x1A, 0x1B };
  int g = s[BR_TARGET_GROUP] & 0x7F, one = 1;
  if (g >= 0x21) g = 0x20;                                       // C1/1FC1-1FC5
  for (unsigned i = 0; i < sizeof none; i++) if (g == none[i]) one = 0;
  s[BR_TARGET_ONE_HAND] = (uint8_t)one;
}
static void battleTargetLitFlag(uint8_t* s) {
  battleSelectOneHand(s);
  s[BR_TARGET_NONE_LIT] = 0;
  for (int x = 0; x < 0x0B && (s[BR_TARGET_HIGHLIGHT + x] & 0x80); x++)
    if (x == 0x0A) s[BR_TARGET_NONE_LIT] = 0xFF;
}
static int battleGroupCasterRadius(int grp) { int g = grp & 0x7F; return g == 0x11 || g == 0x13 || g == 0x14 || g == 0x1B; }
static int battleCasterRadiusBuild(CtBattleHost* h, int chooser) {
  uint8_t* s = h->mem;
  int g = s[BR_TARGET_GROUP] & 0x7F, c = chooser;
  s[BR_TARGET_HANDLER_OWNS] = 0;                                                        // C1/1F83
  for (int i = 0; i < 12; i++) { s[BR_TARGET_CANDIDATES + i] = 0xFF; s[BR_TARGET_HIGHLIGHT + i] = 0xFF; }   // C1/1F8F-1F9B
  if (g != 0x11) {                                                      // C1/22A4-22B6 / C1/22D3-22E5
    int want = (g == 0x1B) ? 0x06 : 0x03;
    for (c = 0; c < 3 && s[BR_PARTY_CHAR_ID + c] != want; c++) {}
    if (c >= 3) { battleTargetLitFlag(s); return 0; }
  }
  if (c < 0 || c >= 3) { battleTargetLitFlag(s); return 0; }
  s[BR_AREA_SIDE] = 0; s[BR_AREA_ORIGIN] = (uint8_t)c;
  s[BR_AREA_SIZE] = (uint8_t)((g == 0x11 || g == 0x13) ? 0x10 : 0x19);      // C1/2254 / C1/22C2-22C8 / C1/22EA
  battleAreaRadius2701(h);                                              // JSR C1/2701
  s[BR_TARGET_HANDLER_OWNS] = 0x80;                                                     // C1/27E8-27F7
  for (int x = 0; x <= 0x0A; x++) s[BR_TARGET_HIGHLIGHT + x] = s[BR_TARGET_CANDIDATES + x];
  int n = 0;
  for (int x = 0; x < 0x0B; x++) if (!(s[BR_TARGET_HIGHLIGHT + x] & 0x80)) n++;     // C1/1FCC-1FD9
  battleTargetLitFlag(s);
  return n;
}
// The PC-side target list (C1/1F79 -> C1/1FF8[grp & 7F]): 00/80 C1/203A, 01/81 C1/209A (04 too, without the $A0A8 test)
// = the caster first, then the eligible seats ($96F5, $9FF7 bit 7, $A0A8, $A09B); 03 C1/20E0 = the fallen seats. Returns
// the count; the cursor $9614 indexes it. battle_target_select_pc_side.md sec. 0.
static int battlePcTargetList(const uint8_t* s, int grp, int caster, int* out) {
  int g = grp & 0x7F, n = 0;
  if (g == 0x03) {
    for (int k = 0; k < 3; k++)
      if (s[BR_PRESENT + k] && !s[BR_EQUIP_STOLEN + k] && (s[battleBlock(k) + 0x1D] & 0x80)) out[n++] = k;
    return n;
  }
  int chk = (g != 0x04);
  #define PCT_OK(k) (s[BR_PRESENT + (k)] && !(s[BR_HIDDEN + (k)] & 0x80) && (!chk || !s[BR_TARGET_DELISTED + (k)]) && !s[BR_EQUIP_STOLEN + (k)])
  if (caster >= 0 && caster < 3 && PCT_OK(caster)) out[n++] = caster;
  for (int k = 0; k < 3; k++) if (k != caster && PCT_OK(k)) out[n++] = k;
  #undef PCT_OK
  return n;
}
// The PC-side select's cancel tail C1/1577-158C (B at C1/156E, or the emptied list at C1/1564-156C): `STZ $9614 /
// $960E`, `DEC $9609`, the stashed submenu and its strip come back (C1/1580-15CD), and C1/15D0-15E3 parks OAM
// entries 0-3. battle_target_select_pc_side.md, "Source notes".
static void battleTargetCancel(CtBattleHost* h) {
  uint8_t* s = h->mem;
  s[BR_TARGET_CURSOR] = 0; s[0x960E] = 0; s[BR_TARGET_SELECT_OPEN] = 0;
  if (s[BR_MENU_SUBMODE_STASH]) {
    s[BR_MENU_SUBMODE] = (uint8_t)(s[BR_MENU_SUBMODE_STASH] - 1); s[BR_PARTY_WINDOW_SHOWN] = 0; s[BR_MENU_SUBMODE_STASH] = 0;
    if (s[BR_MENU_SUBMODE] != 1) {
      for (int i = 0; i < 0x180; i++) s[BR_STRIP_FRAME + i] = (uint8_t)bsRom8(ROM_ITEM_FRAME_MAP + i);
      s[BR_ITEM_SCROLL_DRAWN] = 0xFF; s[BR_STRIP_UPLOAD_REQ]++;
    } else { s[0xA869] = 0; s[BR_TECH_STRIP_REDRAW_REQ]++; }
  }
  if (!s[BR_MENU_SUBMODE]) s[BR_CMD_HAND_REDRAW_REQ]++;
  h->handVis = 0; h->brkOn = 0;                                  // C1/15D0-15E3
}
// C1/1F8F-1F9B + the group handler: `$99C0` (the eligible list) and `$A62D` (the lit targets) FF-filled, then the list,
// and `$A62D[0] := $99C0[$9614]` for a single group (C1/1FF8's arity, law 6), the whole list for an all-targets group.
static void battlePcTargetPublish(uint8_t* s, const int* list, int n, int idx) {
  s[BR_TARGET_SELECT_SEAT] = s[BR_CURRENT_CHOOSER]; s[BR_TARGET_SELECT_SEAT + 1] = 0;                                 // C1/1F79 LDA $95D5 / TAX / STX $960F (16-bit X)
  s[BR_TARGET_HANDLER_OWNS] = 0;                                                        // C1/1F83 (a radius select may have left 80)
  // ...and the every-PC handler sets it again: C1/209A (groups 01 and 04) `LDA #80 / STA $960C`, so C1/15F4 `LDA
  // $960C / BMI` skips the navigation and its blip (C1/1602 / C1/1611). battle_target_select_pc_side.md,
  // "Source notes".
  { int g = s[BR_TARGET_GROUP] & 0x7F; if (g == 0x01 || g == 0x04) s[BR_TARGET_HANDLER_OWNS] = 0x80; }
  for (int i = 0; i < 12; i++) { s[BR_TARGET_CANDIDATES + i] = 0xFF; s[BR_TARGET_HIGHLIGHT + i] = 0xFF; }
  for (int i = 0; i < n; i++) s[BR_TARGET_CANDIDATES + i] = (uint8_t)list[i];
  if (battleGroupAll(s[BR_TARGET_GROUP])) { for (int i = 0; i < n; i++) s[BR_TARGET_HIGHLIGHT + i] = (uint8_t)list[i]; }
  else if (idx < n) s[BR_TARGET_HIGHLIGHT] = (uint8_t)list[idx];
  battleTargetLitFlag(s);                                               // C1/1F80 + C1/1FCC-1FD9
}
static int battlePcTargetTick(CtBattleHost* h, int caster, int dir) {
  uint8_t* s = h->mem;
  int list[3], n = battlePcTargetList(s, s[BR_TARGET_GROUP], caster, list);
  int idx = s[BR_TARGET_CURSOR];
  battlePcTargetPublish(s, list, n, idx);
  if (n == 0 || idx >= n) { battleTargetCancel(h); battleTrace(h, "target-autocancel"); return 0; }
  if (dir && !battleGroupAll(s[BR_TARGET_GROUP])) { s[BR_TARGET_HAND_MOVED]++; idx = ((idx + dir) % n + n) % n; s[BR_TARGET_CURSOR] = (uint8_t)idx; }   // C1/15FF / C1/160E
  battlePcTargetPublish(s, list, n, idx);
  h->itemTgtSel = list[idx];
  return 1;
}
// The opener's veto (C1/1379 techs / C1/14C5 items, after C1/1F79): an empty list leaves $9609 at 0 -- target-select
// never opens, the submenu stays, nothing is spent. Else the cursor starts at index 0 (the caster, or the lowest
// fallen seat for 03). Returns 1 when it opened.
static int battlePcTargetOpen(CtBattleHost* h, int caster) {
  uint8_t* s = h->mem;
  int list[3], n = battlePcTargetList(s, s[BR_TARGET_GROUP], caster, list);
  // C1/1F9D-1FB9, the builder's head on its first build: a group with bit 7 (Tonic and Aura 80, Lapis 81) swaps the
  // bottom window to the party's -- `$A86B := $95DB + 1` (the submenu to come back to), `STZ $95DB`, `$A6DF := FE`,
  // `INC $A09A`, C1/1C3A's frame base; the list is the same as without the bit. It runs before the veto (law 8).
  if ((s[BR_TARGET_GROUP] & 0x80) && !s[BR_MENU_SUBMODE_STASH]) {
    s[BR_MENU_SUBMODE_STASH] = (uint8_t)(s[BR_MENU_SUBMODE] + 1); s[BR_MENU_SUBMODE] = 0; s[BR_READY_HEAD_DRAWN] = 0xFE; s[BR_PARTY_WINDOW_SHOWN]++;
    battleHudChromeBase(s);                                     // C1/1FB9 JSR C1/1C3A
  }
  s[BR_TARGET_CURSOR] = 0;
  battlePcTargetPublish(s, list, n, 0);
  if (n == 0) { battleTrace(h, "target-veto"); return 0; }
  s[BR_TARGET_HAND_MOVED]++;                                                  // C1/1386 (tech) / C1/14D2 (item) INC $A4EE, with the open
  s[BR_TARGET_SELECT_OPEN] = 1; h->itemTgtSel = list[0];
  return 1;
}
static void battleCommitPcAction(CtBattleHost* h, int atk) {
  uint8_t* s = h->mem;
  // The action kind follows the target-select the confirm came from: a Tech/Item submenu ($95DB = 1/2) owns its
  // target-select, so its pend counts only while that submenu is open; a plain physical confirm has both flags
  // clear. This keeps a stale pend (a tech/item chosen, then B out of the select and the list) off a later attack.
  int techId = h->techOpen ? h->pendTechId : 0;          // battle_tech_slice.md sec. 2.6: the chosen tech (0 = physical)
  int itemId = h->itemOpen ? h->pendItemId : 0;          // battle_item_slice.md sec. 2.5: the chosen item (0 = none)
  int itemSlot = h->itemOpen ? h->pendItemSlot : -1;     //   the staging slot (for the consume DEC $1583, C1/1688)
  int tgt, slot, itemTgt = -1;
  if (itemId == 0 && techId > 0 && battleGroupPcSide(s[BR_TARGET_GROUP])) {   // --- a tech aimed at the PC side (Aura, Life ..)
    itemTgt = (h->itemTgtSel >= 0 && h->itemTgtSel < 3 && !(s[BR_PARTY_CHAR_ID + h->itemTgtSel] & 0x80)) ? h->itemTgtSel : atk;
    tgt = itemTgt; slot = -1;
  } else if (itemId > 0) {                                // --- item confirm: the target is a PC (heal), not an enemy
    // battle_items_nonhp.md sec. 0.5: the item heals/revives the PC chosen in the target-select (h->itemTgtSel),
    // not just the chooser; falls back to the chooser if the selection is gone. Not ported: all-party items
    // (Lapis 0x81). itemTgt = the PC combatant idx (== seat for PCs).
    itemTgt = (h->itemTgtSel >= 0 && h->itemTgtSel < 3 && !(s[BR_PARTY_CHAR_ID + h->itemTgtSel] & 0x80)) ? h->itemTgtSel : atk;
    tgt = itemTgt; slot = -1;
  } else if (techId > 0 && battleGroupCasterRadius(s[BR_TARGET_GROUP]) && s[BR_TARGET_HIGHLIGHT] >= 3 && s[BR_TARGET_HIGHLIGHT] < 11) {
    tgt  = s[BR_TARGET_HIGHLIGHT];                                     // C1/1703 `LDA $A62D / STA $93F1,X`: the set's first
    slot = tgt - 3;
  } else {
    tgt  = battleSelectedEnemy(s);                        // the cursor's target combatant at confirm ($9614, T3.3)
    slot = (tgt >= 3) ? (tgt - 3) : -1;                  // enemy slot (or -1 = degenerate no-enemy confirm)
  }
  if (s[BR_MENU_SUBMODE_STASH]) { s[BR_MENU_SUBMODE] = (uint8_t)(s[BR_MENU_SUBMODE_STASH] - 1); s[BR_MENU_SUBMODE_STASH] = 0; }   // C1/161A-1623: a stashed submenu back
  s[BR_TARGET_SELECT_OPEN] = 0;                                          // close target-select (DEC $9609, C1/1626)
  if (h->techOpen) { h->techOpen = 0; s[BR_MENU_SUBMODE] = 0; }   // sec. 2.6: the target confirm closes the Tech submenu
  if (h->itemOpen) { h->itemOpen = 0; s[BR_MENU_SUBMODE] = 0; }   // sec. 2.5: ...or the Item submenu ($95DB 2->0 at commit)
  // battle_item_slice.md sec. 2.5 (C1/1685-1688): the item is consumed at the confirm, on the battle staging copy
  // (DEC $1583,X), not at animate (unlike a tech's MP). The field's $2400/$2500 stay untouched all fight; the
  // merge-back at battle end (C1/B500) is handled elsewhere.
  if (itemId > 0 && itemSlot >= 0 && itemSlot < 0x100) {   // (any of the 256 records: C1/1685 has no bound. A `< 8` here left
                                                           //  the ninth item on -- the HyperEther of the ending route's e17 f40635 --
                                                           //  unspent and unmarked: 19 on the list where the cartridge showed 17)
    { int x = s[BR_ITEM_PICKED_REC_OFS] | (s[BR_ITEM_PICKED_REC_OFS + 1] << 8);              //   C1/1685-1688 `LDX $9F36 / DEC $1583,X`
      if (x < 0x500) s[BR_ITEM_STAGE + 3 + x]--; }
    s[BR_ITEM_SCROLL_DRAWN] = 0xFF;                                     //   C1/168B-168D: the list's next open redraws its arrows
    // (C1/1690-169B's `$80 = 40 / $84 = $9F35 / $82 = FF` go into the chooser's record below -- not seat 0's: a Revive
    // chosen by another seat left seat 0's marker for the victory's C1/B6D1 to refund, leg 135.)
    if (!s[BR_LIST_CURSOR_MEMORY]) {                                    //   C1/169D-16A5: with the item cursor memory off ($A0D5 =
      s[BR_ITEM_CURSOR] = 0; s[BR_ITEM_SCROLL] = 0;                      //   0) STZ $95E5 / STZ $95E6; with it on the list reopens
                                                         //   where it was
    }
  }
  h->pendTechId = 0; h->pendItemId = 0; h->pendItemSlot = -1;   // consume the pend (both submenus)
  if (techId > 0) {                                       // C1/163B-1683, the Tech branch of the confirm:
    // The hit set the selection showed. While the target select is open the group handler rebuilds $99C0 (and the
    // highlight $A62D) as the enemies move; the confirm closes the select and the table keeps its last build, written
    // here for the radius groups. The dispatch does not read it: its area pass C1/C586 rebuilds $99C0 from the
    // action's target (battleAreaC586, C1/C7A7 + C1/2701).
    { int grp = battleTechGroup(techId), set[11];
      if ((grp == 0x12 || grp == 0x1A) && tgt >= 3) {
        int n = battleBuildHitSet(h, grp, tgt, set, 11);
        for (int x = 0; x < 11; x++) s[BR_TARGET_CANDIDATES + x] = (uint8_t)(x < n ? set[x] : 0xFF);
      } }
    if (s[BR_LIST_CURSOR_MEMORY]) {                                      //   C1/1644-1656: the cursor memory, per seat
      s[BR_TECH_SCROLL_MEMORY + atk] = s[BR_TECH_SCROLL + atk]; s[BR_TECH_CURSOR_MEMORY + atk] = s[BR_TECH_CURSOR + atk]; s[BR_TECH_ID_MEMORY + atk] = s[BR_TECH_CURSOR_REC];
    }
    int pb = s[BR_TECH_CURSOR_REC + 4];                                   //   C1/165C-1683: the partners leave the queue with the
    if (pb != 0xFF) {                                     //   chooser (C1/174E for the low nibble, and the high one
      int ps[2] = { pb & 0x0F, (pb >> 4) & 0x0F };        //   unless it is F): `DEC $A6DE` if queued, `$A6D9 := FF`,
      for (int i = 0; i < 2; i++) {                       //   their queue record's bit 7 cleared ($93EE + CC/FAF0[p])
        int pp = ps[i];
        if (i == 1 && pp == 0x0F) break;
        if (pp > 2) continue;
        if (s[BR_READY_QUEUE + pp] != 0xFF && s[BR_READY_QUEUE_COUNT] > 0) s[BR_READY_QUEUE_COUNT]--;
        s[BR_READY_QUEUE + pp] = 0xFF;
        s[BR_CMD_RECORD + pp * 7] &= 0x7F;
      }
    }
  }
  // C1/16A8-16D4: unless the X shortcut chose ($A114), the chooser's command row goes into its cursor memory
  // (`$9916,X := $95DC,X`, X = $95D5) -- and with the cursor memory off ($A0D4 = 0, CC/E3A1) every seat's row and
  // memory are zeroed; then `STZ $A114 / $960E / $9614` (the next target select starts on the list's first entry).
  if (!s[BR_CMD_X_SHORTCUT]) {
    if (s[BR_CURRENT_CHOOSER] < 3) s[BR_CMD_CURSOR_SAVED + s[BR_CURRENT_CHOOSER]] = s[BR_CMD_CURSOR + s[BR_CURRENT_CHOOSER]];
    if (!s[BR_CMD_CURSOR_MEMORY]) for (int k = 0; k < 3; k++) { s[BR_CMD_CURSOR + k] = 0; s[BR_CMD_CURSOR_SAVED + k] = 0; }
  }
  s[BR_CMD_X_SHORTCUT] = 0; s[0x960E] = 0; s[BR_TARGET_CURSOR] = 0;
  s[BR_READY_HEAD_DRAWN] = 0xFE;                                       // C1/1716-171B: `STZ $95DB`, the next pass rebuilds
  battleQueueRemove(s, atk);                              // dequeue the confirming PC ($A6D9[atk]=FF, C1/1727)
  // C1/172A-1742: the new head is the lowest ready seat (a scan of $A6D9[0..2] from 0), else FF -- not the next one
  // after the chooser (battle_dual_triple_techs.md sec. 5).
  { int nh = -1; for (int k = 0; k < 3; k++) if (s[BR_READY_QUEUE + k] != 0xFF) { nh = k; break; }
    s[BR_READY_QUEUE_HEAD] = (nh >= 0) ? (uint8_t)nh : 0xFF;
    s[BR_CURRENT_CHOOSER] = (nh >= 0) ? (uint8_t)nh : 0xFF; }         // advance head/current ($A6DD/$95D5, C1/1732/1735)
  s[BR_TECH_LIST_BUILDING] = 0; s[BR_ATB_WAIT_FREEZE] = 0;                           // C1/1745 STZ $A862 / C1/1748 STZ $99E0 (the Wait gate drops)
  // C1/16DA-16F2 and C1/1713: the chooser's seat into the confirm FIFO at `$99D8`, its record's first byte from queued
  // (81) to confirmed (`AND #7F / ORA #40`: 41), `INC $99D8`.
  // The rest of the record, C1/16F5-1710: +1 = `$80 | $9F38,Y` (the command's class: 80 Att, C1/162E; 20 Tech, C1/167F;
  // 40 Item, C1/1690), +2 = `$9615`, +3 = `$A62D` (the target), +5 = `$82` (FF, or a tech's partners `$9EE7`), +6 = `$84`
  // (the tech `$9EE3`, the item `$9F35`; Att stores none, so its +6 is the byte `$84` held).
  if (itemId > 0) { s[0x80] = 0x40; s[0x84] = s[BR_ITEM_PICKED_ID]; s[0x82] = 0xFF; }
  else if (techId > 0) { s[0x82] = s[BR_TECH_CURSOR_REC + 4]; s[0x84] = s[BR_TECH_CURSOR_REC]; s[0x80] = 0x20; }
  else { s[0x80] = 0x80; s[0x82] = 0xFF; }
  s[BR_CONFIRM_FIFO + s[BR_CONFIRM_FIFO_DEPTH]] = (uint8_t)atk;
  { int r = 0x93EE + atk * 7;
    s[r] = (uint8_t)((s[r] & 0x7F) | 0x40);
    s[r + 1] = (uint8_t)(s[0x80] | s[BR_CMD_REC_KIND_BITS + atk]); s[r + 2] = s[BR_CMD_KIND_CHOSEN]; s[r + 3] = s[BR_TARGET_HIGHLIGHT];
    s[r + 5] = s[0x82]; s[r + 6] = s[0x84]; }
  s[BR_CONFIRM_FIFO_DEPTH]++;
  if (h->schedN < 3) { h->schedAtk[h->schedN] = atk; h->schedTgtSlot[h->schedN] = slot;
                       h->schedTech[h->schedN] = techId; h->schedItem[h->schedN] = itemId;
                       h->schedItemTgt[h->schedN] = itemTgt; h->schedVoid[h->schedN] = 0; h->schedN++; }   // sec. 2.6: carry tech/item id + PC target
  const char* ev = itemId ? "pc-commit-item" : techId ? "pc-commit-tech" : "pc-commit";
  battleTrace(h, ev);                                    // confirm registered (the action animates later)
  if (itemId) battleItemTrace(h, ev); else battleTechTrace(h, ev, atk);
}

// ---- Tech command (disasm/notes/battle_tech_slice.md) ----
// A tech's target group ($9EE4 -> $960D at confirm) and base flags ($9EE5, bit 7 = grey): CC:1ACB, two bytes per tech
// (0x75 techs; C1/C990, C1/C9BC `LDA $CC1ACC,X / AND #3F`, C1/C9C9 `LDA $CC1ACB,X` fill the record at $9EE3).
// Not ported: C1/C264 reads CC:1BB5[id] & 7F when the actor record's bit 6 is set. Unknown groups stay single-target.
int battleTechGroup(int techId) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || techId <= 0 || techId >= 0x75 || (long)ROM_TECH_TARGET_TBL + techId * 2 >= rl) return 0x01;
  return CtRomByte(rom, 0x400000L, (long)(ROM_TECH_TARGET_TBL + techId * 2));                  // C1/C9C9
}

// The band around a party member (C1/2191-21AC 0B, C1/21E4-2200 0D, C1/2228-2248 0C): `$9604 = 0`, `$9605 = caster`,
// `$9606 = primary`, `$9607 = 02`, `$9608 = sh`, JSR C1/25A3; the bytes are put back after (see the band groups below).
static int battleBandSet(CtBattleHost* h, int caster, int primary, int sh, int* out, int cap) {
  uint8_t* s = h->mem;
  uint8_t keep[5 + 12 + 12];
  memcpy(keep, s + BR_AREA_SIDE, 5); memcpy(keep + 5, s + BR_TARGET_CANDIDATES, 12); memcpy(keep + 17, s + BR_TARGET_HIGHLIGHT, 12);
  s[BR_AREA_SIDE] = 0; s[BR_AREA_ORIGIN] = (uint8_t)caster; s[BR_AREA_TARGET] = (uint8_t)primary;
  s[BR_AREA_SIZE] = 2; s[BR_AREA_FAR_EDGE] = (uint8_t)sh;
  battleAreaBand25A3(h);
  int n = 0;
  for (int x = 0; x < 11 && n < cap; x++)
    if (s[BR_TARGET_CANDIDATES + x] != 0xFF) out[n++] = s[BR_TARGET_CANDIDATES + x];
  memcpy(s + BR_AREA_SIDE, keep, 5); memcpy(s + BR_TARGET_CANDIDATES, keep + 5, 12); memcpy(s + BR_TARGET_HIGHLIGHT, keep + 17, 12);
  return n;
}
// The hit set of a dispatched action from its target group and primary victim (battle_multitarget.md sec. 2, 4b).
// Groups 0x12 / 0x1A are the radius set (C1/225F -> C1/2701, squared distance <= $9607 by CC/FB6F); the primary goes
// first (C1/27C0) and the loop skips it (C1/274D). Returns the count (>= 1, <= cap).
int battleBuildHitSet(CtBattleHost* h, int group, int primary, int* out, int cap) {
  uint8_t* s = h->mem;
  out[0] = primary;                                              // $99C0[0] = the centre/primary (C1/27C0)
  // All-enemies groups 0x08 / 0x0A (C1/1FF8 -> C1/20B6, range [3, 0x0B), $960C = 0x80): every alive enemy in
  // slot order (C1/2071 STA $99C1,Y). battle_multitarget_cursor.md sec. 2.
  if ((group == 0x08 || group == 0x0A) && cap > 0) {
    int n = 0;
    for (int slot = 0; slot < 8 && n < cap; slot++)
      if (s[BR_ENEMY_ALIVE_ID + slot] != 0xFF) out[n++] = 3 + slot;         // alive gate ($96F5/$9FF7, C1/2047-204F)
    if (n > 0) return n;
    out[0] = primary; return 1;                                  // degenerate (none alive): keep the primary
  }
  // Band groups 0B (Slash, C1/2169) and 0C (Flame Toss, C1/2203): a single-enemy cursor, then C1/25A3 and C1/27E8
  // (`$960C = 80`, $99C0 -> $A62D) light every enemy in the band. The renderer calls this every frame, so the band's
  // bytes are put back; the dispatch's own area pass (C1/C586, battleAreaC586) stages them. battle_multitarget.md.
  if ((group == 0x0B || group == 0x0C) && primary >= 3 && primary < 11 && s[BR_CURRENT_CHOOSER] < 3 && cap > 0) {
    // 2191-2238 ($960F = the chooser), 223B-2242 / 21A1-21A6, 2245 / 21A9 JSR C1/25A3
    int n = battleBandSet(h, s[BR_CURRENT_CHOOSER], primary, group == 0x0C, out, cap);
    if (n > 0) return n;
    out[0] = primary; return 1;
  }
  if ((group & 0x7F) == 0x01 && cap > 0) {                      // C1/C1DD group 01: every seat whose $AEFF is not FF,
    int n = 0;                                                   //   in seat order (not the cursor's caster-first list)
    for (int seat = 0; seat < 3 && n < cap; seat++)
      if (s[BR_ROSTER_ID + seat] != 0xFF) out[n++] = seat;
    if (n > 0) return n;
    out[0] = primary; return 1;
  }
  if ((group != 0x12 && group != 0x1A) || primary < 3 || primary >= 11 || !h->mvInited) return 1;  // single-target
  int rad2 = (group == 0x1A) ? 0x19 : 0x09;                     // $9607 radius^2 (C1/2291-229B: 0x1A->0x19 else 0x09)
  int cx = BT_LIVEX(h, primary) >> 4, cy = BT_LIVEY(h, primary) >> 4;   // centre coords, scaled >>4 (C1/2705 -> C1/011A)
  int n = 1;
  for (int slot = 0; slot < 8; slot++) {                        // ROM scans the enemy side [3, 0x0B) (C1/271A-2722)
    int cmb = 3 + slot;
    if (cmb == primary) continue;                               // exclude the centre (C1/274D CPX $92 BEQ skip)
    if (s[BR_ENEMY_ALIVE_ID + slot] == 0xFF) continue;                     // alive only ($9FF7/$96F5 gates, C1/2739-2741)
    int dx = (BT_LIVEX(h, cmb) >> 4) - cx, dy = (BT_LIVEY(h, cmb) >> 4) - cy;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;                                       // 16-bit abs of each delta (C1/276E / C1/277B)
    if (dx > 15 || dy > 15) continue;                           // CC/FB6F valid index range 0..15 (squares table)
    if (dx * dx + dy * dy <= rad2 && n < cap) out[n++] = cmb;   // FB6F[dx]+FB6F[dy] <= radius^2 (C1/2787-279C)
  }
  return n;
}
// The target cursor's renderer builds the same set as the dispatch: the ROM's highlight table $A62D is the $99C0
// the group handler built.
int CtBattleHitSet(CtBattleHost* h, int group, int primary, int* out, int cap) {
  if (!h || !out || cap <= 0) return 0;
  return battleBuildHitSet(h, group, primary, out, cap);
}
// The target hand's actors, C1/1979's `$A62D` (battle_multitarget_cursor.md sec. 2), shared by the menu pass's rebuild
// (battleMenuPassTail) and the renderer (fight_figures.c battleTargetCursorRender): a PC-side group (C1/1FF8) and a
// radius around a party member use the published $A62D; any other group the hit set (`$960C = 80`) or the cursor entry.
int CtBattleTargetHandSet(CtBattleHost* h, const uint8_t* mem, int* set, int cap) {
  if (!h || !mem || !set || cap <= 0) return 0;
  int group = mem[BR_TARGET_GROUP], n = 0;
  if (battleGroupPcSide(group)) {
    for (int i = 0; i < 3 && i < cap && mem[BR_TARGET_HIGHLIGHT + i] < 3; i++) set[n++] = mem[BR_TARGET_HIGHLIGHT + i];
  } else if (battleGroupCasterRadius(group)) {
    for (int i = 0; i < 11 && i < cap && mem[BR_TARGET_HIGHLIGHT + i] >= 3 && mem[BR_TARGET_HIGHLIGHT + i] < 11; i++) set[n++] = mem[BR_TARGET_HIGHLIGHT + i];
  } else {
    int cur = CtBattleEnemyCursor(mem);                          // `$99C0[$9614]`: $9614 indexes the select's list
    if (cur < 0) return 0;                                        // past the list's end -> nothing
    n = CtBattleHitSet(h, group & 0x7F, cur, set, cap);
  }
  return n;
}
// The per-actor cursor offset $9708,cmb / $9713,cmb (battle_multitarget_cursor.md sec. 1): PCs load (0x00, 0xF0) at
// CC/E3C7 / CC/E3CA, an enemy bytes +1/+2 of its graphics record E4/F604 + id*10 (CC/EBB0 / CC/EBB7).
// Returns 0 if the ROM record is unavailable (the caller draws nothing).
#define ROM_ENEMY_GFXREC 0x24F604u   /* E4/F604 + id*10 (flat file offset) */
int CtBattleCursorOfs(const CtBattleHost* h, int cmb, int* dx, int* dy) {
  if (!h || cmb < 0 || cmb >= 11 || !dx || !dy) return 0;
  if (cmb < 3) { *dx = 0; *dy = -16; return 1; }                 // PC: CC/E3C7 STZ / CC/E3CA #F0 = (0,-16)
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  int id = h->mem[battleBlock(cmb) + 0];
  long off = (long)ROM_ENEMY_GFXREC + (long)id * 10;
  if (!rom || off + 2 >= romLen) return 0;                       // no ROM -> documented absent-render boundary
  *dx = battleS8(CtRomByte(rom, 0x400000L, (long)(off + 1))); *dy = battleS8(CtRomByte(rom, 0x400000L, (long)(off + 2)));
  return 1;
}

// ---- Tech records, list and menu: singles, duals, the triple (disasm/notes/battle_dual_triple_techs.md) ----
// The ROM builds every seat's records once at the battle's boot (C1/FB5D, areas FD/A84F = $1A80 / $1B0C / $1B98, 20
// slots x 7 bytes) and the display lists from them (CC/E755: $94D0 / $9551, counts $A02A[seat]); the menu only moves a
// cursor over a seat's list, greys the three visible rows and copies the record under the cursor into $9EE3-9.
#define ROM_TECH_SINGLES  0x3DA89Du   /* FD/A89D[char] = 01 09 11 19 21 29 31 39 (the singles' first id) */
static int battleTechListBase(const uint8_t* rom, int seat) { return rom ? CtRomByte(rom, 0x400000L, (long)(ROM_TECH_LISTBASE + seat)) : seat * 0x14; }
static int battleTechRecBase(const uint8_t* rom, int seat) {
  int o = rom ? (CtRomByte(rom, 0x400000L, (long)(ROM_TECH_RECOFS + seat * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_TECH_RECOFS + seat * 2 + 1)) << 8)) : seat * 0x8C;
  return 0x1A80 + o;
}
// C1/CBF6: the accessory's cost scaling -- A2 ceil(c/2), A3 ceil(ceil(c/2)/2) (`LSR / ADC #00` twice).
int battleTechCostScale(int acc, int c) {
  if (acc == 0xA2) return (c >> 1) + (c & 1);
  if (acc == 0xA3) { int t = (c >> 1) + (c & 1); return (t >> 1) + (t & 1); }
  return c;
}
// C1/CB93: the participants $B2EA/$B2EB/$B2EC = CC/249F[(CC/1BEB[id*11] & 7F) * 3 + 0/1/2] (char ids, FF none).
void battleTechParticipants(uint8_t* s, const uint8_t* rom, int id) {
  int grp = CtRomByte(rom, 0x400000L, (long)(ROM_TECH_META + (unsigned)id * 11)) & 0x7F;
  for (int k = 0; k < 3; k++) s[BR_TECH_PARTICIPANTS + k] = CtRomByte(rom, 0x400000L, (long)(ROM_TECH_PARTICIPANTS + grp * 3 + k));
}
// C1/CB48 / CB61 / CB7A: participant k's cost CC/253B[CC/1BF0[id*11 + k] & 7F].
int battleTechCostK(const uint8_t* rom, int id, int k) {
  return CtRomByte(rom, 0x400000L, (long)(ROM_TECH_MP_TBL + (CtRomByte(rom, 0x400000L, (long)(ROM_TECH_META + (unsigned)id * 11 + 5 + k)) & 0x7F)));
}
// C1/CBC3 / CC0B / CC3E: the cost stored by the participant's seat ($B1BE[char]: 0 -> +3 with $B3BA, 1 -> +5 with
// $B3BB, else +6 with $B3BC), scaled by that seat's accessory.
static void battleTechRecMp(uint8_t* s, int rec, int ch, int cost) {
  int seat = s[BR_CHAR_SEAT + ch];
  if (seat == 0)      s[rec + 3] = (uint8_t)battleTechCostScale(s[BR_SEAT_ACCESSORY], cost);
  else if (seat == 1) s[rec + 5] = (uint8_t)battleTechCostScale(s[BR_SEAT_ACCESSORY + 1], cost);
  else                s[rec + 6] = (uint8_t)battleTechCostScale(s[BR_SEAT_ACCESSORY + 2], cost);
}
static void battleTechRecHead(uint8_t* s, const uint8_t* rom, int rec, int id) {
  s[rec + 2] = (uint8_t)(CtRomByte(rom, 0x400000L, (long)(ROM_TECH_TARGET_TBL + id * 2 + 1)) & 0x3F);   // C1/C9BC CC/1ACC & 3F
  s[rec + 1] = CtRomByte(rom, 0x400000L, (long)(ROM_TECH_TARGET_TBL + id * 2));                        // C1/C9C9 CC/1ACB
  s[rec + 0] = (uint8_t)id;
  s[rec + 3] = s[rec + 5] = s[rec + 6] = 0xFF;
}
static int battleTechSeatOf(const uint8_t* s, int ch) { return (ch == 0xFF) ? 0xFF : s[BR_CHAR_SEAT + (ch & 0x7F)]; }
// C1/FB5D (C1/C96A singles, C1/CA1A duals, C1/CCCB the triple) after FD/AD09's FF fill, then CC/E755's lists.
void battleTechBootRecords(CtBattleHost* h) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  if (!rom) return;
  memset(s + BR_TECH_RECORDS, 0xFF, 0x1A4);                       // FD/AD09: $1A80..$1C23 := FF
  for (int seat = 0; seat < 3; seat++) {
    if (s[BR_ROSTER_ID + seat] == 0xFF) continue;                       // C96A / CA29 / CCDA: an absent seat, no records
    int ch = s[BR_ROSTER_ID + seat], base = battleTechRecBase(rom, seat);
    // C1/C96A singles: ids FD/A89D[char] .. FD/A89E[char]; the learned bits $2837+char MSB first; the record pointer
    // moves 7 for every id, learned or not.
    { int id = CtRomByte(rom, 0x400000L, (long)(ROM_TECH_SINGLES + ch)), end = CtRomByte(rom, 0x400000L, (long)(ROM_TECH_SINGLES + ch + 1)), bits = s[BR_TECH_LEARNED_BITS + ch], rec = base;
      for (; id < end; id++, rec += 7, bits = (bits << 1) & 0xFF) {
        if (!(bits & 0x80)) continue;                             // C9AE-C9B2
        battleTechParticipants(s, rom, id);                       // C9B6
        battleTechRecHead(s, rom, rec, id);                       // C9B9-C9E3
        battleTechRecMp(s, rec, s[BR_TECH_PARTICIPANTS], battleTechCostK(rom, id, 0));   // C9E7-C9F1
        s[rec + 4] = 0xFF;                                        // C9F4-C9F8
      } }
    // C1/CA1A duals: ids 39..65, the learned bits $283E + pair, bits 7/6/5; a record when both participants are
    // present ($B1BE bit 7 clear) and this seat is one of them; packed from +0x46, six at most (CAFD-CB03).
    { int rec = base + 0x46, n = 0, pair = 0, sub = 0, bits = s[BR_COMBO_LEARNED_BITS];
      for (int id = 0x39; id < 0x66; id++) {
        if (bits & 0x80) {
          battleTechParticipants(s, rom, id);
          int sa = battleTechSeatOf(s, s[BR_TECH_PARTICIPANTS]), sb = battleTechSeatOf(s, s[BR_TECH_PARTICIPANTS + 1]);
          if (s[BR_TECH_PARTICIPANTS] != 0xFF && !(sa & 0x80) && s[BR_TECH_PARTICIPANTS + 1] != 0xFF && !(sb & 0x80) && (sa == seat || sb == seat)) {
            battleTechRecHead(s, rom, rec, id);                   // CA9B-CAC5
            battleTechRecMp(s, rec, s[BR_TECH_PARTICIPANTS], battleTechCostK(rom, id, 0));   // CAC9-CAD3
            battleTechRecMp(s, rec, s[BR_TECH_PARTICIPANTS + 1], battleTechCostK(rom, id, 1));   // CAD7-CAE1
            s[rec + 4] = (uint8_t)(0xF0 | ((sb == seat) ? sa : sb));           // CAE4-CAFA
            if (++n >= 6) break;                                  // CAFD-CB03 (the loop's RTS)
            rec += 7;
          }
        }
        bits = (bits << 1) & 0xFF;                                // CB12-CB15
        if (++sub >= 3) { sub = 0; bits = s[BR_COMBO_LEARNED_BITS + (++pair)]; } // CB19-CB2B
      } }
    // C1/CCCB the triple: ids 66..74, learned = bit 7 of $284D + (id - 66); all three present (this seat need not be
    // one of them); the first that qualifies, at +0x7E, and no other (CDCE BRA RTS).
    { int rec = base + 0x7E;
      for (int id = 0x66; id < 0x75; id++) {
        if (!(s[BR_COMBO_LEARNED_BITS + 0xF + (id - 0x66)] & 0x80)) continue;
        battleTechParticipants(s, rom, id);
        int sa = battleTechSeatOf(s, s[BR_TECH_PARTICIPANTS]), sb = battleTechSeatOf(s, s[BR_TECH_PARTICIPANTS + 1]), sc = battleTechSeatOf(s, s[BR_TECH_PARTICIPANTS + 2]);
        if (s[BR_TECH_PARTICIPANTS] == 0xFF || (sa & 0x80) || s[BR_TECH_PARTICIPANTS + 1] == 0xFF || (sb & 0x80) || s[BR_TECH_PARTICIPANTS + 2] == 0xFF || (sc & 0x80)) continue;
        battleTechRecHead(s, rom, rec, id);                       // CD47-CD70
        battleTechRecMp(s, rec, s[BR_TECH_PARTICIPANTS], battleTechCostK(rom, id, 0));
        battleTechRecMp(s, rec, s[BR_TECH_PARTICIPANTS + 1], battleTechCostK(rom, id, 1));
        battleTechRecMp(s, rec, s[BR_TECH_PARTICIPANTS + 2], battleTechCostK(rom, id, 2));
        int hi = (sc == seat) ? sa : sc, lo = (sb == seat) ? sa : sb;   // CD9D-CDC7
        s[rec + 4] = (uint8_t)((hi << 4) | lo);
        break;
      } }
  }
  // CC/E755: the flags, then the three passes (singles, FC + duals, FD + the triple) into each seat's 20 entries.
  // $94D0..$95D1 were FF-filled by CC/E345; $9F25/$9F28 only ever get a 1 here (the battle boot's clears zero them).
  memset(s + BR_TECH_LIST, 0xFF, 0x102);                          // CC/E342-E349
  for (int seat = 0; seat < 3; seat++) { s[BR_SEAT_HAS_DOUBLE + seat] = 0; s[BR_SEAT_HAS_TRIPLE + seat] = 0; }
  for (int seat = 2; seat >= 0; seat--) {                         // CE755-CE77E
    int base = battleTechRecBase(rom, seat);
    if (!(s[base + 0x46] & 0x80)) s[BR_SEAT_HAS_DOUBLE + seat] = 1;
    if (!(s[base + 0x7E] & 0x80)) s[BR_SEAT_HAS_TRIPLE + seat] = 1;
  }
  int y[3];
  for (int seat = 0; seat < 3; seat++) {                          // CE786-CE7EA: singles, then FC
    int base = battleTechRecBase(rom, seat); y[seat] = battleTechListBase(rom, seat);
    for (int slot = 0; slot < 8; slot++)
      if (s[base + slot * 7] != 0xFF) { s[BR_TECH_LIST + y[seat]] = s[base + slot * 7]; s[BR_TECH_LIST_SLOT + y[seat]] = (uint8_t)slot; y[seat]++; }
    if (s[BR_SEAT_HAS_DOUBLE + seat]) s[BR_TECH_LIST + y[seat]++] = 0xFC;
  }
  for (int seat = 0; seat < 3; seat++) {                          // CE7F2-CE860: the duals, then FD
    int base = battleTechRecBase(rom, seat);
    for (int slot = 0x0A; slot < 0x10; slot++)
      if (s[base + slot * 7] != 0xFF) { s[BR_TECH_LIST + y[seat]] = s[base + slot * 7]; s[BR_TECH_LIST_SLOT + y[seat]] = (uint8_t)slot; y[seat]++; }
    if (s[BR_SEAT_HAS_TRIPLE + seat]) s[BR_TECH_LIST + y[seat]++] = 0xFD;
  }
  for (int seat = 0; seat < 3; seat++) {                          // CE869-CE8A8: the triple
    if (!s[BR_SEAT_HAS_TRIPLE + seat]) continue;
    int base = battleTechRecBase(rom, seat);
    s[BR_TECH_LIST + y[seat]] = s[base + 0x7E];
    if (!(s[base + 0x7E] & 0x80)) s[BR_TECH_LIST_SLOT + y[seat]] = 0x12;
  }
  for (int seat = 2; seat >= 0; seat--) {                         // CE8AA-CE8D0: $A02A, headers included, 0x14 at most
    int b = battleTechListBase(rom, seat), n = 0;
    while (n < 0x14 && s[BR_TECH_LIST + b + n] != 0xFF) n++;
    s[BR_TECH_LIST_COUNT + seat] = (uint8_t)n;
  }
  s[BR_CMD_CURSOR_SAVED] = s[BR_CMD_CURSOR_SAVED + 1] = s[BR_CMD_CURSOR_SAVED + 2] = 0;                          // (CF/FB92-FB9C cleared $2D00..$ACEB before the setup)
  for (int seat = 2; seat >= 0; seat--) {                         // CE8D2-CE920: the cursor memory per character
    if (s[BR_PARTY_CHAR_ID + seat] & 0x80) continue;
    int yy = (s[BR_PARTY_CHAR_ID + seat] & 0x7F) * 4;
    if (s[BR_CMD_CURSOR_MEMORY]) s[BR_CMD_CURSOR_SAVED + seat] = s[BR_CHAR_CMD_CURSOR_MEMORY + yy];
    if (!s[BR_LIST_CURSOR_MEMORY]) continue;
    s[BR_TECH_ID_MEMORY + seat] = s[BR_CHAR_TECH_MEMORY_ID + yy];
    s[BR_TECH_CURSOR_MEMORY + seat] = s[BR_CHAR_TECH_CURSOR_MEMORY + yy];
    s[BR_TECH_SCROLL_MEMORY + seat] = s[BR_CHAR_TECH_SCROLL_MEMORY + yy];
    int x = (s[BR_TECH_SCROLL_MEMORY + seat] + s[BR_TECH_CURSOR_MEMORY + seat] + battleTechListBase(rom, seat)) & 0xFF;
    if (s[BR_CHAR_TECH_MEMORY_ID + yy] != s[BR_TECH_LIST + x]) { s[BR_TECH_CURSOR_MEMORY + seat] = 0; s[BR_TECH_SCROLL_MEMORY + seat] = 0; }   // CE90E-CE91B
  }
  if (s[BR_LIST_CURSOR_MEMORY]) { s[BR_ITEM_SCROLL] = s[BR_ITEM_SCROLL_KEPT]; s[BR_ITEM_CURSOR] = s[BR_ITEM_CURSOR_KEPT]; }  // CE922-CE930
  for (int i = 0; i < 15; i++) s[BR_PC_STAGE_REC_COPY + i] = s[BR_PC_STAGE_REC + i];     // CE933-CE93C
  // CE941-CE978 (Y = 0..2, X += 5), every seat, present or not: $1D0C,Y / $1D23,Y from $96A4-$96A7,X (CE944-CE95D),
  // $1D7F,Y := 0F (CE960), $A4DC,Y := $96A8,X (CE965), $96DB,Y := 0 (CE96B). $1D0C..$1D7F are not written here: the
  // port keeps a combatant's $1D0C/$1D23 in h->mvLiveX/Y (battleMoveInit). battle_boot.md, "Source notes".
  for (int y = 0, x = 0; y < 3; y++, x += 5) {
    s[BR_BOOT_POSE + y] = s[BR_PC_STAGE_REC_COPY + 4 + x];                                 // CE965-CE968
    s[BR_COMBATANT_FACING + y] = 0;                                             // CE96B-CE96C
  }
}
// C1/12BC -- open the list: `$9EE7 = FF`, `STZ $A09A / $A099`, C1/0AD3's validity mask $1CDB[0..19] (0 for a header
// or an empty entry FB..FF, 1 for a tech) of the chooser's list, `$9615 = 1`, `$95DB = 1`, `STZ $A869`, `INC $A86A`.
// The cursor $95DF,seat and the scroll $95EB,seat are not reset.
static void battleTechOpen(CtBattleHost* h, int seat) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  s[BR_TECH_CURSOR_REC + 4] = 0xFF; s[BR_PARTY_WINDOW_SHOWN] = 0; s[BR_TECH_ROWS_READY] = 0;
  int b = battleTechListBase(rom, seat);
  for (int i = 0; i < 20; i++) { int v = s[BR_TECH_LIST + b + i]; s[BR_TECH_ROW_SELECTABLE + i] = (uint8_t)((v >= 0xFB) ? 0 : 1); }
  s[BR_CMD_KIND_CHOSEN] = 1; s[BR_MENU_SUBMODE] = 1; s[0xA869] = 0; s[BR_TECH_STRIP_REDRAW_REQ]++;
  h->techOpen = 1;
}
// C1/103E -- a partner seat is unavailable when it is not in the ready queue ($A6D9 bit 7) or its queue entry's $A0D1
// (the tech lock) is set.
static int battleTechPartnerOff(const uint8_t* s, int p) {
  if (p < 0 || p > 2) return 1;
  int q = s[BR_READY_QUEUE + p];
  if (q & 0x80) return 1;
  return s[BR_SEAT_LOCKED + q] != 0;
}
// C1/0EE1 -- the grey pass over the chooser's three visible rows: sets (C1:100B) or clears (C1:0FFB) each record's +2
// bit 7, then `$A099 = 1` (C1:103D); returns the rows' greys in *rowGrey. With `strip` (the pass head's run, C1/0C40)
// each row's attribute `$94` also goes into the list's image (C1/100F-1029). battle_dual_triple_techs.md.
void battleTechGreyPass(CtBattleHost* h, int seat, int* rowGrey, int strip) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int mp[3];
  for (int k = 0; k < 3; k++) mp[k] = s[BR_COMBATANT_BLOCK + 7 + k * 0x80] | (s[BR_COMBATANT_BLOCK + 8 + k * 0x80] << 8);
  int base = battleTechListBase(rom, seat) + s[BR_TECH_SCROLL + seat];
  for (int r = 0; r < 3; r++) {
    int grey = 0, e = s[BR_TECH_LIST + ((base + r) & 0xFF)];
    if ((e & 0xF0) == 0xF0) {                                     // a header
      if (e == 0xFC) grey = s[BR_READY_QUEUE_COUNT] < 2;
      else if (e == 0xFD) grey = s[BR_READY_QUEUE_COUNT] < 3;
    } else {
      int slot = s[BR_TECH_LIST_SLOT + ((base + r) & 0xFF)];
      if (slot != 0xFF) {
        int rec = battleTechRecBase(rom, seat) + slot * 7;
        if (s[rec + 3] != 0xFF && mp[0] < s[rec + 3]) grey = 1;   // C1/0F7E
        if (s[rec + 5] != 0xFF && mp[1] < s[rec + 5]) grey = 1;
        if (s[rec + 6] != 0xFF && mp[2] < s[rec + 6]) grey = 1;
        if (s[rec + 4] != 0xFF) {
          if (battleTechPartnerOff(s, s[rec + 4] & 0x0F)) grey = 1;
          if ((s[rec + 4] & 0xF0) != 0xF0 && battleTechPartnerOff(s, s[rec + 4] >> 4)) grey = 1;
        }
        if (s[BR_SEAT_LOCKED + seat]) grey = 1;
        if (s[rec] == 0x74 && s[BR_PC_WEAPON + s[BR_FROG_SEAT_X5]] != 0x42) grey = 1;   // C1/0FE3-0FEF
        if (grey) s[rec + 2] |= 0x80; else s[rec + 2] &= 0x7F;    // C1:100B / C1:0FFB
      }
    }
    if (rowGrey) rowGrey[r] = grey;
    if (strip) {                                                  // C1/100F-1029: `LDX $84 / LDY #0012 / STA $A6E2,X`, the same
      int o = bsRom16(ROM_TECH_ROW_TEXT_POS + r * 2);                 //   at $A722,X; $84 = CC/F39B[r] (C1/0F28-0F36)
      uint8_t at = grey ? 0x2D : 0x29;                            //   ($94: 29 at C1/0F38, 2D for a grey row C1/0F62 / 100B)
      for (int i = 0; i < 0x12; i++) { BS_W(s, BR_TECH_LIST_TEXT_POSTED + 1 + o + 2 * i, at); BS_W(s, BR_TECH_LIST_TEXT_POSTED + 0x41 + o + 2 * i, at); }
    }
  }
  s[BR_TECH_ROWS_READY] = 1;                                                  // C1:103D
}
// C1/0D4D -- the resolver: the entry under the cursor (CC/F38C[seat] + $95EB,seat + $95DF,seat); a header or an empty
// entry makes $9EE3-9 FF, a tech copies its 7-byte record.
void battleTechResolve(CtBattleHost* h, int seat) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  int x = (battleTechListBase(rom, seat) + s[BR_TECH_SCROLL + seat] + s[BR_TECH_CURSOR + seat]) & 0xFF;
  int slot = s[BR_TECH_LIST_SLOT + x];
  if (slot == 0xFF) { for (int i = 0; i < 7; i++) s[BR_TECH_CURSOR_REC + i] = 0xFF; s[BR_TECH_LIST_TEXT_POSTED + 0xFA] = s[BR_TECH_LIST_TEXT_POSTED + 0xFC] = 0xFF; return; }
  int rec = battleTechRecBase(rom, seat) + slot * 7;
  for (int i = 0; i < 7; i++) s[BR_TECH_CURSOR_REC + i] = s[rec + i];
}
// C1/13F4 Down / C1/13AD Up over the list: `$80 = $95EB + $95DF` steps past the headers ($1CDB = 0) and stops at the
// count $A02A (down) or below 0 (up) without moving; the cursor never passes row 2 -- the window scrolls instead.
static void battleTechNav(CtBattleHost* h, int seat, int dir) {
  uint8_t* s = h->mem;
  int cur = s[BR_TECH_CURSOR + seat], scr = s[BR_TECH_SCROLL + seat], at = scr + cur, steps = 0;
  if (dir > 0) {
    do { steps++; at++; if (at >= s[BR_TECH_LIST_COUNT + seat]) return; } while (!s[BR_TECH_ROW_SELECTABLE + at]);   // C1/13F4-1417
    int c = cur + steps;
    while (c >= 3) { scr++; c--; }                                // C1/1418-1433
    s[BR_TECH_CURSOR + seat] = (uint8_t)c; s[BR_TECH_SCROLL + seat] = (uint8_t)scr;
  } else if (dir < 0) {
    do { steps++; at--; if (at < 0) return; } while (!s[BR_TECH_ROW_SELECTABLE + at]);                    // C1/13AD-13C4
    int c = cur - steps;
    if (c < 0 && scr == 0) return;
    while (c < 0) { scr--; c++; }
    s[BR_TECH_CURSOR + seat] = (uint8_t)c; s[BR_TECH_SCROLL + seat] = (uint8_t)scr;
  }
}

// The enemy side of C1/1F79, the target select's group handler (disasm/notes/battle_target_nav_order.md sec. 2): run at
// the select's open (C1/12B0 Att, C1/1369 tech) and first on every pass (C1/1561). `$9614` indexes the list
// (battleEnemyList), not an enemy slot; no entry lit (C1/1FCC-1FD9) -> `$9613 = FF`.
static int battleEnemyGroupStep(const uint8_t* s, uint8_t ef, const char** site) {
  int g = s[BR_TARGET_GROUP] & 0x7F;
  if (g >= 0x21) g = 0x20;                                       // C1/1FC1-1FC5
  int fwd = (ef & 0x09) != 0, back = !fwd && (ef & 0x06);
  if (!fwd && !back) return 0;
  switch (g) {
    case 0x0B: *site = fwd ? "217A" : "2188"; return 1;          // C1/2174-218B: both C1/27FA
    case 0x0D: *site = fwd ? "21C0" : "21CE"; return 1;          // C1/21BA-21D1
    case 0x0C: *site = fwd ? "2214" : "2222"; return 1;          // C1/220E-2225
    case 0x12: case 0x1A: *site = fwd ? "226B" : "2279"; return fwd ? 1 : -1;   // C1/2265-227C: 27FA / 2814
    case 0x0F: *site = fwd ? "2301" : "230F"; return fwd ? 1 : -1;              // C1/22FB-2312
  }
  return 0;
}
static int battleEnemyGroupHandled(int grp) {
  int g = grp & 0x7F;
  return g == 0x07 || g == 0x08 || g == 0x0A || (g >= 0x0B && g <= 0x0D) || g == 0x0F || g == 0x12 || g == 0x1A;
}
static void battleEnemyTargetPass(CtBattleHost* h, int step) {
  uint8_t* s = h->mem;
  int g = s[BR_TARGET_GROUP] & 0x7F;
  if (!battleEnemyGroupHandled(g)) { battleSelectOneHand(s); return; }   // (C1/1F86 and the handler's own count)
  int list[8], n = battleEnemyList(s, list);                     // C1/20A9 -> C1/2045 + C1/27C5
  if (step) battleTargetNav(s, step);                            // C1/27FA / C1/2814 (C1/282D: an entry at all)
  int cur = s[BR_TARGET_CURSOR] < n ? list[s[BR_TARGET_CURSOR]] : 0xFF;              // `$99C0[$9614]` (FF past the list's end)
  int set[11], m = 0, all = 1;
  if (g == 0x07) { all = 0; }
  else if (g == 0x08 || g == 0x0A) { for (int i = 0; i < n; i++) set[m++] = list[i]; }
  else if (cur == 0xFF) { m = 0; }
  else if (g == 0x0B || g == 0x0C) m = battleBandSet(h, s[BR_CURRENT_CHOOSER], cur, g == 0x0C, set, 11);   // C1/2191 / C1/222B
  else if (g == 0x0D) {                                          // C1/21D4-21E3: the seat holding char 03
    int c = 0;
    while (c < 3 && s[BR_PARTY_CHAR_ID + c] != 0x03) c++;
    if (c < 3) m = battleBandSet(h, c, cur, 0, set, 11); else all = 0;
  } else if (g == 0x12 || g == 0x1A) {                           // C1/227F-22A1
    s[BR_AREA_SIDE] = 0; s[BR_AREA_ORIGIN] = (uint8_t)cur; s[BR_AREA_SIZE] = (uint8_t)(g == 0x1A ? 0x19 : 0x09);
    m = battleBuildHitSet(h, g, cur, set, 11);
  } else if (g == 0x0F && h->mvInited) {                         // C1/2315-2325 -> C1/2332
    s[BR_AREA_SIDE] = 0; s[BR_AREA_ORIGIN] = (uint8_t)cur;
    int y = BT_LIVEY(h, cur) & 0xFF, lo = y >= 0x20 ? y - 0x20 : 0, hi = y + 0x20 <= 0xFF ? y + 0x20 : 0xFF;
    set[m++] = cur;                                              // C1/239E `LDA $88 / STA $99C0`
    for (int i = 0; i < n; i++) {
      int yy = BT_LIVEY(h, list[i]) & 0xFF;
      if (list[i] != cur && yy >= lo && yy <= hi) set[m++] = list[i];   // C1/236B-2392
    }
  }
  s[BR_TARGET_HANDLER_OWNS] = (uint8_t)((g == 0x07) ? 0 : 0x80);                 // C1/1F83; C1/20BE / C1/216F / C1/27E8
  for (int i = 0; i < 12; i++) { s[BR_TARGET_CANDIDATES + i] = 0xFF; s[BR_TARGET_HIGHLIGHT + i] = 0xFF; }   // C1/1F8F-1F9B
  if (!all) {                                                    // the list, and the cursor's entry lit (C1/207E)
    for (int i = 0; i < n; i++) s[BR_TARGET_CANDIDATES + i] = (uint8_t)list[i];
    s[BR_TARGET_HIGHLIGHT] = (uint8_t)cur;
  } else {                                                       // the set, all of it lit (C1/27E8)
    for (int i = 0; i < m && i < 11; i++) { s[BR_TARGET_CANDIDATES + i] = (uint8_t)set[i]; s[BR_TARGET_HIGHLIGHT + i] = (uint8_t)set[i]; }
  }
  battleTargetLitFlag(s);                                        // C1/1F80 + C1/1FCC-1FD9
}
// The pass's own walk (C1/15F9 -> C1/176C / C1/1786) also lights the entry it lands on: `STA $A62D`. A group whose
// handler set `$960C = 80` takes no walk (C1/15F4); the groups the port has no handler for (02 / 05 / 06 one entry,
// 09 / 18 `$960C = 80`) have none to take either.
static void battleEnemyTargetWalk(CtBattleHost* h, int dir) {
  uint8_t* s = h->mem;
  if (!battleEnemyGroupHandled(s[BR_TARGET_GROUP]) || (s[BR_TARGET_HANDLER_OWNS] & 0x80)) return;
  battleTargetNav(s, dir);
  int t = battleEnemyCursor(s);
  if (t >= 0) s[BR_TARGET_HIGHLIGHT] = (uint8_t)t;
}
// C1/1564: the pass's handler found nothing to light (`$9613` FF) -> C1/1569 `STZ $9614` and C1/1577's cancel tail,
// before B, A or the walk. Returns 1 when it cancelled.
static int battleEnemyTargetEmpty(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!battleEnemyGroupHandled(s[BR_TARGET_GROUP]) || !(s[BR_TARGET_NONE_LIT] & 0x80)) return 0;
  battleTargetCancel(h);
  battleTrace(h, "target-autocancel");
  return 1;
}
// The Tech submenu (battle_tech_slice.md sec. 2.3-2.6), shared by step F (tick edges) and the frozen menu pass (raw
// edges), like battleNav. `cur` = the choosing seat; $9609 = 0 while the list is up, 1 in target select.
static void battleTechSubmenu(CtBattleHost* h, int cur, int aE, int bE, int upE, int dnE, int lE, int rE, int step) {
  uint8_t* s = h->mem;
  if (!s[BR_MENU_SUBMODE_STASH]) s[BR_MENU_SUBMODE] = 1;                          // submenu open ($95DB = 1, sec. 2.2; 0 while stashed)
  // C1/10C6's order: the grey pass (C1/0EE1) and the resolver (C1/0D4D) run before the input (C1/1320), so a cursor
  // move reaches $9EE3-9 on the next pass (disasm/notes/battle_dual_triple_techs.md sec. 3). This runs inside the menu
  // pass (battleMenuPass, every 4th frame on the $993A request), after its head has run the same two.
  battleTechGreyPass(h, cur, NULL, 0);
  battleTechResolve(h, cur);
  h->techListN = s[BR_TECH_LIST_COUNT + cur]; h->techSel = s[BR_TECH_SCROLL + cur] + s[BR_TECH_CURSOR + cur];   // (host mirrors for the traces)
  if (s[BR_TARGET_SELECT_OPEN] == 0) {                                    // --- navigating the tech list (C1/1320)
    if (aE) {                                             // A on a tech -> confirm (C1/1369)
      if (s[BR_TECH_ROWS_READY] && !(s[BR_TECH_CURSOR_REC + 2] & 0x80)) {             // grey (bit 7; a header's FF too) -> blocked
        h->pendTechId = s[BR_TECH_CURSOR_REC];                        //   remember the tech through target select (-> commit)
        s[BR_TARGET_GROUP] = s[BR_TECH_CURSOR_REC + 1];                            //   sec. 2.5: target group = $9EE4 (0x12) -> open target select
        if (battleGroupPcSide(s[BR_TARGET_GROUP])) battlePcTargetOpen(h, cur);   // the PC side: its list, or the veto (C1/1379)
        else if (battleGroupCasterRadius(s[BR_TARGET_GROUP])) {          // the radius around a party member: its set, or the veto
          if (battleCasterRadiusBuild(h, cur)) { s[BR_TARGET_HAND_MOVED]++; s[BR_TARGET_SELECT_OPEN] = 1; }   //   (C1/137C `LDA $9613 / BPL` -> C1/1381
                                                                //    STZ $9614; else C1/1386 INC $A4EE / INC $9609)
          else { s[BR_TARGET_CURSOR] = 0; battleTrace(h, "target-veto"); }
        } else {
          battleEnemyTargetPass(h, 0);                          //   C1/1379: C1/1F79, the group's handler
          if (battleEnemyGroupHandled(s[BR_TARGET_GROUP]) && (s[BR_TARGET_NONE_LIT] & 0x80)) {   //   C1/137C `LDA $9613 / BPL`
            s[BR_TARGET_CURSOR] = 0; battleTrace(h, "target-veto");      //   C1/1381 STZ $9614: the select never opens
          } else { s[BR_TARGET_HAND_MOVED]++; s[BR_TARGET_SELECT_OPEN] = 1; }                //   C1/1386 INC $A4EE / C1/1389 INC $9609
        }
        battleTechTrace(h, "tech-confirm", cur);
      } else battleTechTrace(h, "tech-grey-block", cur);   // A on a greyed tech = no-op (confirm blocked)
    } else if (bE) {                                      // C1/138F cancel: `$A6DF = FF`, the remembered cursor back
      battleHudChromeBase(s);                             //   C1/138F JSR C1/1C3A (not posted: the next head's post)
      h->techOpen = 0; s[BR_MENU_SUBMODE] = 0; s[BR_READY_HEAD_DRAWN] = 0xFF;
      s[BR_TECH_CURSOR + cur] = s[BR_TECH_CURSOR_MEMORY + cur]; s[BR_TECH_SCROLL + cur] = s[BR_TECH_SCROLL_MEMORY + cur];
      battleTechTrace(h, "tech-cancel", cur);
    } else if (upE || dnE) {                              // C1/13AD Up / C1/13F4 Down (headers skipped, 3-row window)
      battleTechNav(h, cur, dnE ? 1 : -1); battleTechTrace(h, "tech-nav", cur);
    }
  } else {                                                 // --- target select for the tech ($9609 == 1)
    int dir = (dnE || rE) ? 1 : (upE || lE) ? -1 : 0;
    if (battleGroupPcSide(s[BR_TARGET_GROUP])) {                    // the PC side: rebuilt every tick (C1/1561 -> C1/1F79)
      if (!battlePcTargetTick(h, cur, (aE || bE) ? 0 : dir)) return;   //   emptied / shrank -> silent cancel (C1/1564)
      if (dir && !aE && !bE) battleTrace(h, "target-nav");
    } else if (battleGroupCasterRadius(s[BR_TARGET_GROUP])) {        // C1/1561 JSR C1/1F79: rebuilt every pass, no cursor
      if (!battleCasterRadiusBuild(h, cur)) {                //   ($960C = 80); emptied -> C1/1569 the silent cancel
        battleTargetCancel(h); battleTrace(h, "target-autocancel"); return;
      }
    } else {                                               // C1/1561 JSR C1/1F79: the handler first, its own pad
      battleEnemyTargetPass(h, step);
      if (battleEnemyTargetEmpty(h)) return;                 //   C1/1564
      if (step) battleTrace(h, "target-nav");
      if (dir) { s[BR_TARGET_HAND_MOVED]++; battleEnemyTargetWalk(h, dir); battleTrace(h, "target-nav"); }   //   C1/15F9 (`$960C` clear):
                                                             //   C1/15FF / C1/160E INC $A4EE, then the walk
    }
    if (aE)      battleCommitPcAction(h, cur);             // sec. 2.6 confirm -> commit (carries pendTechId, closes submenu)
    else if (bE) { battleTargetCancel(h); battleTechTrace(h, "target-cancel", cur); }   // B -> back to the tech list
  }
}

// ---- Item command (disasm/notes/battle_item_slice.md) ----
// An item goes through the same confirm/dispatch split as an attack or a tech, with queue marker 0x40.
// The battle item staging $1580 (C1/CDFF-CE35 with FD/AF80 and FD/B01C; sec. 2.0): built once at battle entry, 256
// five-byte records that keep the inventory's gaps and order; the confirm's DEC $1583 changes this copy.
void battleItemBuildList(CtBattleHost* h) {
  uint8_t* s = h->mem; const uint8_t* rom = CtBattleRom(NULL);
  memset(s + BR_ITEM_STAGE, 0, 0x500);                         // C1/CDFF-CE09
  if (!rom) return;
  int rec = 0;                                                 // $04, the record's byte offset
  for (int fi = 0; fi < 0x100; fi++) {                         // $00 / $08
    int id = s[BR_INVENTORY_ID + fi];
    if (!id) { rec += 5; continue; }                           // C1/CE1A -> FD/B01C
    s[BR_ACTION_NO_TARGET] = 0;                                             // FD/AF80
    int sub = id - 0xBC, b0 = (id >= 0xBC) ? CtRomByte(rom, 0x400000L, (long)(ROM_ITEM_BATTLE_TBL + sub * 3)) : 0;
    if (id < 0xBC || !(b0 & 0x80)) { s[BR_ACTION_NO_TARGET]++; continue; }  // FD/AFD9 / FD/AFF2 -> FD/B02B
    uint8_t* r = s + BR_ITEM_STAGE + rec;                      // FD/AFF6-B019
    r[0] = (uint8_t)id; r[1] = CtRomByte(rom, 0x400000L, (long)(ROM_ITEM_TGTGRP_TBL + sub)); r[2] = (uint8_t)(b0 & 0x7F); r[3] = s[BR_INVENTORY_COUNT + fi];
    rec += 5;                                                  // FD/B01C
  }
}

// The Item submenu (battle_item_slice.md sec. 2.2-2.5), shared by step F and the frozen menu pass, like
// battleTechSubmenu. `cur` = the choosing seat; the list's cursor is the global $95E5; A confirms an item with count
// != 0 ($9F35 id, $960D group $1581, $9F36 slot*5) and opens target select.
static void battleItemSubmenu(CtBattleHost* h, int cur, int aE, int bE, int upE, int dnE, int lE, int rE) {
  uint8_t* s = h->mem;
  if (!s[BR_MENU_SUBMODE_STASH]) s[BR_MENU_SUBMODE] = 2;                            // submenu open ($95DB = 2, sec. 2.2; 0 while stashed)
  // C1/143D, one key per pass in this order: A (C1/1498), B (C1/14DB), Up|Left (C1/14EC), Down|Right (C1/1502), L
  // (C1/151C) and R (C1/1537) -- `lE` / `rE` here are the shoulder buttons. The cursor is $95E5, the row in the three-row
  // window (0..2), over $95E6, the window's top record (0..FA): Up on row 0 scrolls the window up one (C1/17A1), Down on
  // row 2 down one (C1/17BF, not past FA), L pages it down three (to FA at most), R up three (to 0).
  if (s[BR_TARGET_SELECT_OPEN] == 0) {                                      // --- navigating the item list
    if (!aE && !bE && (upE || dnE || lE || rE)) {
      if (upE) {                                             // C1/14EC-14FF
        if (!s[BR_ITEM_CURSOR]) {                                    //   row 0: C1/17A1 -- up one unless at the top, and the
          if (s[BR_ITEM_SCROLL]) s[BR_ITEM_SCROLL]--;                        //   list redrawn (C1/095D) either way
          bsItemScrollRedraw(s, s[BR_ITEM_SCROLL]);
        }
        if (s[BR_ITEM_CURSOR]) s[BR_ITEM_CURSOR]--;
      } else if (dnE) {                                      // C1/1502-1519
        if (s[BR_ITEM_CURSOR] == 2) {                                //   row 2: C1/17BF -- down one (redrawn) below FA; the
          if (s[BR_ITEM_SCROLL] < 0xFA) { s[BR_ITEM_SCROLL]++; bsItemList(s, s[BR_ITEM_SCROLL]); }   //   `$991F / $9920 := FF` either way
          s[BR_ITEM_ROW_DRAWN] = 0xFF; s[BR_ITEM_SCROLL_DRAWN] = 0xFF;
        }
        if (s[BR_ITEM_CURSOR] < 2) s[BR_ITEM_CURSOR]++;
      } else if (lE) {                                       // C1/151C-152C (8-bit: FA at or past FA, or a wrap to 00)
        uint8_t t = (uint8_t)(s[BR_ITEM_SCROLL] + 3); if (t >= 0xFA || t == 0) t = 0xFA;
        s[BR_ITEM_SCROLL] = t; bsItemScrollRedraw(s, t);             //   C1/1531 JSR C1/17D1
      } else {                                               // C1/1537-1540
        s[BR_ITEM_SCROLL] = (uint8_t)(s[BR_ITEM_SCROLL] >= 3 ? s[BR_ITEM_SCROLL] - 3 : 0);
        bsItemScrollRedraw(s, s[BR_ITEM_SCROLL]);                    //   C1/1545 JSR C1/17B3
      }
      battleItemTrace(h, "item-nav");
    }
    if (aE) {                                               // A on an item -> confirm (resolver C1/1498)
      int x = ((s[BR_ITEM_SCROLL] + s[BR_ITEM_CURSOR]) & 0xFF) * 5;          //   C1/1498-14AA: record $95E6 + $95E5 (8-bit), x5 (C1/0089)
      if (!(s[BR_ITEM_STAGE + 2 + x] & 0x80) && s[BR_ITEM_STAGE + 3 + x]) {        //   C1/14AC-14B4: `$1582,X BMI` / `$1583,X BEQ` -> nothing
        h->pendItemId = s[BR_ITEM_STAGE + x]; h->pendItemSlot = x / 5;   // remember through target select -> commit
        s[BR_ITEM_PICKED_ID] = s[BR_ITEM_STAGE + x];                           //   C1/14B6: $9F35 = item id ($1580,X)
        s[BR_TARGET_GROUP] = s[BR_ITEM_STAGE + 1 + x];                           //   C1/14BC: $960D = target group ($1581,X; Tonic 0x80)
        s[BR_ITEM_PICKED_REC_OFS] = (uint8_t)x; s[BR_ITEM_PICKED_REC_OFS + 1] = (uint8_t)(x >> 8);   //   C1/14C2 `STX $9F36`: the record's offset
        if (battleGroupPcSide(s[BR_TARGET_GROUP])) battlePcTargetOpen(h, cur);   //   the PC list, or the veto (C1/14C5): Revive
        else { s[BR_TARGET_HAND_MOVED]++; s[BR_TARGET_SELECT_OPEN] = 1; h->itemTgtSel = cur; }   //   with nobody fallen never opens -- nothing is spent
                                                             //   (C1/14D2 INC $A4EE / C1/14D5 INC $9609)
        battleItemTrace(h, "item-confirm");
      } else battleItemTrace(h, "item-count-block");         // an empty record or a spent stack: nothing (sec. 2.4)
    } else if (bE) {                                         // sec. 2.5 cancel (C1/14DB-14E9): C1/1C3A, `$9920 := FF`
      battleHudChromeBase(s);
      h->itemOpen = 0; s[BR_MENU_SUBMODE] = 0; s[BR_READY_HEAD_DRAWN] = 0xFF; s[BR_ITEM_SCROLL_DRAWN] = 0xFF; battleItemTrace(h, "item-cancel");
    } else if (!upE && !dnE && !lE && !rE && s[BR_ITEM_LIST_REDRAW_REQ]) {     // C1/148D -> C1/154B: the list redrawn on request
      bsItemScrollRedraw(s, s[BR_ITEM_SCROLL]); s[BR_ITEM_LIST_REDRAW_REQ] = 0;
    }
  } else {                                                   // --- target select for the item ($9609 == 1)
    // battle_items_nonhp.md sec. 0.5: outside the PC-side groups the cursor walks the present seats ($2980 bit 7
    // clear), Down/Right +1, Up/Left -1. Not ported: the group -> selectable set rule (alive only, or fallen only for
    // Revive); the cursor walks every present seat.
    int dir = (dnE || rE) ? 1 : (upE || lE) ? -1 : 0;
    if (battleGroupPcSide(s[BR_TARGET_GROUP])) {                      // C1/1561: the list rebuilt, the cursor an index into it
      if (!battlePcTargetTick(h, cur, (aE || bE) ? 0 : dir)) return;   //   (disasm/notes/battle_target_select_pc_side.md)
      if (dir && !aE && !bE) battleItemTrace(h, "target-nav");
    } else if (dir) {
      s[BR_TARGET_HAND_MOVED]++;                                           //   C1/15FF / C1/160E INC $A4EE
      for (int i = 0; i < 3; i++) { int n = (((h->itemTgtSel + dir * (i + 1)) % 3) + 3) % 3;
        if (!(s[BR_PARTY_CHAR_ID + n] & 0x80)) { h->itemTgtSel = n; break; } }   // first present seat in the nav direction
      battleItemTrace(h, "target-nav");
    }
    if (aE)      battleCommitPcAction(h, cur);               // sec. 2.5 confirm -> commit (consume $1583, queue 0x40)
    else if (bE) { battleTargetCancel(h); battleItemTrace(h, "target-cancel"); }   // B -> back to the item list
  }
}

// ---- Pad latch and menu pass (disasm/notes/battle_menu_pass.md) ----
// The NMI, every frame: C2/84D2 decodes the held word $F8 (the previous frame's auto-read, h->joyAutoRead), then
// CD/0340 (battlePadLatch) ORs the presses into $EE/$EF. The menu pass, every fourth frame ($993A): C1/1153's handlers
// take one key per pass (battleMenuPassKey) and all leave through C1/179C `STZ $EE / STZ $EF`.
// C1/ACF2 -- the action header of an enemy's command: `$AE90 = 0`, `$AE91 = $B18B`, `$AE92 = $AEE3`, `$AE93 = $AEE4`.
// The turn (C1/8DA4) calls it once the op's handler has returned, after an enemy tech's name box (C1/9B2A-9B35, whose
// CD/0295 waits run inside the handler), so on the frame C1/4058 starts, not at the decode (C1/99BE / C1/9A3D write
// $AEE4 only). disasm/notes/battle_ai_interp.md sec. 21.
void battleAiActionHeader(uint8_t* s) {
  s[BR_ACTION_HDR_BYTE0] = 0; s[BR_ACTION_ACTOR] = s[BR_CURRENT_ACTOR]; s[BR_ACTION_KIND] = s[BR_ENEMY_TURN_OP]; s[BR_ACTION_ID] = s[BR_ENEMY_TURN_P1];   // C1/ACF2-AD05
}
uint16_t battlePadWord(CtBattleHost* h, int script, int absMode) {
  uint16_t hw = h->joyAutoRead;
  if (script) {
    char b = battleScriptBtn((absMode ? h->frames : h->frames - battleBootIntro(h) - 1) - 1);
    hw |= (uint16_t)((b == 'a') ? 0x0080 : (b == 'b') ? 0x8000 : (b == 'u') ? 0x0800 : (b == 'd') ? 0x0400
                   : (b == 'l') ? 0x0200 : (b == 'r') ? 0x0100
                   : (b == 'L') ? 0x0020 : (b == 'R') ? 0x0010 : 0);          // L / R: the shoulders ($EE 20 / 10)
  }
  unsigned m = h->holdBtnPrev; h->holdBtnPrev = battleHoldBtnMask(h);
  hw |= (uint16_t)((m & 0xF0) | ((m & 0x0F) << 12));
  return hw;
}
// CD/0340-0398 (16-bit A from D0342 to D038C).
void battlePadLatch(CtBattleHost* h, uint16_t f8) {
  uint8_t* s = h->mem;
  uint16_t prev = (uint16_t)(s[BR_PAD_HELD] | (s[BR_PAD_HELD + 1] << 8));      // D0342 LDA $CC99 / STA $CC97
  uint16_t out;
  s[BR_PAD_HELD] = (uint8_t)f8; s[BR_PAD_HELD + 1] = (uint8_t)(f8 >> 8);       // D0348 LDA $F8 / STA $CC99
  if (!(prev | f8)) {                                            // D034D ORA $CC97 / BNE ->D035D
    out = 0; s[BR_PAD_REPEAT_DELAY] = 0x0F; s[BR_PAD_REPEAT_DELAY + 1] = 0x00;                 // D0352 STA $CC97 / LDA #000F / STA $CC9B
  } else if (!(prev & f8)) {                                     // D035D LDA $CC97 / AND $CC99 / BNE ->D0373
    out = (uint16_t)(~prev & f8);                                // D0365 EOR #FFFF / AND $CC99 / STA $CC97
  } else {
    uint16_t c = (uint16_t)((s[BR_PAD_REPEAT_DELAY] | (s[BR_PAD_REPEAT_DELAY + 1] << 8)) - 1); // D0373 DEC $CC9B
    s[BR_PAD_REPEAT_DELAY] = (uint8_t)c; s[BR_PAD_REPEAT_DELAY + 1] = (uint8_t)(c >> 8);
    if (c) out = (uint16_t)(~prev & f8);                          //   BNE ->D0365
    else { s[BR_PAD_REPEAT_DELAY] = 1; s[BR_PAD_REPEAT_DELAY + 1] = 0; out = f8; }              // D0378 LDA #0001 / STA $CC9B / LDA $CC99 / STA $CC97
  }
  s[BR_PAD_LATCH] = (uint8_t)out; s[BR_PAD_LATCH + 1] = (uint8_t)(out >> 8);
  s[BR_MENU_PAD] |= (uint8_t)out; s[BR_MENU_PAD + 1] |= (uint8_t)(out >> 8);  // D0384 LDA $CC97 / ORA $EE / STA $EE
  if (out & 0x80) s[BR_PAD_REPEAT_DELAY] = 0x18;                              // D038E LDA $CC97 (8-bit) / BPL / LDA #18 / STA $CC9B
}
// C1/1153's handlers: the key each one acts on, in its own order, then C1/179C. $EE = A 80, X 40, L 20, R 10, B 08|02,
// Y 01, Select 04; $EF = Up 08, Down 04, Left 02, Right 01 (the default config, battle_ui_sfx_sites.md 2.4).
typedef struct { int a, b, up, dn, l, r, step; const char* stepSite; } BattleMenuKey;
static BattleMenuKey battleMenuPassKey(CtBattleHost* h, int cur) {
  uint8_t* s = h->mem;
  BattleMenuKey k = { 0, 0, 0, 0, 0, 0, 0, 0 };
  uint8_t ee = s[BR_MENU_PAD], ef = s[BR_MENU_PAD + 1];
  if (cur < 0) {                                                 // C1/1157 `LDA $95D5 / BPL` else C1/179C
  } else if (s[BR_TARGET_SELECT_OPEN]) {                                        // C1/1561, the target
    k.step = battleEnemyGroupStep(s, ef, &k.stepSite);           //   JSR C1/1F79 first: a handler's own pad
    if (ee & 0x08) k.b = 1;                                      //   C1/156E cancel
    else if (ee & 0xC0) k.a = 1;                                 //   C1/15E8 A or X -> C1/161A
    else if (!(s[BR_TARGET_HANDLER_OWNS] & 0x80)) {                              //   C1/15F4
      if (ef & 0x05) k.dn = 1;                                   //   C1/15F9 Down|Right -> C1/176C
      else if (ef & 0x0A) k.up = 1;                              //   C1/1608 Up|Left -> C1/1786
    }
  } else if (h->techOpen || h->itemOpen) {                       // C1/1320 (tech) / C1/143D (item)
    if (ee & 0x80) k.a = 1;                                      //   C1/132E / C1/143D
    else if (ee & 0x08) k.b = 1;                                 //   C1/133A / C1/1449
    else if (ef & 0x0A) k.up = 1;                                //   C1/1346 `BIT #08 / BNE / AND #02`
    else if (ef & 0x05) k.dn = 1;                                //   C1/1356 `BIT #04 / BNE / AND #01`
    else if (h->itemOpen && (ee & 0x20)) k.l = 1;                //   C1/1475 -> C1/151C (the item list only: L)
    else if (h->itemOpen && (ee & 0x10)) k.r = 1;                //   C1/1481 -> C1/1537 (R)
    // (C1/148D's `$A0D0` arm, C1/154B, only redraws the window: the port draws it from $95E6 every frame)
  } else {                                                       // C1/1184, the command row
    if (s[BR_CMD_CURSOR_MEMORY] && (ee & 0x40)) {                              //   C1/118F-11A5: X = Att at once (INC $A114,
      s[BR_CMD_X_SHORTCUT]++; s[BR_CMD_CURSOR + cur] = 0; k.a = 1;                 //   $95DC,X := 0, JMP C1/127B)
    }
    else if (ef & 0x02) k.l = 1;                                 //   C1/11A8 -> C1/11E1
    else if (ef & 0x08) k.up = 1;                                //   C1/11B1 -> C1/1250
    else if (ef & 0x04) k.dn = 1;                                //   C1/11BD -> C1/1264
    else if (ef & 0x01) k.r = 1;                                 //   C1/11C9 -> C1/1218
    else if (ee & 0x80) k.a = 1;                                 //   C1/11D2 -> C1/127B
  }
  s[BR_MENU_PAD] = 0; s[BR_MENU_PAD + 1] = 0;                                  // C1/179C
  return k;
}
// C1/1153's handlers on that key. `cur` = the chooser (the queue head, $95D5).
static void battleMenuInput(CtBattleHost* h, int cur, BattleMenuKey k, const char* pass) {
  uint8_t* s = h->mem;
  if (cur < 0) return;
  // The Wait gate is set by the pass from the $95DB it finds, before any key is handled: `LDA $9609 / BEQ ->1167 /
  // JMP C1/1561` (target select: $99E0 untouched), then C1/1167 `LDA $95DB / BEQ ->1184`: 1 or 2 (a list open)
  // `LDA $99E1 / STA $99E0`, 0 (the command row) C1/1187 `STZ $99E0`. So the pass that opens a list still clears it,
  // and the gate rises on the next pass.
  if (s[BR_TARGET_SELECT_OPEN] == 0) s[BR_ATB_WAIT_FREEZE] = s[BR_MENU_SUBMODE] ? s[BR_ATB_MODE] : 0;    // C1/116A-1187
  if (k.step) battleUiBlip(h, k.stepSite, pass);                // C1/1561 -> C1/1F79: the group handler's C1/1B55
  battleUiBlipDispatch(h, k.a, k.b, k.up, k.dn, k.l, k.r, pass);   // C1/1B55 inside each handler, before its work
  if (!h->techOpen && !h->itemOpen && s[BR_TARGET_SELECT_OPEN] == 0 && (k.l || k.r)) {   // C1/11E1 / C1/1218: the ready-PC switch
    battleCursorCycle(s, k.r ? 1 : -1);                          //   (DEC / INC $A6DD, cyclic, skipping the empty)
    int old = s[BR_CURRENT_CHOOSER]; cur = battleQueueHead(s);
    if (cur >= 0 && old < 3) {                                   // C1/11FE-1215 (X = the new seat, Y = $95D5): with no
      if (!s[BR_CMD_CURSOR_MEMORY]) s[BR_CMD_CURSOR + cur] = s[BR_CMD_CURSOR + old];         //   cursor memory the new seat takes the old one's row,
      else s[BR_CMD_CURSOR + old] = s[BR_CMD_CURSOR_SAVED + old];                    //   with it the old seat's row goes back to its memory
    }
    // (`$95D5` is not written here: the next pass's C1/0C4E rebuild does it -- battleMenuPassHead)
    battleTrace(h, "ready-switch");
    return;                                                      //   JMP C1/179C
  }
  if (h->techOpen) {                                             // C1/1320 + its target select
    battleTechSubmenu(h, cur, k.a, k.b, k.up, k.dn, k.l, k.r, k.step);
  } else if (h->itemOpen) {                                      // C1/143D + its target select
    battleItemSubmenu(h, cur, k.a, k.b, k.up, k.dn, k.l, k.r);
  } else if (s[BR_TARGET_SELECT_OPEN] == 0) {                                   // C1/1184, the command row
    s[BR_MENU_SUBMODE] = 0;
    int oldCur = s[BR_CMD_CURSOR + cur];
    battleNav(h, cur, k.up, k.dn, 0, 0);                         // C1/1250 / C1/1264 (the repeat is CD/0340's)
    if (k.up || k.dn) s[BR_CMD_HAND_REDRAW_REQ]++;                               // C1/125E / C1/1275 `INC $A43F`: the next head's C1/0872
    if (s[BR_CMD_CURSOR + cur] != oldCur) battleTrace(h, "cursor");
    if (k.a) s[BR_TARGET_ROW_DRAWN] = 0xFF;                                   // C1/127B `LDA #FF / STA $A0D7`
    if (k.a && s[BR_CMD_CURSOR + cur] == 0) {                                 // C1/127B -> C1/129C: Att opens the target select
      s[BR_CMD_HAND_REDRAW_REQ] += 2;                                            //   C1/12A2 / C1/12A5 `INC $A43F` twice (the hand goes)
      battleTargetMsgPost(h, 0xFF, 0x0B);                        //   C1/129C `LDA #FF / JSL CD/002D`: the latch reset
      s[BR_TARGET_SELECT_OPEN] = 1;                              //   C1/12B6 INC $9609, whatever the list holds: an empty one
      s[BR_TARGET_GROUP] = 7;                                    //   C1/12A8 `LDA #07 / STA $960D`      cancels on the next pass
      battleEnemyTargetPass(h, 0);                               //   C1/12B0 JSR C1/1F79 (C1/1F83 `STZ $960C`, C1/20A9)
      s[BR_TARGET_HAND_MOVED]++;                                 //   C1/12B3 INC $A4EE: the hand has a new place
      battleTrace(h, "target-select");
    } else if (k.a && s[BR_CMD_CURSOR + cur] == 1) {                    // C1/12BC: the Tech list, behind $A0A7 bit 0
      if (!(s[BR_CMD_VETO_FLAGS] & 1)) {
        bsTechBuild(s);                                          //   C1/12D1 JSR C1/0A88: $99E3 (the next head posts the list)
        // C1/12C3-12E7 and no more: `$9EE7` = FF, `STZ $A09A / STZ $A099`, C1/0A88, C1/0AD3, `$9615` = `$95DB` = 1,
        // `STZ $A869 / INC $A86A`. The grey pass C1/0EE1 and the resolver C1/0D4D are the NEXT pass head's (C1/0C40 /
        // C1/0C83). battle_dual_triple_techs.md, "Source notes".
        battleTechOpen(h, cur);
        battleTechTrace(h, "tech-open", cur);
      }
    } else if (k.a && s[BR_CMD_CURSOR + cur] == 2) {                    // C1/12ED: the Item list
      if (!s[BR_CMD_VETO_FLAGS]) {                                          //   `LDA $A0A7 / BNE` (the whole byte, not bit 0)
        s[BR_PARTY_WINDOW_SHOWN] = 0;                                           //   C1/12F2
        h->itemOpen = 1; s[BR_MENU_SUBMODE] = 2;                          // the list opens at `$95E6` (C1/12FA,
        s[BR_CMD_KIND_CHOSEN] = 2;                                           //   C1/095D): $95E5/$95E6 are not cleared here
        bsItemList(s, s[BR_ITEM_SCROLL]);                                //   C1/12FF JSR C1/095D: the list's image,
        bsPost(s, 0x0E80);                                       //   C1/1302 JSL CF/FD6A: posted by the key itself,
        for (int i = 0; i < 0x180; i++) s[BR_STRIP_FRAME + i] = (uint8_t)bsRom8(ROM_ITEM_FRAME_MAP + i);   // C1/1306-1313: its frames
        s[BR_STRIP_UPLOAD_REQ]++;                                             //   C1/1315 `INC $99E2`
      }
      battleItemTrace(h, "item-open");
    }
  } else {                                                       // C1/1561, the Att's target select
    battleEnemyTargetPass(h, k.step);                            //   JSR C1/1F79 (07: C1/20A9, no pad of its own)
    if (battleEnemyTargetEmpty(h)) return;                       //   C1/1564: nothing lit -> the cancel tail
    int dir = k.dn ? 1 : k.up ? -1 : 0;                          //   C1/176C next / C1/1786 previous
    if (dir) { s[BR_TARGET_HAND_MOVED]++; battleEnemyTargetWalk(h, dir); battleTrace(h, "target-nav"); }   // C1/15FF / C1/160E INC $A4EE
    if (k.a) battleCommitPcAction(h, cur);                       //   C1/161A: the confirm (queued; the dispatch runs it)
    else if (k.b) { battleTargetCancel(h); battleTrace(h, "target-cancel"); }   // C1/1577
  }
}
// CF/FAE2, C1/1153's first step (every menu pass): the highest seat with `$A0B5,Y` set hands its record `$A0B8 + Y * 8`
// (FD/B655's, a charmed item) to the battle's bag $1580 (5-byte entries): an entry with the record's id counts one more
// (+3, below 100), else the record is copied over the first entry whose id is 0. The flag and the record are cleared,
// and an open item list is asked to redraw (`$95DB` = 2 with a chooser: `INC $A0D0`). One seat a pass. A record with no
// id (the item went to the inventory) meets the first empty entry and counts it up: the ROM's own.
static void battleBagMergeFAE2(uint8_t* s) {
  int y = 2;
  while (y >= 0 && !s[BR_LOOT_PENDING + y]) y--;                            // FAE2-FAEB
  if (y < 0) return;                                               // FAED
  int x = y * 8, e;                                                // FAEE-FAF5
  for (e = 0; e < 0x500; e += 5) if (s[BR_ITEM_STAGE + e] == s[BR_LOOT_REC + x]) break;   // FAF7-FB0D
  if (e < 0x500) { int c = s[BR_ITEM_STAGE + 3 + e] + 1; if (c < 0x64) s[BR_ITEM_STAGE + 3 + e] = (uint8_t)c; }   // FB32-FB3C
  else {
    for (e = 0; e < 0x500; e += 5) if (!s[BR_ITEM_STAGE + e]) break;      // FB0F-FB1E (none: Y = 0500, as the ROM)
    memcpy(s + BR_ITEM_STAGE + e, s + BR_LOOT_REC + x, 5);         // FB20-FB2E
  }
  s[BR_LOOT_PENDING + y] = 0; memset(s + BR_LOOT_REC + x, 0, 5);            // FB3F-FB52
  if (!(s[BR_CURRENT_CHOOSER] & 0x80) && s[BR_MENU_SUBMODE] == 2) s[BR_ITEM_LIST_REDRAW_REQ]++;   // FB55-FB61
}
// One pass: C1/0C2D (the tech list's grey pass, resolver and description), C1/1153 (the key), C1/17DD (the bracket and
// the target's name box). The waits' passes (C1/10E3, C1/10FA; pass "frozen" here) also `STZ $E5` after their
// `STZ $993A` (C1/10E8-10EB, C1/10FF-1102). battle_menu_pass.md, "Source notes".
void battleMenuPass(CtBattleHost* h, int masha, const char* pass) {
  uint8_t* s = h->mem;
  battleQueueBoxMove(s);                                         // C1/10CE / 10ED / 1104 JSR C1/1B67
  battleMenuPassHead(h);
  battleBagMergeFAE2(s);                                         // C1/1153 JSL CF/FAE2
  int cur = battleQueueHead(s);
  if (masha && cur >= 0) s[BR_MENU_PAD] |= 0x80;
  CtBattleOamEntry b[4];                                         // C1/1157-1167: a chooser and no target select -> C1/1115,
  int w1115 = !(s[BR_CURRENT_CHOOSER] & 0x80) && !s[BR_TARGET_SELECT_OPEN] && battleBracketPlace(h, s, b);   //   before the key
  BattleMenuKey k = battleMenuPassKey(h, cur);
  battleMenuInput(h, cur, k, pass);
  battleMenuPassTail(h, w1115 ? b : NULL);
}

// The physical to-hit roll (disasm/notes/battle_miss_evade.md sec. 1): the D306 executor's D174 -> DE9E -> DEF0 ->
// DC64 chain, drawn on the main $26 stream every time (C1/DC92, C1/DC99).
// ---- Software multiply and divide (C1/C90B, C1/C92A; same note, "The software multiply and divide") ----
// Ported as routines, not C arithmetic: they change five direct-page words and C1/DC64 chains them.
// C1/C90B, 16-step shift-add multiply, $28 x $2A -> $2C (low) / $2E (high). It destroys $2A. Returns the carry out.
int battleMul16(uint8_t* s, int c) {
  int a28 = s[0x28] | (s[0x29] << 8);
  int a2A = s[0x2A] | (s[0x2B] << 8);
  int a2C = 0, a2E = 0;                                       // C910 / C912
  for (int i = 0; i < 16; i++) {                              // C90D LDX #0010
    { int b = a2A & 1; a2A = (a2A >> 1) | (c << 15); c = b; } // C914 ROR $2A
    if (c) {                                                  // C916 BCC ->C91F
      int sum = a28 + a2E;                                    // C918 CLC / LDA $28 / ADC $2E
      a2E = sum & 0xFFFF; c = (sum > 0xFFFF) ? 1 : 0;         // C91D STA $2E, carry out
    }
    { int b = a2E & 1; a2E = (a2E >> 1) | (c << 15); c = b; } // C91F ROR $2E
    { int b = a2C & 1; a2C = (a2C >> 1) | (c << 15); c = b; } // C921 ROR $2C
  }
  s[0x2A] = (uint8_t)a2A; s[0x2B] = (uint8_t)(a2A >> 8);
  s[0x2C] = (uint8_t)a2C; s[0x2D] = (uint8_t)(a2C >> 8);
  s[0x2E] = (uint8_t)a2E; s[0x2F] = (uint8_t)(a2E >> 8);
  return c;                                                   // C926 TDC / C927 SEP #20 / C929 RTS
}
