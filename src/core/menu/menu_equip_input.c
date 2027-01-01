// menu_equip_input.c - what the buttons do on the Equip / Status screen (C2/9C29): the member, the gear, its list.
#include "menu_input.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "menu_sfx.h"
#include "battle.h"           // CtBattleRom
#include "menu_tilebuf.h"
#include "menu_panel_poses.h"
#include "rom_tables.h"
#include "romview.h"
#include "menu_ram.h"
#include "battle_ram.h"
#include "bank7f_ram.h"

// C2/A051's head (2A054-2A07A), the member window as the Equip tab's builder leaves it: $0FC4 = $85 - 3 (or 0), $0413 <=
// $0FC4, $54 = $0412 held below $73; then $71 = row + scroll (2A1B5, 2A242).
void menuEquipWindow(CtMenuSession* ms, uint8_t* wr) {
  uint8_t* m = wr;
  int max = m[MR_MEMBER_LIST_COUNT] > 3 ? m[MR_MEMBER_LIST_COUNT] - 3 : 0, n = m[MR_ACTIVE_MEMBER_COUNT];
  m[MR_EQUIP_MEMBER_SCROLL_MAX] = (uint8_t)max;
  if (m[MR_EQUIP_MEMBER_SCROLL] > max) m[MR_EQUIP_MEMBER_SCROLL] = (uint8_t)max;
  int row = m[MR_EQUIP_MEMBER_ROW];
  if (row >= n) row = n ? n - 1 : 0;
  m[MR_EQUIP_MEMBER_ROW] = (uint8_t)row;
  m[MR_MEMBER_INDEX] = (uint8_t)(row + m[MR_EQUIP_MEMBER_SCROLL]);
  ms->statSlot = m[MR_ROSTER_SLOT + m[MR_MEMBER_INDEX]];      // (the $2980 slot the rest of the port keys on)
  ms->stat0412 = ms->statDimSlot = row;          // (rows of the window from here on)
}
// The ribbon's substate 0 (C2/99EA-9A0D): the remembered member, row + scroll, becomes the row of a window at its top;
// past the third row it is forgotten. The Tech's pair $0419 / $041A alike. Then the Equip tab's build.
void menuRibbonMembers(CtMenuSession* ms, uint8_t* wr) {
  uint8_t* m = wr;
  uint8_t eq = (uint8_t)(m[MR_EQUIP_MEMBER_ROW] + m[MR_EQUIP_MEMBER_SCROLL]);
  uint8_t te = (uint8_t)(m[MR_TECH_MEMBER_ROW] + m[MR_TECH_MEMBER_SCROLL]);
  m[MR_EQUIP_MEMBER_ROW] = eq < 3 ? eq : 0; m[MR_EQUIP_MEMBER_SCROLL] = 0;
  m[MR_TECH_MEMBER_ROW] = te < 3 ? te : 0; m[MR_TECH_MEMBER_SCROLL] = 0;
  ms->stat0412 = ms->statDimSlot = m[MR_EQUIP_MEMBER_ROW];
  if (ms->opt == 0) menuEquipWindow(ms, wr);             // C2/9A13 JSR C2/9B54 -> C2/A051
}
// C2/E9E2 before a list's page (C2/93BF): an arrow of this frame has moved $54 inside the window ($0DDB .. $0DDC) by then.
int menuArrowCell(const CtMenuSession* ms, const uint8_t* wr, int uHeld, int dHeld, int cell) {
  if (uHeld && !ms->prevU && cell > wr[MR_LIST_FIRST_CELL]) return cell - 1;
  if (dHeld && !ms->prevD && cell < wr[MR_LIST_LAST_CELL]) return cell + 1;
  return cell;
}
// fieldMenuScreenInput's arm for Equip / Status (screen 1, C2/9C29) and Tech (3). Moved out unchanged (D8).
void menuEquipInput(CtMenuSession* ms, uint8_t* wr, uint8_t* glb, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew) {
  // (screen 3, C2/B353): both are char-select -> read-only detail (Status page / Single-tech list).
  if (ms->statSub == 0 && ms->screen == 3 && ms->memSlide > 0) {
    // C2/B5C8's loop (2B60E-2B654), as C2/9DAF's; the twelfth settles (2B656-2B687: $0D30 := 0, C2/F566) and
    // C2/B54D goes on: $0419, C2/BC6F (the preview of $71's list, the blip for a new $84), C2/BE16.
    wr[MR_SCROLLBAR_POS] = (uint8_t)(wr[MR_SCROLLBAR_POS] + ms->memDir);
    if (++ms->memSlide < 12) { wr[MR_SLIDE_OFFSET] = (uint8_t)(4 * ms->memDir * ms->memSlide);
                               wr[MR_PARTY_SPRITE_Y_OFS] = (uint8_t)(-4 * ms->memDir * ms->memSlide);
                               wr[MR_SLIDE_COUNTER] = (uint8_t)(12 - ms->memSlide); }
    else {
      ms->memSlide = 0; wr[MR_SLIDE_COUNTER] = 0; wr[MR_SLIDE_STEP] = 0; wr[MR_PARTY_SPRITE_Y_OFS] = 0;
      wr[MR_FAST_SCROLL_REQ]--;                                                     // 2B6AA DEC $0D18
      int was71 = wr[MR_MEMBER_INDEX];
      wr[MR_MEMBER_INDEX] = (uint8_t)(wr[MR_TECH_MEMBER_ROW] + wr[MR_TECH_MEMBER_SCROLL]);
      ms->statSlot = wr[MR_ROSTER_SLOT + wr[MR_MEMBER_INDEX]];
      ms->stat0412 = ms->statDimSlot = wr[MR_TECH_MEMBER_ROW];
      if (wr[MR_MEMBER_INDEX] != was71) menuSfx(wr, 0x00, "charsel");
      menuStrF2F3(wr, 0x76 + ms->techTab, 1, 96, 10);                  // C2/B55B JSR C2/BE16
    }
  } else
  if (ms->statSub == 0 && ms->screen == 1 && ms->memSlide > 0) {
    // C2/9DAF's loop (29E06-29E3F): one step a frame -- $0DAB and the column's V += $0D22, $0D95 +-1 -- and a
    // yield; the twelfth leaves it: the column settled (29E41-29E6D), DEC $0D18, and C2/9D3D -- STZ $0D22,
    // C2/9E76 (the dim, $0412 unchanged), $0412, $71 = $54 + $0413, the blip for a new $71, C2/A22F.
    wr[MR_SCROLLBAR_POS] = (uint8_t)(wr[MR_SCROLLBAR_POS] + ms->memDir);
    if (++ms->memSlide < 12) { wr[MR_SLIDE_OFFSET] = (uint8_t)(4 * ms->memDir * ms->memSlide); wr[MR_SLIDE_COUNTER] = (uint8_t)(12 - ms->memSlide); }
    else {
      ms->memSlide = 0; wr[MR_SLIDE_COUNTER] = 0; wr[MR_SLIDE_STEP] = 0;
      wr[MR_FAST_SCROLL_REQ]--;                                                     // 29E72 DEC $0D18
      int was71 = wr[MR_MEMBER_INDEX];
      wr[MR_MEMBER_INDEX] = (uint8_t)(wr[MR_EQUIP_MEMBER_ROW] + wr[MR_EQUIP_MEMBER_SCROLL]);
      ms->statSlot = wr[MR_ROSTER_SLOT + wr[MR_MEMBER_INDEX]];
      ms->statDimSlot = ms->stat0412 = wr[MR_EQUIP_MEMBER_ROW];
      if (wr[MR_MEMBER_INDEX] != was71) menuSfx(wr, 0x00, "charsel");            // 29D4E CMP $83 / JSR C2/EAC2
    }
  } else if (ms->statSub == 0) {                   // char-select: hand on a party panel ($0054/$0412)
    menuEquipCharSelect(ms, wr, lHeld, rHeld, uHeld, dHeld, aNew, bNew);
  } else if (ms->statSub == 1 && ms->screen == 3) {   // ---- Tech list (ROM substate 3, C2/B6xx)
    menuTechList(ms, wr, lHeld, rHeld, uHeld, dHeld, aNew, bNew);
  } else if (ms->statSub == 2 && ms->screen == 3) {   // ---- Tech target overlay (substate 4)
    menuTechTarget(ms, wr, lHeld, rHeld, uHeld, dHeld, aNew, bNew);
  } else if (ms->statSub == 1 && ms->screen == 1 && ms->eqSlide >= 0 && ms->eqSlide < 25) {
    // C2/A71E's loop: C2/A7B7 once a frame, 24 steps, C2/A321's build on the 24th; then C2/9C5B's yield, and the
    // frame after runs C2/9C5E-9C67 -- the second blip and the list (C2/8953, C2/A569, FC1B). No input is read.
    if (++ms->eqSlide <= 24) mbEquipStep(wr, ms->eqSlide == 24);      // C2/A7B7 (and C2/A321 on the 24th)
    if (ms->eqSlide == 24) wr[MR_SCROLLBAR_HIDE]--;                              // C2/A321's build: 2A36F DEC $0D9A
    if (ms->eqSlide == 25) menuSfx(wr, 0x00, "equip-panel-open");     // C2/9C5E JSR C2/EAC2
  } else if (ms->statSub == 1 && ms->screen == 1 && ms->eqExit >= 0) {
    // C2/A85C: the B frame's yield, its build frame, its setup, then 24 steps (C2/A970); the 24th ends in C2/A2CD
    // (the member select rebuilt, $54 := $0412) and C2/9C39 reads input again from the frame after. None here.
    if (++ms->eqExit == 2) wr[MR_SCROLLBAR_HIDE]--;                              // the setup frame: 2A90A DEC $0D9A
    if (ms->eqExit == 1) mbEquipCloseBuild(wr);                       // C2/A862 $FF:BE5B
    else if (ms->eqExit == 2) mbEquipCloseSetup(wr);
    else if (ms->eqExit <= 26) mbEquipCloseStep(wr, ms->eqExit == 26); // C2/A970 (and C2/A2CD on the 24th)
    if (ms->eqExit == 26) { ms->statSub = 0; ms->statDimSlot = ms->stat0412 = wr[MR_EQUIP_MEMBER_ROW];   // C2/A2CD: $54 =
                            wr[MR_MEMBER_INDEX] = (uint8_t)(wr[MR_EQUIP_MEMBER_ROW] + wr[MR_EQUIP_MEMBER_SCROLL]);             //   $0412, $71,
                            menuMemberScrollbar(wr, &ms->sbTask); }                       //   C2/A2ED A170
  } else if (ms->statSub == 1 && ms->screen == 1 && ms->eqLRYield) {
    // C2/A04C's yield after an L/R switch: C2/9ECD goes on at C2/9ED6 -- the saved gear cursor, the dirty key
    // ($0077 + $71 changed: C2/9EFD yields again, C2/A45D the frame after) -- and reads no input.
    ms->eqLRYield = 0;
    if (ms->equipSlot != wr[MR_EQUIP_GEAR_CURSOR_SAVED]) menuSfx(wr, 0x00, "equip-slot");
    wr[MR_EQUIP_GEAR_CURSOR_SAVED] = (uint8_t)ms->equipSlot;
    { int key = (ms->equipSlot + wr[MR_MEMBER_INDEX]) & 0xFF;
      if (key != ms->eqKey) { ms->eqKey = key; ms->eqA45D = 1; } }
  } else if (ms->statSub == 1 && ms->screen == 1 && ms->eqA45D) {
    // C2/9EFD's yield, then C2/9F00 JSR C2/A45D: the frame after the dirty key changed reads no input -- the list is
    // rebuilt for the new (slot, member) here (C2/8953, drawn by C2/A569 + FC1B: the old one stays up until now) and
    // the scrollbar task spawned (C2/A4A3 -> C2/8B93: STZ $0D9A).
    ms->eqA45D = 0;
    ms->eqCount = menuEqCandidates(wr, ms->equipSlot, ms->statChar, ms->eqCand, ms->eqCnt);
    wr[MR_SCROLLBAR_X] = 0x68; wr[MR_SCROLLBAR_Y_BASE] = 0x62;          // C2/A45D LDX #6268 / STX $0D92
    menuEqScrollbarSeed(wr, ms->eqCount);           // C2/A463
    ms->sbTask = 1; wr[MR_SCROLLBAR_HIDE] = 0;
  } else if (ms->statSub == 1) {                   // gear-slot select (ROM substate 2, C2/9C70)
    menuEquipSlotSelect(ms, wr, lHeld, rHeld, uHeld, dHeld, aNew, bNew);
  } else if (ms->eqListRise >= 0) {                // C2/A4AF's loop: one pass a frame, no input read
    ms->eqListRise += 4;
    menuEqSlideDp(wr, 0, 1);                       // C2/A518's pass: $22 / $24 += $26
    wr[MR_SCROLLBAR_HIDE] = 0xE5;                             // C2/A518: 2A560 LDA #E5 / STA $0D13 / STA $0D9A
    if (ms->eqListRise >= CT_MENU_EQ_LIST_RISE_PX) { ms->eqListRise = -1; ms->eqListFresh = 1;   // the list is drawn
                                                     wr[MR_SCROLLBAR_X] = 0x68; wr[MR_SCROLLBAR_Y_BASE] = 0x42;   // C2/A42C LDX #4268
                                                     menuEqScrollbarSeed(wr, ms->eqCount);   // C2/A463
                                                     ms->sbTask = 1; wr[MR_SCROLLBAR_HIDE] = 0;     // (C2/A432 -> A463 -> 8B93)
                                                     // C2/A441-A44D `LDX #0025 / STX $9698 / LDA $0F00,X / JSR
                                                     // C2/F2F3 / INC $00C1`: the bar takes the list's byte
                                                     // $25. C2/A44D-A45A `INC $00C1 / LDA #DF / STA $0D13 /
                                                     // LDA #04 / STA $54 / PLP / JMP C2/EAC2`: the list is
                                                     // live and blips. menu2_equip_change.md.
                                                     menuStrF2F3(wr, wr[MR_EQUIP_CANDIDATE_ID + 0x25], 0, 24, 1);
                                                     if (g_strRun) g_strWait++;
                                                     menuSfx(wr, 0x00, "equip-list-drawn"); }
  } else if (ms->eqListFall > 0) {                 // C2/A64D's yield, then C2/A697's loop: no input read
    ms->eqListFall -= 4;
    menuEqSlideDp(wr, 0, 0);                       // C2/A518's pass: $22 / $24 += $26
    wr[MR_SCROLLBAR_HIDE] = 0xE5;                             // C2/A697: 2A6D1 DEC $0D9A, then C2/A518's E5 each step
    if (ms->eqListFall <= 0) { ms->eqListFall = 0; ms->statSub = 1; ms->eqRowsHold = 1;     // the gear panel;
                               wr[MR_SCROLLBAR_X] = 0x68; wr[MR_SCROLLBAR_Y_BASE] = 0x62;   // C2/A667 JSR C2/A45D: its seeds
                               menuEqScrollbarSeed(wr, ms->eqCount); wr[MR_SCROLLBAR_HIDE] = 0;   //   and spawn
                               ms->sbTask = 0; ms->eqKey = -1; }   // C2/A667's spawn, then C2/9CEF $84 := FF and
                                                                    //   C2/9CF7's kill of slot 4 in the same frame
  } else if (ms->eqSlideStep > 0) {                // C2/9F90's loop (C2/9F05 has not returned): no input
    if (ms->eqSlideStep < 3) {                     // 29F9A $0DAB += $0D22, 29FA4 $0D95 +-1, 29FAF DEC $0D24,
      int dir = ms->eqSlideO > 0 ? 1 : -1;         //   29FB4 JSR C2/EB1F: the table at the new $0DAB, a yield
      ms->eqSlideStep++; ms->eqSlideO = 3 * dir * ms->eqSlideStep;
      wr[MR_SLIDE_OFFSET] = (uint8_t)ms->eqSlideO; wr[MR_SLIDE_COUNTER] = (uint8_t)(4 - ms->eqSlideStep);
      wr[MR_SCROLLBAR_POS] = (uint8_t)(wr[MR_SCROLLBAR_POS] + dir);
    } else {                                       // the 4th step: $0D24 reaches 0 -> 29FB9: $0D95 = $0FC8 x 4,
      ms->eqSlideStep = 0; ms->eqSlideO = 0;       //   C2/9FDE shifts the buffer a slot, the table back ($9710),
      wr[MR_SLIDE_OFFSET] = 0x0C; wr[MR_SLIDE_COUNTER] = 0;           //   $0D22 := 0; C2/9F05 returns and C2/9CB2 previews
      wr[MR_SLIDE_STEP] = 0; wr[MR_SCROLLBAR_POS] = (uint8_t)(ms->eqScroll * 4);
      if (ms->eqCell >= 0 && ms->eqCell < ms->eqCount) {
        menuStrF2F3(wr, ms->eqCand[ms->eqCell], 0, 24, 1);   // C2/A5C3 -> C2/A5DF
        ms->eqPrevId = ms->eqCand[ms->eqCell]; }
    }
  } else {                                         // candidate list (ROM substate 3, C2/9CA5)
    // C2/9F05: the L/R page first (C2/93BF on $0DD9 = $0FC8) -- a moved page redraws the rows, blips and
    // returns (C2/9F26), and the $0D95 it wrote becomes quarter rows (C2/9F14 JSR C2/8BA6); a clamp alone
    // only moves the cursor to the first / last cell ($0DDB 4 / $0DDC) and falls through to the Up/Down.
    int eqPaged = 0;
    { const int pg = ms->pageBits;
      if (pg) {
        int cell = 4 + ms->eqCell - ms->eqScroll, wasCell = cell;
        wr[MR_LIST_PAGE_SCROLL] = (uint8_t)ms->eqScroll;                        // 29F07 LDA $0FC8 / STA $0DD9
        wr[MR_CURSOR_CELL_BEFORE] = (uint8_t)cell;                                // ($81 = the cell before, C2/E9E5)
        cell = menuArrowCell(ms, wr, uHeld, dHeld, cell);
        if (CtMenuListPage(wr, pg, &cell)) {
          ms->eqScroll = wr[MR_LIST_PAGE_SCROLL]; wr[MR_EQUIP_LIST_SCROLL] = (uint8_t)ms->eqScroll;   // 29F1D STA $0FC8
          wr[MR_SCROLLBAR_POS] = (uint8_t)(wr[MR_SCROLLBAR_POS] * 4);                  // 29F14 JSR C2/8BA6
          ms->eqCell = ms->eqScroll + cell - 4; eqPaged = 1;
          menuSfx(wr, 0x00, "equip-cand-page");                   // 29F26 JSR C2/EAC2
          menuSfx(wr, 0x00, "equip-cand");                        // 29CBD: $81 (FF) != $54
        } else if (cell != wasCell) {
          ms->eqCell = ms->eqScroll + cell - 4;
          menuSfx(wr, 0x00, "equip-cand");                        // 29CBD: the clamp moved $54
        }
        if (!eqPaged) ms->prevU = ms->prevD = 1;               // (293D9 / 293F0 overwrote the arrow's $54)
      } }
    // C2/EA53's head: with a scroll range ($57), Start held ($00F2 bit0) counts $0D18 down -- negative, it
    // skips every later slide (29F90 LDA $0D18 / BMI).
    if (!eqPaged && wr[MR_LIST_SCROLL_RANGE] && (wr[MR_PAD_HELD] & 1)) wr[MR_FAST_SCROLL_REQ]--;
    // Up/Down walk the list; with more than 8 candidates the window scrolls instead of wrapping.
    int eqSlid = 0;
    if (!eqPaged && ((uHeld && !ms->prevU) || (dHeld && !ms->prevD))) {
      int was = ms->eqCell, scWas = ms->eqScroll;
      ms->eqCell += (dHeld && !ms->prevD) ? +1 : -1;
      if (ms->eqCell < 0) ms->eqCell = (ms->eqCount <= 8) ? ms->eqCount - 1 : 0;
      if (ms->eqCell >= ms->eqCount) ms->eqCell = (ms->eqCount <= 8) ? 0 : ms->eqCount - 1;
      if (ms->eqCell < ms->eqScroll) ms->eqScroll = ms->eqCell;
      if (ms->eqCell > ms->eqScroll + 7) ms->eqScroll = ms->eqCell - 7;
      if (ms->eqScroll != scWas) {                                  // C2/9F4A: the row past the edge --
        int dir = ms->eqScroll > scWas ? 1 : -1;                    //   C2/EB9B ($0D22 +-3, $0D24 4), then
        wr[MR_EQUIP_LIST_SCROLL] = (uint8_t)ms->eqScroll;                         //   C2/9F5E INC/DEC $0FC8 and the row
        CtMenuListSlideSeed(wr, dir);                               //   drawn into slot 8 ($53C6)
        if (!(wr[MR_FAST_SCROLL_REQ] & 0x80)) {                                 // 29F90: the loop's first step, this frame
          ms->eqSlideStep = 1; ms->eqSlideO = 3 * dir; eqSlid = 1;
          wr[MR_SLIDE_OFFSET] = (uint8_t)ms->eqSlideO; wr[MR_SLIDE_COUNTER] = 3;
          wr[MR_SCROLLBAR_POS] = (uint8_t)(scWas * 4 + dir);
        } else { wr[MR_SCROLLBAR_POS] = (uint8_t)(ms->eqScroll * 4); wr[MR_SLIDE_STEP] = 0; }   //   (no loop: 29FB9 at once)
      }
      if (ms->eqCell != was) menuSfx(wr, 0x00, "equip-cand");
      else menuSfxSilent("equip-cand-edge");
    }
    if (!eqSlid && ms->eqCell >= 0 && ms->eqCell < ms->eqCount) {   // C2/A5C3's preview -> C2/A5DF `LDA
      menuStrF2F3(wr, ms->eqCand[ms->eqCell], 0, 24, 1);   //   $04C9 / JSR C2/F2F3`: the description, typed
      ms->eqPrevId = ms->eqCand[ms->eqCell]; }              //   from this frame (not while C2/9F90 loops)
    if (eqSlid) { }
    else if (aNew && ms->eqCell >= 0 && ms->eqCell < ms->eqCount) {
      // Commit (C2/9CC1): the old piece goes back in the bag, the new one comes out, the sheet's
      // derived block is recomputed, and the SFX is id $B5 -- not the ordinary blip (C2/9CDE).
      memcpy(ms->eqShowCand, ms->eqCand, sizeof ms->eqCand);   // (C2/A64D's frame keeps the rows C2/A569
      ms->eqShowCount = ms->eqCount;                           //  drew: the new list is C2/A45D's, after the
                                                                       //  descent)
      CtMenuEquipApply(wr, glb, ms->statChar, ms->equipSlot, ms->eqCand[ms->eqCell]);
      menuSfx(wr, 0xB5, "equip-commit");
      menuSfx(wr, 0x00, "equip-commit-blip");      // C2/9CE4 JSR C2/EAC2: behind the $B5's throttle -- staged in
                                                   //   $1E00 / $1E01, never posted (C2/EB0E)
      ms->eqCount = menuEqCandidates(wr, ms->equipSlot, ms->statChar, ms->eqCand, ms->eqCnt);
      if (ms->eqCell >= ms->eqCount) ms->eqCell = ms->eqCount ? ms->eqCount - 1 : 0;
      if (ms->eqScroll > ms->eqCell) ms->eqScroll = ms->eqCell;
      ms->eqListFall = 32;                         // both A and B go back to the gear panel through C2/A64D
      mbListClose(wr);
      menuEqSlideDp(wr, 1, 0);                     // C2/A64D -> C2/A697's offsets (C2/A6BE-A6CB)
    } else if (bNew) {
      memcpy(ms->eqShowCand, ms->eqCand, sizeof ms->eqCand);   // (nothing moved: the same rows)
      ms->eqShowCount = ms->eqCount;
      ms->eqListFall = 32;                         // discard (C2/9CB4 -> C2/A64D): its hand swap, this frame
      mbListClose(wr);
      menuEqSlideDp(wr, 1, 0);                     // C2/A64D -> C2/A697's offsets (C2/A6BE-A6CB)
      menuSfx(wr, 0x00, "equip-cand-back");
    }
  }
}
// menuEquipInput's arm for the gear-slot select (ROM substate 2, C2/9C70). Moved out unchanged (D8).
void menuEquipSlotSelect(CtMenuSession* ms, uint8_t* wr, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew) {
  ms->eqSlide = -1;                              // (the build's tail is over: substate 2's own handler)
  // C2/9C70 is one branch a frame: Left ($5A bit 1) goes back, else A opens the list, else B goes back, else
  // C2/9ECD moves the cursor.
  int eqBack = (lHeld && !ms->prevL) || (!aNew && bNew);
  if (eqBack) {
    ms->eqExit = 0;                              // C2/9C98 $68 := 1, C2/9C9C JSR C2/EAC2, C2/9C9F JSR C2/A85C
    menuSfx(wr, 0x00, "equip-back");
  } else if (!aNew) {            // Up/Down cycle the 4 gear slots (Weapon..Accessory).
                                                 // The `&3` ring is the ROM's nav graph for cells
    if (uHeld && !ms->prevU) ms->equipSlot = (ms->equipSlot + 3) & 3;   // 0..3 (up=03 dn=01 / 00 02 /
    if (dHeld && !ms->prevD) ms->equipSlot = (ms->equipSlot + 1) & 3;   // 01 03 / 02 00).
    // C2/A00B -- L/R switch the member: $0D1D's page bits (C2/E9B5: $F4 & $2999 -> bit1, the next member;
    // $F4 & $299A -> bit0, the previous), X = $71 stepped over the list length $85 with wrap; a change
    // stores $71 / $0412 / $0413 (the 3-wide window), blips, redraws the panel for the member (C2/A21F:
    // $0D68 / C2/8820 / C2/9137 / the portrait) and yields -- C2/9ED6 onwards runs the next frame.
    const int pg = ms->pageBits;
    if (pg) {
      int x = wr[MR_MEMBER_INDEX], n = wr[MR_MEMBER_LIST_COUNT];
      if (pg & 2) { if (++x >= n) x = 0; }                     // 2A022 INX / CPX $85 / BCC / LDX #00
      else if (--x < 0) x = n - 1;                             // 2A01B DEX / BPL / LDX $85 / DEX (DEX INX)
      int was = wr[MR_MEMBER_INDEX];
      wr[MR_MEMBER_INDEX] = (uint8_t)x; wr[MR_EQUIP_MEMBER_ROW] = (uint8_t)x;        // 2A02B STX $71 / STX $0412
      if (x != was) {
        wr[MR_EQUIP_MEMBER_SCROLL] = 0;                                        // 2A032 STZ $0413
        if (x - 2 >= 0) { wr[MR_EQUIP_MEMBER_SCROLL] = (uint8_t)(x - 2); wr[MR_EQUIP_MEMBER_ROW] = 2; }
        menuSfx(wr, 0x00, "equip-member");                     // 2A043 JSR C2/EAC2
        ms->statSlot = wr[MR_ROSTER_SLOT + x];                         // C2/A242 $71 = $0412 + $0413 -> the sheet
        ms->statChar = wr[BR_PARTY_CHAR_ID + ms->statSlot] & 7;
        ms->stat0412 = wr[MR_EQUIP_MEMBER_ROW];
        ms->eqLRYield = 1;                                     // 2A04C JSR C2/821E
        mbPoison("gear panel member");                         //   (C2/A21F's redraw: not modelled)
      }
    }
    if (!ms->eqLRYield) {
    // C2/9ED6 LDA $54 / CMP $0FC5 / STA $0FC5 / BEQ / JSR C2/EAC2: against the saved gear cursor (zeroed by the
    // open's fill, kept across visits), not the previous frame's
    if (ms->equipSlot != wr[MR_EQUIP_GEAR_CURSOR_SAVED]) menuSfx(wr, 0x00, "equip-slot");
    wr[MR_EQUIP_GEAR_CURSOR_SAVED] = (uint8_t)ms->equipSlot;
    // C2/9EF1: the dirty key $84 = $0077 + $71 (slot + roster index); a change yields (C2/9EFD) and the list
    // is rebuilt the next frame (C2/A45D, above)
    { int key = (ms->equipSlot + wr[MR_MEMBER_INDEX]) & 0xFF;
      if (key != ms->eqKey) { ms->eqKey = key; ms->eqA45D = 1; } }
    }
  } else {
    // A on a gear row: C2/9C88 `LDA $0FC6 / BNE` enters the list; C2/9C8D `JMP C2/EACC` buzzes (id $01)
    // when the count is zero.
    ms->eqCount = menuEqCandidates(wr, ms->equipSlot, ms->statChar, ms->eqCand, ms->eqCnt);
    if (ms->eqCount > 0) { mbListOpen(wr);                       // C2/9C95 JMP C2/A41A
                           ms->statSub = 2; ms->eqCell = 0; ms->eqScroll = 0; ms->eqListRise = 4;
                           menuEqSlideDp(wr, 1, 1); menuEqSlideDp(wr, 0, 1);   // C2/A4AF's offsets, its first pass
                           wr[MR_SCROLLBAR_HIDE] = 0xE5;             // C2/A41A -> C2/A4AF's first step: 2A565
                           menuSfx(wr, 0x00, "equip-list-open"); }
    else                   menuSfx(wr, 0x01, "equip-list-empty");   // C2/9C8D -> C2/EACC, id $01
  }
}
// menuEquipInput's arm for the char-select (a hand on a party panel, $0054/$0412). Moved out unchanged (D8).
void menuEquipCharSelect(CtMenuSession* ms, uint8_t* wr, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew) {
  ms->eqExit = -1;                               // (C2/A2CD's frame is over)
  // C2/9C39 on screen 1 is one branch a frame: Right ($5A bit 0) or A confirms, else B goes back, else C2/9D17
  // moves the cursor (and only then runs C2/9E76 and stores $0412).
  int eqKey = ms->screen == 1 && ((rHeld && !ms->prevR) || aNew || bNew);
  if (ms->screen == 1 && !eqKey) mbTone(wr[MR_EQUIP_MEMBER_ROW]);   // C2/9D17 -> 9D40 JSR C2/9E76 every frame, before 9D45's store
  if (!eqKey) ms->statDimSlot = ms->stat0412;    // C2/9D40 JSR C2/9E76 reads $0412 before 9D45 stores it
  if (ms->screen == 1 && !eqKey && ((uHeld && !ms->prevU) || (dHeld && !ms->prevD))) {
    // C2/9D17 on the member window: C2/E9E2 walks FF/B71E (rows 0-1-2, an edge Up from 0 and Down from 2);
    // a list that fits ($0FC4 = 0) wraps over $85 (a row past it -> 0, the Up edge -> $85 - 1, the Down edge
    // -> 0); a longer one scrolls $0413 at the edges instead (C2/9D5B, no wrap). Then $0412, $71, the blip.
    int dir = (dHeld && !ms->prevD) ? +1 : -1, row = wr[MR_EQUIP_MEMBER_ROW], edge = 0;
    if (dir > 0) { if (row < 2) row++; else edge = 1; } else { if (row > 0) row--; else edge = 1; }
    int n85 = wr[MR_MEMBER_LIST_COUNT], fc4 = wr[MR_EQUIP_MEMBER_SCROLL_MAX];
    if (fc4) {
      int sc = wr[MR_EQUIP_MEMBER_SCROLL];
      if (edge && dir > 0 && wr[MR_EQUIP_MEMBER_SCROLL] < fc4) wr[MR_EQUIP_MEMBER_SCROLL]++;        // 29D87 CMP $0FC4 / BCS / INC
      else if (edge && dir < 0 && wr[MR_EQUIP_MEMBER_SCROLL] > 0) wr[MR_EQUIP_MEMBER_SCROLL]--;     // 29D61 DEC / BMI
      if (wr[MR_EQUIP_MEMBER_SCROLL] != sc) {                                        // C2/9DAF: its first step now
        mbPoison("member slide");                                    //   (its C2/EF05 copies, C2/9EB0, FC06)
        ms->memSlide = 1; ms->memDir = dir;
        wr[MR_SLIDE_STEP] = (uint8_t)(4 * dir); wr[MR_SLIDE_OFFSET] = wr[MR_SLIDE_STEP];    //   ($0D22 +-4, $0D24 12 - 1)
        wr[MR_SLIDE_COUNTER] = 11; wr[MR_SCROLLBAR_POS] = (uint8_t)(wr[MR_SCROLLBAR_POS] + dir);   //   29E1A INC / 29E20 DEC $0D95
        goto menuMemSlideStart;                                      //   (the rest after the loop)
      }
    } else {
      if (row >= n85) row = 0;                                       // 29D2C CMP $85 / BCS -> 0
      else if (edge) row = row ? 0 : (n85 ? n85 - 1 : 0);            // 29D34 LDA $54 / BNE; LDX $85 / DEX
    }
    int was71 = wr[MR_MEMBER_INDEX];
    wr[MR_EQUIP_MEMBER_ROW] = (uint8_t)row; wr[MR_MEMBER_INDEX] = (uint8_t)(row + wr[MR_EQUIP_MEMBER_SCROLL]);   // 29D45 / 29D4C
    ms->statSlot = wr[MR_ROSTER_SLOT + wr[MR_MEMBER_INDEX]];
    if (wr[MR_MEMBER_INDEX] != was71) menuSfx(wr, 0x00, "charsel");        // 29D4E CMP $83 / JSR C2/EAC2
    else menuSfxSilent("charsel-refused");
  }
  if (0) { menuMemSlideStart: ; }
  if (ms->screen == 3) wr[MR_FAST_SCROLL_REQ] = 0;           // C2/B545 STZ $0D18, every frame of the char select
  if (ms->screen == 3 && ((uHeld && !ms->prevU) || (dHeld && !ms->prevD))) {
    // C2/B542 JSR C2/EA53 over cells 0B-0D (FF/B7A6: an edge Up from 0B and Down from 0D): no range, the
    // edge wraps (Down -> $0DDB, Up -> $0DDC) and a cell past $0DDC -> $0DDB; a range -> C2/B568: Up while
    // $041A > 0, Down while $041A + 3 < $85 (2B599 ADC #03 / CMP $85). $0419 = $54 - 0B (C2/B54D).
    int dir = (dHeld && !ms->prevD) ? +1 : -1, cell = 0x0B + wr[MR_TECH_MEMBER_ROW], edge = 0;
    if (dir > 0) { if (cell < 0x0D) cell++; else edge = 1; } else { if (cell > 0x0B) cell--; else edge = 1; }
    int was71 = wr[MR_MEMBER_INDEX];
    if (!wr[MR_LIST_SCROLL_RANGE]) {
      if (edge) cell = dir > 0 ? wr[MR_LIST_FIRST_CELL] : wr[MR_LIST_LAST_CELL];            // 2EA6A AND #04
      if (wr[MR_LIST_LAST_CELL] < cell) cell = wr[MR_LIST_FIRST_CELL];                       // 2EA78 CMP / BCC
    } else if (edge) {
      int sc = wr[MR_TECH_MEMBER_SCROLL];
      if (dir < 0 && wr[MR_TECH_MEMBER_SCROLL] > 0) wr[MR_TECH_MEMBER_SCROLL]--;                    // 2B56E DEC / BMI
      else if (dir > 0 && wr[MR_TECH_MEMBER_SCROLL] + 3 < wr[MR_MEMBER_LIST_COUNT]) wr[MR_TECH_MEMBER_SCROLL]++;  // 2B599
      if (wr[MR_TECH_MEMBER_SCROLL] != sc) {                                        // C2/B5C8: its first step now
        ms->memSlide = 1; ms->memDir = dir;
        wr[MR_SLIDE_STEP] = (uint8_t)(4 * dir); wr[MR_SLIDE_OFFSET] = wr[MR_SLIDE_STEP]; wr[MR_SLIDE_COUNTER] = 11;
        wr[MR_PARTY_SPRITE_Y_OFS] = (uint8_t)(-4 * dir);                            // 2B60E $0D30 -= $0D22
        wr[MR_SCROLLBAR_POS] = (uint8_t)(wr[MR_SCROLLBAR_POS] + dir);
        goto menuTechSlideStart;                                     // (C2/B54D after the loop)
      }
    }
    wr[MR_TECH_MEMBER_ROW] = (uint8_t)(cell - 0x0B);
    wr[MR_MEMBER_INDEX] = (uint8_t)(wr[MR_TECH_MEMBER_ROW] + wr[MR_TECH_MEMBER_SCROLL]);
    ms->statSlot = wr[MR_ROSTER_SLOT + wr[MR_MEMBER_INDEX]];
    if (wr[MR_MEMBER_INDEX] != was71) menuSfx(wr, 0x00, "charsel");           // (C2/BC6F's $84 changed)
    else menuSfxSilent("charsel-refused");
  }
  if (0) { menuTechSlideStart: ; }
  if (ms->screen != 1 && ms->screen != 3 && !eqKey && ((uHeld && !ms->prevU) || (dHeld && !ms->prevD))) {   // Up/Down cycle occupied slots (wrap, skip
    int dir = (dHeld && !ms->prevD) ? +1 : -1;           //   empty) -- oracle: Down 0<->1 on 2-member
    int slotWas = ms->statSlot;                         //   party; never lands on a $80-empty slot
    for (int k = 0; k < 3; k++) {
      ms->statSlot = (ms->statSlot + dir + 3) % 3;
      if (!(wr[BR_PARTY_CHAR_ID + ms->statSlot] & 0x80)) break;
    }
    // C2/9D4E CMP $83 / STA $83 / C2/9D52 BEQ ->9D57 / C2/9D54 JSR C2/EAC2: the blip is on
    // the composite cursor changing, so a one-character roster is silent.
    if (ms->statSlot != slotWas) menuSfx(wr, 0x00, "charsel");   // C2/9D54 -> EAC2, id $00
    else menuSfxSilent("charsel-refused");
  }
  if (!eqKey && !aNew && !bNew)
    ms->stat0412 = ms->screen == 1 ? wr[MR_EQUIP_MEMBER_ROW] : ms->screen == 3 ? wr[MR_TECH_MEMBER_ROW] : ms->statSlot;   // C2/9D45
  if (ms->screen != 3) wr[MR_EQUIP_MEMBER_ROW] = (uint8_t)ms->stat0412;         //   (screen 1: the row; the Tech's is $0419)
  if (ms->screen == 3 && ((rHeld && !ms->prevR) || (lHeld && !ms->prevL))) {
    // C2/B520: Left/Right move the tab with wrap, and the ROM's redraw gate is the composite
    // $84 = (charIdx << 4) | tab changing -- so a tab move blips like a cursor move.
    ms->techTab = (ms->techTab + ((rHeld && !ms->prevR) ? 1 : 2)) % 3;
    wr[MR_TECH_TAB] = (uint8_t)ms->techTab;           // C2/B53F STX $0418
    ms->techRow = 0; ms->techScroll = 0;
    menuSfx(wr, 0x00, "tech-tab");
  }
  int eqGo = aNew || (ms->screen == 1 && rHeld && !ms->prevR);   // C2/9C3C: Right confirms too
  if (eqGo) {                                    // A confirms -> the detail (Equip slot-select / Tech list)
    ms->clockKept = 1;                           // (C2/9C4C: C2/A71E's setup, not C2/9D17 -> C2/A22F)
    if (ms->screen == 3) {
      // C2/B38F: A on a character whose list for this tab is empty is refused with the buzz.
      CtMenuHost th; memset(&th, 0, sizeof th); th.mem = wr;
      { long rl2 = 0; th.rom = CtBattleRom(&rl2); th.romLen = rl2; }
      int tt[64];
      int tn = CtMenuTechList(&th, wr[BR_PARTY_CHAR_ID + ms->statSlot] & 7, ms->techTab, tt, NULL, NULL, NULL, 64);
      if (tn == 0) { menuSfx(wr, 0x01, "tech-list-empty"); goto menuTechRefused; }
      ms->techRow = 0; ms->techScroll = 0;      // C2/BC87 STZ $0F48
      ms->techSlide = 0; ms->techPageTop = -1; ms->techColRow = -1;
      wr[MR_SPRITE_ADVANCE_BUDGET] = 2;                           // C2/B39F JSR C2/B9E1: $0D75 = 2 (C2/B9E6)
      ms->techListRan = 0; ms->techListIn = 1;
      wr[MR_SCROLLBAR_POS] = 0; wr[MR_LIST_FIRST_CELL] = 0;           // C2/B3A2 JSR C2/BB50: $0D95 = $0F4A x 4, $0DDB 0,
      CtMenuListWindow(wr, 8, tn, 0x1500);      //   8 a page over $0F49, $4204 = 1500, $0D94 x 4,
      wr[MR_SCROLLBAR_MAX] = (uint8_t)(wr[MR_SCROLLBAR_MAX] * 4);   //   X/Y E8/32
      wr[MR_SCROLLBAR_X] = 0xE8; wr[MR_SCROLLBAR_Y_BASE] = 0x32;
    }
    ms->statSub = 1; ms->statChar = wr[BR_PARTY_CHAR_ID + ms->statSlot] & 7;
    if (ms->screen != 1)                         // $71 = the member's index in the list C2/816A packed
      for (int y = 0; y < 9; y++)                //   (screen 1 keeps it: $0412 + $0413)
        if (wr[MR_ROSTER_SLOT + y] == ms->statSlot && wr[MR_ROSTER_CHAR + y] != 0xFF) { wr[MR_MEMBER_INDEX] = (uint8_t)y; break; }
    ms->equipSlot = 0;                           // C2/A321 STZ $54
    if (ms->screen == 1) { ms->eqSlide = 0; ms->eqKey = -1; ms->eqA45D = 0;     // C2/9C4C $84 := FF; C2/9C55
                           wr[MR_SCROLLBAR_HIDE]--;                                      //   (C2/A76C DEC $0D9A)
                           mbEquipOpen(wr); }                                 //   (C2/A71E's setup)
                                                                              //   JSR C2/A71E: this frame is its setup
    ms->eqCount = menuEqCandidates(wr, 0, ms->statChar, ms->eqCand, ms->eqCnt);   // C2/9E9A
    menuSfx(wr, 0x00, "charsel-confirm");        // C2/9C52 -> EAC2, id $00 (blip #2 is C2/9C5E's, below)
  }
  menuTechRefused: ;
  if (ms->screen == 3) {
    ms->techFresh = 0;                           // substate 1 (C2/B365) then 2: the list is C2/BC6F's now
    if (eqGo && ms->statSub == 1) wr[MR_DESC_DRAWN_VALUE_ID]--;  // C2/B39C DEC $0D78: the tech line redraws in the list
    else if (!eqGo && !bNew)     // C2/B520 -> C2/B55B JSR C2/BE16: the tab name, ten
      menuStrF2F3(wr, 0x76 + ms->techTab, 1, 96, 10);   //   characters a step at x 96
  }
  if (bNew && !(ms->screen == 1 && eqGo)) {
    ms->screen = 0;                              // B -> ribbon ($0067 1->0)
    mbProgram(wr, 0xBD2E);                       // (C2/9B71's C2/9B8F; C2/A101 writes no tilemap)
    ms->clockKept = 1;                           // (C2/9A98 -> C2/9B71 -> C2/A101: no C2/F28D)
    menuSfx(wr, 0x00, "back-to-ribbon");         // C2/9C6D -> C2/9A98 -> C2/9AAA JMP C2/EAC2
  }
}
