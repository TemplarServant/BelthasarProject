// fight_entry.c - a room's side of a fight's start (fight_entry.h).
#include "fight_entry.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "field_vm.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "fight_return.h"
#include "room_map.h"
#include "move.h"
#include "objslot.h"
#include "bank7f_ram.h"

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

// $29B0..$2A1F as the staging wrote them. --battletest grades the staging but samples after the run, and the battle's
// exit (CF/FC08-FC71, CtBattleStagerRecords) rewrites every record's +0..+4 with the live foot and $9907 first.
uint8_t g_stagedRecs[0x70];

// C0/188C -> C0/024C: when the room asks for a fight, everything the fight reads of the room -- the enemies, the party's
// and the enemies' records ($29B0, $29BF), the picture's registers, the walls around, the lead's cell -- and the save of the
// object page (C0/0918). Returns 1 when the fight is to start.
int fightEntryStage(CtScene* vm) {
  if (!vm) return 0;
  uint8_t* s = CtSceneMem7E(vm);
  // C0/1770-188B's bit-5 half is the VM's own machine (ct_vm.c, the $0117 bit-5 service at the top of CtSceneTick).
  // Left here is C0/188C: bit 0 is reached only by a dispatch that finds bit 5 clear at the start of a normal frame,
  // never behind bit 7 or bit 6 (0C8F / 0CC7). This consumer runs at the end of a frame, so it asks what the next
  // frame is. battle_entry.md, "Source notes".
  if (CtSceneXferFrame(vm) != CT_XF_NORMAL || (s[FR_TRANSFER_REQ] & 0xC0)) return 0;
  if (!(s[FR_TRANSFER_REQ] & 0x01)) return 0;                    // C0/188C `BIT #01`: no battle pending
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
    return 0;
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
  // and the lead cell. C0/2C41 runs under the battle (battle_nmi.c battleFieldScrollTick). Not checked here: the $0153 pulse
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
      fprintf(stderr, "[stage] collision window oT=(%d,%d) solids=%d\n", oTX, oTY, nsol); }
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
  return 1;
}
// C0/1BAB: the command the fight's start hands the sound driver, its song or the demo's sample set; returns its place in the
// game's code, for the traces.
const char* fightEntrySoundCmd(uint8_t* s) {
  if (!(s[BR_BATTLE_FLAGS_2] & 0x40)) {                // C0/1BB7 LDA $7E2A1F / BIT #40 / BNE
    s[FR_SOUND_DRIVER_MODE] = 0xFF;                    // C0/1BBF -- the driver normalises FF -> 1
    s[BR_SOUND_CMD + 1] = s[FR_BATTLE_SONG_ID];        //   at C7/04D0 (measured); $01FA = the battle
    s[BR_SOUND_CMD] = 0x14;                            //   song id, seeded $45 by C0/0C58
    return "C0/1BCE";
  }
  s[BR_SOUND_CMD + 1] = 0x01; s[BR_SOUND_CMD] = 0x70;  // C0/1BD5-1BDC
  return "C0/1BDF";
}
