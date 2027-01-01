// menu_input.c - what the buttons do in the menus: the ribbon and every screen's cursor; the larger screens' are in their own
// files (menu_equip_input.c, menu_item_input.c, menu_tech_input.c, menu_save_input.c, menu_loader_input.c).
#include "menu_input.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "battle.h"           // CtBattleRom
#include "ct_vm.h"
#include "plain_post.h"
#include "menu_sfx.h"
#include "menu_tilebuf.h"
#include "menu_panel_poses.h"
#include "rom_tables.h"
#include "romview.h"
#include "menu_ram.h"
#include "battle_ram.h"
#include "bank7f_ram.h"

// The ribbon as it stands now.
CtMenuRibbonState menuRibbonState(const CtMenuSession* ms, const uint8_t* wr) {
  return (CtMenuRibbonState){
    .opt = ms->opt,
    .memberRow = ms->stat0412, .memberScroll = wr[MR_EQUIP_MEMBER_SCROLL],
    // $0416 is kept across visits; C2/9A4D zeroes it on a ribbon move unless $0D88, the cursor memory, is set
    .itemScroll = wr[MR_ITEM_LIST_SCROLL] <= 232 ? wr[MR_ITEM_LIST_SCROLL] : 0, .itemNoRows = wr[MR_BAG_CONFISCATED],
    // $0418: 0 after a ribbon move (C2/9A5C), the screen's last tab after its B (C2/9B71 -> C2/B960 redraws no tab)
    .techTab = wr[MR_TECH_TAB] < 3 ? wr[MR_TECH_TAB] : 0, .techScroll = wr[MR_TECH_MEMBER_SCROLL],
    .savePanel = ms->saveHoverPanel };
}

// the menu's input: the ribbon and every screen's cursor. Moved out of fieldMenuShellFrame unchanged (D8).
void menuInput(const CtMenuInput* in) {
  CtMenuSession* const ms = in->ms;
  uint8_t* const wr = in->wr;
  uint8_t* const glb = in->glb;
  {                                                    // ribbon input. L/R move the cursor
    // (wrap both ways; Up/Down inert per menu_phase2.md R1), A commits (phase-3 boundary below), B closes.
    // The input is the pad latch of this frame's NMI (fieldPadMenuNmi). The four directions are $F3 (held) and $F5 (C2/E9E2
    // reads it: a new press, or all that is held when the repeat's countdown ends). A and B are the Confirm and Cancel of the
    // button map, `$F0 & $2993` and `$F0 & $2994` (C2/E9A2-E9A5): new presses only (aNew, bNew). For a direction what follows tests
    // the held state and `prev?Btn`.
    const uint8_t dirHeld = wr[MR_PAD_HELD + 1], dirNav = wr[MR_PAD_NAV + 1];
    int rHeld = dirHeld & 1, lHeld = dirHeld >> 1 & 1, dHeld = dirHeld >> 2 & 1, uHeld = dirHeld >> 3 & 1;
    const int dir1 = dirNav & 1 ? 0 : dirNav & 2 ? 1 : dirNav & 4 ? 2 : dirNav & 8 ? 3 : -1;   // C2/E9EE-E9FE: the first bit of $F5 alone
    ms->prevR = dir1 != 0; ms->prevL = dir1 != 1; ms->prevD = dir1 != 2; ms->prevU = dir1 != 3;
    int aNew = (wr[MR_PAD_NEW] & wr[MR_BUTTON_MAP]) != 0, bNew = (wr[MR_PAD_NEW] & wr[MR_BUTTON_MAP + 1]) != 0;
    if (aNew) bNew = 0;                                    // `BIT $0D1D / BMI confirm / BVS cancel` (C2/9A23, C2/AA8F, C2/B3B6)
    // $0D1D's page bits, C2/E9B5-E9CA: 2 = `$F4 & $2999` (R), 1 = `$F4 & $299A` (L).
    ms->pageBits = ((wr[MR_PAD_NAV] & wr[MR_BUTTON_MAP + 6]) ? 2 : 0) | ((wr[MR_PAD_NAV] & wr[MR_BUTTON_MAP + 7]) ? 1 : 0);
    if (ms->shellFirst) ms->pageBits = 0;
    if (ms->shellFirst) aNew = bNew = 0;                // C2/E984: the first call's A/B edges are lost
    // C2/9A91's poisoned $0D17: the screen's (or, after a gate's refusal, the ribbon's) first C2/E984 call
    // reads no A/B -- the frame after the build.
    if (ms->enterFirst) { aNew = bNew = 0; ms->enterFirst = 0; }
    ms->navHandOk = !wr[MR_NAV_HAND_HIDE]; wr[MR_NAV_HAND_HIDE] = 0;      // C2/E954 `LDA #FF / TRB $0D9B / BNE`: the frame's nav hand
    ms->clockKept = 0;
    if (ms->enterPending) {                            // the destination's substate 0 (the build), the frame
      int dest = ms->enterPending; ms->enterPending = 0;   //   after C2/9A77: no input is read this frame
      ms->clockKept = 1;                               //   (C2/9C31 -> C2/A11A: no C2/F28D)
        ms->screen = dest;                             //   open the sub-screen (1 Equip/2 Item/3 Tech/
        if (dest == 1) mbProgram(wr, 0xBDCD);          //   (C2/9C31 -> C2/A11A's $FF:BDCD; the other screens'
        else mbPoison("screen");                       //    builds are not modelled)
        if (ms->screen == 3) { ms->techTab = wr[MR_TECH_TAB] < 3 ? wr[MR_TECH_TAB] : 0;   // $0418 as it stands: only the
                               ms->techRow = 0; ms->techScroll = 0;   //   ribbon's move (C2/9A5C) and the tab move
                                                                    //   (C2/B53F) write it -- not the entry
                               ms->sbTask = 1; wr[MR_SCROLLBAR_HIDE] = 0;   // C2/B35D -> C2/B979 -> C2/B9DA JSR C2/8B93
                               menuTechColumnSeeds(wr);           // (C2/BA4F, run by the tab's own build)
                               wr[MR_MEMBER_INDEX] = (uint8_t)(wr[MR_TECH_MEMBER_ROW] + wr[MR_TECH_MEMBER_SCROLL]);   // C2/B982 $54 = $0419 + 0B
                               ms->statSlot = wr[MR_ROSTER_SLOT + wr[MR_MEMBER_INDEX]];
                               ms->stat0412 = ms->statDimSlot = wr[MR_TECH_MEMBER_ROW];
                               wr[MR_DESC_DRAWN_VALUE_ID] = 0xFF; ms->techFresh = 1;   // C2/B991 STA $0D78; no list until the
                               g_strN = 0; g_strRun = 0; }             //   next frame's C2/BC6F ($84 = FF)
        if (ms->screen == 1) {
          menuEquipWindow(ms, wr);
          menuMemberScrollbar(wr, &ms->sbTask);        // C2/A15D JSR C2/A170
        }
        if (ms->screen == 1 || ms->screen == 3)        //   4 Config/5 Form/6 Save). Char-select (1/3) enters
          ms->statSub = 0;                             //   on the persisted cursor slot (menuStatSlot kept,
                                                       //   so backing out to the ribbon keeps that member).
        if (ms->screen == 2) {                         //   Item (C2/ADD0): cursor on the saved list row
          ms->sbTask = 1; wr[MR_SCROLLBAR_HIDE] = 0;              //   (C2/AE02 JSR C2/8B93: the scrollbar task from this frame;
                                                       //   its first tick on the build frame)
          wr[MR_SCROLLBAR_X] = 0xE8; wr[MR_SCROLLBAR_Y_BASE] = 0x50;        // C2/ADDE LDA #50E8 / STA $0D92: the scrollbar at x E8, y 50
          wr[MR_LIST_FIRST_CELL] = 0; CtMenuListWindow(wr, 0x0A, 0xF2, 0x6800);   // C2/ADE4-ADF9: 242 rows 10 a page
          wr[MR_SCROLLBAR_POS] = wr[MR_ITEM_LIST_SCROLL];                     // C2/ADFC LDA $0416 / STA $0D95
          ms->itemRow = wr[MR_ITEM_LIST_ROW]; ms->itemScroll = wr[MR_ITEM_LIST_SCROLL];   // C2/AE05 LDA $0415 / STA $54; $0416 is kept
          if (ms->itemRow > 9) ms->itemRow = 9;        //   (neither is in C2/940D's fill: they outlive the menu)
          if (ms->itemScroll > 232) ms->itemScroll = 232;
          ms->itemLabel = -1; ms->itemPicked = -1; ms->itemTgt = -1;
          ms->itemSub = 2; ms->itemSubSeen = 0xFF; ms->itemOrg = 0;   // $68 = 2; $0D17 poisoned by C2/9A91
          g_strN = 0; g_strRun = 0;                    // the build redraws the screen: the line is blank
        }
        if (ms->screen == 4) { ms->cfgCur = 0; ms->cfgSub = 1; ms->cfgFresh = 1;   // Config opens on cell 0, substate 1
                               wr[MR_CFG_BAR_CELL] = 0; wr[MR_SCREEN_CELL] = 0;    // (C2/BF3D INC $68 -> the C2/BF45 idle)
                               CtMenuConfigBuild(wr); }           // C2/C3B5: re-lay the nav table + mirror
        if (ms->screen == 6) { ms->savePrompt = 0; ms->saveDoWrite = 0; }   // the prompt is per-visit
        if (ms->screen == 6) {                         //   Save (C2/CED4) -- but first its own entry gate
          // (C2/CEDC + C2/9875, menu_open_items.md 4.1): save is allowed on the overworld ($0100 >= 0x1F0) or
          // on a field map only when $7F01CE bit 15 (the save-point flag) is set. Otherwise the screen's
          // substate-0 handler writes $0067 straight back to 0 and sets $0068 = 1: the ROM refuses to open the
          // screen, as the Form gate below does.
          if (!CtMenuSaveCanOpen(wr, glb)) {
            ms->screen = 0;                            //   C2/CEEC STZ $67 -> straight back to the ribbon.
            // The refusal buzzes: C2/CEF2 is `JMP C2/EACC`, id $01 (a JMP-form site, which a `20 C2 EA`
            // scan of the bank does not see); $1E00-03 = 00 01 80 0D on the refusal frame.
            menuSfx(wr, 0x01, "save-refuse");          //   C2/CEF2 -> EACC, id $01
          } else {
            ms->saveCur = 0;                           //   cursor on the first slot ($0079=0)
            menuSfx(wr, 0x00, "screen-open");          //   C2/CEF5 JSR C2/EAC2 (sub-state 0)
          }
        }
        if (ms->screen == 5) { ms->formPick = -1;                      // C2/C649: the picker starts on
          ms->formSlot = CtMenuFormEntryCell(wr, glb);                 //   the first selectable panel
          ms->formAnimReq = 1;                                         //   (C2/CAF3 -> C2/CB74 JSR C2/C805)
          ms->winDim = ms->winColour; }                                //   (C2/CB71 JSR C2/A0E7 just before)
        if (ms->screen == 5) {                         //   Form (C2/C621) -- but first its own entry
          // gate (C2/C627, menu_open_items.md 3.1). The screen's substate-0 handler computes ($0F0B + $0F0C)
          // and, when it is < 2, writes $0067 straight back to 0 and sets $0068 = 1: the ROM refuses to open the
          // screen and bounces to the ribbon (e.g. Crono locked by $7F01DF and one exchangeable member).
          if (!CtMenuFormCanOpen(wr, glb)) {
            ms->screen = 0;                            //   C2/C636 STZ $67 -> straight back to the ribbon.
            //   (C2/C638's `INC $68` sets the ribbon's idle substate; screen 0 has no substate here,
            //   it is always idle, so there is nothing to mirror.)
            menuSfx(wr, 0x01, "form-refuse");          //   C2/C63A JMP C2/EACC, id $01 -- the same
          } else {                                     //   shape as the Save refusal above
            ms->formPick = -1;                         //   no pick yet ($0F00/$0F01 = FF); the picker on
            ms->formSlot = CtMenuFormEntryCell(wr, glb);   //   C2/C649's first entry with neither bit 7 (empty)
                                                       //   nor bit 6 (locked)
            menuSfx(wr, 0x00, "screen-open");          //   C2/C642 JSR C2/EAC2 (gate passed)
          }
        }
        // The A press itself is silent: C2/9A77 (`JSR C2/ED31 / LDA $0411 / INC A / STA $67 / STZ $68`) posts
        // nothing. The blip is the destination screen's substate 0, on this build frame (the A frame was
        // C2/9A77's), the first instruction of every ungated screen: C2/9C31 (Equip), C2/AA40 (Item), C2/B35D
        // (Tech), C2/BF3D (Config). Screens 5 and 6 post theirs (or their refusal buzz) inside their gates above.
        if (ms->screen >= 1 && ms->screen <= 4) menuSfx(wr, 0x00, "screen-open");
      ms->enterFirst = 1;
    } else
    if (ms->screen == 0x0E) {                          // ---- Screen $0E (C2/E60B): the load list, substate 1,
      menuLoaderInput(in, dir1, dirNav, aNew, bNew);      //   and New Game +'s question, substate 2
    } else
    if (ms->screen == 0x0D) {                          // ---- Screen $0D (C2/E1E3): the selector, the naming
      int aE = aNew, bE = bNew;
      int uE = uHeld && !ms->prevU, dE = dHeld && !ms->prevD, lE = lHeld && !ms->prevL, rE = rHeld && !ms->prevR;
      int stE = (wr[MR_PAD_NEW] & 0x01) != 0;              // Start: C2/E224 `LDA $00F0 / AND #01` (the pad latch;
                                                       //   the keyboard's Enter reaches it as the pad's Start)
      int fadeStep = ms->name68 == 2 && ms->nameOut;
      if (ms->name68 == 2 && !ms->nameOut) {           // C2/E236, the selector
        if (wr[MR_NAV_SUBSTATE_SEEN] != 2) aE = bE = 0;              // C2/E984: 2E98D `LDA $68 / CMP $0D17 / STA $0D17 / BNE` --
        wr[MR_NAV_SUBSTATE_SEEN] = 2;                                //   A and B are dropped on a new substate's first call
        int rowWas = ms->atbSelRow;                        // C2/E9E5 `LDA $54 / STA $81`
        if (uE || dE) ms->atbSelRow ^= 1;                  // C2/E9E2 over $7E:9500 (FF/CE9A): Up or Down is the other
                                                       //   node, Left or Right the node itself (inert)
        long arl = 0; const uint8_t* arom = CtBattleRom(&arl);
        if (wr[MR_DESC_DRAWN_ID] != ms->atbSelRow + 1) {             // C2/E5D3 `LDA $54 / INC A / CMP $0D77 / BEQ`: a new row
          wr[MR_DESC_DRAWN_ID] = (uint8_t)(ms->atbSelRow + 1);       //   restages the description (C2/FA49: the task in slot 2,
          ms->atbTypeStep = 0;                             //   whose first pair is on this frame)
          CtMenuAtbSelRestage(arom, arl, ms->atbSelRow);
          CtMenuAtbSelTick(arom, arl);
        } else if (!aE && CtMenuAtbSelTyping()) { ms->atbTypeStep++; CtMenuAtbSelTick(arom, arl); }   // (the A kills slot 2 first)
        if (aE) {                                      // C2/E24C: the confirm
          CtSceneSetAtbMode(in->vm, ms->atbSelRow == 0);     // 2E24C LDA $54 / LSR / BCS: row 0 TSB, row 1 TRB $2990 bit 6
          if (in->trace) printf("atbselcfg: row=%d 2990=%02X bit6=%s\n", ms->atbSelRow, wr[BR_CONFIG_ATB],
                               (wr[BR_CONFIG_ATB] & 0x40) ? "SET" : "CLEAR");
          ms->nameOut = 1; fadeStep = 1;               // 2E25B $68 = 3, 2E25F `LDA #74 / JSR C2/8255` (slots 2, 4,
          CtMenuAtbSelKill();
        }                                              //   5, 6 killed: the typing stops), 2E264 JMP C2/83CA
        else if (ms->atbSelRow != rowWas) fieldMenuSfx(wr, 0x00);   // C2/E241 `LDA $0081 / CMP $54` / C2/E248 EAC2
      } else if (ms->name68 == 4) {                    // C2/E209, the prompt: `LDX $00F0 / BEQ` with X sixteen bits
        if (wr[MR_PAD_NEW] | wr[MR_PAD_NEW + 1]) {                 //   (C2/827D REP #30), so any new press dismisses it --
          nameSfx(wr, 0x00, "prompt-dismiss");         //   C2/E20E JSR C2/EAC2, $0D13 = 1D (the prompt's windows
          wr[MR_HDMAEN_SHADOW] = 0x1D; wr[MR_SCROLLBAR_HIDE] = 0;           //   off), STZ $0D9A, $68 = 1. No E984 here: the press
          ms->name68 = 1; ms->nmMsgShow = 0;               //   neither types nor moves.
        }
      } else if (ms->name68 == 1) {                    // C2/E21E, the keyboard
        if (wr[MR_NAV_SUBSTATE_SEEN] != 1) aE = bE = 0;              // C2/E984's first-call drop (the dismiss's next frame, or
        wr[MR_NAV_SUBSTATE_SEEN] = 1;                                //   a direct open's P+1)
        int nmColWas = ms->nmCol, nmRowWas = ms->nmRow;        // C2/E267: C2/E26A LDX $9380 -- the pre-move cursor
        if (lE) ms->nmCol = (ms->nmCol + 9) % 10;              // C2/E2CC / C2/E2D6, wrapping 0 <-> 9
        if (rE) ms->nmCol = (ms->nmCol + 1) % 10;
        if (uE) ms->nmRow = (ms->nmRow + 7) % 8;               // C2/E2A0 / C2/E2AA, wrapping 0 <-> 7
        if (dE) ms->nmRow = (ms->nmRow + 1) % 8;
        // C2/E282 CPX $9380 / C2/E285 BEQ: the blip is the cursor moving -- on this wrapping grid every accepted
        // direction rewrites $9380/$9381 ($24 + col*16, $53 + row*16), so it never suppresses here.
        if (ms->nmCol != nmColWas || ms->nmRow != nmRowWas) nameSfx(wr, 0x00, "cursor");   // C2/E287 -> EAC2
        if (aE) {                                      // A: C2/E2F7 BIT $0D1D / BMI ->E30A. The index is min($0F06,4)
          int w = (ms->nmPos < 5) ? ms->nmPos : 4;             //   (C2/E337 CPY #05 / BCC / LDY #04: a full name overwrites
          ms->nmCt[w] = in->nameGrid[ms->nmRow * 10 + ms->nmCol];     //   its last letter), C2/E330 LDA $FFC9AC,X / E33D STA $0F00,Y,
                                                       //   the cursor on while below 6 (C2/E341 CPY #06 / BCS) --
          if (w + 1 < 6) ms->nmPos = w + 1;                //   and the blip unconditional (C2/E30A falls into C2/E30D)
          nameSfx(wr, 0x00, "type");
        }
        if (bE) {                                      // B: C2/E2F9 BVC ->E310
          if (ms->nmPos > 0) {                             // C2/E2FE LDX $0F06 / BEQ ->E310
            ms->nmPos--;                                   // C2/E300 LDA #FF / STA $0EFF,X / DEC $0F06: the erased
            ms->nmCt[ms->nmPos] = 0xFF;                        //   sentinel, not a typed space ($EF)
            nameSfx(wr, 0x00, "backspace");            // C2/E30D -> EAC2
          } else nameSfxSilent("backspace-at-0");      // the BEQ jumps over C2/E30D: a measured silence
        }
        if (stE) {                                     // Start -> C2/E22C JSR C2/E363, the commit, in its order:
          uint8_t* recs = wr + BR_CHAR_NAME;                 //   (1) C2/E369 STZ the character's own record's byte 0,
          uint8_t st[6] = {0, 0, 0, 0, 0, 0};          //   (2) C2/E390 the trim into $9890 (pre-cleared),
          uint8_t w6[6]; memcpy(w6, ms->nmCt, 6);          //   (3) C2/E3E0 the duplicate check, (4) C2/E37F the MVN
          for (int i = 5; i >= 0; i--) {               // C2/E3B3: trailing blanks go, walking down; a zero is
            if (w6[i] == 0x00) continue;               //   stepped over, any byte but $EF ends the strip (so a
            if (w6[i] != 0xEF) break;                  //   backspaced $FF survives)
            w6[i] = 0x00;
          }
          { int y = 0; uint8_t skip = 0xEF;            // C2/E3C2: leading blanks only (C2/E3D5 STZ $00 after the
            for (int i = 0; i < 5; i++) {              //   first stored byte keeps the interior ones)
              if (w6[i] == 0x00) break;
              if (w6[i] == skip) continue;
              st[y++] = w6[i]; skip = 0x00;
            } }
          recs[ms->nameId * 6] = 0x00;                 // (1): the own record is empty for the compare
          int dup = 0;                                 // C2/E3E0: eight records, five bytes each; a shared
          for (int k = 0; k < 8 && !dup; k++) {        //   terminator is a match too
            const uint8_t* r = recs + k * 6; int m = 1;
            for (int i = 0; i < 5; i++) { if (st[i] != r[i]) { m = 0; break; } if (st[i] == 0x00) break; }
            dup = m;
          }
          if (dup) nameSfx(wr, 0x01, "reject-duplicate");   // C2/E3FB JSR C2/EACC, `LDA #FF`: C2/E231 BNE -> RTS,
                                                            //   nothing committed, the screen stays up
          else if (st[0] == 0x00) nameSfxSilent("reject-empty");   // C2/E376 -- dead code (the own record matched)
          else {
            memcpy(recs + ms->nameId * 6, st, 6);      // C2/E381-E38A: six bytes of the trimmed name
            nameSfxSilent("accept");                   // C2/E233 JMP C2/82B2: no mailbox store on the way out
            ms->closeReq = 1;
          }
        }
      }
      if (fadeStep) {                                  // C2/83CA -> C2/83D0 with $0D20 = FE, one step a frame from
        if (ms->bri - 2 > 0) ms->bri -= 2;             //   what the fade-in reached, the first on the A frame; the
        else {                                         //   step that reaches 0 or below leaves $0D10 = 0 and yields
          ms->bri = 0; ms->nameOut = 0; ms->name68 = 3; //   (28403 JMP C2/821E) = Z; Z+1 is the dispatcher's own
          ms->shellP = ms->shellF + 2 + in->nameFrames;   // yield (2826C), Z+2 C2/E201 -> C2/E40E, whose spawn is
        }                                              //   four frames on under the valve: P' = Z+6; none under
      }                                                //   the rule: P' = Z+2 (nameBuildFrames)
    } else
    if (ms->screen == 0x0C) {                          // ---- The shop (screen $0C, menu_shop.c CtMenuShopFrame)
      CtMenuShopIn si; memset(&si, 0, sizeof si);
      si.a = aNew; si.b = bNew;
      si.up = uHeld && !ms->prevU; si.down = dHeld && !ms->prevD;
      si.left = lHeld && !ms->prevL; si.right = rHeld && !ms->prevR;
      si.r = !ms->shellFirst && (wr[MR_PAD_NAV] & wr[MR_BUTTON_MAP + 6]) != 0;   // 2E9B5 $F4 & $2999, 2E9C1 $F4 &
      si.l = !ms->shellFirst && (wr[MR_PAD_NAV] & wr[MR_BUTTON_MAP + 7]) != 0;   //   $299A: the page buttons repeat too;
                                                       //   dropped, like A / B, on the screen's first call (C2/E984)
      long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
      CtMenuShopOut so; memset(&so, 0, sizeof so);
      int subWas = in->shop->sub;
      CtMenuShopFrame(in->shop, wr, glb, rom, rl, &si, &so);
      for (int k = 0; k < so.nSfx; k++)                // C2/EAC2 / C2/EACC / C2/EABA -> C2/EB03
        menuSfx(wr, so.sfx[k], so.sfx[k] == 0x55 ? "shop-trade" : so.sfx[k] == 0x01 ? "shop-buzz" : "shop-blip");
      if (getenv("CT_SHOPTRACE") && (in->shop->sub != subWas || so.nSfx))
        printf("shop: f%d sub %d->%d cell=%d id=%02X qty=%d max1=%d total=%u gold=%02X%02X%02X bag=%02X%02X%02X/%02X%02X%02X sfx=%d\n",
               in->frameNo, subWas, in->shop->sub, in->shop->cell, in->shop->curId, in->shop->qty, in->shop->curMax1,
               (unsigned)in->shop->total, wr[BR_GOLD + 2], wr[BR_GOLD + 1], wr[BR_GOLD], wr[BR_INVENTORY_ID], wr[BR_INVENTORY_ID + 1], wr[BR_INVENTORY_ID + 2],
               wr[BR_INVENTORY_COUNT], wr[BR_INVENTORY_COUNT + 1], wr[BR_INVENTORY_COUNT + 2], so.nSfx);
      if (so.close) ms->closeReq = 1;                      // B on Buy/Sell: C2/82B2
    } else
    if (ms->screen == 0 && ms->ribbonWait > 0) {       // ---- Ribbon inside C2/9B54, the tab's builder: its
      if (--ms->ribbonWait == 0) {                     //   yields end with the new hover uploaded, and then
        mbTabEnd(wr, ms->opt);                         //   (the builder's tail and C2/9B8F)
        if (ms->opt == 4) wr[MR_SPRITE_ADVANCE_BUDGET] = 2;              //   (the Form tab's builder: C2/CA36 LDA #02 / STA $0D75)
        if (ms->opt == 0) ms->winDim = ms->winColour;  //   (the Equip tab's builder resumes into C2/A0E2)
        menuSfx(wr, 0x00, "ribbon-tab");               //   C2/9A73 JSR C2/EAC2 (the blip); no input meanwhile
      } else ms->clockKept = 1;                        //   (the old hover's cells; the Equip tab's builder C2/A051
    } else                                             //    ends in C2/A0B7 and C2/A22F: its clock is this frame's)
    menuScreenInput(in, lHeld, rHeld, uHeld, dHeld, aNew, bNew);   // the ribbon and each screen's arms
    // C2/8BB8, the scrollbar task (slot 4), every frame it lives: `$0D96 &= 7 / DEC`, on the wrap `$0D97 ^= 1`;
    // the arrows show while $0D97 bit0 is set and $0D9A is 0. Spawned by C2/8B93, killed by the $74 masks of
    // C2/9A98 / C2/9A45 and by C2/9CF7; the two bytes hold while no task runs. menu2_equip_change.md.
    if (ms->screen == 4 && g_cfgPhase) {              // C2/F9B2's task: one C2/0009 step a frame
      CtMenuHost ch; memset(&ch, 0, sizeof ch); ch.mem = wr;
      char cn[24], cv2[12]; int nameId = (ms->cfgCur > 11) ? (wr[MR_CFG_BAR_CELL] & 0x0F) : ms->cfgCur;
      CtMenuConfigItem(&ch, nameId, cn, sizeof cn, cv2, sizeof cv2);
      if (g_cfgPhase == 1) {
        if (g_cfgNameN < (int)strlen(cn)) g_cfgNameN++;
        else { g_cfgPhase = 2; wr[MR_DESC_DRAWN_VALUE_ID] = (uint8_t)CtMenuConfigBarVal(&ch, nameId); g_cfgValN = 1; }   // 2FA0E
      } else {
        // The value run types the id it latched at its start (C2/FA08 `LDA $0DCF / STA $020C / STA $0D78`), not
        // this frame's value: the old string goes on to its terminator and C2/F988's `LDA $00C0 / BNE` lets the
        // restart in on the pass after. menu2_config_toggles.md.
        CtMenuConfigBarStr(wr[MR_DESC_DRAWN_VALUE_ID], cv2, sizeof cv2);
        if (g_cfgValN < (int)strlen(cv2)) g_cfgValN++;
        else g_cfgPhase = 0;
      }
    }
    if ((ms->screen == 1 || ms->screen == 2 || ms->screen == 3) && g_strRun) {   // C2/FAA5, the string task: one
                                                       //   C2/0009 step a frame (screen 1: the Equip list's bar),
      int sn = CtMenuStrLen(wr, g_strKind, wr[MR_DESC_DRAWN_ID]);  //   $0DC9 decoded characters each, and the step that
      if (g_strWait) g_strWait--;                    //   reads the terminator ends it (C2/81D6: not this pass)
      else { if (g_strN < sn) g_strN += g_strPer;
             if (g_strN >= sn) { g_strN = sn; g_strRun = 0; } }
    }
    if (ms->screen != 2) ms->itemPinTask = 0;         // ($74 kills slot 6 with the screen)
    if (ms->screen != 5 && !(ms->screen == 0x07 && ms->exchOn)) ms->formPickTask = 0;   // (the exchange runs the same task)
    if (ms->screen != 2 || ms->itemTgt < 0) ms->itemAllTask = 0;   // (C2/B1DC `LDA #40 / JSR C2/8255` kills slot 6
                                                      //   in the B's frame, before the task would run: that frame
                                                      //   has no nav hand only by the run before)
    if (ms->itemAllTask) {                            // C2/8AFD: `TRB #FC` the three, DEC each, a wrap toggles its bit
      int flip = 0;
      for (int k = 0; k < 3; k++) {
        int c = (wr[MR_HAND_BLINK_COUNT + k] & 3) - 1;
        if (c < 0) flip |= 1 << k;
        wr[MR_HAND_BLINK_COUNT + k] = (uint8_t)(c & 0xFF);
      }
      wr[MR_HAND_BLINK_MASK] ^= (uint8_t)flip;
      wr[MR_NAV_HAND_HIDE] = 0x20;                              // C2/8B0E STA $0D9B: next frame's C2/E954 skips the nav hand
    }
    if (ms->itemPinTask || ms->formPickTask) {        // C2/89F2 / C2/8A45 -> C2/8B6E: `$0DA3 &= 3 / DEC`, on the wrap
      int c3 = (wr[MR_HAND_BLINK_COUNT] & 3) - 1;                  //   `$0DA0 ^= 1`; the hand shows while bit 0 is set. The
      if (c3 < 0) { c3 = 0xFF; wr[MR_HAND_BLINK_MASK] ^= 1; }     //   two bytes are only zeroed at the open (C2/940D).
      wr[MR_HAND_BLINK_COUNT] = (uint8_t)c3;
    }
    if (ms->screen == 0) ms->sbTask = 0;
    if (ms->sbTask == 1 || (ms->shopOn && in->shop->sbTask)) {   // (the shop's lists spawn the same task; 2 =
                                                                 //   held by C2/B466, its OAM still drawn)
      int c96 = (wr[MR_SCROLLBAR_BLINK_COUNT] & 0x07) - 1;
      if (c96 < 0) { c96 = 0xFF; wr[MR_SCROLLBAR_BLINK_PHASE] ^= 1; }
      wr[MR_SCROLLBAR_BLINK_COUNT] = (uint8_t)c96;
    }
    // (the four directions are staged above by the repeat machine and must not be re-latched here)
  }
}

// menuInput's per-screen arms (the ribbon, then each screen's cursor and commits); the pad bits are read only.
// Moved out unchanged (D8).
void menuScreenInput(const CtMenuInput* in, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew) {
  CtMenuSession* const ms = in->ms;
  uint8_t* const wr = in->wr;
  uint8_t* const glb = in->glb;
  if (ms->screen == 0) {                             // ---- Ribbon (screen 0): L/R nav, A opens, B closes
    if ((rHeld && !ms->prevR) || (lHeld && !ms->prevL)) {    // L/R tab nav (C2/E9E5 -> $0411, wrap 0<->5)
      int optWas = ms->opt;                          // C2/9A2C LDA $54 / CMP $0411 -- the pre-move tab
      ms->opt = CtMenuRibbonStep(ms->opt, (rHeld && !ms->prevR) ? +1 : -1);
      if (ms->opt != optWas) {                       // (the old hover as built, for C2/9B54's yields)
        ms->hover = menuRibbonState(ms, wr); ms->hover.opt = optWas;
        ms->clockKept = 1;                           // C2/9A2F BNE ->9A45: no C2/9A3A
      }
      if (ms->opt != optWas) ms->saveHoverPanel = -1;  // a moved ribbon builds its preview afresh
      if (ms->opt != optWas) wr[MR_RIBBON_OPTION] = (uint8_t)ms->opt;   // C2/9A45 STA $0411
      // C2/9A2F BNE ->9A45 / C2/9A45 STA $0411 / C2/9A73 JSR C2/EAC2: the blip belongs to the tab changing, not
      // to the press (Up/Down never move $54: the nav records at $7E:9382). C2/9A70 JSR C2/9B54 builds the new
      // tab's hover with yields; the picture keeps the old hover until then and the blip follows the builder.
      // menu_shell_timing.md.
      if (ms->opt != optWas && !wr[MR_CFG_WORK + 2])          // C2/9A48: unless $0D88, the move forgets every screen's
        for (int k = 0x0412; k <= 0x041A; k++)       //   cursor -- STZ $0415 $0416 $0412 $0413 $0417 $0418 $0419
          if (k != 0x0414) wr[k] = 0;                //   $041A (the Tech tab too: its preview then shows tab 0)
      if (ms->opt != optWas) { ms->stat0412 = ms->statDimSlot = wr[MR_EQUIP_MEMBER_ROW];
                               if (ms->opt == 0) menuEquipWindow(ms, wr); }                  // C2/9A70 -> C2/9B54 -> C2/A051
      if (ms->opt != optWas) { wr[MR_SCREEN_CELL] = wr[MR_SCREEN_SCROLL] = 0; }   // C2/9A65 STZ $7F / $80
      if (ms->opt != optWas) mbTabStart(wr, ms->opt);   // C2/9A70 JSR C2/9B54, to the builder's first yield
      if (ms->opt != optWas) { ms->ribbonWait = (ms->opt == 2 || ms->opt == 3) ? 1 : 2;
                               if (ms->opt == 4) ms->winDim = ms->winColour;   // C2/CA27, before its yields
                               if (ms->opt == 1) wr[MR_DESC_DRAWN_ID] = wr[MR_DESC_DRAWN_VALUE_ID] = 0xFF; }   // C2/AD5B STA $0D77 (16-bit)
      else menuSfxSilent("ribbon-tab-nomove");
    }
    if (aNew) {                        // A / confirm (C2/9A77-9A81): $0067 := opt+1, $68 := 0,
      mbProgram(wr, 0xBD51);                         //   (C2/9A77 `LDX #BD51 / JSR C2/ED31`: the hover box off)
      ms->enterPending = ms->opt + 1;                //   $0D17 poisoned. C2/9A77 queues no upload: this frame's
      ms->clockKept = 1;                             //   picture is the ribbon's; the screen builds next frame
    }                                                //   (C2/9A26 BMI ->9A77: past C2/9A3A)
    if (bNew) {
      ms->clockKept = 1;                             // (C2/9A28 BVS ->9A95: past C2/9A3A)
      ms->closeReq = 1;                                  // B on the ribbon closes the whole menu (C2/82B4)
      // The close is silent: the brightness ramp back up posts nothing, and there is no $70-resume or
      // $83-undo on the way out.
      menuSfxSilent("menu-close");
    }
  } else if (ms->screen == 1 || ms->screen == 3) {   // ---- Equip/Status (screen 1, C2/9C29) + Tech
    menuEquipInput(ms, wr, glb, lHeld, rHeld, uHeld, dHeld, aNew, bNew);
  } else if (ms->screen == 2) {                      // ---- Item (screen 2, C2/AA34): Use / Move / Organize
    menuItemInput(ms, wr, lHeld, rHeld, uHeld, dHeld, aNew, bNew);
  } else if (ms->screen == 4) {                      // ---- CONFIG (screen 4, C2/BF35)
    // The 21-cell machine (disasm/notes/menu2_config_toggles.md): the cursor mover C2/E9E2 walks the
    // nav graph FF/B5A0 (live at $7E:9380), the per-cell handlers off the C2/BFFF table change
    // $0D86..$0D91, and B packs them into $2990-92 on the way out (C2/BF67 -> C2/934F), so a setting
    // is in save record 0 once the player leaves. B is the only exit; X/L/R/Select do nothing.
    { CtMenuConfigIO cio; memset(&cio, 0, sizeof cio);
      cio.a = aNew; cio.b = bNew;
      cio.dir = (rHeld && !ms->prevR) ? 0 : (lHeld && !ms->prevL) ? 1     // C2/E9F4's own scan order,
              : (dHeld && !ms->prevD) ? 2 : (uHeld && !ms->prevU) ? 3 : -1;  // Right, Left, Down, Up
      cio.start = wr[MR_PAD_NEW] & 0x01;             // C2/C186 LDA $F0 / BIT #01: the button itself, new; the
                                                     // editor (substate 2) alone looks at it
      ms->cfgFresh = 0;
      int cfgBack = CtMenuConfigFrame(wr, &ms->cfgCur, &ms->cfgSub, &cio);
      if (cio.winLoad) ms->winColour = wr[MR_CFG_WORK + 6] & 7;   // C2/C13D -> C2/C511 on cell 6's edit
      if (!cfgBack) {                                // C2/BFD4 -> C2/C4BC -> C2/F943, every frame
        CtMenuHost ch; memset(&ch, 0, sizeof ch); ch.mem = wr;
        int nameId = (ms->cfgCur > 11) ? (wr[MR_CFG_BAR_CELL] & 0x0F) : ms->cfgCur;
        int valId = CtMenuConfigBarVal(&ch, nameId);
        if (nameId != wr[MR_DESC_DRAWN_ID]) {                  // 2F967 CMP $0D77 / BEQ: a new name -- name, then value
          wr[MR_DESC_DRAWN_ID] = (uint8_t)nameId; g_cfgPhase = 1; g_cfgNameN = 0; g_cfgValN = 0;
        } else if (!g_cfgPhase && valId != wr[MR_DESC_DRAWN_VALUE_ID]) {   // 2F988 ($00C0 idle) / 2F990 CMP $0D78: the value
          g_cfgPhase = 2; g_cfgValN = 0; wr[MR_DESC_DRAWN_VALUE_ID] = (uint8_t)valId;   //   alone, cleared and typed again
        }
      }
      if (cfgBack) {
        ms->screen = 0;                              // C2/BF6A -> C2/9A98
        menuSfx(wr, 0x00, "back-to-ribbon");         // ... -> C2/9AAA
      } else {
        // The screen's one sound is the blip C2/EAC2 id $00, posted by eleven sites (cursor move, any
        // A, a strip step, entering/leaving each sub-mode, a button re-assign). C2/BF00..C2/C600 has no
        // C2/EACC: nothing here is refused.
        if (cio.blip) menuSfx(wr, 0x00, "config-blip");
        if (cio.apuStereo >= 0) {                    // C2/C028: cmd $F3, param 0 stereo / 1 mono.
          wr[BR_SOUND_CMD] = 0xF3;                         // Staged and dispatched directly, not through
          wr[BR_SOUND_CMD + 1] = (uint8_t)cio.apuStereo;       // the C2/EB03 stager: no throttle, no pan byte.
          CtPlainPost(wr);
          g_mnSfxEvents++; g_mnSfxPosts++; g_mnSfxSeen = 1;
          if (getenv("CT_MENUSFX"))
            printf("menusfx-menu: config-stereo -> cmd=F3 param=%02X posted (C2/C028, unthrottled)\n",
                   cio.apuStereo);
        }
      }
    }
  } else if (ms->screen == 0x07 && ms->exchOn) {     // ---- Exchange (screen $07: C2/C7E0, C2/C6B9)
    // C2/E984 decodes A and B on their edge ($00F0); C2/E9E2 walks the graph on $F5 (R, L, D, U: the first set
    // bit). The picker C2/C7E0: A -> C2/C7F7 -> C2/C674 `INC $68`, B -> C2/C7FF (the close), else C2/C805. The
    // second pick C2/C6B9: A -> C2/C6D0, B -> the cancel, both C2/C6DE's one blip and `DEC $68`.
    // menu2_form_screen.md.
    int dir = ((rHeld && !ms->prevR) ? 1 : 0) | ((lHeld && !ms->prevL) ? 2 : 0)
            | ((dHeld && !ms->prevD) ? 4 : 0) | ((uHeld && !ms->prevU) ? 8 : 0);
    int aE = aNew, bE = bNew;
    if (ms->exch68 == 1) {
      if (aE) {
        if (CtMenuExchPick(wr)) { menuSfx(wr, 0x00, "exch-pick"); ms->exch68 = 2;   // C2/C674 ...
                                  ms->formPickTask = 1; }          // ... C2/C6B0 JMP C2/8A31: the Form's slot-6 task
      } else if (bE) {
        if (ms->exchSong) {                          // C2/CC0E-CC1D: `81 08 01 01` (C2/CBF7), the song down
          wr[BR_SOUND_CMD] = 0x81; wr[BR_SOUND_CMD + 1] = 0x08; wr[BR_SOUND_CMD + 2] = 0x01; wr[BR_SOUND_CMD + 3] = 0x01;
          CtPlainPost(wr);
          g_mnSfxPosts++; g_mnSfxEvents++; g_mnSfxSeen = 1;
        }
        ms->closeReq = 1;                                // C2/CC20 JSR C2/83CA, then C2/C802 JMP C2/82B2
      } else { if (CtMenuExchMove(wr, dir)) menuSfx(wr, 0x00, "exch-cursor");   // C2/C7EA-C7F3
               ms->formAnimReq = 1; }                // C2/C840 JSR C2/C973
    } else if (ms->exch68 == 2) {
      if (aE || bE) {
        int sw = CtMenuExchSecond(wr, glb, aE);      // C2/C6D0 / C2/C6DE-C70A
        ms->formPickTask = 0;                        // (as the Form's second pick: the picked hand's task ends)
        menuSfx(wr, 0x00, "exch-confirm");           // C2/C6DE, shared by A, B and a refused A
        ms->exch68 = 1;                              // C2/C6E5 DEC $68
        ms->formAnimReq = -1;                        // C2/C6F7: every block's $1811 := 0
        if (sw && getenv("CT_SHOPTRACE"))
          printf("exchange: f%d swap -> party %02X %02X %02X | %02X %02X %02X %02X %02X %02X\n", in->frameNo,
                 wr[BR_PARTY_CHAR_ID], wr[BR_PARTY_CHAR_ID + 1], wr[BR_PARTY_CHAR_ID + 2], wr[MR_RESERVE_CHAR_ID], wr[MR_RESERVE_CHAR_ID + 1], wr[MR_RESERVE_CHAR_ID + 2], wr[MR_RESERVE_CHAR_ID + 3],
                 wr[MR_RESERVE_CHAR_ID + 4], wr[MR_RESERVE_CHAR_ID + 5]);
      } else { if (CtMenuExchMove(wr, dir)) menuSfx(wr, 0x00, "exch-cursor");   // C2/C6C3-C6CC
               ms->formAnimReq = 1; }
    }
  } else if (ms->screen == 5) {                      // ---- FORM / PARTY-EXCHANGE (screen 5, C2/C621)
    // The picker (ROM $0054, cursor mover C2/C805) rests on a panel of C2/CD2B's array $0F02..$0F0A and
    // skips locked members and empty slots: C2/C805 -> C2/C9AE -> C2/C9CD repeats the graph step while
    // the landed entry has bit 6 or 7. Left/Right do nothing, by data: the graph sends the cursor to
    // cells 3..5, whose entries are 0x80 ($0D36 = 0xFF in the whole X-menu), and C2/C9AE subtracts 3 back.
    uint8_t fpan[9]; CtMenuFormPanels(wr, glb, fpan);
    // C2/C65D / C2/C6B9: A, else B, else the cursor mover C2/C805 -- whose C2/C840 is C2/C973's only caller, so
    // the sprites' requests (the cursor's member walking, the picked one on anim 0B) follow only on a frame
    // without A or B: the pick's anim starts the frame after the A.
    ms->formAnimReq = !aNew && !bNew;
    if ((uHeld && !ms->prevU) || (dHeld && !ms->prevD)) {
      int dir = (dHeld && !ms->prevD) ? +1 : -1, was = ms->formSlot;
      for (int k = 0; k < 3; k++) {
        ms->formSlot = (ms->formSlot + dir + 3) % 3;
        if (!(fpan[ms->formSlot] & 0xC0)) break;          // skip locked (0x40) and empty (0x80)
      }
      // C2/C670 (substate 1) / C2/C6CC (substate 2): the blip fires only when the cursor moves (the
      // `$81 != $54` test of the other screens), so a one-member roster is silent.
      if (ms->formSlot != was) menuSfx(wr, 0x00, "form-cursor");
      else menuSfxSilent("form-cursor-refused");
    }
    if (aNew) {
      if (ms->formPick < 0) { ms->formPick = ms->formSlot;        // first pick (C2/C674 -> $0F00)
                              ms->formPickTask = 1;                // C2/C6B0 JMP C2/8A31: slot 6's task
                              menuSfx(wr, 0x00, "form-pick"); }   // C2/C674, unconditional
      else {
        // C2/C6D0 `BIT $0F0D / BVS` refuses the second pick on a locked panel (bit 6), not on slot equality;
        // C2/C6DE falls into C2/C6E7 either way (picks cleared, one blip). C2/C70C swaps the picked ENTRIES
        // ($0F00/$0F01, stored by C2/C6A8 and C2/C6D5), not the cursor cells. menu2_form_screen.md.
        if (!(fpan[ms->formSlot] & 0x40) && ms->formPick != ms->formSlot)
          CtMenuFormSwap(wr, fpan[ms->formPick] & 0x3F, fpan[ms->formSlot] & 0x3F);   // C2/C70C
        ms->formPick = -1; ms->formPickTask = 0;
        ms->formAnimReq = -1;                                     // C2/C6F7: every block's $1811 := 0
        menuSfx(wr, 0x00, "form-confirm");                        // C2/C6DE, shared by A and B
      }
    }
    if (bNew) {
      if (ms->formPick >= 0) { ms->formPick = -1; ms->formPickTask = 0; ms->formAnimReq = -1;   // B cancels a pending pick
                               menuSfx(wr, 0x00, "form-confirm"); }  // C2/C6DE, the same site
      else {
        ms->screen = 0;                                          // B -> ribbon (C2/C6B3 -> C2/9A98)
        // Form is the one sub-screen that does not jump straight into C2/9A98: C2/C6B3 calls C2/C6E7
        // first, then C2/C6B6 JMP C2/9A98 -> C2/9AAA. Same sound.
        menuSfx(wr, 0x00, "back-to-ribbon");
      }
    }
  } else if (ms->screen == 6 || ms->screen == 0x0B) {   // ---- SAVE (screen 6, C2/CED4; the save point's $0B, C2/D4F0)
    menuSaveInput(in, lHeld, rHeld, uHeld, dHeld, aNew, bNew);
  } else {                                           // ---- SUB-SCREEN (2): B returns to the ribbon
    // B goes back to the ribbon (C2/9A98: STZ $0067); it does not close the menu. Not ported: A and
    // the cursor on the other sub-screens. L/R navigation is ribbon-only, so it is not polled here.
    if (bNew) {
      ms->screen = 0;
      menuSfx(wr, 0x00, "back-to-ribbon");           // the shared C2/9A98 -> C2/9AAA exit
    }
  }
}
