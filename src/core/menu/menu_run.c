// menu_run.c - how a menu opens, goes on and closes (menu_run.h). menu_shell_timing.md.
#include "menu_run.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ct_vm.h"
#include "player.h"
#include "battle.h"           // CtBattleRom
#include "plain_post.h"
#include "load_lengths.h"
#include "timing_rule.h"
#include "menu_cost.h"
#include "menu_sfx.h"
#include "menu_tilebuf.h"
#include "vram_image.h"
#include "rom_tables.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "battle_ram.h"
#include "bank7f_ram.h"

void menuOpenBegin(CtMenuSession* ms, uint8_t* wr) {
  ms->saveHoverPanel = -1;
  // C2/99D9 `LDA $0D88 / BNE`: the Config's cursor memory ($0D88, bit 5 of the packed $2990 as C2/9350 packs it;
  // C2/8133 unpacks it at C+15, but the ribbon's option already sets the builder's yields at the switch). Off,
  // $0411 / $0412 / $0413 / $041A are zeroed and the ribbon opens on Equip; on, they stand.
  int curMem = (wr[BR_CONFIG_ATB] >> 5) & 1;
  if (!curMem) { wr[MR_RIBBON_OPTION] = wr[MR_EQUIP_MEMBER_ROW] = wr[MR_EQUIP_MEMBER_SCROLL] = wr[MR_TECH_MEMBER_SCROLL] = 0; }
  ms->opt = wr[MR_RIBBON_OPTION] < 6 ? wr[MR_RIBBON_OPTION] : 0;           // ribbon opens on $0411 (Equip/Status unless remembered)
  ms->screen = 0;                                      // ...on the ribbon (C2/8076: mode-1 $0067=0)
  ms->statSlot = ms->stat0412 = ms->statDimSlot = 0;   // (the member cursor: menuRibbonMembers, at S0)
}

void menuOpenTimes(const CtMenuInput* in) {
  CtMenuSession* const ms = in->ms;
  uint8_t* const wr = in->wr;
  // $0407 is released by C2/8073 at C+15 (menuShellF == 15 below), the frame before the first menu NMI.
  ms->shellF = 0; ms->bri = 0; ms->rngCur = 0;   // C2/940D's fill zeroes $0D00 / $0D10
  // P = S0 + the screen's substate 0 (menu_shell_timing.md sec. 2.3): the ribbon's tab builder yields twice on tabs
  // 0/1/4/5 and once on 2/3 (C2/A0AC / A0BD). S0 = C + the boundaries the init's NMI-off stretch crosses
  // (menu_cost.h: C0/011B over the PC slots, the caller's arm, C2/8000's mode test, C2/D156 over the battery,
  // C2/816A over the roster): 16 with no save, 17 with one, 19 with three.
  { long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    int caller = ms->exchOn == 1 ? CT_MENU_CALLER_Y : ms->exchOn == 2 ? CT_MENU_CALLER_C8_00
               : (ms->nameOn || ms->shopOn || ms->savePtOn) ? CT_MENU_CALLER_C8_HI
               : ms->loaderOn ? CT_MENU_CALLER_C8_ODD : CT_MENU_CALLER_X;
    int mode = ms->exchOn ? 5 : ms->loaderOn ? 0 : ms->nameOn ? 3 : ms->shopOn ? 2 : ms->savePtOn ? 6 : 1;
    long st = ct_menu_open_stretch(rom, rl, wr, in->sram, mode, caller);
    ms->shellS0 = st > 0 ? (int)(st / CT_FRAME_CPU_CYCLES) : 16;
    int saves = 0; for (int k = 0; in->sram && k < 3; k++) saves += ct_menu_slot_verdict(in->sram, k) == 0;
    ms->shellS0 = loadLength("menu", mode << 4 | saves, in->frameNo, ms->shellS0, NULL, st);
    if (getenv("CT_MENUSHELL")) printf("menushell: f%d C, NMI-off stretch %ld cycles = %.3f frames -> S0 = C+%d\n",
                                       in->frameNo, st, st / (double)CT_FRAME_CPU_CYCLES, ms->shellS0); }
  ms->shellP = ms->shellS0 + (ms->shopOn ? 4 : ((ms->opt == 2 || ms->opt == 3) ? 1 : 2));
  // Under the rule (menuRuleNmiOnHold): the shop's substate 0, C2/D52B `JSR C2/DACA` / `INC $68 / JMP C2/83B2`,
  // has no yield (the 4 frames above were the one-frame valve rolling C2/DACA's CPU into real time), so the
  // fade-in task is spawned in S0's own frame. The ribbon's tab builder yields (C2/A0AC, A0BD) are the ROM's own
  // waits and do not move.
  if (ms->shopOn && menuRuleNmiOnHold()) ms->shellP = ms->shellS0;
  // Screen $07's substate 0 (C2/C7AC) reaches C2/C649 and C2/83B2 two scheduler scans after S0, and the song task
  // C2/CB8B spawns holds the CPU in its `JSL C7/0004`s, so with the song the two scans come after them (below).
  if (ms->exchOn) ms->shellP = ms->shellS0 + 2;
  // Screen $0B's substate 0 (C2/D4F8): C2/9AAD / C2/D065 / C2/D0E5, then C2/83B2 spawns the fade-in, two frames
  // after S0.
  if (ms->savePtOn) ms->shellP = ms->shellS0 + 2;
  // Screen $0D's substate 0, C2/E1ED: $299F | $71 zero -> C2/E576 builds the selector and C2/83B2 spawns in the
  // same frame (P = S0); otherwise C2/E201 -> C2/E40E, CPU work the valve's logical oracle rolls into four frames
  // and the rule's into none (nameBuildFrames).
  if (ms->nameOn) ms->shellP = ms->shellS0 + (((wr[MR_NAMING_DONE] | ms->nameId) & 0xFF) ? in->nameFrames : 0);
  // Screen $0E's substate 0, C2/E613: `JSR C2/E7C3` (the slot list), `INC $68 / JMP C2/83B2`: spawn = S0 + 1 on
  // the logical oracle without the rule (menu_shell_timing.md 2.3). (S0 above counts the battery's slot scan,
  // C2/D156.)
  if (ms->loaderOn) ms->shellP = ms->shellS0 + 1;
  // Under the rule (menuRuleNmiOnHold): C2/E613 has no yield either (the + 1 was the valve rolling C2/E7C3's CPU
  // into real time), so the spawn is S0's.
  if (ms->loaderOn && menuRuleNmiOnHold()) ms->shellP = ms->shellS0;
}

void menuOpenStep(const CtMenuInput* in, int shopNo) {
  CtMenuSession* const ms = in->ms;
  uint8_t* const wr = in->wr;
  uint8_t* const glb = in->glb;
  // The init chain's RAM in its own order (menu_shell_timing.md section 2.2): C2/940D's fill zeroes $0C00-1DFF on
  // C+1 (both callers put their block back at the RTL, menuStash) and the direct page (C2/9503), which nothing
  // puts back for the field; C2/8133 and C2/8139 -> C2/9875 at C+15; the shop's C2/D52B -> C2/DACA at S0.
  if (ms->shellF == ms->shellP) ms->fadeLive = 1;   // C2/83B2: the fade-in task, spawned at P
  if (ms->shellF == 1) { memset(wr + MR_MENU_BLOCK, 0, 0x1200); ms->sbTask = 0;   // (C2/82B6's FF kill: no task survives)
                         memset(wr, 0, 0x00F0);              // C2/9503: the direct page (see above)
                         ms->winDim = -1; }                  // (the fill's $2E00-FFFF: the CGRAM shadow too)
  if (ms->shellF == ms->shellS0 - 1) {
    ms->winColour = wr[BR_CONFIG_CURSOR_MEMORY] & 7;                  // C2/983F: $0D8C = $2991 & 7 / JMP C2/C511
    CtMenuRosterLists(wr);                           // C2/8115 + C2/8130 JSR C2/816A (+ FF/F813's $85)
    CtMenuConfigUnpack(wr); CtMenuConfigBuild(wr);   // C2/8133 (+ the screen build's nav table, C2/C3B5)
    CtMenuOpenFlags(wr, glb);                        // C2/9875's head: $0D32 / $0D34 / $0D36
    CtMenuOpenSheets(wr);                            // C2/8139 -> C2/9875: the bag cleanup + the seven sheets
    CtMenuItemOpenGate(wr, glb);                     // ... and C2/9969: the Shelter's bit on a save point only
  }
  // The ribbon's substate 0 (C2/99EA, C2/9A10 JSR C2/9AAD, C2/9A13 JSR C2/9B54) at S0; the tab builder's tail at P.
  if (ms->screen == 0 && ms->shellF == ms->shellS0) menuRibbonMembers(ms, wr);
  if (g_mbOn && ms->screen == 0 && ms->shellF == ms->shellS0) { mbMarble(); mbTabStart(wr, ms->opt); }
  if (g_mbOn && ms->screen == 0 && ms->shellF == ms->shellP) mbTabEnd(wr, ms->opt);
  if (ms->nameOn && ms->shellF == ms->shellS0 - 1) wr[MR_REQUEST_ARG] = (uint8_t)ms->nameId;   // C2/806B LDA $0A01 / STA $71
  if (ms->exchOn && ms->shellF == ms->shellS0 - 1) wr[MR_SCREEN_ID] = 0x07;   // C2/807F, C2/808F[5] (C+15)
  if (ms->loaderOn && ms->shellF == ms->shellS0) {                  // S0: C2/E613 -> C2/E7C3 (C2/E7CF: the cursor on
    const CtMenuHost* const lh = in->loader;               //   $30:7FE0's slot, else New Game)
    ms->ldrCur = CtMenuLoaderDefaultRow(lh);
    ms->ldrAsk = ms->ldrAskEnd = ms->ldrHold = ms->ldrHoldArm = 0;
    memset(&ms->ldrPlus, 0, sizeof ms->ldrPlus);
    ms->ldrPlus.shown = CtMenuLoaderPlusOn(lh);           // C2/E7F9
    wr[MR_NAV_NODE + 6 * 3] = CT_LOADER_X_NEW;         // C2/E7C9 JSR C2/ED31: the graph, node 3's X
    CtMenuLoaderEraStep(lh, ms->ldrCur, wr);          // C2/E7E8 JSR C2/D36C
    if (in->trace) printf("loader: screen $0E open, %d slot(s), cursor row %d\n",
                         CtMenuLoaderOccupancy(lh, NULL), ms->ldrCur);
  }
  if (ms->nameOn && ms->shellF == ms->shellS0 && ms->name68 == 0) {   // S0: C2/E1ED, the router
    wr[MR_NAMING_DONE] |= wr[MR_REQUEST_ARG];                          // 2E1ED LDA $299F / ORA $71 / STA $299F / BNE
    if (!wr[MR_NAMING_DONE]) {                                 // 2E1F7 JSR C2/E576: the selector (the ROM's MVNs, C2/ED31
      wr[MR_BG3_VOFS] = 1; wr[MR_BG3_VOFS + 1] = 0;                  //   $FF:C429, C2/86DD -- CtMenuDrawAtbSel draws them),
      wr[MR_HDMAEN_SHADOW] = 5;                                  //   $0D0E = 1, $0D13 = 5; $54 is the fill's 0 (ACTIVE)
      ms->atbSelRow = 0; ms->atbTypeStep = 1 << 20;            //   and $0D77 too, so the first call types (C2/E5D3)
      CtMenuAtbSelOpen();                                  //   (the typewriter's RAM as C2/9819's fill leaves it)
      ms->name68 = 2;                                  // 2E1FA LDA #02 / STA $68 / JMP C2/83B2
    }
  }
  if (ms->nameOn && ms->shellF == ms->shellP && (ms->name68 == 0 || ms->name68 == 3)) {
    // C2/E201 -> C2/E40E's RAM when the build returns: the record prefilled into $0F00 (C2/E47B-E49A), $0F06 = 0,
    // the grid cursor $0F08/09, the prompt's gate C2/E528 on $299F and C2/E534's $0D13 / $299F; then C2/E204 `INC
    // $68` and C2/83B2's fade-in spawn (P). naming_screen_sfx.md.
    memcpy(ms->nmCt, wr + BR_CHAR_NAME + ms->nameId * 6, 6);
    ms->nmPos = 0; ms->nmRow = 0; ms->nmCol = 0;
    int prompt = !(wr[MR_NAMING_DONE] | wr[MR_NAMING_DONE + 1]);
    if (prompt) wr[MR_SCROLLBAR_HIDE]--;
    wr[MR_HDMAEN_SHADOW] = prompt ? 0x7F : 0x1D; wr[MR_NAMING_DONE] = wr[MR_HDMAEN_SHADOW];
    ms->nmMsgShow = prompt;
    ms->name68++;
  }
  if (ms->screen <= 6 && ((ms->shellF == ms->shellP && ms->opt == 0) || (ms->shellF == ms->shellS0 && ms->opt == 4)))
    ms->winDim = ms->winColour;                      // C2/A0E7: the Equip tab's C2/A0E2 / the Form tab's C2/CA27
  if (ms->shellF == ms->shellS0 && ms->shopOn) {              // S0: C2/D52B -> C2/DACA, the shop's own build
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    CtMenuShopOpen(in->shop, wr, glb, rom, rl, shopNo);
    ms->winDim = ms->winColour;                      // C2/DB46 JSR C2/A0E7
    wr[MR_SPRITE_ADVANCE_BUDGET] = 7;                                  // C2/DC26 LDA #07 / STA $0D75 (the build's sprite budget)
    if (getenv("CT_SHOPTRACE")) printf("shop: f%d built shop %02X: %d item(s) at S0 (C2/DACA); substate 1 at P+1\n",
                                       in->frameNo, in->shop->shopNo, in->shop->nList);
  }
  // Screen $07's substate 0 (C2/C7AC): `$0D36 = $0D37 = $71` (0: C0/19C7's X), C2/CB8B (the song task) and the
  // roster C2/CD2B, at S0. C2/CB8B: unless $7F01CF bit 6, the song playing ($02AE, or $29AE when $0D32) goes to
  // $0F0E and, if it is not $3E already, $0F0F = 1 and a task (C2/CBBF: `$2141` = 0, then C2/CBEB `14 3E 80 80`,
  // C2/CBF7 `81 01 FF FF`, then `$2143 & 0F` != 0, C2/8216) whose JSLs and wait are the frames C2/C649 waits for.
  if (ms->shellF == ms->shellS0 && ms->exchOn) {
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    wr[MR_REQUEST_ARG] = 0; wr[MR_FORM_RESERVE_OFF] = wr[MR_REQUEST_ARG]; wr[MR_FORM_RESERVE_OFF + 1] = wr[MR_REQUEST_ARG];   // C2/C7AC-C7B3
    CtMenuExchRoster(wr, glb);                         // C2/CD2B
    CtMenuExchGraph(wr, rom, rl);                      // the setup list's $FF:B77A -> $9380
    CtMenuExchPrompt(wr, rom, rl);                     // C2/C9E5's C2/F905 + C2/FBB4: the prompt's text (at S0)
    ms->winDim = ms->winColour;
    ms->exchSong = 0; wr[MR_FORM_SONG_SWAPPED] = 0;                  // C2/CB8B STZ $0F0F
    if (!(glb[B7_MENU_RULES] & 0x40)) {                       // C2/CB8E-CB94
      uint8_t cur = wr[MR_OPENED_ON_FIELD_MAP] ? wr[MR_FIELD_SONG_ID] : wr[MR_WORLD_SONG_PLAYING];   // C2/CB96-CBA1
      wr[MR_FORM_SONG_BEFORE] = cur; ms->exchOld = cur;
      if (cur != 0x3E) {                               // C2/CBA4-CBA8: C2/CBBF's task, posted below
        wr[MR_FORM_SONG_SWAPPED] = 1; ms->exchSong = 3;
        // C2/CBAB `LDX #0108 / STX $02 / JSR C2/CBF7`: `81 08 01 01`, the room's song down, posted here -- before the
        // task C2/CBBF is spawned (C2/CBB5) and long before its `14 3E` (leg 75: both on f976, the 81 first)
        wr[BR_SOUND_CMD] = 0x81; wr[BR_SOUND_CMD + 1] = 0x08; wr[BR_SOUND_CMD + 2] = 0x01; wr[BR_SOUND_CMD + 3] = 0x01;   // C2/CBF7-CC06
        CtPlainPost(wr);                           // C2/CC09 JSL C7/0004
      }
    }
    if (getenv("CT_SHOPTRACE")) printf("exchange: f%d S0, roster %02X%02X%02X%02X%02X%02X%02X%02X%02X free %d reserve %d, P = S0 + %d\n",
                                       in->frameNo, wr[MR_FORM_PANEL], wr[MR_FORM_PANEL + 1], wr[MR_FORM_PANEL + 2], wr[MR_FORM_PANEL + 3], wr[MR_FORM_PANEL + 4], wr[MR_FORM_PANEL + 5],
                                       wr[MR_FORM_PANEL + 6], wr[MR_FORM_PANEL + 7], wr[MR_FORM_PANEL + 8], wr[MR_FORM_FREE_ACTIVE_COUNT], wr[MR_FORM_RESERVE_COUNT], ms->shellP - ms->shellS0);
  }
}

void menuExchangeBuild(CtMenuSession* ms, uint8_t* wr, const CtMenuHost* figures, int inRoom, int frameNo) {
  CtMenuExchEntry(wr);
  ms->exch68 = 1;                                    // C2/C65A INC $68 (the task's own $68: C2/81FF / C2/8211
                                                     //   swap it per scheduler slot, so the byte is not the screen's)
  CtMenuExchValidate(wr);                            // C2/CAF3's C2/C805: $0F0D, $7F, $56 for the entry cell
  wr[MR_PPU_SHADOW_TM] = 0x17;                                 // C2/C7D5
  { long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    CtMenuExchWaveInit(wr, rom, rl);                 // C2/CE86 (FF/F677) and C2/CE9D: BG3's wave
    if (inRoom) fieldRingMenuExchChars(wr, rom && rl >= ROM_EXCHANGE_WAVE_TBL + 0x7F);   // C2/CE8A's CE96
    CtMenuExchWaveTick(wr, rom, rl);                 // C2/CECE's first FF/F716 (at P)
    ms->exchFig = 1;                             // block 7's tiles uploaded ($8240, 7E:9693)
    ms->exchWaveP = frameNo; }
  wr[MR_SPRITE_ADVANCE_BUDGET] = 2;                                    // C2/CA39 ($0D75 = 02 by C2:CA3C at P)
  // The build's C2/CB74 JSR C2/C805 -> C2/C973 asks the cursor's member to walk, and C2/F643's task plays the
  // request in this same frame's scan (P, not P + 1). menu2_form_screen.md.
  CtMenuSprReset(figures); ms->sprBuiltAtP = 1;
  CtMenuSprFormAnims(figures, wr[MR_FORM_CURSOR_ENTRY], wr[MR_FORM_PICK_FIRST] < 0x80 ? wr[MR_FORM_PICK_FIRST] : -1);
  CtMenuSprTick(figures);
}

void menuPadsAfterInit(uint8_t* wr) {
  wr[FR_PAD_REPEAT_RELOAD] = wr[FR_PAD_REPEAT_COUNT] = 1;
  wr[MR_FAST_SCROLL_REQ] = wr[MR_PAD_REPEAT_RATE] = 0;
}

enum { BAG_COPY = 0x9B96 };   // [0x200] the bag put aside while it is confiscated (C2/90FC, C2/9121)

void menuFrameTasks(CtMenuSession* ms, uint8_t* wr, int menuNmi, int (*busy)(void), int frameNo) {
  // $7E:0D00, C2/8ECC's RNG cursor: C2/842F increments it in the menu's NMI, so once per frame from the first menu
  // NMI (S0 = C+16) through the close's fade-out; C2/940D's WRAM fill zeroed it at the switch (after the RTL C0/0905
  // puts the field's byte back).
  if (menuNmi) {
    ms->rngCur = (ms->rngCur + 1) & 0xFF;
    wr[MR_NMI_FRAME_COUNT] = (uint8_t)ms->rngCur;
  }
  // The NMI-path clock (C2/85AE): paused by $0407 = FF through the X path's entry fade; no NMI at all through the
  // init chain (C..C+15) and through the field's reload (phase 5); live from S0 on and during the field fade-in.
  if (!(ms->phase == MENU_PHASE_SHELL && ms->shellF < ms->shellS0) && ms->phase != MENU_PHASE_RELOAD)
    CtMenuClockTick(wr);
  // The bag hidden while the items are confiscated ($0D7E = FF, C2/9875): the Equip and Item screens' substates C2/A11A /
  // C2/ADD0 `JSR C2/90FC` -- `$2400-$25FF -> $7E:9B96` (MVN, $200 bytes), then the ids `$2400-$24FF` zeroed (STZ / MVN
  // $FD) -- and their exits C2/A101 / C2/ADC3 (C2/9B71's dispatch by $0411) `JSR C2/9121`, the $200 bytes back. Here a frame
  // after the screen's entry (the cartridge: $67 = 2 at f67421, the clear at f67422; leg 125) and at its exit.
  { int inBag = ms->phase == MENU_PHASE_SHELL && (ms->screen == 1 || ms->screen == 2);
    if (inBag && !ms->bagHidden && wr[MR_BAG_CONFISCATED]) {
      memcpy(wr + BAG_COPY, wr + BR_INVENTORY_ID, 0x200); memset(wr + BR_INVENTORY_ID, 0, 0x100); ms->bagHidden = 1;
    } else if (!inBag && ms->bagHidden) { memcpy(wr + BR_INVENTORY_ID, wr + BAG_COPY, 0x200); ms->bagHidden = 0; } }
  // The exchange's BG3 wave task (C2/CECE -> FF/F716): every second frame from P, through the close's fade and its
  // `$2141` wait, until the `11` post's JSLs hold the CPU (no step on the frame the close posts `11`). The task is the
  // menu's: after C2/82B2's RTL nothing steps it, and `$0D0C` / `$0D0E` / `$0F10` / `$0F11` are the caller's again
  // (C0/0905's restore). Measured on playthrough leg 156: menu2_form_screen.md.
  if (ms->exchOn && (ms->phase == MENU_PHASE_SHELL || ms->phase == MENU_PHASE_CLOSING) && ms->exchWaveP >= 0 && frameNo > ms->exchWaveP && !((frameNo - ms->exchWaveP) & 1) &&
      ms->exchSong != 2 && !ms->exchHold &&
      !(ms->phase == MENU_PHASE_CLOSING && ms->bri <= 0 && ms->exchSong == 1 && !busy())) {
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    CtMenuExchWaveTick(wr, rom, rl);
  }
}

void menuShellStep(CtMenuSession* ms, uint8_t* wr) {
  ms->t++;
  // C2/83D0's fade-in step: $0D10 = 2 at P+2, +2 a frame, 15 lands at P+9 without a yield (menu_shell_timing.md
  // sec. 2.4), stepped by C2/83B2's task: C2/83BD `LDA #02 / JSR C2/83D0`, whose step is $0D20, C2/83D0's variable,
  // one for every caller. A C2/83CA running beside the task (the selector's confirm, C2/E264: its kill mask $74
  // spares slot 0) stores FE there, and the task steps -2 with it until one of them reaches 0 (four a frame).
  if (ms->shellF >= ms->shellP + 2 && ms->fadeLive) {
    int v = ms->bri + (ms->nameOut ? -2 : 2);
    if (v >= 15) { ms->bri = 15; ms->fadeLive = 0; }          // 283EE CMP #0F / BCS: 15, and the task ends
    else if (v <= 0) { ms->bri = 0; ms->fadeLive = 0; }       // 283EA BEQ / BMI
    else ms->bri = v;
  }
  // P+1 = the screen's first input call: C2/E984 `LDA $68 / CMP $0D17 / STA $0D17 / BNE` skips the A/B/L/R
  // build on a new substate's first call (the d-pad, C2/E9E2, is not gated) -- an A or B edge here is lost.
  ms->shellFirst = (ms->shellF == ms->shellP + 1);
  // C2/845E-8463 -- the mode-3 NMI drains the throttle once per frame for as long as the shell
  // is up -- every screen of it, the ATB selector and the naming keyboard (screen $0D) included;
  // without this the first blip would arm $0D76 = 3 and the menu would go silent for good.
  // Not in menuPhase 1 -- the C0/1943 fade runs before the mode-3 shell exists.
  fieldMenuSfxTick(wr);
  ms->closeReq = 0;
}

void menuFiguresStep(const CtMenuInput* in, const CtMenuHost* mh) {
  CtMenuSession* const ms = in->ms;
  const uint8_t* const wr = in->wr;
  // ---- Menu sprite animator (C2/F643's task): one tick per menu frame over all seven blocks; only the Form
  // screen asks anyone to move (C2/C973).
  if (ms->t <= 1 && !ms->sprBuiltAtP) CtMenuSprReset(mh);   // the blocks are (re)built on menu open (or at P, above)
  if (ms->t <= 1) CtMenuWeaponPal(mh, 0, &ms->weapons);                   // the init: colours 13-15 black until a screen's C2/F5A7
  // ...and the exchange (screen 7): C2/C7AC runs the Form's build C2/CAF3, whose C2/CB0A is `JSR C2/F5A7`. MEASURED on the
  // rule's cartridge, playthrough leg 158 (the exchange before the Lavos shell, f34651 / f34683: `$95BA`-`$95BF` and
  // `$95DA`-`$95DF` by C2/F5DC): Crono's pose on f34773 shows colour 13 of his OBJ palette, CGRAM 9D = 7FFF (his
  // weapon's D1:4B00 + 6 * CD:6CEC[0B]); the port drew it black (1 px).
  else if (ms->screen == 2 || ms->screen == 3 || ms->screen == 5 || ms->screen == 7) CtMenuWeaponPal(mh, 1, &ms->weapons);   // C2/AE0A, B8EF, CA21 / CB0A
  if (ms->screen == 3 && ms->statSub >= 1) CtMenuSprBlock7(mh, ms->statChar);   // C2/BA09: the caster's copy
  if (ms->screen == 5) {
    if (ms->formAnimReq > 0) CtMenuSprFormAnims(mh, ms->formSlot, ms->formPick);
    else if (ms->formAnimReq < 0) CtMenuSprFormAnims(mh, -1, -1);
    ms->formAnimReq = 0;
  }
  else if (ms->screen == 0x07 && ms->exchOn) {         // C2/C973 from C2/C805 (cursor $0F0D, pick $0F00); C2/C6F7 clears
    if (ms->formAnimReq > 0) CtMenuSprFormAnims(mh, wr[MR_FORM_CURSOR_ENTRY],   // ($40 with nobody to exchange, C2/C823: C2/C998 reads $29C0)
                                                wr[MR_FORM_PICK_FIRST] < 0x80 ? wr[MR_FORM_PICK_FIRST] : -1);
    else if (ms->formAnimReq < 0) CtMenuSprFormAnims(mh, -1, -1);
    ms->formAnimReq = 0;
  }
  else if (ms->screen == 0x0C)                         // the shop: $1811 as C2/DD7C / C2/D605 left it
    for (int c = 0; c < 7; c++) CtMenuSprRequest(c, in->shop->anim[c]);
  // The Item overlay's requests stand as its builds left them (C2/AFED's B032 at the build and C2/B34F's rebuild; no
  // frame resets them in the ROM), and so do the Tech overlay's (C2/BEDC's BF22). Elsewhere the port still puts
  // everyone still each frame: bank C2's other writers of `$1811` -- C2/FF3E, ... -- are not modelled, and the
  // Form's and the shop's are above.
  else if (ms->screen == 3 && ms->statSub == 2) { }      // the Tech overlay's stand as C2/BEDC left them
  else if (ms->itemTgt < 0) CtMenuSprFormAnims(mh, -1, -1);
  CtMenuSprTick(mh);
}

void menuHoldsStep(CtMenuSession* ms) {
  if (ms->saveRowsHold > 0) ms->saveRowsHold--;        // the frames C2/CF37's yields keep the old picture (above)
  if (ms->savePanelHold > 0) ms->savePanelHold--;
  if (ms->savePromptHold > 0) ms->savePromptHold--;
}

void menuExchangeDone(CtMenuSession* ms) {
  ms->exchOn = 0; ms->exchDrawn = 0; ms->exch68 = 0; ms->exchSong = 0; ms->exchHold = 0; ms->exchTail = 0;
  ms->exchWaveP = -1; ms->exchFig = 0; ms->screen = 0;
}

void menuVisitEnd(CtMenuSession* ms, uint8_t* wr, CtScene* vm, int frameNo) {
  ms->phase = MENU_PHASE_NONE; mbClose();
  wr[FR_PLAY_CLOCK_PAUSE] = 0;                                        // C0/2844 STZ $0407 (resume complete)
  if (ms->shopOn || ms->savePtOn) {                      // C0/0D33-0D39: $0117 bit6 off, $0118 bit6 on -> the
    const char* what = ms->savePtOn ? "savepoint" : "shop";
    ms->shopOn = 0; ms->savePtOn = 0; ms->screen = 0;    //   op's next visit steps over it (C0/3774)
    if (vm) CtSceneShopDone(vm);
    if (getenv("CT_SHOPTRACE")) printf("%s: f%d closed, script resumes\n", what, frameNo);
  }
  if (ms->nameOn) {                                      // the same C0/0D33-0D39 handshake: the op's next visit
    ms->nameOn = 0; ms->screen = 0;                      //   steps over it and the script goes on
    if (vm) CtSceneNameDone(vm);
    if (getenv("CT_NAMETRACE")) printf("naming: f%d closed, script resumes\n", frameNo);
  }
  if (ms->exchOn) {                                      // C0/19EB-19F7 (the Y path's return, `C8 00`'s too): $0117
    if (ms->exchOn == 2 && vm) CtSceneShopDone(vm);          //   bit6 -> $0118 bit6, so a parked `C8 00` steps over
    if (getenv("CT_SHOPTRACE")) printf("exchange: f%d closed, party %02X %02X %02X\n", frameNo,
                                       wr[BR_PARTY_CHAR_ID], wr[BR_PARTY_CHAR_ID + 1], wr[BR_PARTY_CHAR_ID + 2]);
    menuExchangeDone(ms);
  }
}
