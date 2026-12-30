// The field's side of a fight (field_battle.h). Moved out of field.c unchanged (docs/ROADMAP.md D8).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "move.h"
#include "collision.h"
#include "player.h"
#include "motion.h"
#include "tileanim.h"
#include "objslot.h"
#include "battle.h"
#include "audio.h"
#include "field_host.h"
#include "field_collide.h"
#include "field_window.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "menu.h"
#include "host_text.h"
#include "romview.h"
#include "battle_draw.h"
#include "battle_pieces.h"
#include "oam.h"
#include "lz.h"
#include "rom_verify.h"
#include "field_treasure.h"
#include "field_winrom.h"
#include "field_load.h"
#include "field_battle.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "world_ram.h"
#include "bank7f_ram.h"

// (as field.c declares them: move.c's map vouch and lz.c's hooks)
extern uint8_t g_ctMapVouch[FV_MAP_CELLS_BYTES];
extern uint8_t* g_ctLzMapVouch;
void CtVmBgWramMark(int lo, int hi, int known);
void CtVmBgKnownFightEnter(const uint8_t* r); void CtVmBgKnownFightLeave(const uint8_t* r);
extern void (*g_ctLzMapImageHook)(int lo, int hi);

// The battle tail: the C0/18B9 ack (TRB $17 bit 0 + TSB $18 bit 0) and the C0/0283 outcome dispatch on the host's
// $7F01EC (`outcome`), on the frame the battle ends: headless right after CtBattleRun, interactive when CtBattleTick
// reports the end, so the parked op 0xD8 sees the $0118 ack on its next VM visit.
int g_battleObjSaved = 0;          // C0/0918 copied $0920..$1DFF to $7F:2000 at the entry (see the staging)
// The fight's last feet, $1D0C-$1D2D as the module left them at the ack (the page is the field's again from C0/0905).
// The pictures after the ack (C0/02A0's defeat wait, which runs no draw pass) are the battle's last OAM, which the
// port composes from the battle's state. Valid from the ack to the next battle's entry.
uint8_t g_battleEndFeet[0x1D2E - 0x1D0C];
int g_battleEndFeetOn = 0;
// $29B0..$2A1F as the staging wrote them. --battletest grades the staging but samples after the run, and the battle's
// exit (CF/FC08-FC71, CtBattleStagerRecords) rewrites every record's +0..+4 with the live foot and $9907 first.
uint8_t g_stagedRecs[0x70];
// C0/0837-086E (a surviving enemy) and C0/08CB-0902 (a PC), after the position: the field object takes the record's
// pose (+4 -> $0F01,Y), its screen position ($0A00,Y / $0A80,Y), `STZ $1601,Y`, the link C0/A9CD and `BRL C0/CB0A`,
// the drain's twin (anim_drain_cad9.md; move.c CtObjRebuildLive). Listing: battle_forest_return.md, "Source notes".
void fieldEpilogueFrame(uint8_t* s, int X, const uint8_t* r) {
  s[FV_OBJ_FRAME + X] = r[4];
  s[FV_OBJ_SCREEN_X + X] = (uint8_t)((r[0] << 4) | r[2]);
  s[FV_OBJ_SCREEN_Y + X] = (uint8_t)((r[1] << 4) | r[3]);
  s[FV_OBJ_ANIM_TIMER + X] = 0;
  CtObjListLink(s, X);
  // BRL C0/CB0A: its four gates, then the live records of this $0F01 and `$1B00,X = $80` (move.c CtObjRebuildLive) --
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
  // and CF/FBE5's records -- run in the battle module on their own frames (battle.c battleModuleTail), not here.
  // How many times the main loop's CD/0009 ran the effect teardown CD/0453 this battle (battle.c battleFxTeardown), so a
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
      // ->000E. Stages (a) and (b) are in the main loop below (goPhase); (c)'s gap is noted there.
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
void fieldResumeRebuild(uint8_t* s, int loc, int part) {
  long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);
  if (part & 1) fieldMapBuildA33B(s, loc);                                                             // 0316 C0/A33B
  if (part & 32) fieldMapBuildPart(s, loc, 2);                                                         // ...without its header (stage -1)
  if (part & 2) if (rimg) ct_lz_load_assembly(rimg, (size_t)rl, loc, s + FR_BG12_METATILES);           // 0324 C0/09DD
  if (part & 4) if (rimg) ct_lz_load_assembly3(rimg, (size_t)rl, loc, s + FR_BG3_METATILES);           // 032A C0/0A14
  if (part & 8) fieldChestPrebumpWram(s, CtWramGlb(fieldWram()), loc, 0, 0);                          // 0333 C0/A712
  if (part & 16) fieldDoorListApply("battle", g_sndTraceFrame);                                       // 18C4 C0/28E1
}
void fieldResumeRebuildRun(CtScene* vm) {
  if (g_resumeRebuildLoc < 0) return;
  uint8_t* s = vm ? CtSceneMem7E(vm) : NULL;
  if (s) fieldResumeRebuild(s, g_resumeRebuildLoc, 2 | 4 | 8 | 16 | 32);
  g_resumeRebuildLoc = -1;
}
// Returns the frames C0/0330's sound posts cost (CtSceneRunObj0Slot1): C0/0304 waits them out in C7's poll before it goes on.
int fieldBattleResume(CtScene* vm, CtBattleHost* h, int stage) {
  uint8_t* s = CtSceneMem7E(vm);
  if (!s) return 0;
  battleObjVramLeave();                                   // the fight's OBJ uploads stay in the field's VRAM
  int outcome = h->glb[B7_BATTLE_OUTCOME];
  int cont = outcome == 1 ? (s[BR_BATTLE_FLAGS_2] & 0x20) != 0 : outcome != 2;   // C0/028D-029E
  if (!cont) return 0;
  // The map in WRAM, built again (the fight used $7E:3000-$CFFF): C0/0316 JSR C0/A33B (the image, its header's decode over
  // the page C0/0905 put back, the cells, the exit plane), C0/0324 JSR C0/09DD and C0/032A JSR C0/0A14 (the assemblies at
  // $7E:B000 / $7E:C000), C0/0333 JSR C0/A712 (the treasure plane and the opened chests' bump).
  int loc = (s[MR_FIELD_LOCATION] | (s[MR_FIELD_LOCATION + 1] << 8)) & 0x1FF;
  if (stage < 0) { fieldMapBuildPart(s, loc, 1); g_resumeRebuildLoc = loc; }   // 0316's header (the rest next frame: fieldResumeRebuildRun)
  if (stage == 0) fieldResumeRebuild(s, loc, 1);          // 0316 C0/A33B
  // C0/032D JSR C0/56D4 / C0/0330 JSR C0/595C run after C0/0327's wait, in stage 2 below (obj0 slot 1's `EA 18` posts
  // `$1E01 = 18` at the ack + 2). field_load_cost.md sec. 16.
  // C0/031C `JSL C0/29F7` and C0/0320 `LDA #09 / TSB $47`, before C0/0324: the window's map rows, uploaded by the NMI
  // that ends this segment (bit 0, C0/6EB0; bit 3's C0/6F5E the NMI after).
  if (stage < 0 || stage == 1) fieldWinMapUpload(s, 0);
  if (stage == 1) fieldResumeRebuild(s, loc, 2);          // 0324 C0/09DD
  if (stage == 2) fieldResumeRebuild(s, loc, 4);          // 032A C0/0A14
  int stall = 0;
  if (stage < 0 || stage == 2) {
    CtSceneScriptImage(vm);                               // 032D JSR C0/56D4: the image C0/0918 overwrote
    stall = CtSceneRunObj0Slot1(vm, "C0/0330");           // 0330 JSR C0/595C (its sound posts: frames in C7's poll)
  }
  if (stage == 2) fieldResumeRebuild(s, loc, 8);          // 0333-033F DP=$1D00 / JSR C0/A712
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
  if (stage == 4) fieldResumeRebuild(s, loc, 16);
  return stall;
}

// ---- CT_BATTLESHOT_AT=<frame> (battle_actionfx.md V2/V3) ----
// A --battletest fight runs inside one CtBattleRun call; this rides the host's h->frame callback to snapshot the
// combatant and action-feedback layers (no field BG) at a chosen liveHost.frames value, in CT_BATTLESHOT's format.
// Inert unless both CT_BATTLESHOT and CT_BATTLESHOT_AT (or _ON) are set.
typedef struct { CtScene* vm; CtBattleHost* h; int target, fired; const char* path;
                 const char* onEv; int onNth, onPlus, onSeen, onAt; } BattleShotAtCtx;
// CT_BATTLESHOT_ON=<event>[#N][+F]: the shot F frames after the Nth occurrence of a battleTrace event (default N=1,
// F=0), e.g. `strike+18`, `act-end#3`. battleTrace counts the occurrences itself (h->watchSeen): one frame may fire
// several events. battle_actionfx.md, "Source notes".
static int battleShotOnDue(BattleShotAtCtx* c) {
  if (!c->onEv) return 0;
  if (c->onAt < 0) {                                    // not yet armed: has the Nth occurrence fired?
    if (c->h->watchSeen >= c->onNth) c->onAt = c->h->watchFrame;
    else return 0;
  }
  return c->h->frames >= c->onAt + c->onPlus;
}
static int battleShotAtCb(void* ctx0) {
  BattleShotAtCtx* c = (BattleShotAtCtx*)ctx0;
  if (!c->fired && c->onEv && battleShotOnDue(c)) {
    fprintf(stderr, "battleshot: anchor '%s'#%d fired f%d, shooting f%d (+%d)\n",
            c->onEv, c->onNth, c->onAt, c->h->frames, c->onPlus);
    c->target = c->h->frames;                            // fall through to the shot below
  }
  // CT_BATTLESHOT_RANGE=<a>:<b>: the same composition's fnv for every frame in [a, b], one `battleshotrange:` line each
  // and no file (one run instead of a CT_BATTLESHOT_AT run per frame). Independent of the shot itself.
  static int rA = -2, rB = -1;
  if (rA == -2) { const char* r = getenv("CT_BATTLESHOT_RANGE"); rA = -1;
                  if (r && *r) { rA = atoi(r); const char* q = strchr(r, ':'); rB = q ? atoi(q + 1) : rA; } }
  int isShot = !c->fired && c->h->frames == c->target;
  int inRange = rA >= 0 && c->h->frames >= rA && c->h->frames <= rB;
  if (isShot || inRange) {
    if (isShot) c->fired = 1;
    uint8_t* buf = (uint8_t*)calloc((size_t)CAMW * CAMH * 3, 1);
    if (buf) {
      const uint8_t* smem = CtSceneMem7E(c->vm);
      CtBattlePictureTables(c->h, 1);                                 // (a preset the V-IRQ installed this frame is the NEXT picture's)
      static CtFramePieces pcs; CtFramePiecesClear(&pcs);             // (the painter records, battle_pieces.c draws)
      battleCombatantsRender(&pcs, smem, c->h);       // the ROM's own OAM order (Y sort)
      battleFxCloudRender(&pcs, c->h);                                // a program's sprite cloud (CD/2BFC), OAM 4-19
      battleBracketRender(&pcs, smem, c->h);                          // active-PC selection bracket ($9609==0; ADD6)
      battleTargetCursorRender(&pcs, smem, c->h);                     // target hand if $9609==1 (replaces bracket, P5/A6.4)
      CtFramePiecesDraw(&pcs, NULL, 0, pcs.n, buf);
      // CT_BATTLESHOT_HUD: also composite the HUD strip (as the main compose), for the per-PC command-box queue gating
      // (ADDENDUM 3 sec. C) and the target-select layout. Opt-in, so the combatant-only shots stay HUD-free.
      if (getenv("CT_BATTLESHOT_HUD")) CtBattleHudRender(buf, smem, CtBattleStripVram(c->h));
      // CT_BATTLESHOT_RESULTS: also composite the victory results box, so a shot anchored on `victory+N` can check the
      // window's onset and per-line close (battle_results_box_timing.md). Opt-in.
      if (getenv("CT_BATTLESHOT_RESULTS")) {
        long rl2 = 0; const uint8_t* rr2 = CtBattleRom(&rl2);
        battleResultsRender(buf, c->h, g_font, rr2, rl2);
      }
      CtBattlePictureTables(c->h, 0);
      FILE* of = isShot ? fopen(c->path, "wb") : NULL;
      if (of) { uint32_t wh[2] = { (uint32_t)CAMW, (uint32_t)CAMH };
                fwrite(wh, 4, 2, of); fwrite(buf, (size_t)CAMW * CAMH * 3, 1, of); fclose(of); }
      // fnv32 over the composed 256x224 frame, a regression signature like the battlehud:/atbselshot: lines, printed
      // whether or not the file opened.
      uint32_t shfnv = 2166136261u;
      for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) shfnv = (shfnv ^ buf[i]) * 16777619u;
      if (inRange) printf("battleshotrange: f%d fnv=%08X\n", c->h->frames, shfnv);
      if (!isShot) { free(buf); return 0; }
      printf("battleshot: f%d fnv=%08X\n", c->target, shfnv);
      // The line an anchored check pins: the moment's identity and its render, with no frame number in it, so a
      // re-time does not fail the check. The frame lines above are for humans; an anchor that never fires is reported
      // at the end of the run.
      if (c->onEv) printf("battleshot: on %s#%d+%d fnv=%08X\n", c->onEv, c->onNth, c->onPlus, shfnv);
      free(buf);
    }
  }
  return 0;   // never an end-request -- purely observational
}

// ============================================================================
// The $0117 transfer-request consumer, C0/1770-18D6, run once per frame right after the VM pass (the ROM polls it
// after C0/00BF). Op 0xD8 sets bit 5 (the screen-effect pulse) and bit 0 (the battle handoff: C0/024C -> JSL C1/0000
// -> the ack and C0/0283). `interactive` = CtBattleBegin here, a frame per outer iteration (*entered = 1); 0 = the
// synchronous CtBattleRun + fieldBattleFinish.
// C0/0617 (C0/024C's first call): the eligible-enemy list at $019D. Returns its length; `list` takes it (12 at most).
int fieldEnemyList0617(CtScene* vm, uint8_t list[13]) {
  uint8_t* s = CtSceneMem7E(vm);
  // Arena origin $DB/$DD = $1D0A>>1 / $1D0E>>1 (the camera scroll, in tiles; op 0xE7 settles it,
  // ct_vm.c). Scan X = objCount*2 down to 2 (object 0 is never scanned); eligible =
  // ($0F00,X != 0 [drawn] OR $1A81,X bit7) AND mode $1100,X in {5,6} AND relX 1..14 AND relY 1..13;
  // store objIdx*2 -> $019D,Y, cap 12, terminator 0x80.
  int oTX = ((s[FR_CAM_LEFT] | (s[FR_CAM_LEFT + 1] << 8)) >> 1) & 0xFF;
  int oTY = ((s[FR_CAM_TOP] | (s[FR_CAM_TOP + 1] << 8)) >> 1) & 0xFF;
  int nobj = CtSceneActorCount(vm);
  int nl = 0;
  for (int o = nobj - 1; o >= 1; o--) {
    int X = o * 2;
    int pl, sp, ax, ay, fa; CtSceneActor(vm, o, &pl, &sp, &ax, &ay, &fa);
    // C0/062B `LDA $1A81,X / BMI ->063F` then C0/0630 `LDA $0F00,X / BNE ->063F`: $1A81 bit 7 or $0F00 != 0 (the
    // C0/A810 activation pass at the end of CtSceneTick maintains $0F00). CtSceneActor's `placed` is a render-side
    // predicate, not this byte.
    if (!((s[FV_OBJ_VISIBLE + X] & 0x80) || s[FV_OBJ_ACTIVE + X])) continue;
    int mode = CtSceneActorMode(vm, o);
    if (mode != 5 && mode != 6) continue;            // C0/0637: live-enemy move-modes only
    int relX = (ax >> 4) - oTX, relY = (ay >> 4) - oTY;
    if (relX < 1 || relX > 14 || relY < 1 || relY > 13) continue;   // on-screen window
    if (nl < 12) list[nl++] = (uint8_t)X;
  }
  if (getenv("CT_STAGE_LISTDBG"))                    // every C0/0617 predicate term, per object, so
    for (int o = nobj - 1; o >= 1; o--) {            //   a missing combatant names the term that
      int X = o * 2, pl, sp, ax, ay, fa;             //   dropped it (compare vs the oracle's
      CtSceneActor(vm, o, &pl, &sp, &ax, &ay, &fa);  //   --monitor 7E0D40:4,7E0F40:4,7E1140:4,...)
      if (!pl && !(s[FV_OBJ_VISIBLE + X] & 0x80) && !s[FV_OBJ_ACTIVE + X]) continue;
      fprintf(stderr, "[stagelist] obj%d pl=%d 0F00=%02X 1A81=%02X 1100=%02X 0D00=%02X "
              "tile=(%02X,%02X) rel=(%d,%d) mode=%d\n", o, pl, s[FV_OBJ_ACTIVE + X], s[FV_OBJ_VISIBLE + X],
              s[FV_OBJ_STATE + X], s[FV_OBJ_TILE_BASE + X], (ax >> 4) & 0xFF, (ay >> 4) & 0xFF,
              (ax >> 4) - oTX, (ay >> 4) - oTY, CtSceneActorMode(vm, o));
    }
  return nl;
}

// ============================================================================
void fieldBattleConsumer(CtScene* vm, int interactive, CtBattleHost* h,
                                int* battleRan, int* gameOver, int* entered) {
  if (!vm) return;
  uint8_t* s = CtSceneMem7E(vm);
  uint8_t* g = CtSceneMemGlb(vm);
  // C0/1770-188B's bit-5 half is the VM's own machine (ct_vm.c, the $0117 bit-5 service at the top of CtSceneTick).
  // Left here is C0/188C: bit 0 is reached only by a dispatch that finds bit 5 clear at the start of a normal frame,
  // never behind bit 7 or bit 6 (0C8F / 0CC7). This consumer runs at the end of a frame, so it asks what the next
  // frame is. battle_entry.md, "Source notes".
  if (CtSceneXferFrame(vm) != CT_XF_NORMAL || (s[FR_TRANSFER_REQ] & 0xC0)) return;
  if (!(s[FR_TRANSFER_REQ] & 0x01)) return;                    // C0/188C `BIT #01`: no battle pending
  // ---- C0/024C -> C0/0617: build the eligible-enemy list at $019D ----
  uint8_t list[13]; int nl = fieldEnemyList0617(vm, list);
  int oTX = ((s[FR_CAM_LEFT] | (s[FR_CAM_LEFT + 1] << 8)) >> 1) & 0xFF;   // (the staging below reads the same origin and scroll)
  int oTY = ((s[FR_CAM_TOP] | (s[FR_CAM_TOP + 1] << 8)) >> 1) & 0xFF;
  int nobj = CtSceneActorCount(vm);
  memcpy(s + FR_BATTLE_CANDIDATE_OBJ, list, (size_t)nl); s[FR_BATTLE_CANDIDATE_OBJ + nl] = 0x80;
  if (nl == 0) {
    // Empty list -> carry set at C0/027E -> C0/18CE: TRB $17 bit 0 + TSB $18 bit 0, the battle is skipped and the
    // parked D8 op completes on its next visit.
    s[FR_TRANSFER_REQ] &= (uint8_t)~0x01; s[FR_ACK_FADE_FLAGS] |= 0x01;
    return;
  }
  // ---- C0/0257-0263, a dialogue box the fight interrupts is discarded: `LDA $29 / BEQ / LDA #00 / STA $29 / LDA #00 /
  // STA $26 / STZ $27` -- no close ramp, nothing put back after the fight. The box's script, parked on `$0129 != 0`
  // (C0/3606), takes its advance arm on its first visit after the return; the fight is drawn without the box.
  if (s[MR_FIELD_TEXTBOX_STATE]) { s[MR_FIELD_TEXTBOX_STATE] = 0; s[MR_FIELD_TEXTBOX_SIDE] = 0; s[MR_FIELD_TEXTBOX_HEIGHT] = 0; }
  // ---- C0/066D-068F, the BG map shadows handed to the battle: `$2C56 = $1D7D | $1D84`, `$2C57 = $1D7F | $1D85`,
  // `$2C58 = $1D81 | $1D86` (BG1/BG2/BG3SC as the field's C129-C13C build them), `$2C59 = 0`. The battle's CD/0CF6
  // restages `$BC87 = $2C58` from them (battle.c).
  s[BR_FIELD_BGSC] = (uint8_t)(s[FR_TILEMAP_VRAM_ADDR + 1] | s[FR_TILEMAP_SIZE_BITS]); s[BR_FIELD_BGSC + 1] = (uint8_t)(s[FR_TILEMAP_VRAM_ADDR + 3] | s[FR_TILEMAP_SIZE_BITS + 1]);
  s[BR_FIELD_BGSC + 2] = (uint8_t)(s[FR_TILEMAP_VRAM_ADDR + 5] | s[FR_TILEMAP_SIZE_BITS + 2]); s[BR_FIELD_BGSC + 3] = 0;
  // ---- C0/0691-06CF, the effect layer's field-side staging: `$2C66 = $0BD7`, `$2C67 = $0BD8` (the map header's
  // byte 4 as C0/A415-A456 packed it), `$2C68 = $2C69 = 0`, `$2C6A = 02`, `$2C6B = $0BDF`, `$2C6C = $21`, `$2C6D = 0`,
  // `$2C6E = 09`, `$2C6F = 0`. The effect load's CD/0F16 `LDA $2C66 / ORA $2C67 / AND #04` decides its fifteen-packet
  // clear (CD/0F23 `LDA #0F / JSR CD/3E3B`): loc 07D's demo tech pays it (`$0BD8 = 04`), loc 0AD's X-Strike does not.
  s[BR_FIELD_TM] = s[FR_TM_SHADOW]; s[BR_FIELD_TM + 1] = s[FR_TS_SHADOW]; s[BR_FIELD_TM + 2] = 0; s[BR_FIELD_TM + 3] = 0; s[BR_FIELD_CGWSEL] = 0x02;
  s[BR_FIELD_CGWSEL + 1] = s[FR_MAP_CGADSUB]; s[BR_FIELD_CGWSEL + 2] = s[FR_COLDATA_SHADOW]; s[BR_FIELD_CGWSEL + 3] = 0; s[BR_FIELD_BGMODE] = 0x09; s[BR_FIELD_MOSAIC] = 0;
  // ---- C0/038F staging master (`JSR 039B / JSR 041A / JSR 04ED / BRL 066D`). Ported: 041A/0430 (PCs), 04ED/0557
  // (enemies), 066D's $2C56-$2C6F (above), 039B's collision windows (below; its tail C0/0409 runs on the module's tick 1)
  // and the lead cell. C0/2C41 runs under the battle (battle.c battleFieldScrollTick). Not checked here: the $0153 pulse
  // and the C0/EC60 frame waits, of which only the OBJ queue's flush is taken (below, before C0/0918's page save).
  for (int k = 0; k < 3; k++) {                      // PC records $29B0+5k (C0/0430)
    int po = -1;                                     // PC k = the object at party slot k ($1100 == k)
    for (int o = 0; o < nobj; o++) if (CtSceneActorMode(vm, o) == k) { po = o; break; }
    if (po < 0) continue;
    // battle_loop.md ADDENDUM T3: the ROM staging (C0/041A-044D) reads rel from the maintained tile byte
    // $1801/$1881,X and fine from the maintained on-screen pixel $0A00/$0A80,X (CtActorScreenCoords, & 0x0F), not
    // from the world position: the two differ while the arena camera is still settling at the trigger frame.
    int scrX, scrY; CtActorScreenCoords(s, po * 2, &scrX, &scrY);
    uint8_t* r = s + BR_PC_STAGE_REC + k * 5;
    r[0] = (uint8_t)(s[MR_FIELD_OBJ_X + 1 + po * 2] - oTX);      // +0 relTileX = $1801,X - oTX (T3.1)
    r[1] = (uint8_t)(s[MR_FIELD_OBJ_Y + 1 + po * 2] - oTY);      // +1 relTileY = $1881,X - oTY
    r[2] = (uint8_t)(scrX & 15);                     // +2 fineX = $0A00,X (maintained on-screen pixel) & 0x0F
    r[3] = (uint8_t)(scrY & 15);                     // +3 fineY = $0A80,X & 0x0F
    r[4] = s[FV_OBJ_FRAME + po * 2];                       // +4 prio ($0F01,X = the live assembly frame)
    s[FV_OBJ_PRIO + po * 2] = s[FV_OBJ_PRIO + 1 + po * 2] = (uint8_t)((s[BR_BATTLE_FLAGS] & 0x10) | 0x20);   // C0/045A prio override
    if (getenv("CT_BATTLE_STAGEDBG"))                // debug (V5): dump the staged PC record
      fprintf(stderr, "[stage] PC seat%d obj%d rec=%02X %02X %02X %02X (relX relY fineX fineY) tile1801=%02X\n",
              k, po, r[0], r[1], r[2], r[3], s[MR_FIELD_OBJ_X + 1 + po * 2]);
  }
  for (int k = 0; k < 8; k++) {                      // C0/04ED: FF-init only slot bytes +5/+6 (#FFFF
    s[BR_ENEMY_STAGE_REC + 5 + k * 12] = 0xFF; s[BR_ENEMY_STAGE_REC + 6 + k * 12] = 0xFF;   //   at $29C4+12k), not the whole slot
  }
  memset(s + BR_FIELD_ENEMY_SLOT_OBJ, 0xFF, 8);      // + the slot->object back-map $01A3-$01AA
  for (int i = 0; i < nl && i < 6; i++) {            // C0/0557 fill, one per list entry (dp $9D..$A2:
    int X = list[i], o = X / 2;                      //   the ROM consumes only the first 6 -- $01A3+
    uint8_t d = s[FV_OBJ_TILE_BASE + X];                       //   overwrites list bytes 6+ by layout)
    if (d >= 0xC0) continue;                         // C0/055B: screen-Y >= 0xC0 -> skip
    int slot = ((d >> 4) - 4) + ((d >> 3) & 1);      // slot = ((ypix>>4)-4)+((ypix>>3)&1) (C0/0560)
    if (slot < 0 || slot > 7) continue;
    int pl, sp, ax, ay, fa; CtSceneActor(vm, o, &pl, &sp, &ax, &ay, &fa);
    int mode = CtSceneActorMode(vm, o);
    uint8_t* r = s + BR_ENEMY_STAGE_REC + slot * 12;
    r[0] = (uint8_t)((ax >> 4) - oTX);
    r[1] = (uint8_t)((ay >> 4) - oTY);
    r[2] = (uint8_t)(s[FV_OBJ_SCREEN_X + X] & 15);            // 0589 `LDA $0A00,Y / AND #0F`: the on-screen pixel C0/AB45 left --
    r[3] = (uint8_t)(s[FV_OBJ_SCREEN_Y + X] & 15);            // 059C `LDA $0A80,Y`: a hidden object's is its last one (THE STORED PIXEL)
    r[4] = ((s[FV_OBJ_CLASS + X] & 3) >= 3) ? 0 : s[FV_OBJ_FRAME + X];   // 05D8-05E7: `$D9 = $1201,Y & 03`; class 3 -> 0, else `$0F01,Y`
    r[5] = s[FV_OBJ_LOAD_ID + X];                            // +5 enemy id
    r[6] = 0;                                        // +6 = 0 (valid)
    r[7] = (uint8_t)((s[FV_OBJ_CLASS + X] & 3) | (mode == 6 ? 0x40 : 0) | (s[FV_OBJ_VISIBLE + X] & 0x80));
    // CT_STAGE_MODE6=<hex slot mask> (test surface only): forces bit 6 for the named slots. That bit alone survives the
    // end-of-battle teardown (C1/B3BB `$29C6 &= 0x40`) and decides whether a staged enemy's field object lives through
    // the fight (C0/07ED); the fixtures stage only mode-5 enemies, so this reaches the keep arm.
    { const char* m6 = getenv("CT_STAGE_MODE6");
      if (m6 && (strtol(m6, NULL, 16) & (1 << slot))) r[7] |= 0x40; }
    // C0/05EB-05F8: a hidden enemy ($1A81,Y bit 7) takes its palette here -- `STY $6D / JSR C0/72B4`, the scan of slots
    // 1-3 (share, else claim) with the 48-byte upload -- and C0/05F9 reads the `$0F81,Y` it left.
    if (s[FV_OBJ_VISIBLE + X] & 0x80) { s[FR_CURRENT_OBJECT] = (uint8_t)X; CtScenePalAlloc72B4(vm, o); }   // (THE HIDDEN ENEMY'S PALETTE)
    r[8] = (uint8_t)(s[FV_OBJ_PALETTE + X] >> 1);            // +8..+11 tail (synthesis 1.6)
    r[9] = s[FV_OBJ_GFX_ADDR + X]; r[10] = s[FV_OBJ_GFX_ADDR + 1 + X]; r[11] = s[FV_OBJ_GFX_BANK + X];
    s[BR_FIELD_ENEMY_SLOT_OBJ + slot] = (uint8_t)X;                    // back-map
  }
  memcpy(g_stagedRecs, s + BR_PC_STAGE_REC, sizeof g_stagedRecs);   // the records as the staging left them (--battletest)
  if (getenv("CT_STAGE_LISTDBG")) {                  // the two ROM arrays the fill produces, verbatim
    fprintf(stderr, "[stagelist] $019D=");           //   ($019D = C0/0617's list, $01A3 = C0/0574's
    for (int i = 0; i < 6; i++) fprintf(stderr, "%02X", s[FR_BATTLE_CANDIDATE_OBJ + i]);   //   slot->object back-map)
    fprintf(stderr, " $01A3=");
    for (int i = 0; i < 8; i++) fprintf(stderr, "%02X", s[BR_FIELD_ENEMY_SLOT_OBJ + i]);
    fprintf(stderr, "\n");
  }
  // The collision-plane windows (battle_ai_interp.md sec. 9, C0/039B-0407): 16 rows of 16 bytes from $7E:7000 /
  // $7E:7040 at the origin `($1D0A >> 1) & $1D1E` / `($1D0E >> 1) & $1D1F` into $2A23 / $2B23, which the boot merges
  // into the arena grid $7BFD. (C0/0409, the routine's tail, is on the module's tick 1: battle.c CtBattleTick.)
  { int nsol = 0;
    int col0 = (s[FR_CAM_LEFT] >> 1) & s[FR_MAP_MASK_X], row0 = (s[FR_CAM_TOP] >> 1) & s[FR_MAP_MASK_Y];
    for (int gr = 0; gr < 16; gr++)
      for (int gc = 0; gc < 16; gc++) {
        int o = ((row0 << 8) | col0) + gr * 0x100 + gc;
        s[BR_FIELD_WINDOW_PROP_PLANE + gr * 16 + gc] = s[(FR_TILE_PROP1 + o) & 0xFFFF];
        s[BR_FIELD_WINDOW_SOLID_PLANE + gr * 16 + gc] = s[(FR_TILE_PROP2 + o) & 0xFFFF];
        nsol += s[BR_FIELD_WINDOW_SOLID_PLANE + gr * 16 + gc] >> 7;
      }
    if (getenv("CT_BATTLE_STAGEDBG"))
      fprintf(stderr, "[stage] collision window oT=(%d,%d) g_fc=%p mv=%p cw=%d solids=%d\n",
              oTX, oTY, (void*)g_fc, g_fc ? (void*)g_fc->mv : NULL, g_fc ? g_fc->cw : -1, nsol); }
  {                                                  // lead respawn cell $0102/03/04 (C0/026B-027A):
    int lead = s[FV_PARTY_LEAD] / 2;                         //   $1801,Y/$1881,Y/$1600,Y with Y = $0197
    if (lead >= 0 && lead < nobj) {
      int pl, sp, ax, ay, fa; CtSceneActor(vm, lead, &pl, &sp, &ax, &ay, &fa);
      s[MR_FIELD_LEAD_TILE_X] = (uint8_t)(ax >> 4); s[MR_FIELD_LEAD_TILE_Y] = (uint8_t)(ay >> 4); s[MR_FIELD_LEAD_FACING] = (uint8_t)fa;
    }
  }
  // ---- C0/0268 JSR C0/0918: `LDX #0920 / LDY #2000 / LDA #14DF / MVN $7F,$00` saves the object page $0920..$1DFF to
  // $7F:2000 before the module runs; C0/0283's `JSR C0/0905` puts it back. The battle's NMI reads the copy (D1/E7E3 ->
  // C0/2C41, battleFieldScrollTick). Before it, C0/038F's C0/EC60 waits let the field NMI ship the OBJ upload queue
  // (C0/EB8C JSR C0/B1B2, `B201 STZ $A0`), so the saved `$09A0` is 0. oam.md; battle_entry.md, "Source notes".
  if (CtSceneFrameLegsOn()) CtAnimUploadFlush(s, NULL);
  memcpy(s + B7_IMAGE(B7_BATTLE_STASH_FIELD), s + MR_FIELD_BLOCK, 0x14E0); g_battleObjSaved = 1; g_battleEndFeetOn = 0;
  // ...and what the field's NMI last shipped to the PPU, which the boot's pictures keep (fieldFrameObjsFill's overrides)
  memcpy(g_bootOam, s + WR_OAM_SHADOW, sizeof g_bootOam); memcpy(g_bootVram, g_fieldVram, sizeof g_bootVram);
  CtVmBgKnownFightEnter(s);                               // (what the fight leaves of $7E:C800-$DFFF stays known: move.c)
  g_bootHave = 1; g_ringForeign = 1; fieldMapVouchForget();                      // (a fight's programs write VRAM the image does not follow)
  g_bootSheetDone = 0;                                    // (CC/E1B0's upload is this boot's: fieldBootObjSheet)
  fieldLowKnown(0x5800, 0x800, 0);                        // (the boot ships its font, $FF:8C60 x $1000, over the window's text
                                                          //  lines and the message box its strips after it: not followed)
  // MEASURED on the rule's cartridge, playthrough leg 117 (Kajar, the fight from f18437): the statue's OBJ palette 2,
  // which a field record was lifting (`$2344` 1042 -> 3146 -> 7FFF on f18436-f18440), shows lit on the boot's pictures;
  // drawn from the CGRAM the field's NMI shipped before the entry, the port's was the dim one (676 px a picture,
  // f18441-f18460).
  battleObjVramEnter();                                   // ...and the OBJ tiles the fight's enemies show until shipped
  // ---- JSL C1/0000 (C0/18A7): the battle module ----
  // The module starts from its own init on every fight, so the host (the port's half of that per-fight state) starts
  // fresh here too (battle_action_state_leak.md). (The main loop sets the frame's pad and the boot's post after this.)
  memset(h, 0, sizeof *h);
  h->mem = s; h->glb = g; h->frame = NULL; h->ctx = NULL;   // interactive: the host pumps events, not h->frame
  { const char* de = getenv("CT_BATTLE_DEBUGEND");          // env in both modes; unset -> -1 interactive / 4000 headless
    // 4000: a headless real-HP-kill fight (CT_BATTLE_MASHA, no explicit DEBUGEND) spans the $A013 action freeze
    // (battle_loop.md ADDENDUM sec. E-H: each action freezes the ATB for ~125f (PC) / ~157f (enemy)) and resolves in
    // ~1.5-2k module frames; this safety net needs headroom above that.
    h->debugEndAfter = de ? atoi(de) : (interactive ? -1 : 4000); }
  h->maxFrames = 0; h->frames = 0;
  if (interactive) {
    // per-frame mode: stage/boot now and hand the live host back. The main loop drives CtBattleTick
    // (field frozen) and calls fieldBattleFinish on the end frame, where the ack + dispatch happen.
    CtBattleBegin(h);
    if (entered) *entered = 1;
    return;
  }
  // headless: run to the debug end synchronously, then ack + C0/0283 dispatch.
  BattleShotAtCtx shotAtCtx = { vm, h, -1, 0, NULL, NULL, 1, 0, 0, -1 };
  static char onEvBuf[24];
  { const char* at = getenv("CT_BATTLESHOT_AT"), *sp = getenv("CT_BATTLESHOT");   // V2/V3 shot hook (see above)
    const char* on = getenv("CT_BATTLESHOT_ON");        // the event anchor (preferred; see battleShotOnDue)
    if (on && sp) {                                     // "<event>[#N][+F]"
      size_t k = 0; while (on[k] && on[k] != '#' && on[k] != '+' && k + 1 < sizeof onEvBuf) { onEvBuf[k] = on[k]; k++; }
      onEvBuf[k] = 0; shotAtCtx.onEv = onEvBuf;
      const char* q = strchr(on, '#'); if (q) shotAtCtx.onNth = atoi(q + 1);
      q = strchr(on, '+');             if (q) shotAtCtx.onPlus = atoi(q + 1);
      if (shotAtCtx.onNth < 1) shotAtCtx.onNth = 1;
      { size_t j = 0; while (j + 1 < sizeof h->watchEv && onEvBuf[j]) { h->watchEv[j] = onEvBuf[j]; j++; }
        h->watchEv[j] = 0; h->watchSeen = 0; h->watchFrame = -1; }   // battleTrace counts from here
      shotAtCtx.path = sp; h->frame = battleShotAtCb; h->ctx = &shotAtCtx;
    } else if (at && sp) { shotAtCtx.target = atoi(at); shotAtCtx.path = sp; h->frame = battleShotAtCb; h->ctx = &shotAtCtx; } }
  CtBattleRun(h);
  // A shot that never happened is reported, with what was asked and what was seen, so a check that misses its
  // expect line has a reason.
  if (!shotAtCtx.fired && shotAtCtx.onEv)
    fprintf(stderr, "battleshot: anchor '%s'#%d NEVER FIRED -- saw %d occurrence(s) in %d frames\n",
            shotAtCtx.onEv, shotAtCtx.onNth, h->watchSeen, h->frames);
  else if (!shotAtCtx.fired && shotAtCtx.target >= 0)
    fprintf(stderr, "battleshot: f%d NEVER REACHED -- the run ended at f%d\n", shotAtCtx.target, h->frames);
  h->frame = NULL; h->ctx = NULL;   // don't leave a dangling pointer to this stack-local ctx
  if (battleRan) *battleRan = 1;
  fieldBattleFinish(vm, h, gameOver);
  fieldBattleResume(vm, h, -1);                      // C0/0304-038C (no driver-mode sound chain on this path)
}

// (An interactive battle is driven per frame by the main loop: CtBattleTick + fieldBattleFinish, the field composed
// live each frame.)
