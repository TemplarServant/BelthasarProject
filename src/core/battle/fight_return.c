// fight_return.c - the end of a fight for the room it was in (fight_return.h).
#include "fight_return.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "field_vm.h"
#include "map_known.h"
#include "rom_verify.h"   // CtRomImage
#include "move.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "world_ram.h"
#include "bank7f_ram.h"
#include "lz.h"
#include "treasure.h"
#include "room_map.h"
#include "window_map.h"
#include "battle.h"

#define CT_NL "\n"

// The battle tail: the C0/18B9 ack (TRB $17 bit 0 + TSB $18 bit 0) and the C0/0283 outcome dispatch on the host's
// $7F01EC (`outcome`), on the frame the battle ends: headless right after CtBattleRun, interactive when CtBattleTick
// reports the end, so the parked op 0xD8 sees the $0118 ack on its next VM visit.
int g_battleObjSaved = 0;          // C0/0918 copied $0920..$1DFF to $7F:2000 at the entry (see the staging)
// The fight's last feet, $1D0C-$1D2D as the module left them at the ack (the page is the field's again from C0/0905).
// The pictures after the ack (C0/02A0's defeat wait, which runs no draw pass) are the battle's last OAM, which the
// port composes from the battle's state. Valid from the ack to the next battle's entry.
uint8_t g_battleEndFeet[0x1D2E - 0x1D0C];
int g_battleEndFeetOn = 0;
// C0/0837-086E (a surviving enemy) and C0/08CB-0902 (a PC), after the position: the field object takes the record's
// pose (+4 -> $0F01,Y), its screen position ($0A00,Y / $0A80,Y), `STZ $1601,Y`, the link C0/A9CD and `BRL C0/CB0A`,
// the drain's twin (anim_drain_cad9.md; obj_load.c CtObjRebuildLive). Listing: battle_forest_return.md, "Source notes".
void fieldEpilogueFrame(uint8_t* s, int X, const uint8_t* r) {
  s[FV_OBJ_FRAME + X] = r[4];
  s[FV_OBJ_SCREEN_X + X] = (uint8_t)((r[0] << 4) | r[2]);
  s[FV_OBJ_SCREEN_Y + X] = (uint8_t)((r[1] << 4) | r[3]);
  s[FV_OBJ_ANIM_TIMER + X] = 0;
  CtObjListLink(s, X);
  // BRL C0/CB0A: its four gates, then the live records of this $0F01 and `$1B00,X = $80` (obj_load.c CtObjRebuildLive) --
  // what the OAM mirror shows of the object until the drain commits another frame.
  { long rl = 0; const uint8_t* rom = CtRomImage(&rl); CtObjRebuildLive(s, rom, (int)rl, X);
    CtObjFightPoseTiles(s, rom, (int)rl, X); }   // (a MODEL: the fight's last upload into the slot -- move.c)
}

// C0/080D-0836 / C0/08A1-08C8: the corpse's or the PC's field words straight from its battle record (`$1801,Y = rel +
// $F0`, `$1881,Y = rel + $F1`, `$1800,Y = fine << 4`, `$1880,Y = fine << 4`): the object stands where the fight left it
// in WRAM at once, not on the VM's next position commit. The host reads the lead's px/py from $1800/$1880, which the
// restored entry page (C0/0905) had set back to the pre-battle words.
void fieldEpilogueWords(uint8_t* s, int X, int px, int py) {
  int wx = (px * 16) & 0xFFFF, wy = (py * 16) & 0xFFFF;
  s[MR_FIELD_OBJ_X + X] = (uint8_t)wx; s[MR_FIELD_OBJ_X + 1 + X] = (uint8_t)(wx >> 8);
  s[MR_FIELD_OBJ_Y + X] = (uint8_t)wy; s[MR_FIELD_OBJ_Y + 1 + X] = (uint8_t)(wy >> 8);
}

void fieldBattleFinish(CtScene* vm, CtBattleHost* h, int* gameOver) {
  uint8_t* s = CtSceneMem7E(vm);
  // The module's own end tails -- the rewards (C1/83D2-83F2), C1/EAE8, the C1/B442 writeback, C1/B4E9, the drops, `$29AD`
  // and CF/FBE5's records -- run in the battle module on their own frames (battle_exit.c battleModuleTail), not here.
  // How many times the main loop's CD/0009 ran the effect teardown CD/0453 this battle (battle_nmi.c battleFxTeardown), so a
  // check can pin that a battle ran none (the demo's: its pass ends the battle, C1/83AE -> 83B8).
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-fx-teardown runs=%d\n", h->fxTeardownRuns);
  if (!h->moduleTailDone && getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-module-tail NOT RUN before the ack\n");
  s[FR_TRANSFER_REQ] &= (uint8_t)~0x01; s[FR_ACK_FADE_FLAGS] |= 0x01;      // the ack (C0/18B9 TRB $17 + C0/18BD TSB $18)
  // C0/18C1 JSR C0/0283: `JSR C0/B262` (the four OAM hides $0701/$0705/$0709/$070D = E0) and `JSR C0/0905`, the
  // object page $0920..$1DFF back from the save C0/0918 made at the entry (see the staging). Before the outcome
  // dispatch and before the C0/0304 tail's own writes (the $1000 dead marks, the positions) -- the ROM's order.
  s[WR_OAM_SHADOW + 1] = s[WR_OAM_SHADOW + 5] = s[WR_OAM_SHADOW + 9] = s[WR_OAM_SHADOW + 0xD] = 0xE0;
  memcpy(g_battleEndFeet, s + BR_FOOT_X, sizeof g_battleEndFeet); g_battleEndFeetOn = 1;   // (the picture after the ack, above)
  if (g_battleObjSaved) { memcpy(s + MR_FIELD_BLOCK, s + B7_IMAGE(B7_BATTLE_STASH_FIELD), 0x14E0); g_battleObjSaved = 0; }   // C0/0905: $7F:2000 -> $0920
  CtVmBgKnownFightLeave(s);                               // (the words of $7E:C800-$DFFF the fight left as they were)
  int outcome = h->glb[B7_BATTLE_OUTCOME];
  // ---- C1/B3BB: the end-of-battle staging teardown, unconditional (battle_end_teardown_survivor.md) ----
  // `LDA $29C6,Y / AND #40 / STA $29C6,Y` over the 8 slots (Y += 12), from every exit that returns to the field
  // (C1/813A, 8176, 821B, 83A3). Bit 6 is set at staging by C0/05B2-05C2 for a move-mode-6 object; the epilogue keeps
  // those.
  for (int slot = 0; slot < 8; slot++) {                     // 1B3C6 CPX #0008
    uint8_t was = s[BR_ENEMY_STAGE_CLASS + slot * 12];
    s[BR_ENEMY_STAGE_CLASS + slot * 12] &= 0x40;                           // 1B3C1 AND #40
    if ((was || s[BR_ENEMY_STAGE_CLASS + slot * 12]) && getenv("CT_BATTLE_TRACE"))
      fprintf(stderr, "endclear slot=%d 29C6 %02X -> %02X" CT_NL, slot, was, s[BR_ENEMY_STAGE_CLASS + slot * 12]);
  }
  // ---- Module epilogue (battle_forest_return.md AD.5) ----
  // C0/07C3: per bound enemy slot ($01A3+slot, C0/0557) the survivor byte $7E29C6,X removes the field object or
  // restores its position from the staging; then each PC seat's position from its staging tile (C0/08A0). Every
  // outcome that reaches C0/0304 runs it (C0/0289-029E: outcome 0, and 1 with `$2A1F` bit 5; C0/0313 `JSR C0/0715`).
  const int cont0304 = outcome == 0 || (outcome == 1 && (s[BR_BATTLE_FLAGS_2] & 0x20));
  if (cont0304) {
    int nobj = CtSceneActorCount(vm);
    int oTX = ((s[FR_CAM_LEFT] | (s[FR_CAM_LEFT + 1] << 8)) >> 1) & 0xFF;   // arena origin tiles ($F0/$F1), staging's oTX/oTY
    int oTY = ((s[FR_CAM_TOP] | (s[FR_CAM_TOP + 1] << 8)) >> 1) & 0xFF;
    for (int slot = 0; slot < 8; slot++) {                    // C0/076B-07EB, unrolled per slot in the ROM:
      const uint8_t* r = s + BR_ENEMY_STAGE_REC + slot * 12;
      int X = s[BR_FIELD_ENEMY_SLOT_OBJ + slot];                                //   `LDA $A3+slot / BMI` -- the slot->object back-map
      if (X & 0x80) continue;                                 //   (obj*2; the staging FFs all eight, then fills)
      int obj = X / 2;
      CtObjListUnlink(s, X);                                  //   `STA $6D / JSR C0/A98A`, dead or alive
      // C0/07ED `LDA $7E29C6,X / BNE ->080D`: the survivor test, read out of the staging record the teardown above
      // masked. It is not "did it die": a staged enemy's field object survives iff it was staged with move mode 6,
      // whatever happened to it in the fight.
      int survive = s[BR_ENEMY_STAGE_CLASS + slot * 12] != 0;               // C0/07ED BNE ->080D
      if (getenv("CT_BATTLE_TRACE"))
        fprintf(stderr, "endteardown slot=%d obj=%d 29C6=%02X alive=%d stand=%d -> %s\n", slot, obj,
                s[BR_ENEMY_STAGE_CLASS + slot * 12], s[BR_ENEMY_ALIVE_ID + slot] != 0xFF, h->deadStanding[slot],
                survive ? "keep" : "remove");
      if (!survive) {
        CtSceneBattleRemoveObj(vm, obj);                      // C0/07F3 $1000,Y |= 80 (+ $1A81,Y = 0)
      } else {                                                // C0/080D restore the field position
        int px = (r[0] + oTX) * 16 + r[2], py = (r[1] + oTY) * 16 + r[3];   // (rel+origin)*16 + fine
        CtSceneSetActorPos(vm, obj, px, py);
        fieldEpilogueWords(s, X, px, py);                     // C0/080D-0836
        fieldEpilogueFrame(s, X, r);                          // C0/0837-086E
      }
    }
    // C0/0871-089F: the three party slots through the slot->object table $0197/$0199/$019B (`LDA $97` has no BMI:
    // the lead is always there), each unlinked (C0/A98A) and then C0/08A0 -- the same stores from $29B0 + 5*slot.
    for (int seat = 0; seat < 3; seat++) {
      int X = s[FV_PARTY_LEAD + seat * 2];
      if (seat > 0 && (X & 0x80)) continue;                   // C0/0881 / C0/0891 BMI
      const uint8_t* r = s + BR_PC_STAGE_REC + seat * 5;
      int po = X / 2;
      if (po >= nobj) continue;
      CtObjListUnlink(s, X);                                  // STA $6D / JSR C0/A98A
      int px = (r[0] + oTX) * 16 + r[2], py = (r[1] + oTY) * 16 + r[3];
      CtSceneSetActorPos(vm, po, px, py);                     // C0/08A1-08C8
      fieldEpilogueWords(s, X, px, py);                       // C0/08A1-08C8's words
      fieldEpilogueFrame(s, X, r);                            // C0/08CB-0902
    }
    // C0/0304-0311 (`LDX #0900 / STX $7D`, `#0770 / $7F`, `#08A0 / $7B`): the draw pass's three stale marks set to their
    // groups' ends, and C0/072B `JSR C0/B271`, the pass itself, after the two epilogues (C0/0723 JSR C0/076B / 0726 JSR
    // C0/0871): the OAM mirror is the field's again from the return's first frame. oam.md (THE RETURN'S DRAW PASS).
    s[FR_OAM_MAIN_END_MARK] = 0xA0; s[FR_OAM_MAIN_END_MARK + 1] = 0x08; s[FR_OAM_GROUP_B_END_MARK] = 0x00; s[FR_OAM_GROUP_B_END_MARK + 1] = 0x09; s[FR_OAM_GROUP_C_END_MARK] = 0x70; s[FR_OAM_GROUP_C_END_MARK + 1] = 0x07;
    if (CtSceneFrameLegsOn()) CtAnimDrawPass(s, NULL);
    // (the regroup CALL, C0/0330 -> C0/5B1F, is fieldBattleResume's -- it follows the C0/595C run there)
  }
  // ---- C0/0283 outcome dispatch on $7F01EC ----
  if (outcome == 1) {
    if (s[BR_BATTLE_FLAGS_2] & 0x20) {
      // scripted-loss continue (C0/0298 -> 0304): C0/0715's own tail C0/072E-076A, after the epilogue above and its draw
      // pass -- `LDA $97 / BMI` (then `$99`, `$9B`: the slot -> object table, not the party list), `LDA #03 / STA $1780,Y`,
      // `LDA $0F01,Y / STA $1301,Y`: the fallen pose staged from the frame C0/08CB just stored.
      for (int k = 0; k < 3; k++) {
        uint8_t Y = s[FV_PARTY_LEAD + k * 2];
        if (Y & 0x80) continue;                      // C0/073C / 074C / 075C BMI
        s[FV_OBJ_ANIM_PLAY + Y] = 3; s[FV_OBJ_STATIC_FRAME + Y] = s[FV_OBJ_FRAME + Y];
      }
    } else {
      // Game over: the defeat path C0/02A0 (disasm/notes/battle_gameover_reboot.md): the world keeps ticking (JSR C0/00EB)
      // until a button edge on $00F6/$00F0, the brightness ramps down a step a frame (DEC $19), then C0/0B4E and BRL
      // ->000E. Stages (a) and (b) are in the main loop (roomDefeatStep); (c)'s gap is noted there.
      printf("battle: GAME OVER (party defeated, $2A1F bit5 clear) -- C0/02A0 defeat sequence\n");
      if (gameOver) *gameOver = 1;
    }
  }
  // outcome == 2 is vestigial: no ROM writer of 2 exists (all four $7F01EC stores are 0 or 1; D = 0 at CF/FB74-78).
  // Its C0/02CD gate is `2C 10 00` = BIT $0010 absolute, apparently a ROM bug for `BIT #$10`. Not implemented
  // (synthesis 1.8/1.9); outcome 0 falls through = continue.
}

// ---- C0/0304-038C: the field resume tail every continuing outcome reaches (after fieldBattleFinish) ----
// Dispatch C0/0289-0295: `$7F01EC` 0 or >= 3 -> 0304; 1 -> 0304 when $2A1F bit 5, else the game over; 2 -> 02CD (not
// modelled). Under the rule the tail runs on its own C0/00EB waits (`stage` 0-4, battleReturnWait; -1 = all at once: the
// map header's decode at once, before obj0's slot 1 as in the ROM (0316, then 0330: the slot may write the same cells, loc
// 1A0's `4A E0 0B 7E 00`), the rest of the map's WRAM at the next field frame's start, fieldResumeRebuildRun).
// battle_forest_return.md, "Source notes".
int g_resumeRebuildLoc = -1;

void fieldResumeRebuild(CtWram* wram, int loc, int part, int frameNo) {
  uint8_t* const s = CtWramSys(wram);
  long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);
  if (part & 1) fieldMapBuildA33B(s, loc);                                                             // 0316 C0/A33B
  if (part & 32) fieldMapBuildPart(s, loc, 2);                                                         // ...without its header (stage -1)
  if (part & 2) if (rimg) ct_lz_load_assembly(rimg, (size_t)rl, loc, s + FR_BG12_METATILES);           // 0324 C0/09DD
  if (part & 4) if (rimg) ct_lz_load_assembly3(rimg, (size_t)rl, loc, s + FR_BG3_METATILES);           // 032A C0/0A14
  if (part & 8) fieldChestPrebumpWram(s, CtWramGlb(wram), loc, 0, 0);                          // 0333 C0/A712
  if (part & 16) fieldDoorListApply(wram, "battle", frameNo);                                       // 18C4 C0/28E1
}

void fieldResumeRebuildRun(CtWram* wram, CtScene* vm, int frameNo) {
  if (g_resumeRebuildLoc < 0) return;
  if (vm) fieldResumeRebuild(wram, g_resumeRebuildLoc, 2 | 4 | 8 | 16 | 32, frameNo);
  g_resumeRebuildLoc = -1;
}
// Returns the frames C0/0330's sound posts cost (CtSceneRunObj0Slot1): C0/0304 waits them out in C7's poll before it goes on.
int fieldBattleResume(CtWram* wram, CtScene* vm, int outcome, int stage, int frameNo) {
  uint8_t* s = CtSceneMem7E(vm);
  if (!s) return 0;
  int cont = outcome == 1 ? (s[BR_BATTLE_FLAGS_2] & 0x20) != 0 : outcome != 2;   // C0/028D-029E
  if (!cont) return 0;
  // The map in WRAM, built again (the fight used $7E:3000-$CFFF): C0/0316 JSR C0/A33B (the image, its header's decode over
  // the page C0/0905 put back, the cells, the exit plane), C0/0324 JSR C0/09DD and C0/032A JSR C0/0A14 (the assemblies at
  // $7E:B000 / $7E:C000), C0/0333 JSR C0/A712 (the treasure plane and the opened chests' bump).
  int loc = (s[MR_FIELD_LOCATION] | (s[MR_FIELD_LOCATION + 1] << 8)) & 0x1FF;
  if (stage < 0) { fieldMapBuildPart(s, loc, 1); g_resumeRebuildLoc = loc; }   // 0316's header (the rest next frame: fieldResumeRebuildRun)
  if (stage == 0) fieldResumeRebuild(wram, loc, 1, frameNo);          // 0316 C0/A33B
  // C0/032D JSR C0/56D4 / C0/0330 JSR C0/595C run after C0/0327's wait, in stage 2 below (obj0 slot 1's `EA 18` posts
  // `$1E01 = 18` at the ack + 2). field_load_cost.md sec. 16.
  // C0/031C `JSL C0/29F7` and C0/0320 `LDA #09 / TSB $47`, before C0/0324: the window's map rows, uploaded by the NMI
  // that ends this segment (bit 0, C0/6EB0; bit 3's C0/6F5E the NMI after).
  if (stage < 0 || stage == 1) fieldWinMapUpload(s, 0);
  if (stage == 1) fieldResumeRebuild(wram, loc, 2, frameNo);          // 0324 C0/09DD
  if (stage == 2) fieldResumeRebuild(wram, loc, 4, frameNo);          // 032A C0/0A14
  int stall = 0;
  if (stage < 0 || stage == 2) {
    CtSceneScriptImage(vm);                               // 032D JSR C0/56D4: the image C0/0918 overwrote
    stall = CtSceneRunObj0Slot1(vm, "C0/0330");           // 0330 JSR C0/595C (its sound posts: frames in C7's poll)
  }
  if (stage == 2) fieldResumeRebuild(wram, loc, 8, frameNo);          // 0333-033F DP=$1D00 / JSR C0/A712
  // C0/034B `LDA $7E2A1F / BIT #80 / BNE ->035D`: a scripted battle (D8's imm2 bit 7, e.g. the attract's demo fights
  // `D8 B0 C0`) skips the regroup and the control restore: only `$7F03FE = 3` (C0/035D).
  // Every return that reaches C0/0304 runs it: a won fight and a lost one that continues (C0/0289-029E: `$7F01EC` 0 ->
  // BRL 0304; 1 with `$2A1F` bit 5 -> BNE 0304, the same tail).
  if (stage < 0 || stage == 3) {
    fieldWinMapUpload(s, 1);                                 // 0343 `JSL C0/2B78`, 0347 `LDA #02 / TSB $47` (C0/6EF1)
    if (s[BR_BATTLE_FLAGS_2] & 0x80) s[FV_LOCAL_VARS + 0x1FE] = 3;                    // 035D-035F, $7F is at +0x10000 in the flat image
    else CtSceneBattleReturn(vm);                            // 0353-038C seed barrier + VM-CALL the followers
  }
  // The tail ends `038C BRL ->00EB` and returns through C0/0283 to C0/18C4 `JSR C0/28E1`: the opened-door list re-applied
  // over the map C0/0316's C0/A33B decompressed afresh (above).
  if (stage == 4) fieldResumeRebuild(wram, loc, 16, frameNo);
  return stall;
}
