// menu_save_input.c - what the buttons do on the Save screen and at a save point.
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

// menuScreenInput's arm for the Save screen (6, C2/CED4; the save point's $0B, C2/D4F0). Moved out unchanged (D8).
void menuSaveInput(const CtMenuInput* in, int lHeld, int rHeld, int uHeld, int dHeld, int aNew, int bNew) {
  CtMenuSession* const ms = in->ms;
  uint8_t* const wr = in->wr;
  // The slot cursor ($0079, stepped in the C2/D0E5 slot loader) rests on a save slot; Up/Down cycle
  // the 3 slots (wrap). A on a slot writes the save (below). B -> ribbon (C2/CEEC: STZ $0067 /
  // $0068=1, the shared back path C2/9A98), not a menu close.
  if (ms->savePrompt) {
    // Sub-state 2, the overwrite confirm. Up/Down toggle nodes 3 (Yes) and 4 (No) of the graph the
    // slot list walks; A saves only on node 3 (C2/D4BB's `$54 == 3` test), anything else and B
    // cancel. After a save the ROM stays on screen 6 sub-state 1.
    if ((uHeld && !ms->prevU) || (dHeld && !ms->prevD)) {
      int was = ms->savePrompt;
      ms->savePrompt = (ms->savePrompt == 3) ? 4 : 3;
      if (ms->savePrompt != was) menuSfx(wr, 0x00, "save-prompt-cursor");
    }
    if (aNew) {
      int yes = (ms->savePrompt == 3);
      int shown = ms->savePrompt;
      ms->savePrompt = 0;                            // either way the prompt closes ($FF:C191)
      if (yes) { ms->saveDoWrite = 1;                // ... and only Yes falls into C2/CF37, in this frame
                 ms->savePromptShown = shown;        //   (C2/CF7B), C2/D4D5 closing the prompt only after
                 ms->savePromptHold = 2;             //   its two C2/821E yields
                 goto menuSaveWriteArm; }
      else     menuSfx(wr, 0x00, "save-prompt-no");
    } else if (bNew) {
      ms->savePrompt = 0;
      menuSfx(wr, 0x00, "save-prompt-cancel");
    }
    goto menuSaveDone;                               // the slot list does not run while it is up
  }
  { int svWas = ms->saveCur;
    if (uHeld && !ms->prevU) ms->saveCur = (ms->saveCur + CT_MENU_SAVE_SLOTS - 1) % CT_MENU_SAVE_SLOTS;
    if (dHeld && !ms->prevD) ms->saveCur = (ms->saveCur + 1) % CT_MENU_SAVE_SLOTS;
    // C2/CFA5 LDA $54 / STA $79 / CFA9 CMP $7F / STA $7F / CFAD BEQ ->CFB2 / CFAF JSR C2/EAC2
    if (ms->saveCur != svWas) menuSfx(wr, 0x00, "save-cursor"); }
  // A on a slot: C2/CF0A `LDX $79 / LDA $0D49,X / C2/CF0F BEQ ->CF1E` branches on whether the slot
  // already holds a save.
  if (aNew) {
    CtMenuHost sh; memset(&sh, 0, sizeof sh);
    sh.mem = wr; sh.sram = in->sram; sh.sramLen = CT_SRAM_BYTES;
    CtMenuSaveSummary ss;
    if (CtMenuSaveSlot(&sh, ms->saveCur, &ss)) {
      // Occupied -> C2/CF11 `JSR C2/EAC2` (id $00, entering the prompt) and C2/CF19 `INC $68` /
      // CF1B `JMP C2/D4BB`: the overwrite-confirm sub-state, seeded $54 = 3 (Yes).
      menuSfx(wr, 0x00, "save-overwrite-prompt");
      ms->savePrompt = 3;
    }
  }
  menuSaveWriteArm:
  if (ms->saveDoWrite || (aNew && ms->savePrompt == 0)) {
    CtMenuHost sh; memset(&sh, 0, sizeof sh);
    sh.mem = wr; sh.sram = in->sram; sh.sramLen = CT_SRAM_BYTES;
    CtMenuSaveSummary ss;
    // The write arm is shared, as in the ROM: an empty slot falls into C2/CF37 (C2/CF1E) and a Yes
    // on the prompt jumps to the same routine.
    if (ms->saveDoWrite || !CtMenuSaveSlot(&sh, ms->saveCur, &ss)) {
      ms->saveDoWrite = 0;
      // Empty -> C2/CF1E JSR C2/CF37, whose first four instructions are the jingle:
      //   LDA #19 / STA $1E00 ; LDA #8A / STA $1E01 ; LDA #80 / STA $1E02 ; JSL $C7:0004
      // It stages the mailbox directly, not through C2/EB03, and never touches the throttle $0D76.
      wr[BR_SOUND_CMD] = 0x19; wr[BR_SOUND_CMD + 1] = 0x8A; wr[BR_SOUND_CMD + 2] = 0x80;
      // The trace reads the mailbox back (the bytes about to be sent, and the throttle, still 0).
      uint8_t jc = wr[BR_SOUND_CMD], ji = wr[BR_SOUND_CMD + 1], jp = wr[BR_SOUND_CMD + 2], jt = wr[MR_SFX_THROTTLE];
      CtPlainPost(wr);                         // C2/CF46 JSL $C7:0004
      g_mnSfxPosts++; g_mnSfxEvents++; g_mnSfxSeen = 1;
      if (getenv("CT_MENUSFX"))
        printf("menusfx-menu: save-jingle -> cmd=%02X id=%02X pan=%02X posted, $0D76=%d (C2/CF37)\n",
               jc, ji, jp, jt);
      // Then the save: C2/CF4A `LDX $79 / LDA #FF / STA $0D49,X` marks the slot occupied and C2/CF51
      // `JSL $FF:F9FB` packs it into SRAM. The port's slot list reads occupancy back through FF/F9C4's
      // test (C2/D171's), so the $0D49 mark is not needed.
      memcpy(ms->saveShowSram, in->sram, sizeof ms->saveShowSram);   // the picture before the write
      ms->saveRowsHold = 2; ms->savePanelHold = 3;
      int ok = CtMenuSaveWrite(in->sram, CT_SRAM_BYTES, ms->saveCur,
                               wr);
      if (ok) in->sramStore();                    // the battery
      if (in->trace) {
        // Report what landed, read back out of the image: the slot's FF/FBE7 checksum and its $E41B
        // signature, the two words the validity test FF/F9C4 judges the slot by.
        const uint8_t* sr = in->sram;
        unsigned cs  = sr[SR_SLOT_CHECKSUM + ms->saveCur * 2] | (sr[SR_SLOT_CHECKSUM + 1 + ms->saveCur * 2] << 8);
        unsigned sig = sr[SR_SLOT_SIGNATURE + ms->saveCur * 2] | (sr[SR_SLOT_SIGNATURE + 1 + ms->saveCur * 2] << 8);
        // Printed: the pack length (the record table's eight lengths, 0x0834) and the signature.
        // The checksum value moves with the clock and the party, so `--sramcheck` grades FF/FBE7
        // instead, over a save the ROM made.
        (void)cs;
        // The save number in the slot (+0x059C, "Save #" in C2/D21B). $299C's saturating increment
        // runs before the pack, so a first save on an erased cart records 1.
        unsigned sb = CtMenuSaveSlotBase(ms->saveCur);
        unsigned no = sr[sb + SV_SAVE_COUNT] | (sr[sb + SV_SAVE_COUNT + 1] << 8);
        // The location the pack recorded (record 3, $00:0100), which the C0/0000 reboot re-enters
        // on a load; only the location-change commit writes it.
        unsigned wl = sr[sb + SV_LOCATION] | (sr[sb + SV_LOCATION + 1] << 8);
        // The arrival trio of the record: +0x05F5/+0x05F6 = $0102/$0103, +0x05F7 = $0104 (on the overworld the
        // position in 8-px cells and the facing, C2/3ACB). `play#`/`snap` are FF/FA6B's pair, $30:7FE1 and
        // $299E: the save advances the counter only while the two match. menu2_save_rest.md.
        printf("savewrite: slot=%d %s bytes=0x%04X sig=%04X save#=%u loc=%03X cell=(%d,%d) fac=%d play#=%02X snap=%02X\n",
               ms->saveCur, ok ? "written" : "FAILED", (unsigned)ok, sig, no, wl & 0x1FF,
               sr[sb + SV_LEAD_TILE_X], sr[sb + SV_LEAD_TILE_Y], sr[sb + SV_LEAD_FACING] & 3,
               sr[SR_NEXT_FILE_ID], wr[MR_FILE_ID]);
      }
    }
  }
  if (bNew && ms->screen == 0x0B) {
    ms->closeReq = 1;                                  // C2/D516 JMP C2/82B2: the menu closes, back to the field
  } else if (bNew) {
    ms->screen = 0;
    ms->saveHoverPanel = ms->saveCur;              // C2/9B71 -> C2/D0DB: the picture stays (its panel too)
    menuSfx(wr, 0x00, "back-to-ribbon");           // C2/CF5E JMP C2/9A98 -> C2/9AAA
  }
  menuSaveDone: ;
}
