// menu_equip.c -- the Equip/Status screen (menu screen 1), the gear list and the gear panel's slides, out of menu.c
// (D8): what the screen shows, filled once a frame into CtFrameEquipMenu (frame.h). Its drawer is menu_equip_pic.c.
#include <string.h>
#include <stdio.h>
#include "rom_tables.h"
#include "romview.h"
#include "menu.h"
#include "tables/menu_chrome.h"  // BG2 chrome: marble desktop + dark-blue window panels + ribbon box
#include "ct_vm.h"   // CtNameText
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files
#include "menu_ram.h"
#include "battle_ram.h"

// ------------------------------------------------------- Screen 1 = Equip/Status
// Char sheet $7E2600 + charId*0x50.
#define SH_STRIDE   0x50
#define SH_STATS    0x36   /* 7 effective stats (base + equipment), Power,Stamina,Speed,Magic,Hit,Evade,M.Def --
                            * the derived block the status page displays (0x0B is the base). e.g. Crono 0x38
                            * SPD = 13 (base 12 + Wood Sword +1). Recomputed by C2/916E (CtMenuRecalcDerived). */
#define SH_LEVEL    0x12
#define SH_XP       0x13   /* EXP, 3-byte LE */
#define SH_HELM     0x27   /* equipped Helm id      (name-record icon byte 0x27) */
#define SH_ARMOR    0x28   /* equipped Armor/body   (icon byte 0x28) */
#define SH_WEAPON   0x29   /* equipped Weapon       (icon byte 0x20-0x26) */
#define SH_ACCESSORY 0x2A  /* equipped Accessory    (icon byte 0x29) */
#define SH_NEXT     0x2B   /* XP to next level, word (Crono/Marle LV1=20, Lucca LV2=40 = displayed NEXT) */

// ---- The screen as its widgets (CtFrameEquipMenu, frame.h), drawn by menu_equip_pic.c ----
// The TIME / G box, as C2/F28E: HH:MM from the digit pairs $0404-05 / $0402-03 (C2/F2CC), capped at 99:59 when $0406 !=
// 0. The cells are tilemap: they show what the last C2/F28D wrote (callers C2/9A3A, A0B7, A238, D3AA), so mClockKept =
// the pair the last build wrote (hh * 100 + mm, -1 = none), CtMenuClockCells is a frame's build (`kept` = a frame that
// runs none) and the fill only reads. menu2_equip_change.md.
static int mClockKept = -1;
static int mClockNow(const uint8_t* m) {
  int hh = m[MR_PLAY_CLOCK_HOUR_TENS] * 10 + m[MR_PLAY_CLOCK_HOUR_UNITS], mm = m[MR_PLAY_CLOCK_MINUTE_TENS] * 10 + m[MR_PLAY_CLOCK_MINUTE_UNITS];
  if (m[MR_PLAY_CLOCK_OVERFLOW]) { hh = 99; mm = 59; }                // overflow cap (C2/F290-F296 default 63/3B)
  return hh * 100 + mm;
}
void CtMenuClockCells(const uint8_t* mem, int kept) { if (!kept || mClockKept < 0) mClockKept = mClockNow(mem); }

// The member on row `row` of the window scrolled to `scroll` ($0413).
static int mRowChar(const uint8_t* mem, int scroll, int row, int fallback) {
  int sl = mWindowSlot(mem, scroll, row);
  return (sl >= 0 && sl < 9) ? (mem[BR_PARTY_CHAR_ID + sl] & 7) : fallback;
}
// The party's column: the window's three members, the one the cursor stands on bright (C2/9E76), the clock and the
// gold.
static void mColumnFill(const uint8_t* m, int scroll, int brightRow, CtFrameEquipMenu* f) {
  for (int row = 0; row < 3; row++) mPanelFill(m, mWindowSlot(m, scroll, row), &f->member[row]);
  f->brightRow = brightRow;
  const int c = mClockKept >= 0 ? mClockKept : mClockNow(m);
  f->hours = c / 100; f->minutes = c % 100;
  f->gold = m[BR_GOLD] | (m[BR_GOLD + 1] << 8) | (m[BR_GOLD + 2] << 16);   // $7E2C53 24-bit LE
}
// The detail on the right: the name, LEVEL, the 4 equipped items, the 7 stats, EXP and NEXT.
static void mDetailFill(const CtMenuHost* h, int charId, int brightGear, CtFrameEquipDetail* o) {
  const uint8_t* sh = h->mem + BR_CHAR_SHEET + (size_t)(charId & 7) * SH_STRIDE;
  const uint8_t eq[4] = { sh[SH_WEAPON], sh[SH_HELM], sh[SH_ARMOR], sh[SH_ACCESSORY] };
  o->charId = charId & 7; CtNameText(h->mem + BR_CHAR_NAME + (charId & 7) * 6, o->name);
  o->lv = sh[SH_LEVEL]; o->brightGear = brightGear;
  for (int i = 0; i < 4; i++) {
    o->gearId[i] = eq[i];
    if (eq[i]) CtMenuItemName(h->rom, h->romLen, eq[i], o->gear[i], 16);
    // C2/A6F0 -> C2/F2DC: the record as it is (an empty slot's id, e.g. the confiscated 00 / 5A / 7B / 94, is all EF:
    // blank)
  }
  for (int i = 0; i < 7; i++) o->stat[i] = sh[SH_STATS + i];   // the values are the effective stats
  o->exp = sh[SH_XP] | (sh[SH_XP + 1] << 8) | (sh[SH_XP + 2] << 16);
  o->next = sh[SH_NEXT] | (sh[SH_NEXT + 1] << 8);
}
// The picked member's panel over the gear's column (the Equip screen shows only this member, not the party column).
static void mPickedFill(const uint8_t* m, int charId, CtFrameMenuPanel* o) {
  const uint8_t* sh = m + BR_CHAR_SHEET + (size_t)(charId & 7) * SH_STRIDE;
  o->on = 1; o->charId = charId & 7; CtNameText(m + BR_CHAR_NAME + (charId & 7) * 6, o->name);
  o->lv = sh[0x12];
  o->hp = sh[3] | (sh[4] << 8); o->hpMax = sh[0x3F] | (sh[0x40] << 8);   // +0x3F (string 06)
  o->mp = sh[7] | (sh[8] << 8); o->mpMax = sh[9] | (sh[10] << 8); o->hpLow = CtMenuHpLow(m, charId & 7);
  o->attack = sh[0x3D]; o->defense = sh[0x3E];
}
// ---- C2/A5C3 / C2/A5E7: the candidate list's live preview (menu2_equip_change.md sec. 2.16) ----
// The candidate's id is patched into the sheet copy's gear byte ($9A90 + $0D26), the copy recomputed (C2/916E) and each
// row of C2/A642 compared with the current value: $0D4D+row = 00 unchanged / 08 higher (BG palette 2) / 1C lower
// (palette 7). The panel and the detail then show the new values.
static int mTone(int now, int was) {                          // C2/A609: 00 / 08 higher / 1C lower
  return now == was ? 0 : now > was ? 1 : -1;
}
static void mPreviewFill(const uint8_t* m, int charId, int gearSlot, int candId, CtFrameEquipMenu* f) {
  static const uint8_t kSheetOff[4] = { 0x29, 0x27, 0x28, 0x2A };   // C2/A4AB by slot: weapon helm armor accessory
  uint8_t tmp[SH_STRIDE], now[11];                  // CtMenuRecalcDerived's 11 bytes: +36..+3C, +3D, +3E, +3F/+40
  const uint8_t* sh = m + BR_CHAR_SHEET + (size_t)(charId & 7) * SH_STRIDE;
  const uint8_t* was = sh + SH_STATS;                          // the committed values (C2/A600 LDA $9A90,X)
  memcpy(tmp, sh, sizeof tmp);
  tmp[kSheetOff[gearSlot & 3]] = (uint8_t)candId;                   // C2/A5D6 STA $9A90,X
  CtMenuRecalcDerived(tmp, now);                                    // C2/A5EA JSR C2/916E (+ the $A8 doubling)
  for (int i = 0; i < 7; i++) { f->detail.stat[i] = now[i]; f->detail.statTone[i] = mTone(now[i], was[i]); }
  f->picked.attack = now[7]; f->picked.attackTone = mTone(now[7], was[7]);
  f->picked.defense = now[8]; f->picked.defenseTone = mTone(now[8], was[8]);
  // String 09 `goto 0114 / PAL $0D57 / NUM $9B25 f22` -- the new effective max over the panel's, in C2/A61F's colour
  // ($9B25 against $9ACF, 16-bit: 00 same / 08 higher / 1C lower).
  const int nw = now[9] | (now[10] << 8), od = was[9] | (was[10] << 8);
  f->picked.hpMax = nw;
  f->picked.hpMaxTone = mTone(nw, od);
}
// The candidate list. C2/A569 writes the 8 rows at $7E:4FC6 + row*0x80 (BG1 map row 7 col 3 = x 24; $7E:4E00 -> VRAM
// word $6800, descriptor $C2:FC1B) and neither gear substate rewrites them: the window moves. The one-row slide
// (C2/EB9B + C2/EB1F) has the incoming row too (slot 8, $53C6; C2/9F84). The name only: C2/A59A draws no count ($0F62,
// C2/8953's, is never shown; menu_equip_list_no_count.md). menu2_equip_change.md.
static void mRowsFill(const CtMenuHost* h, const CtMenuEquipState* s, CtFrameEquipMenu* f) {
  if (!s->cand) return;
  f->slide = s->slideO;
  // (a slide Down: the old window + the new bottom row; Up: the new top row + the old window)
  f->row0 = s->slideO < 0 ? -1 : 0;
  f->rowN = s->slideO ? CT_EQUIP_ROWS + 1 : CT_EQUIP_ROWS;
  const int first = s->slideO > 0 ? s->scroll - 1 : s->scroll;
  for (int k = 0; k < f->rowN; k++) {                        // ($0DD8 = page 8), scrolled by $0FC8
    const int i = first + k;
    if (i >= 0 && i < s->candN) CtMenuItemName(h->rom, h->romLen, s->cand[i], f->row[k], 16);
  }
}
// The Equip/Status screen (C2/9C29) as its widgets: the state is described in menu.h, the part in frame.h.
void CtMenuEquipFill(const CtMenuHost* h, const CtMenuEquipState* s, CtFrameEquipMenu* f) {
  memset(f, 0, sizeof *f);
  if (h) f->windows = h->windows;
  if (!h || !h->mem) return;
  const uint8_t* m = h->mem;
  const int scroll = s->memberScroll, lead = m[BR_PARTY_CHAR_ID] & 7;
  const int slot = s->slot < 0 ? 0 : s->slot > 3 ? 3 : s->slot;
  const CtFrameHand onMember = { s->row >= 0 && s->row < 3, 8, 8 + s->row * MP_PITCH + 27 };   // (8,35), pitch 48
  const CtFrameHand onGear = { 1, 120, EQ_GEAR_Y(slot) - 1 };
  f->view = s->view; f->preview = s->preview; f->slot = slot;
  switch (s->view) {
  // The character select (the entered screen, and the ribbon's preview of it): party panels, ATK/DEF, TIME/G and the
  // selected member's full detail, plus the hand on the selected row. The cursor is $0054/$0412.
  case CT_EQUIP_SELECT:
    // The panels' dim is C2/9E76's (BG1 AND BG2), which reads $0412 BEFORE C2/9D17 stores the new cursor: it follows
    // the hand one frame late. The detail (C2/A22F) is drawn after the store: the new member at once. The select's own
    // frames end in C2/9D58 `JMP C2/A22F`, whose first call is C2/F28D: the clock of this frame. The frames that keep
    // the last one (CtMenuClockCells) do not get there: C2/A2CD's (C2/9C9F `JSR C2/A85C / JMP C2/A2CD`, the way back's
    // landing; the next frame's handler draws the minute, leg 92 f31229 / f31230), the A frame (C2/9C4C -> C2/A71E's
    // setup) and the screen's build frame (C2/9C31 -> C2/A11A).
    mColumnFill(m, scroll, s->brightRow, f);
    mDetailFill(h, mRowChar(m, scroll, s->row, lead), -1, &f->detail);   // (all equips bright)
    if (s->hand) f->hand = onMember;
    break;
  // C2/9DAF: the incoming member's panel is written off-screen (C2/A216) and toned dim (C2/9EB0), the column
  // block-copied (C2/EF05) into one strip, and each of twelve steps adds $0D22 (+-4) to the column's offset-per-tile V
  // ($5D42), cut to lines 16-159. The dim, $0412 / $71, the blip and the right-hand detail (C2/A22F) wait for the
  // twelfth step. menu2_equip_change.md.
  case CT_EQUIP_MEMBER_SLIDE: {
    const int old = scroll - s->dir;                         // the buffer still holds the old window
    // (the TIME cells: C2/9DAF's loop 29E06-29E3F yields inside the handler: C2/A22F is the twelfth frame's, after the
    // loop)
    mColumnFill(m, old, s->brightRow, f);
    f->incomingRow = s->dir > 0 ? 3 : -1;
    mPanelFill(m, mWindowSlot(m, old, f->incomingRow), &f->incoming);
    f->columnUp = s->dir > 0 ? 4 * s->step : -4 * s->step;
    mDetailFill(h, s->charId, -1, &f->detail);
    f->hand = onMember;
    break; }
  // C2/A71E + C2/A7B7: the gear panel's entry slide (menu2_shell_exit.md, "The gear panel's entry slide"). Each of 24
  // steps C2/A7B7 adds 6 to $5CC2 (the new column) and $0DAB to $5D42 (the party column, after $0D25 = (3 - $0412) * 8
  // steps) and rewrites the channel-6 BG3-V table.
  case CT_EQUIP_ENTRY: {
    int k = s->step;                                      // the steps done (1..23)
    int push = (3 - s->row) * 8;                          // $0D25
    f->columnUp = k > push ? 6 * (k - push) : 0;          // $5D42 - 0x61FF
    f->gearTop = CT_MENU_EQUIP_MARBLE_Y - 6 * k;          // the $26 band's first line: $26 = 6k lines, under $22 + $24
    mColumnFill(m, scroll, s->brightRow, f);   // (C2/A71E's steps run no C2/F28D: the cells of the last select frame)
    mDetailFill(h, mRowChar(m, scroll, s->row, lead), -1, &f->detail);
    f->slot = 0;                                        // string 7 at (5,42) = the Weapon record's cells from column 3
    break; }
  // C2/A85C: the way back, the entry slide run the other way (menu2_shell_exit.md, "The gear panel's way back"). After
  // the setup frame ($5CC2 = 0x60FF, $5D42 = 0x6000 | (48 * $0412 - 1)), 24 steps (C2/A970): $5CC2 -= 6, $5D42 -= $0DAB
  // (6 for $0D25 = 8 * $0412 steps), the gear column cut at line 207.
  case CT_EQUIP_EXIT: {
    int j = s->step;                                      // the steps done (0 = the setup frame .. 23; the 24th is also
                                                          //   C2/A2CD's rebuild, drawn as the member select)
    int push = 8 * s->row;                                // $0D25 when $0412 != 0 ($0DAB = 6 for those steps)
    f->columnUp = s->row ? 48 * s->row - 6 * (j < push ? j : push) : 0;   // ($5D42 & 0x1FF) + 1
    f->gearTop = 16 + 0x30 + 6 * j;                       // the 0x1D0 band's first line, under $22 = 0x30 + 6j
    // (the cells of before the gear panel: C2/A85C runs no C2/F28D. Playthrough leg 92 f31224-31229: 05:04 slides up 57
    // frames after the clock's 05:05, which the landing's rebuild draws)
    mColumnFill(m, scroll, s->row, f);
    mDetailFill(h, s->charId, slot, &f->detail);
    break; }
  // The gear select (substate 2) and the two frames its panel is built in. Stage 1: C2/A321's frame, the last of the
  // entry slide -- the left column built, the right detail still the member select's, no hand, no list. 2: the next
  // frame (C2/9C5E-9C67) -- the list drawn (C2/A569) and the hand on cell 0; the rows dim a frame later (C2/A3E2).
  // menu2_equip_change.md.
  case CT_EQUIP_GEAR:
    f->gearTop = EQ_GEAR_TOP;
    mPickedFill(m, s->charId, &f->picked);
    // C2/9C61 builds (C2/8953) and draws (C2/A569) the list while the cursor is on the gear rows. The list is BG3, on
    // only through HDMA channel 3, which C2/9ECD turns on from the gear select's first frame ($0D13 = 4D; C2/A321 left
    // C5): at stage 2 the rows are in VRAM but their layer is off. menu2_equip_change.md.
    if (s->stage == 0) mRowsFill(h, s, f);
    mDetailFill(h, s->charId, s->stage ? -1 : slot, &f->detail);   // the cursor slot bright, the others dim
    if (s->stage != 1) f->hand = onGear;                 // the hand on the cursor slot's item
    break;
  // The list box's climb, substate 2 -> 3 (C2/A41A -> C2/A4AF): eight passes of C2/A518, each adding 4 to the
  // offset-per-tile tables $5CC2 / $5D42 and to $96A3 and taking 4 off the band's line $96A0; then C2/A463 draws the
  // list with the hand (substate 3). menu2_equip_change.md.
  case CT_EQUIP_LIST:
    f->gearTop = EQ_GEAR_TOP - s->step;
    mPickedFill(m, s->charId, &f->picked);
    mDetailFill(h, s->charId, slot, &f->detail);
    if (!s->inList) f->hand = onGear;
    if (s->step < CT_MENU_EQ_LIST_RISE_PX) break;
    mRowsFill(h, s, f);
    if (s->previewId >= 0) mPreviewFill(m, s->charId, slot, s->previewId, f);
    // The hand on the highlighted candidate, at its nav record: C2/A321's $FF:BE6D loads the graph $FF:B731 = a length
    // byte (0x48, twelve records) then [x, y, up, down, left, right]; cells 4-11 are the list's rows, (8, 75 + 12 *
    // row), one line above the row's text origin. A slide leaves it there.
    { const int row = s->cell - s->scroll;
      if (s->inList && h->rom && h->romLen > ROM_EQUIP_NAV + 12 * 6 && row >= 0 && row < CT_EQUIP_ROWS) {
        const long r = ROM_EQUIP_NAV + (long)(4 + row) * 6;
        f->hand = (CtFrameHand){ 1, CtRomByte(h->rom, 0x400000L, r), CtRomByte(h->rom, 0x400000L, r + 1) };
      } }
    // The bottom bar: C2/A5DF's C2/F2F3, the description of $0D77 (the last id it staged), typed by C2/FA49's string
    // task one character a frame, as on the Item screen.
    f->descId = m[MR_DESC_DRAWN_ID];
    if (s->descN > 0 && CtMenuEquipDesc(f->descId, f->desc, CT_MENU_DESC_CAP) > 0 && s->descN < (int)strlen(f->desc))
      f->desc[s->descN] = 0;
    break;
  }
  if (s->scrollbar) CtMenuScrollbarFill(m, &f->bar);      // C2/8BB8 (task slot 4): OAM 30 / 31
}
