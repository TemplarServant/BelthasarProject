// menu_loader_input.c - what the buttons do on the boot's list of saves, its "Erase old save?" and New Game +'s question.
#include "menu_input.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "battle.h"           // CtBattleRom
#include "ct_vm.h"
#include "plain_post.h"
#include "pad_latch.h"        // PAD_SEL, PAD_ST
#include "tables/ct_charbase.h"
#include "menu_sfx.h"
#include "menu_tilebuf.h"
#include "menu_panel_poses.h"
#include "rom_tables.h"
#include "romview.h"
#include "menu_ram.h"
#include "battle_ram.h"
#include "bank7f_ram.h"

// The load list's "Erase old save? Yes / No" ($68 = 3). Controller 2's Select + Start alone (C2/E61B `LDA $0420 / CMP #30`: held,
// no edge) with the cursor on a save opens it (C2/E891, the hand on Yes), before the list reads its own pad; controller 1
// answers (C2/E705). 1 = the list does not run in this frame. boot_loader.md sec. 5.
// The one-controller option (a mod, settings.h eraseOnePad): Select + Start alone for 60 frames, both pressed on this list, the
// cursor on a save. Another button stops the count until both are up again. 1 = ask now.
static int loaderOnePad(const CtMenuInput* in) {
  CtMenuSession* const ms = in->ms;
  const uint16_t chord = PAD_SEL | PAD_ST, held = in->padSerial & 0xFFF;
  if (held & ~chord) ms->ldrHoldArm = 0;
  else if (!held) ms->ldrHoldArm = 1;
  if (held != chord || !ms->ldrHoldArm || ms->ldrCur >= CT_MENU_SAVE_SLOTS) { ms->ldrHold = 0; return 0; }
  if (++ms->ldrHold < 60) return 0;
  ms->ldrHold = ms->ldrHoldArm = 0;
  return 1;
}

uint8_t g_menuSramBefore[CT_SRAM_BYTES];                   // the battery as it was before a Yes: what the picture still shows

static int loaderAsk(const CtMenuInput* in, int up, int down, int aNew, int bNew) {
  CtMenuSession* const ms = in->ms;
  uint8_t* const wr = in->wr;
  if (ms->ldrAskEnd == 1) {                                // the frame after a Yes: C2/E906's yield is over
    ms->ldrAskEnd = 2; ms->ldrAsk = 0;                     // its rows (C2/E90C); the summary is the list's own next frame's
    fieldMenuSfx(wr, 0x00);                            // C2/E73A
    return 1;
  }
  ms->ldrAskEnd = 0;
  if (!ms->ldrAsk) {
    const int onePad = in->eraseOnePad && loaderOnePad(in);
    if (!onePad && (wr[MR_PAD2_HELD + 1] != 0x30 || ms->ldrCur >= CT_MENU_SAVE_SLOTS)) return 0;
    fieldMenuSfx(wr, 0x00);                            // C2/E62C
    ms->ldrAsk = onePad ? 5 : 4;
    return 1;
  }
  const int first = wr[MR_NAV_SUBSTATE_SEEN] != 3, was = ms->ldrAsk;
  wr[MR_NAV_SUBSTATE_SEEN] = 3;
  if (up || down) ms->ldrAsk = CtMenuLoaderNeighbour(was, down ? 2 : 3);   // C2/E9E5: the lowest bit of $F5
  if (first || !(aNew || bNew)) {
    if (ms->ldrAsk != was) fieldMenuSfx(wr, 0x00);     // C2/E715
    return 1;
  }
  const int yes = aNew && ms->ldrAsk == 4;                 // C2/E70B BMI: A first, then B, which is No (C2/E719)
  if (!yes) { ms->ldrAsk = 0; fieldMenuSfx(wr, 0x00); return 1; }   // C2/E73A
  memcpy(g_menuSramBefore, in->sram, sizeof g_menuSramBefore);
  if (CtMenuLoaderErase(in->sram, CT_SRAM_BYTES, ms->ldrCur)) {
    const CtMenuHost* const lh = in->loader;
    if (!CtMenuLoaderOccupancy(lh, NULL)) wr[MR_NAV_NODE + 6 * 3] = CT_LOADER_X_NEW;   // C2/E8DE, with the mark's 0
    in->sramStore();                                      // (the battery)
    ms->ldrAskEnd = 1;                                     // C2/E906: this frame's picture is still the prompt's
    if (in->trace) printf("loader: save %d erased (C2/E8B7)\n", ms->ldrCur);
  }
  return 1;
}

// A on the list or on New Game +'s question (C2/E647, C2/E6C5): it takes `row`, $54 as the frame's own direction left it --
// whatever the slot holds, for C2/E743, which walks the hand off an empty row, has not run and FF/FAA3 checks nothing: an
// erased save, one cut short as it was written, the bytes of a slot never used. `was` is the row still lit. boot_loader.md sec. 5.
static void loaderPick(const CtMenuInput* in, const CtMenuHost* lh, int was, int row) {
  CtMenuSession* const ms = in->ms;
  uint8_t* const wr = in->wr;
  uint8_t* const glb = in->glb;
  CtMenuLoaderPlus* p = &ms->ldrPlus;
  ms->ldrCur = row;
  fieldMenuSfx(wr, 0x00);                          // E647 / E6C5 JSR C2/EAC2
  if (ms->ldrCur < CT_MENU_SAVE_SLOTS) {               // E64C / E6CA `CMP #03 / BCC` -> a save slot
    wr[MR_SAVE_SLOT_LAST] = (uint8_t)ms->ldrCur;   // E652/E654, E6D3/E6D5 STA $79 / STA $0414
    if (p->ask) {                                      // E6D8 JSL $FF:FAED, over the wipe E65D has done
      CtMenuSaveLoadPlus(in->plusImage(ms->ldrCur), CT_SRAM_BYTES, ms->ldrCur, wr, lh->rom, lh->romLen,
                         ctCharBase, (long)sizeof ctCharBase);   // (the repair: not the ROM's, save_repair.h)
      wr[MR_FIELD_LOCATION] = 0; wr[MR_FIELD_LOCATION + 1] = 0;              // (as New Game's, below)
      ms->ldrPendSlot = -1;
      if (in->trace) printf("loader: NEW GAME + from slot %d (FF/FAED), $7F01CF=%02X\n", ms->ldrCur, glb[B7_NEW_GAME_PLUS]);
    } else {
      int n = CtMenuSaveLoad(in->sram, CT_SRAM_BYTES, ms->ldrCur, wr);   // E657 JSL $FF:FAA3
      if (n) in->repair(ms->ldrCur, wr);      // (not the ROM's: save_repair.h)
      ms->ldrPendSlot = ms->ldrCur;
      if (in->trace) printf("loader: LOAD slot %d -> %d bytes unpacked (FF/FAA3), loc=%03X\n",
                               ms->ldrCur, n, wr[MR_FIELD_LOCATION] | (wr[MR_FIELD_LOCATION + 1] << 8));
    }
  } else {                                             // the New Game row
    if (!p->ask) {                                     // (E6D0 JMP C2/E683: the question comes after E65D)
      CtMenuNewGameWipe(wr, ctCharBase, (long)sizeof ctCharBase);   // E65D JSR C2/956E
      glb[0x61] = 1;                               // E660 LDA #01 / STA $7F0061
      // E666 `LDA $30:7FE1 / STA $299E` -- the snapshot half of the playthrough counter (FF/FA6F compares
      // it). The blank-cart route (C2/8000's short circuit) does not take it; it zeroes $30:7FE1/7FE2.
      wr[MR_FILE_ID] = in->sram[SR_NEXT_FILE_ID];        // E666/E66A
      if (CtMenuLoaderPlusOn(lh) && wr[MR_NAV_NODE + 6 * 3] == CT_LOADER_X_PLUS) {
        p->leftRow = 1 + was;
        p->ask = 1;                                    // E66D-E680: New Game + asks for its save (C2/E841, INC $68)
        if (in->trace) printf("loader: New Game + asks for its save\n");
        return;
      }
    }
    unsigned char occ[4];
    CtMenuLoaderOccupancy(lh, occ);
    int empty = 0;
    while (empty < CT_MENU_SAVE_SLOTS && occ[empty]) empty++;
    wr[MR_SAVE_SLOT_LAST] = (uint8_t)(empty < CT_MENU_SAVE_SLOTS ? empty : 0);   // E683-E691: the first empty slot
    wr[MR_FIELD_LOCATION] = 0; wr[MR_FIELD_LOCATION + 1] = 0;                // the reboot re-enters scene 0 (a wipe does not clear
    ms->ldrPendSlot = -1;                                                            //   $0100, C0/0066's X)
    if (in->trace) printf("loader: NEW GAME (C2/E65D) -> $7F0061=1, $299E=%02X (snapshot of $30:7FE1), reboot\n",
                             wr[MR_FILE_ID]);
  }
  p->heldRow = 1 + was;
  fieldLoaderStereo(wr);                           // E694
  ms->closeReq = 1; ms->ldrFadeF = 1;              // JMP C2/8320: `LDA #FF / JSR C2/8255` (every task), C2/834D,
}                                                      //   C2/83CA -2 a frame from the A frame, then C2/832F

// Screen $0E, the boot's load list (C2/E61B, substate 1) and New Game +'s question over it (C2/E6AE, substate 2). `dir1` is
// the direction C2/E9E5 takes (0 Right, 1 Left, 2 Down, 3 Up, -1 none), `nav` all of $F5 (its copy $5A). new_game_plus.md.
void menuLoaderInput(const CtMenuInput* in, int dir1, int nav, int aNew, int bNew) {
  CtMenuSession* const ms = in->ms;
  uint8_t* const wr = in->wr;
  CtMenuLoaderPlus* p = &ms->ldrPlus;
  const CtMenuHost* const lh = in->loader;
  const int substate = p->ask ? 2 : 1;
  p->leftRow = p->heldRow = 0;
  if (!p->ask && loaderAsk(in, dir1 == 3, dir1 == 2, aNew, bNew)) return;   // "Erase old save?", substate 3
  if (wr[MR_NAV_SUBSTATE_SEEN] != substate) aNew = bNew = 0;       // C2/E984: a press is dropped on the substate's first call
  wr[MR_NAV_SUBSTATE_SEEN] = (uint8_t)substate;
  if (p->ask && bNew) {                                // C2/E6DF: back to the list, on "New Game +" still
    fieldMenuSfx(wr, 0x00);
    p->leftRow = 1 + ms->ldrCur;
    p->ask = 0; ms->ldrCur = 3;                        // E6E2 DEC $68 / E6E4 DEC $0D4C / E6E7
    if (in->trace) printf("loader: New Game + question left\n");
    return;
  }
  // C2/E61B: Up/Down move the cursor over the four rows and C2/E743 settles it onto the next non-empty one, the same press
  // (on the question's first call with no press: the top row is off). The list has no B arm (C2/E635/E638 test A alone).
  int was = ms->ldrCur;                                //   E9E7 `STA $81` snapshots the row first
  int moved = dir1 >= 2 ? CtMenuLoaderNeighbour(was, dir1) : was;
  if (aNew) {                                          // C2/E638 BMI, C2/E6B4 BMI: A, before C2/E743
    loaderPick(in, lh, was, moved);
    return;
  }
  ms->ldrCur = CtMenuLoaderStep(lh, moved, nav & 8, p->ask);          // $005A bit3 = the press was Up
  if (ms->ldrCur == 3 && (nav & 3) && CtMenuLoaderPlusOn(lh)) {       // C2/E75D-E777: Left or Right on the top row
    wr[MR_NAV_NODE + 6 * 3] ^= CT_LOADER_X_NEW ^ CT_LOADER_X_PLUS;
    fieldMenuSfx(wr, 0x00);
    if (in->trace) printf("loader: top row side %02X\n", wr[MR_NAV_NODE + 6 * 3]);
  }
  if (p->ask) wr[MR_ERA_WIDTH] = 0;                // C2/D39C jumps over the era with A still 16 bits wide: D410's STZ $25
                                                       //   clears $26 too, and the era drawn last shows no more
  else CtMenuLoaderEraStep(lh, ms->ldrCur, wr);   // C2/E7AC JSR C2/D36C: the new row's summary
  if (ms->ldrCur != was) {
    fieldMenuSfx(wr, 0x00);                        // C2/E641, C2/E6BD CMP $54 / BEQ -> silent
    if (in->trace) printf("loader: %s row %d -> %d\n", nav & 8 ? "Up" : "Down", was, ms->ldrCur);
  }
}
