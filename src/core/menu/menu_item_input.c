// menu_item_input.c - what the buttons do on the Item screen: the bag, an item's use, the party it is used on.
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

// fieldMenuScreenInput's arm for the Item screen (2, C2/AA34). Moved out unchanged (D8).
void menuItemInput(CtMenuSession* ms, uint8_t* wr, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew) {
  // Interactive item menu. The $54 cursor is unified: list rows, the Use/Move & Organize labels, the Use
  // targets. The list is direct-indexed (holes kept, C2/AE43): a 10-row window over all 242 slots (C2/ADF6 LDY
  // #$00F2); scroll $0416 clamps to [0..232], row $54 to [0..9]. menu2_item_rest.md.
  if (ms->itemScroll > 232) ms->itemScroll = 232;
  if (ms->itemScroll < 0) ms->itemScroll = 0;
  if (ms->itemRow > 9) ms->itemRow = 9;
  if (ms->itemRow < 0) ms->itemRow = 0;
  int partyN = 0;                                  // active party size ($0073)
  for (int k = 0; k < 3; k++) if (!(wr[BR_PARTY_CHAR_ID + k] & 0x80)) partyN++;
  if (partyN < 1) partyN = 1;
  // C2/E984: a frame whose $68 differs from the one its last call saw ($0D17) takes no A or B -- the edge is
  // lost, not deferred. C2/AB4A (the organize) makes no call, so the labels it hands back to are not deaf.
  if (ms->itemSub != 4) {
    if (ms->itemSub != ms->itemSubSeen) aNew = bNew = ms->pageBits = 0;
    ms->itemSubSeen = ms->itemSub;
  }
  if (ms->itemOrg == 1) {                           // -- Organize (C2/AB4A), frame 1: C2/AB62 sorts the bag and
    memcpy(ms->itemShowBag, wr + BR_INVENTORY_ID, 0x200);    //   C2/821E yields; the rows on screen stay the old ones
    CtMenuItemOrganize(wr);
    ms->itemOrg = 2;
  } else if (ms->itemOrg == 2) {                    // frame 2: C2/AE43 + FBE3 (the sorted rows), $54 := 0A,
    ms->itemOrg = 0; ms->itemLabel = 0; ms->itemSub = 1;   //   $68 := 1. It never touches $0415/$0416.
  } else if (ms->itemTgt >= 0 && ms->itemTgtBuild == 1) {   // C2/AF42 after its first yield: C2/AFED lays the
    ms->itemTgtBuild = 2; wr[MR_SPRITE_ADVANCE_BUDGET] = 1;           //   three panels ($0D75 = 1, FBEA) -- with the HP/MP they
    for (int k = 0; k < 3; k++) {                   //   hold now -- and C2/F643 the sprites; no input
      int pid = wr[BR_PARTY_CHAR_ID + k] & 7;
      ms->itemShown[k][0] = (uint16_t)(wr[BR_CHAR_SHEET + 3 + pid * 0x50] | (wr[BR_CHAR_SHEET + 4 + pid * 0x50] << 8));
      ms->itemShown[k][1] = (uint16_t)(wr[BR_CHAR_SHEET + 7 + pid * 0x50] | (wr[BR_CHAR_SHEET + 8 + pid * 0x50] << 8));
    }
    menuItemPanelPoses(wr);                         // C2/B02B-B032: each member's pose request
  } else if (ms->itemTgt >= 0 && ms->itemTgtBuild == 2) {   // its third frame: $0D13 |= 4 -- the overlay shows
    ms->itemTgtBuild = 0; wr[MR_SPRITE_ADVANCE_BUDGET] = 2;           //   (C2/AF70 $0D75 = 2; the loop's first C2/E984 is next)
    if (CtMenuItemAllParty(wr, ms->itemPicked)) {   // C2/B19B -> C2/8AD5: slot 6 becomes the three hands' task
      ms->itemAllTask = 1; ms->itemPinTask = 0;     //   (the pinned hand's C2/89F2 is replaced), seeded
      wr[MR_HAND_BLINK_COUNT] = 0x03; wr[MR_HAND_BLINK_COUNT + 1] = 0x01; wr[MR_HAND_BLINK_COUNT + 2] = 0x02; wr[MR_HAND_BLINK_MASK] = 0x02;   //   `#0103`, 02, 02
    }
  } else if (ms->itemTgt >= 0 && ms->itemPopCurve >= 0) {   // C2/8F55 waits on $E8 while C2/9016 floats the
    long rlp = 0; const uint8_t* rp = CtBattleRom(&rlp);    //   number up FF/CEBA, one entry a frame; no input
    int nx = ms->itemPopCurve + 1;
    if (!rp || rlp <= ROM_POPUP_BOUNCE + nx || (CtRomByte(rp, rlp, ROM_POPUP_BOUNCE + nx) & 0x80)) {   // the run's FF: nothing drawn
      if (ms->itemPopPool == 1 && (ms->itemPopBits & 2)) {  // C2/902C: the MP number next, from $2A, in
        ms->itemPopPool = 2; nx = 0x2A;                     //   the same frame, with its own chime (C2/9047)
        fieldMenuSfxCmd19(wr, 0x07, "heal-mp");
      } else { nx = -1; ms->itemB31C = 1; }                 // C2/9044 JMP C2/8216: the task is done
    }
    ms->itemPopCurve = nx;
  } else if (ms->itemTgt >= 0 && ms->itemB31C) {    // C2/B31C: the unit consumed (C2/87D5), its row redrawn
    ms->itemB31C = 0; wr[MR_SPRITE_ADVANCE_BUDGET] = 1;               //   (C2/AE20) and C2/AFED again (C2/B34F $0D75 = 1) -- the
    if (ms->itemTabX) {                             //   (a Tab: C2/B2D9 -> C2/B2E0's stat first, same frame)
      long trl = 0; const uint8_t* trom = CtBattleRom(&trl);
      CtMenuItemTabApply(trom, trl, wr, ms->itemTgt, ms->itemTabX);
      ms->itemTabX = 0;
    }
    CtMenuItemConsume(wr, ms->itemPicked);          //   healed numbers only now.
    if (!wr[BR_INVENTORY_COUNT + ms->itemPicked])
      menuStrF2F3(wr, wr[BR_INVENTORY_ID + ms->itemPicked], 0, 24, 1);   // C2/B344: the (now empty) slot's line
    for (int k = 0; k < 3; k++) {
      int pid = wr[BR_PARTY_CHAR_ID + k] & 7;
      ms->itemShown[k][0] = (uint16_t)(wr[BR_CHAR_SHEET + 3 + pid * 0x50] | (wr[BR_CHAR_SHEET + 4 + pid * 0x50] << 8));
      ms->itemShown[k][1] = (uint16_t)(wr[BR_CHAR_SHEET + 7 + pid * 0x50] | (wr[BR_CHAR_SHEET + 8 + pid * 0x50] << 8));
    }
    menuItemPanelPoses(wr);                         // C2/B34F's C2/AFED again: the poses on the new HP
  } else if (ms->itemTgt >= 0) {                    // -- Use target-select (nested C2/B17F loop, $0D13 bit2)
    wr[MR_SPRITE_ADVANCE_BUDGET] = 2;                                 // C2/B83E -> C2/B869 every loop frame
    if (ms->itemTgt >= partyN) ms->itemTgt = partyN - 1;
    int tgtWas = ms->itemTgt;
    if (uHeld && !ms->prevU) ms->itemTgt = (ms->itemTgt + partyN - 1) % partyN;  // cycle members (B83E)
    if (dHeld && !ms->prevD) ms->itemTgt = (ms->itemTgt + 1) % partyN;
    if (ms->itemTgt != tgtWas) menuSfx(wr, 0x00, "target-cursor");   // C2/B288 -> EAC2, id $00
    if (aNew) {                       // A on the target (C2/B1A5's loop body)
      // $0DBC is a machine (C2/B870, CtMenuItemTargetMask): a 2-bit mask recomputed every frame. C2/B1B5
      // `LDA $0DBC / BNE` refuses a zero mask with the buzz id $01 and BRAs straight back into the same
      // loop: the item is not consumed and the overlay does not close (e.g. a Tonic on a full-HP character).
      // A Tab runs C2/B200's loop instead: C2/B275's mask (the stat under its cap), C2/B23D's same buzz.
      long trl = 0; const uint8_t* trom = CtBattleRom(&trl);
      int tabX = CtMenuItemTabIndex(wr[BR_INVENTORY_ID + ms->itemPicked]);
      int vmask = tabX ? CtMenuItemTabMask(trom, trl, wr, ms->itemPicked, ms->itemTgt)
                       : CtMenuItemTargetMask(wr, ms->itemPicked, ms->itemTgt);
      if (!vmask) menuSfx(wr, 0x01, "target-invalid");        // C2/B1BA -> C2/EACC, id $01
      else if (tabX) {
        // C2/B2A7: FF/CBAC's four colours into the pop-up's palette ($9588), $0F63.. = FFFF, the target's
        // HP word = 1, then C2/8F6C -- C2/9016's task as a restore's (chime 06, a "1" up FF/CEBA over the
        // target). No sheet change on the A: the stat is C2/B2E0's, after the task (at C2/B31C's frame).
        for (int k = 0; k < 3; k++) ms->itemPopAmt[k][0] = ms->itemPopAmt[k][1] = -1;
        ms->itemPopAmt[ms->itemTgt][0] = 1;
        ms->itemPopBits = 1; ms->itemPopPool = 1; ms->itemPopCurve = 0;
        ms->itemPopPal = ROM_TAB_POPUP_COLOURS; ms->itemTabX = tabX;
        fieldMenuSfxCmd19(wr, 0x06, "tab-pop");
      } else {
        ms->itemPopPal = ROM_RESTORE_POPUP_COLOURS; ms->itemTabX = 0;
        // C2/8F55: C2/8E2D changes the sheets on the A frame, then spawns C2/9016 and waits for it; the
        // consume and the panels' redraw follow in C2/B31C. The success chime is cmd $19 id $06 (HP) / $07
        // (MP), posted by C2/9016 through C2/EAF9 as each number starts; C2/EAF9 clears the throttle first.
        ms->itemPopBits = CtMenuItemApply(wr, ms->itemPicked, ms->itemTgt, ms->itemPopAmt);
        if (ms->itemPopBits & 1) { ms->itemPopPool = 1; ms->itemPopCurve = 0;
                                   fieldMenuSfxCmd19(wr, 0x06, "heal-hp"); }
        else if (ms->itemPopBits & 2) { ms->itemPopPool = 2; ms->itemPopCurve = 0x2A;
                                        fieldMenuSfxCmd19(wr, 0x07, "heal-mp"); }
        else ms->itemB31C = 1;                                  // (a stat tab: no number to float)
      }
      // No exit either way: C2/B1C5 BRAs back to C2/B1A5. The overlay leaves only on B; an item
      // consumed to zero makes the mask 0 from then on (C2/B31C STZ $0DBD).
    }
    if (bNew) {
      ms->itemTgt = -1;                             // B: leave target-select (C2/B1C7: $54 := $0415, the
      wr[MR_SCROLLBAR_HIDE] = 0;                               //   overlay off, C2/B1D6 STZ $0D9A: the scrollbar back),
      ms->itemRow = wr[MR_ITEM_LIST_ROW];                     //   then C2/B0AB returns into C2/AB41: $68 := 2 -- the
      ms->itemPicked = -1; ms->itemSub = 2;         //   LIST, whose every frame clears $0F00 -- and slot 6
      ms->itemPinTask = 0;                          //   killed.
      menuSfx(wr, 0x00, "target-b");                // C2/B1C9 JSR C2/EAC2
    }
  } else if (ms->itemInfo >= 0) {                   // -- INFO PANEL (substate 5, C2/AC1D): INC $0D1F (no
    if (aNew || bNew) {   //   cursor), A OR B dismisses: one blip, $0D13 &= ~4,
      menuSfx(wr, 0x00, "item-info-close");        //   $68 := 2 (the LIST), STZ $0D9A (the scrollbar back)
      ms->itemInfo = -1; ms->itemPicked = -1; ms->itemSub = 2; wr[MR_SCROLLBAR_HIDE] = 0;
    }
  } else if (ms->itemAAFF) {                        // C2/AAFF after its yield: C2/AE43 + FBE3 (the rows
    ms->itemAAFF = 0;                               //   as the bag is now), $68 := 2, slot 6 killed (C2/AB0B)
    ms->itemPicked = -1; ms->itemSub = 2; ms->itemPinTask = 0;
  } else if (ms->itemLabel >= 0) {                  // -- LABEL ROW (C2/AA4A): A, else B, else the L/R move
    if (aNew) {
      menuSfx(wr, 0x00, "item-label-a");            // C2/AA5E JSR C2/EAC2 -- the A itself
      if (ms->itemLabel == 0) {                     // A on Use/Move (C2/AA6C): the list, at the SAVED row
        wr[MR_SCROLLBAR_HIDE] = 0;                             //   STZ $0D9A (the scrollbar back)
        ms->itemRow = wr[MR_ITEM_LIST_ROW];                   //   LDA $0415 / STA $54
        wr[MR_DESC_DRAWN_VALUE_ID] = 0xFF;                          //   LDA #FF / STA $0D78 (the line redrawn next frame)
        ms->itemLabel = -1; ms->itemSub = 2;        //   $68 := 2
      } else {                                      // A on Organize (C2/AA7E): $68 := 4, C2/AB4A from the
        ms->itemSub = 4; ms->itemOrg = 1;           //   next frame (above). The sort itself is silent:
        menuSfxSilent("organize-sort");             //   C2/AB4A..ABE8 calls no sound wrapper
      }
    } else if (bNew) {
      ms->screen = 0;                               // B on the labels (AA83): close the item screen -> ribbon
      menuSfx(wr, 0x00, "back-to-ribbon");          // C2/AA83 JMP C2/9A98 -> C2/9AAA JMP C2/EAC2
    } else if ((lHeld && !ms->prevL) || (rHeld && !ms->prevR)) {
      ms->itemLabel ^= 1;                           // L/R toggle 0A<->0B
      menuSfx(wr, 0x00, "item-label");              // C2/AA54 $81 vs $54 -> C2/AA5A JSR C2/EAC2
    }
  } else {                                          // -- LIST (C2/AA86) / PICKED (C2/AAC8): A, else B, else
    int absSlot = ms->itemScroll + ms->itemRow;     //   the cursor (C2/AC3A)
    if (aNew) {
      // C2/AA99 (list) and C2/AAD5 (picked) both blip before any test of what the slot holds,
      // so the A press sounds the same whether it picks, swaps, uses or does nothing.
      menuSfx(wr, 0x00, "item-a");
      if (ms->itemPicked < 0) {                     // LIST A (AA99): pick the item under the cursor
        // C2/AA9C stores the cursor into $0F00 without testing the slot: an empty slot is picked too, and
        // a later A elsewhere swaps into it (C2/AAD5), which is how the bag's holes are filled.
        ms->itemPicked = absSlot; ms->itemSub = 3;  // C2/AAA2 INC $68
        ms->itemPinTask = 1;                        // C2/AAA4 -> C2/89E4: slot 6's task from now
      } else if (absSlot != ms->itemPicked) {       // PICKED A on a different slot (AAD5): move swap
        memcpy(ms->itemShowBag, wr + BR_INVENTORY_ID, 0x200);  // (the rows on screen are the old ones until
        CtMenuItemSwap(wr, ms->itemPicked, absSlot);  //  C2/AE43, the frame after: C2/AAFF's yield)
        ms->itemAAFF = 1;
        // The swap body C2/AAE0-AAFE has no sound site: a move makes one sound.
      } else {                                      // PICKED A on the same slot (AB14): use or deselect
        if (CtMenuItemUsable(wr[BR_INVENTORY_ID + absSlot])) { ms->itemTgt = 0;   // usable -> target-select
                                                      wr[MR_SCROLLBAR_HIDE] = 0x0C;     // (C2/B195 STA $0D9A)
                                                      CtMenuItemPick(wr, wr[BR_INVENTORY_ID + absSlot]);  // C2/B17F: $0DBF
                                                      ms->itemTgtBuild = 1;  // C2/AF42's first frame
                                                      ms->itemPopCurve = -1; ms->itemB31C = 0;
                                                      ms->itemTabX = 0; }
        else if (wr[BR_INVENTORY_ID + absSlot] && wr[BR_INVENTORY_ID + absSlot] < 0xBC) {   // EQUIPMENT (C2/AB2F): DEC $0D9A,
          wr[MR_SCROLLBAR_HIDE]--; ms->itemInfo = wr[BR_INVENTORY_ID + absSlot];   //   $68 := 5, C2/AE91 builds the info panel,
          ms->itemPinTask = 0;                                 //   slot 6 killed (C2/AB39 LDA #40 / C2/8255)
        }
        else { ms->itemPicked = -1; ms->itemSub = 2;   // not usable -> C2/AB41: $68 := 2, slot 6 killed
               ms->itemPinTask = 0; }
      }
    } else if (bNew) {
      if (ms->itemPicked >= 0) {
        memcpy(ms->itemShowBag, wr + BR_INVENTORY_ID, 0x200);
        ms->itemAAFF = 1;                           // PICKED B (AAFF): the pick ends on the next frame
        // C2/AAD0 BVS ->AAFF branches OVER the C2/AAD5 sound site: cancelling a pick is the
        // screen's one silent input, and B on the LIST (below) does blip.
        menuSfxSilent("item-pick-cancel");
      } else {                                      // LIST B (C2/AAAD): up to the Use/Move label
        menuSfx(wr, 0x00, "item-b-to-labels");      //   JSR C2/EAC2
        wr[MR_DESC_DRAWN_VALUE_ID]--;                               //   C2/AAB0 DEC $0D78 (forces the next line)
        ms->itemLabel = 0; ms->itemSub = 1;         //   $68 := 1, $54 := 0A
        wr[MR_SCROLLBAR_HIDE]--;                               //   C2/AAB7 DEC $0D9A: the scrollbar off
        menuStrF2F3(wr, 0, 0, 24, 1);                        //   C2/AAC3 LDA #00 / JMP C2/F2F3: the line blank
      }
    } else if (ms->itemSlideStep > 0) {             // C2/ACC3's loop (C2/AC3A has not returned): no input,
      if (ms->itemSlideStep < 3) {                  //   one step a frame -- $0DAB += $0D22, $0D9E -= $0D22,
        int dir = ms->itemSlideO > 0 ? 1 : -1;      //   DEC $0D24, C2/EB1F's table and a yield
        ms->itemSlideStep++; ms->itemSlideO = 3 * dir * ms->itemSlideStep;
        wr[MR_SLIDE_OFFSET] = (uint8_t)ms->itemSlideO; wr[MR_SLIDE_COUNTER] = (uint8_t)(4 - ms->itemSlideStep);
        wr[MR_PIN_HAND_Y_OFS] = (uint8_t)(12 * dir - ms->itemSlideO);
      } else {                                      // the 4th: 2ACE4 STZ $0D9E / STZ $0D11, JSR C2/AC59 --
        ms->itemSlideStep = 0; ms->itemSlideO = 0;  //   the description (C2/AD2E) from this frame, $0415 and
        wr[MR_SLIDE_OFFSET] = 0x0C; wr[MR_SLIDE_COUNTER] = 0; wr[MR_PIN_HAND_Y_OFS] = 0; wr[MR_SLIDE_STEP] = 0;   //   no blip ($54 = $81)
        menuStrF2F3(wr, wr[BR_INVENTORY_ID + ms->itemScroll + ms->itemRow], 0, 24, 1);
      }
    } else {
      int rowWas = ms->itemRow, scrWas = ms->itemScroll;
      // C2/AC3A: the L/R PAGE first (C2/93BF on $0DD9 = $0416, 10 rows a page) -- moved, the rows are redrawn
      // (C2/AE43) and C2/AC5C blips for $81 = FF, skipping C2/EA53 and the description (BRA ->2AC5C); a
      // clamp alone puts the cursor on row 0 / 9 and falls through
      int itPaged = 0, itSlid = 0;
      { const int pg = ms->pageBits;
        if (pg) {
          int cell = ms->itemRow;
          wr[MR_LIST_PAGE_SCROLL] = (uint8_t)ms->itemScroll; wr[MR_CURSOR_CELL_BEFORE] = (uint8_t)cell;
          cell = menuArrowCell(ms, wr, uHeld, dHeld, cell);
          if (CtMenuListPage(wr, pg, &cell)) { ms->itemScroll = wr[MR_LIST_PAGE_SCROLL]; itPaged = 1; }
          else ms->prevU = ms->prevD = 1;           // (293D9 / 293F0 overwrote the arrow's $54)
          ms->itemRow = cell;
        } }
      if (!itPaged && wr[MR_LIST_SCROLL_RANGE] && (wr[MR_PAD_HELD] & 1)) wr[MR_FAST_SCROLL_REQ]--;   // C2/EA53's head (START held)
      if (!itPaged && uHeld && !ms->prevU) {         // Up: row-1, scroll at the top
        if (ms->itemRow > 0) ms->itemRow--;
        else if (ms->itemScroll > 0) ms->itemScroll--;
      }
      if (!itPaged && dHeld && !ms->prevD) {         // Down: row+1, scroll at the bottom (all 242 slots,
        if (ms->itemRow < 9) ms->itemRow++;         //   empties included -- ROM 242-slot window)
        else if (ms->itemScroll < 232) ms->itemScroll++;
      }
      if (!itPaged && ms->itemScroll != scrWas) {    // C2/AC6E: the row past the edge -- C2/EB9B ($0D22 +-3),
        int dir = ms->itemScroll > scrWas ? 1 : -1;  //   INC/DEC $0416, $0D9E = +-12, the row drawn at $344A,
        CtMenuListSlideSeed(wr, dir);                //   the blip, then the loop's first step unless $0D18 < 0
        if (!(wr[MR_FAST_SCROLL_REQ] & 0x80)) {
          ms->itemSlideStep = 1; ms->itemSlideO = 3 * dir; itSlid = 1;
          wr[MR_SLIDE_OFFSET] = (uint8_t)ms->itemSlideO; wr[MR_SLIDE_COUNTER] = 3; wr[MR_PIN_HAND_Y_OFS] = (uint8_t)(12 * dir - ms->itemSlideO);
        } else wr[MR_SLIDE_STEP] = 0;                       //   (no loop: 2ACE4 at once)
      }
      if (itPaged) menuSfx(wr, 0x00, "item-page");  // C2/AC65: $81 = FF
      else if ((uHeld && !ms->prevU) || (dHeld && !ms->prevD) || ms->itemRow != rowWas) {
        // Two ROM sites: C2/AC65 for a row move ($54 vs the pre-move $81) and C2/ACB9 for a window
        // scroll ($0416 +/-1), which skips the row blip because $54 did not change. Either way one
        // blip; at the top (row 0, scroll 0) or past slot 240 neither fires.
        if (ms->itemRow != rowWas || ms->itemScroll != scrWas) menuSfx(wr, 0x00, "item-cursor");
        else menuSfxSilent("item-edge");
      }
      wr[MR_ITEM_LIST_ROW] = (uint8_t)ms->itemRow;            // C2/AC5C LDA $54 / STA $0415
      wr[MR_ITEM_LIST_SCROLL] = (uint8_t)ms->itemScroll;         // ($0416 moved by C2/AC93 / C2/AC9E)
      if (ms->itemScroll != scrWas) wr[MR_SCROLLBAR_POS] = wr[MR_ITEM_LIST_SCROLL];   // C2/ACA7 LDA $0416 / STA $0D95 (or C2/93BF's)
      if (!itPaged && !itSlid)                      // C2/AD2E -> C2/F2F3, every frame the cursor handler returns
        menuStrF2F3(wr, wr[BR_INVENTORY_ID + ms->itemScroll + ms->itemRow], 0, 24, 1);
    }
  }
}
