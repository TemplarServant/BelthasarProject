// menu_tech_input.c - what the buttons do in the list of techs and on the party a tech is used on.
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

// menuEquipInput's arm for the Tech target overlay (substate 4). Moved out unchanged (D8).
void menuTechTarget(CtMenuSession* ms, uint8_t* wr, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew) {
  CtMenuHost th; memset(&th, 0, sizeof th); th.mem = wr;
  { long rl2 = 0; th.rom = CtBattleRom(&rl2); th.romLen = rl2; }
  int tt[64];
  int tn = CtMenuTechList(&th, ms->statChar, ms->techTab, tt, NULL, NULL, NULL, 64);
  int tid = (ms->techRow < tn) ? tt[ms->techRow] : -1;
  int tParty = 0; for (int k = 0; k < 3; k++) if (!(wr[BR_PARTY_CHAR_ID + k] & 0x80)) tParty++;
  if (ms->techOvBuild) {
    // C2/BE79's second half, after its yield (C2/BE98): C2/BEDC lays the party's panels and places the
    // sprites (C2:BF2F), $0D75 = 3 (C2/BEAF), queues BECE/BED5/FC3E; no input. The list's A goes on to
    // C2/B48B `INC $C1` here: the string task's count goes 1 -> 2 and the bar's line holds a frame.
    // menu2_tech_screen.md.
    if (ms->techOvFirst && g_strRun) g_strWait++;
    ms->techOvBuild = 0; ms->techOvFirst = 0; wr[MR_SPRITE_ADVANCE_BUDGET] = 3;
    menuTechPanelPoses(wr);                       // C2/BEDC's BF22: the members' poses on their HP
    for (int k = 0; k < 3; k++) {
      int pid = wr[BR_PARTY_CHAR_ID + k] & 7;
      ms->techShown[k][0] = (uint16_t)(wr[BR_CHAR_SHEET + 3 + pid * 0x50] | (wr[BR_CHAR_SHEET + 4 + pid * 0x50] << 8));
      ms->techShown[k][1] = (uint16_t)(wr[BR_CHAR_SHEET + 7 + pid * 0x50] | (wr[BR_CHAR_SHEET + 8 + pid * 0x50] << 8));
    }
    ms->techShownMp = wr[BR_CHAR_SHEET + 7 + (ms->statChar & 7) * 0x50] | (wr[BR_CHAR_SHEET + 8 + (ms->statChar & 7) * 0x50] << 8);
    ms->techShownHp = wr[BR_CHAR_SHEET + 3 + (ms->statChar & 7) * 0x50] | (wr[BR_CHAR_SHEET + 4 + (ms->statChar & 7) * 0x50] << 8);
  } else if (ms->techPre > 0) {
    // C2/B4F9 JSR C2/822B with A = 10: ten frames of sleep, block 7 on its cast pose; then C2/8F55 -- the
    // heal lands on the sheets now (C2/8E2D), and C2/9016's chime and number start.
    if (--ms->techPre == 0) {
      int shown[6];
      if (CtMenuTechUse(wr, ms->statChar, tid, ms->techTab, ms->techTgt, ms->rngCur, shown)) {
        int anyHp = 0, anyMp = 0;
        for (int k = 0; k < 3; k++) {
          ms->techPopAmt[k][0] = shown[k]; ms->techPopAmt[k][1] = shown[3 + k];
          if (shown[k] >= 0) anyHp = 1;
          if (shown[3 + k] >= 0) anyMp = 1;
        }
        if (anyHp) { ms->techPopPool = 1; ms->techPopCurve = 0;
                     fieldMenuSfxCmd19(wr, 0x06, "tech-heal-hp"); }   // C2/9047 -> C2/EAF9
        else if (anyMp) { ms->techPopPool = 2; ms->techPopCurve = 0x2A;
                          fieldMenuSfxCmd19(wr, 0x07, "tech-heal-mp"); }
        else { wr[MR_SPRITE7_ANIM_REQUEST] = 0; CtMenuSprRequest7(0, -1);
               CtMenuTechPay(wr, ms->statChar, tid, ms->techTab); ms->techOvBuild = 1; }
        if (getenv("CT_MENUSFX"))
          printf("menutechcast: tech=%02X caster=%d tgt=%d rng=%02X shown=[%d,%d,%d]\n",
                 tid, ms->statChar, ms->techTgt, ms->rngCur, shown[0], shown[1], shown[2]);
      }
    }
  } else if (ms->techPopCurve >= 0) {
    // C2/8F55 waits on $E8 while C2/9016 floats the number up FF/CEBA, one entry a frame (the Item's own run)
    long rlp = 0; const uint8_t* rp = CtBattleRom(&rlp);
    int nx = ms->techPopCurve + 1;
    if (!rp || rlp <= ROM_POPUP_BOUNCE + nx || (CtRomByte(rp, rlp, ROM_POPUP_BOUNCE + nx) & 0x80)) {
      int more = 0;
      if (ms->techPopPool == 1) for (int k = 0; k < 3; k++) if (ms->techPopAmt[k][1] >= 0) more = 1;
      if (more) { ms->techPopPool = 2; nx = 0x2A; fieldMenuSfxCmd19(wr, 0x07, "tech-heal-mp"); }
      else { nx = -1; ms->techRet = 1; }                     // C2/9016 dies (JMP C2/8216) in slot 7
    }
    ms->techPopCurve = nx;
  } else if (ms->techRet) {
    // ... and slot 1's C2/8F6C sees $E8 clear on its next run: C2/8F55 returns into C2/B4FF -- STZ $19D1 (block
    // 7 back to its animation), C2/B502-B516 the MP, C2/B516 JMP C2/BE79's first half and its yield.
    ms->techRet = 0; wr[MR_SPRITE7_ANIM_REQUEST] = 0; CtMenuSprRequest7(0, -1);
    CtMenuTechPay(wr, ms->statChar, tid, ms->techTab);
    ms->techOvBuild = 1;
  } else {
    wr[MR_SPRITE_ADVANCE_BUDGET] = 2;                                           // C2/B83E -> C2/B869 every body frame
    if ((uHeld && !ms->prevU) || (dHeld && !ms->prevD)) {
      int was = ms->techTgt;
      ms->techTgt += (dHeld && !ms->prevD) ? +1 : -1;
      if (ms->techTgt < 0) ms->techTgt = tParty - 1;
      if (ms->techTgt >= tParty) ms->techTgt = 0;
      if (ms->techTgt != was) menuSfx(wr, 0x00, "tech-target-cursor");
    }
    if (aNew) {
      // $0DBC, recomputed every frame the overlay is up: zero and the A buzzes without
      // spending anything (C2/B1B5's shape, and C2/B839 zeroes it once the MP runs out).
      if (tid >= 0 && CtMenuTechTargetMask(wr, ms->statChar, tid, ms->techTab, ms->techTgt)) {
        wr[MR_SPRITE7_ANIM_REQUEST] = 0x90;                                       // C2/B4E6: arm the cast pose
        wr[MR_SPRITE7_LOOP_FRAME] = ctTechCastPoseByte(ms->statChar);            // $C2:B519[charId]
        CtMenuSprRequest7(0x90, wr[MR_SPRITE7_LOOP_FRAME]);                      // (block 7: anim 10, looping at it)
        ms->techPre = 10;                                         // C2/B4F7 LDA #0A / JSR C2/822B
        // (No sound here: C2/B4DE-B4FC is `LDA $0DBC / BNE / JMP C2/EACC` -- the buzz only when nothing is to be
        // spent -- then the pose and the wait; the cast's sound is C2/EAF9's `19 06` ten frames on. MEASURED on the
        // rule's cartridge, route leg 116 (f18144's A on the target): no post until `19` by C2/EAFE on f18156;
        // the port blipped `18 00` on the A.)
      } else {
        menuSfx(wr, 0x01, "tech-target-invalid");
      }
    }
    if (bNew) {
      ms->statSub = 1; wr[MR_SPRITE7_ANIM_REQUEST] = 0; CtMenuSprRequest7(0, -1);  // back to the list
      menuSfx(wr, 0x00, "tech-target-back");
      // C2/B4BA `INC $D0`: slot 4's state 0 -> 1, a fresh start at its entry `$B2` = C2/8BB8 (not C2/8B93:
      // `$0D9A` stays); `$B1` still 01, so the runner steps it this same frame, after this handler. MEASURED,
      // the rule's cartridge, playthrough leg 143 (f23623 A -> STZ, f23851 B -> INC): $0D96 = 01 frozen
      // from f23622 to f23850, then the countdown and the blink go on from where they stopped.
      if (ms->sbTask == 2) ms->sbTask = 1;
    }
  }
}
// menuEquipInput's arm for the Tech list (ROM substate 3, C2/B6xx). Moved out unchanged (D8).
void menuTechList(CtMenuSession* ms, uint8_t* wr, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew) {
  ms->techListRan = 1;
  CtMenuHost th; memset(&th, 0, sizeof th); th.mem = wr;
  { long rl2 = 0; th.rom = CtBattleRom(&rl2); th.romLen = rl2; }
  int tt[64];
  int tn = CtMenuTechList(&th, ms->statChar, ms->techTab, tt, NULL, NULL, NULL, 64);
  if (ms->techSlide || ms->techPageTop >= 0) {      // C2/B6D3 has not returned: no input is read
    const int dir = ms->techSlide > 0 ? 1 : -1;
    if (ms->techSlide && ms->techSlide != 3 * dir) {   // C2/B78D's loop: $0DAB += $0D22, $0D95 +-1, DEC $0D24,
      ms->techSlide += dir;                              //   C2/EB1F's table and a yield
      wr[MR_SLIDE_OFFSET] = (uint8_t)(3 * ms->techSlide); wr[MR_SLIDE_COUNTER] = (uint8_t)(4 - dir * ms->techSlide);
      wr[MR_SCROLLBAR_POS] = (uint8_t)(wr[MR_SCROLLBAR_POS] + dir);
      return;
    }
    if (ms->techSlide) {                                 // the 4th step, C2/B7AC: the rows moved a slot (C2/B7CC), the
      wr[MR_SLIDE_OFFSET] = (uint8_t)(12 * dir); wr[MR_SLIDE_COUNTER] = 0; wr[MR_SLIDE_STEP] = 0;   //   table back,
      wr[MR_SCROLLBAR_POS] = (uint8_t)(ms->techScroll * 4);   //   $0D95 = $0F4A x 4; $54 = $81, no second blip
    } else menuSfx(wr, 0x00, "tech-page");               // C2/B705's yield is over: 2B717 CMP $81 (FF)
    ms->techSlide = 0; ms->techPageTop = -1; ms->techColRow = -1;   // C2/BB1F: the column's participants
    if (ms->techRow < tn) menuStrF2F3(wr, tt[ms->techRow], 1, 24, 1);   // C2/BE01
    return;
  }
  if (ms->techListIn) { aNew = bNew = ms->pageBits = 0; ms->techListIn = 0; }   // the substate's first C2/E984 (2E98D-2E995)
  const int key = aNew || bNew;   // 2B3B6 BIT $0D1D: A and B are read before the cursor
  int row0 = ms->techRow;
  if (!key) {
    // C2/93BF on $0DD9 = $0F4A: R a page back, L a page on. Moved: $0D95 x 4, the eight rows redrawn in WRAM and a yield --
    // C2/B727's FC1B sends them to VRAM only after it; at an end the cursor alone goes to the first or the last cell, and
    // C2/EA53 goes on.
    const int pg = ms->pageBits;
    if (pg) {
      int cell = ms->techRow - ms->techScroll;
      wr[MR_LIST_PAGE_SCROLL] = (uint8_t)ms->techScroll; wr[MR_CURSOR_CELL_BEFORE] = (uint8_t)cell;
      cell = menuArrowCell(ms, wr, uHeld, dHeld, cell);
      if (CtMenuListPage(wr, pg, &cell)) {
        ms->techColRow = row0; ms->techPageTop = ms->techScroll;
        ms->techScroll = wr[MR_LIST_PAGE_SCROLL]; ms->techRow = ms->techScroll + cell;
        wr[MR_SCROLLBAR_POS] = (uint8_t)(wr[MR_SCROLLBAR_POS] * 4);   // 2B6F2 JSR C2/8BA6
        return;
      }
      ms->techRow = ms->techScroll + cell;
      if (ms->techRow != row0) menuSfx(wr, 0x00, "tech-page-end");   // 2B717: the clamp moved $54
      ms->prevU = ms->prevD = 1;                       // (2E9E2 moved $54 before; the clamp, 293D9 / 293F0, overwrote it)
    }
    if (wr[MR_LIST_SCROLL_RANGE] && (wr[MR_PAD_HELD] & 1)) wr[MR_FAST_SCROLL_REQ]--;   // C2/EA53's head (START held)
  }
  if (!key && ((uHeld && !ms->prevU) || (dHeld && !ms->prevD))) {
    int was = ms->techRow, scWas = ms->techScroll;
    // C2/BB66-BB70 `STZ $0DDB / LDA #08 / STA $00 / LDY $0F49 / JSR C2/EA81`: a page of 8 rows, `$57` =
    // max(0, n - 8), `$0DDC` = min(n, 8) - 1. C2/B70A JSR C2/EA53: with no scroll range an edge wraps, with
    // one C2/B72F scrolls `$0F4A` by a row and stops at its ends. menu2_tech_screen.md.
    int down = dHeld && !ms->prevD, rows = tn < 8 ? tn : 8, smax = tn > 8 ? tn - 8 : 0;
    int last = rows ? rows - 1 : 0, cell = ms->techRow - ms->techScroll, edge = 0;
    if (down) { if (cell >= 7) edge = 1; else cell++; }
    else      { if (cell <= 0) edge = 1; else cell--; }
    if (!smax) {                                              // 2EA53 LDA $57 / BEQ ->2EA66
      if (edge) cell = down ? 0 : last;                       // 2EA6A AND #04: $0DDB / $0DDC
      if (cell > last) cell = 0;                              // 2EA78 CMP $54 / BCC -> $0DDB
    } else if (edge) {                                        // 2B72F
      if (cell == 0) { if (ms->techScroll > 0) ms->techScroll--; }
      else if (ms->techScroll < smax) ms->techScroll++;
    }
    ms->techRow = ms->techScroll + cell;
    if (ms->techRow != was) menuSfx(wr, 0x00, "tech-row");
    else menuSfxSilent("tech-row-edge");
    if (ms->techScroll != scWas) {                        // 2B742: C2/EB9B ($0D22 +-3, $0D24 4), the row past the edge
      const int dir = ms->techScroll > scWas ? 1 : -1;    //   drawn, the blip, then the loop's first step
      CtMenuListSlideSeed(wr, dir);
      if (!(wr[MR_FAST_SCROLL_REQ] & 0x80)) {             // 2B783 LDA $0D18 / BMI ->2B7AC
        ms->techSlide = dir; ms->techColRow = was;
        wr[MR_SLIDE_OFFSET] = (uint8_t)(3 * dir); wr[MR_SLIDE_COUNTER] = 3;
        wr[MR_SCROLLBAR_POS] = (uint8_t)(scWas * 4 + dir);
        return;
      }
      wr[MR_SCROLLBAR_POS] = (uint8_t)(ms->techScroll * 4); wr[MR_SLIDE_STEP] = 0;   // (no loop: 2B7AC at once)
    }
  }
  if (!aNew && !bNew && ms->techRow < tn)
    menuStrF2F3(wr, tt[ms->techRow], 1, 24, 1);  // C2/B6D3 -> C2/BE01 -> C2/BE33: $0F4C's description
  if (aNew) {
    // C2/B3E6's gate ladder, in its order: a reserve caster, then "not usable outside
    // battle" ($7700+id bit7, the nine ids FF/F82E marks), then "not enough MP" ($9A97 <
    // $0F4F, 8-bit). All three refuse with the buzz id $01; otherwise blip and go to the
    // target overlay -- the cast itself happens on the next A.
    int tid = (ms->techRow < tn) ? tt[ms->techRow] : -1;
    if (tid >= 0 && wr[MR_MEMBER_INDEX] < wr[MR_ACTIVE_MEMBER_COUNT]                  // 2B3EB LDA $78 / BPL: not a reserve caster
        && CtMenuTechFieldUsable(wr, ms->statChar, tid)
        && wr[BR_CHAR_SHEET + (ms->statChar & 7) * 0x50 + 7]
           >= CtMenuTechMp(ms->statChar, tid, ms->techTab,
                           wr[BR_CHAR_SHEET + (ms->statChar & 7) * 0x50 + 0x2A])) {
      ms->statSub = 2; ms->techTgt = 0; ms->techPre = 0; ms->techPopCurve = -1;
      // C2/B466 `STZ $00D0`: task slot 4's state byte to 0 -- the scheduler (C2/81D1 `LDY $B0,X / DEY / BMI`)
      // skips the scrollbar task from this frame on, its `$B1-$B7` and its OAM 30 / 31 ($0778 / $077C) left as
      // they stand; C2/B4BA `INC $D0` (the overlay's B) revives it. $0D96 / $0D97 hold meanwhile.
      if (ms->sbTask) ms->sbTask = 2;
      wr[MR_RESTORE_AMOUNT_SRC] = wr[BR_CHAR_SHEET + (ms->statChar & 7) * 0x50 + 0x39];   // C2/B469 LDA $9AC9 / STA $0DBF
      ms->techOvBuild = 1; ms->techOvFirst = 1;               // C2/B488 JSR C2/BE79: C2/BA2F, then
      menuSfx(wr, 0x00, "tech-target-open");                   //   the yield (C2/BE98); C2/B43A's blip
    } else {
      menuSfx(wr, 0x01, "tech-refused");                       // C2/B401 / C2/B42D -> C2/EACC
    }
  }
  if (bNew) {
    ms->statSub = 0;                                           // back to char-select (the row
    menuSfx(wr, 0x00, "tech-back");                            // is kept, C2/B6xx leaves $0F48)
    menuTechColumnSeeds(wr);                                   // 2B3DD JSR C2/BA4F
  }
}
