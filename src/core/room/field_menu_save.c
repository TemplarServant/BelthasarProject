// field_menu_save.c - the room under a menu (field_menu_save.h).
#include "field_menu_save.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "room_map.h"
#include "room_irq.h"
#include "treasure.h"
#include "player.h"
#include "field_cost.h"
#include "load_lengths.h"
#include "timing_rule.h"
#include "hdma_table.h"
#include "lz.h"
#include "battle.h"
#include "field_ram.h"
#include "field_vm.h"
#include "bank7f_ram.h"
#include "menu_ram.h"
#include "battle_ram.h"

int fieldMenuMayOpen(const uint8_t* wr, CtScene* vm) {
  return vm && CtSceneExplore(vm)                    // C0/192F: $011F != 0
           && wr[FR_DECISION_STATE] == 0                               // $0162 == 0
           && wr[FR_MENU_REFUSED] == 0                               // $0110 == 0
           && !CtSceneOffMainLoop(vm);                   // C0/00A1 runs only inside C0/0097's loop
}

void fieldMenuStash(uint8_t* wr, int tileX, int tileY, int facing) {
  wr[MR_FIELD_LEAD_TILE_X] = (uint8_t)tileX; wr[MR_FIELD_LEAD_TILE_Y] = (uint8_t)tileY; wr[MR_FIELD_LEAD_FACING] = (uint8_t)facing;
  // C0/012C `LDY $97` / `LDA $1801,Y` / `$1881,Y` / `$1600,Y`: the three bytes come from the lead's slot, whose
  // position the port keeps in px/py (above). With no lead ($0197 = 0080, the sentinel: loc 0 under the load
  // shell) there is no position to keep: the ROM reads whatever sits at $1881 / $1901 / $1680, and so does this
  // (from power-on FF 00 00, so the New Game reboot goes to loc 000 tile (255, 0)).
  { int ly = wr[BR_FIELD_PARTY_OBJ] | (wr[BR_FIELD_PARTY_OBJ + 1] << 8);
    if (ly & 0x80) { wr[MR_FIELD_LEAD_TILE_X] = wr[(MR_FIELD_OBJ_X + 1 + ly) & 0xFFFF]; wr[MR_FIELD_LEAD_TILE_Y] = wr[(MR_FIELD_OBJ_Y + 1 + ly) & 0xFFFF];
                     wr[MR_FIELD_LEAD_FACING] = wr[(FV_OBJ_FACING + ly) & 0xFFFF]; } }
  // C0/013D-01A4, the rest of the save, into the WRAM where C0/01A5's reload reads it back: each party slot's
  // ($0197,X >= 0) $1800 / $1880 and $0C00 words to $7F:1D09 / 1D0F / 1D15 + X, $01AB-$01AD to $7F:1D1B-1D1D,
  // $7F:3728 / 3748 / 3768 / 3781 to $7F:1D1E-1D25 and the window wave's $1DF9 to $7F:1D26 (C0/01FF puts it back).
  // C0/0918's MVN of $0920-$1DFF to $7F:2000 is not made: the port keeps the field's page live under the menu.
  for (int x = 0; x < 6; x += 2) {
    int sl = wr[BR_FIELD_PARTY_OBJ + x];
    if (sl & 0x80) continue;                                     // C0/0142-0144 `LDA $97,X / BMI`
    for (int b = 0; b < 2; b++) {
      wr[B7_IMAGE(B7_MENU_STASH_OBJ_X) + x + b] = wr[MR_FIELD_OBJ_X + sl + b]; wr[B7_IMAGE(B7_MENU_STASH_OBJ_Y) + x + b] = wr[MR_FIELD_OBJ_Y + sl + b];
      wr[B7_IMAGE(B7_MENU_STASH_OBJ_PRIO) + x + b] = wr[FV_OBJ_PRIO + sl + b];
    }
  }
  wr[B7_IMAGE(B7_MENU_STASH_RING_HEAD)] = wr[MR_FIELD_FOLLOW_RING_HEAD]; wr[B7_IMAGE(B7_MENU_STASH_RING_CURSOR)] = wr[MR_FIELD_FOLLOW_RING_CURSOR]; wr[B7_IMAGE(B7_MENU_STASH_RING_CURSOR + 1)] = wr[MR_FIELD_FOLLOW_RING_CURSOR + 1];
  for (int b = 0; b < 2; b++) {
    wr[B7_IMAGE(B7_MENU_STASH_WALK_TILE) + b] = wr[FV_WALK_PROGRAM_TILE + b]; wr[B7_IMAGE(B7_MENU_STASH_WALK_TILE + 2) + b] = wr[FV_WALK_PROGRAM_TILE + 0x20 + b];
    wr[B7_IMAGE(B7_MENU_STASH_WALK_TILE + 4) + b] = wr[FV_WALK_PROGRAM_TILE + 2 * 0x20 + b]; wr[B7_IMAGE(B7_MENU_STASH_SHOVE_TILE) + b] = wr[FV_SHOVE_PROGRAM_TILE + b];
  }
  wr[B7_IMAGE(B7_MENU_STASH_WINDOW_WAVE)] = wr[MR_FIELD_WINDOW_WAVE_ON];
}

int fieldMenuReturn(CtWram* wram, CtScene* vm, const CtFieldMenuReturn* ask, long* slot1, const char** slot1Why) {
  uint8_t* const wr = CtWramSys(wram);
  // C0/01A5's rebuild legs before its C0/0206 (01C3 C0/0960, 01C6 C0/6DCF, 01C9 C0/7084, 01CF C0/A33B, 01D2
  // C0/09DD, 01D5 C0/0A14), ahead of the slot-1 run below. `01AA JSL FD/C2C1` right after C0/0905's restore;
  // `01CC JSR C0/7F7E` clears the whole $1D page (the wave's phase $1DFB with it); `01FF LDA $7F1D26 / STA
  // $1DF9` puts the wave's switch back. menu_shell_timing.md section 10.
  CtHdmaTableBuild(wr);
  memset(wr + MR_FIELD_WINDOW_PAGE, 0, 0x100);
  fieldMapHeaderStage(CtSceneMem7E(vm), ask->loc, ask->hand);
  ask->characters(ask->ctx);                          // 01C3 C0/0960 -> C0/6D2F: the location's characters again
  wr[MR_FIELD_WINDOW_WAVE_ON] = wr[B7_IMAGE(B7_MENU_STASH_WINDOW_WAVE)];
  // Then C0/0206 `JSR C0/595C`: obj0's slot 1 run to its terminator over the fresh script, before the
  // reconcile (C0/1975 then C0/1978), the same trail the battle return (C0/0330) runs. A location whose
  // slot 1 re-posts its song or re-copies tiles does so here too.
  CtSceneRunObj0Slot1(vm, "C0/0206");
  *slot1 = CtSceneSlot1Cycles(slot1Why);
  // The party reconcile, C0/1A03 (post-menu and post-battle). C0/1A1B compares $2980-82 with the shadow
  // $0194-0196 (the load's C0/0C34-0C44, refreshed by C0/1A5D-1A6D). Equal: only the positions go back.
  // Changed: every PC object is respawned (fn0, C0/597D) and the saved positions go by slot into the objects
  // $0197/$0199/$019B name now. menu2_shell_exit.md.
  int changed = (wr[MR_FIELD_PARTY_SHADOW] != wr[BR_PARTY_CHAR_ID] || wr[MR_FIELD_PARTY_SHADOW + 1] != wr[BR_PARTY_CHAR_ID + 1] || wr[MR_FIELD_PARTY_SHADOW + 2] != wr[BR_PARTY_CHAR_ID + 2]);
  if (changed) {
    int nre = CtSceneReconcileParty(vm);                // C0/597D on every character's object
    wr[MR_FIELD_PARTY_SHADOW] = wr[BR_PARTY_CHAR_ID]; wr[MR_FIELD_PARTY_SHADOW + 1] = wr[BR_PARTY_CHAR_ID + 1]; wr[MR_FIELD_PARTY_SHADOW + 2] = wr[BR_PARTY_CHAR_ID + 2];   // C0/1A5D-1A6D
    if (getenv("CT_MENUSFX")) {
      int so[3];                                           // slot k's object in the table the respawns wrote
      for (int k = 0; k < 3; k++) {
        uint8_t sv = wr[BR_FIELD_PARTY_OBJ + 2 * k];
        so[k] = (sv & 0x80 || sv / 2 >= CtSceneActorCount(vm)) ? -1 : sv / 2;
      }
      printf("menureconcile: party %02X%02X%02X -> %02X%02X%02X, respawned %d, slots -> obj %d/%d/%d\n",
             ask->before[0], ask->before[1], ask->before[2],
             wr[BR_PARTY_CHAR_ID], wr[BR_PARTY_CHAR_ID + 1], wr[BR_PARTY_CHAR_ID + 2], nre, so[0], so[1], so[2]);
    }
  }
  // C0/1A6F-1A97, by slot X = 0, 2, 4: `LDA $97,X / BMI skip / TAY`, then the stashed WORDS go into the object
  // the table names now: $7F1D09,X -> $1800,Y, $7F1D0F,X -> $1880,Y, $7F1D15,X -> $0C00,Y (the sub-pixel
  // nibble with them). An object whose words still read the stash is left as it stands unless it has no
  // position of its own yet. menu2_shell_exit.md.
  for (int x = 0; x < 6; x += 2) {
    int sv = wr[BR_FIELD_PARTY_OBJ + x];
    if (sv & 0x80) continue;                                              // C0/1A74-1A76
    int wx = wr[B7_IMAGE(B7_MENU_STASH_OBJ_X) + x] | (wr[B7_IMAGE(B7_MENU_STASH_OBJ_X + 1) + x] << 8), wy = wr[B7_IMAGE(B7_MENU_STASH_OBJ_Y) + x] | (wr[B7_IMAGE(B7_MENU_STASH_OBJ_Y + 1) + x] << 8);
    // The store is the object's position whatever it held: the VM's own takes the words unless it already
    // stands on them. (Leg 122's exchange, `C8 00` f85609-f107717: Ayla's object 6 is respawned for slot 2
    // with its VM position at 0000 FFFF while its page words, the restored stash's, already read 1780 19FF;
    // a test on the words alone left it there and the cartridge's Ayla was never drawn: 34 px of the end.)
    double vx = 0, vy = 0;
    int had = CtSceneLeadScriptPlaced(vm, sv / 2, &vx, &vy)
              && ((int)lround(vx * 16.0) & 0xFFFF) == wx && ((int)lround(vy * 16.0) & 0xFFFF) == wy;
    if (!had && sv / 2 < CtSceneActorCount(vm))
      CtSceneSetActorPosF(vm, sv / 2, (int16_t)wx / 16.0, (int16_t)wy / 16.0);
    wr[MR_FIELD_OBJ_X + sv] = (uint8_t)wx; wr[MR_FIELD_OBJ_X + 1 + sv] = (uint8_t)(wx >> 8);    // C0/1A7B-1A7F
    wr[MR_FIELD_OBJ_Y + sv] = (uint8_t)wy; wr[MR_FIELD_OBJ_Y + 1 + sv] = (uint8_t)(wy >> 8);    // C0/1A82-1A86
    wr[FV_OBJ_PRIO + sv] = wr[B7_IMAGE(B7_MENU_STASH_OBJ_PRIO) + x]; wr[FV_OBJ_PRIO + 1 + sv] = wr[B7_IMAGE(B7_MENU_STASH_OBJ_PRIO + 1) + x];   // C0/1A89-1A8D
    if (getenv("CT_MENUSFX")) {                    // what the object holds now (the VM's own position)
      double ox = -1, oy = -1;
      CtSceneLeadScriptPlaced(vm, sv / 2, &ox, &oy);
      printf("menureconcile: slot %d obj %d at %04X %04X (stash %04X %04X%s) prio %02X%02X\n", x / 2, sv / 2,
             (int)(ox * 16.0) & 0xFFFF, (int)(oy * 16.0) & 0xFFFF, wx, wy, had ? "" : ", moved",
             wr[FV_OBJ_PRIO + 1 + sv], wr[FV_OBJ_PRIO + sv]);
    }
  }
  // C0/1A99-1AA9, the changed party's tail (C0/1A1B returns before it when the party is the shadow's): the
  // follower ring's cursors come back from the open's stash, `LDA $7F1D1B / STA $AB`, `$7F1D1C -> $AC`,
  // `$7F1D1D -> $AD`. The respawns' follower arm (C0/4356 `STZ $AB/$AC/$AD`) had zeroed them, and C0/A27D
  // moves a follower by the gap between two of them.
  if (changed) { wr[MR_FIELD_FOLLOW_RING_HEAD] = wr[B7_IMAGE(B7_MENU_STASH_RING_HEAD)]; wr[MR_FIELD_FOLLOW_RING_CURSOR] = wr[B7_IMAGE(B7_MENU_STASH_RING_CURSOR)]; wr[MR_FIELD_FOLLOW_RING_CURSOR + 1] = wr[B7_IMAGE(B7_MENU_STASH_RING_CURSOR + 1)]; }
  // Then C0/B192 (`197B` / `19F9` / the shop's `0D30`, each right before its C0/2824): every object's staging
  // counter $1B00,X := 0 (count $7F2000, 8-bit count and index) and `BRL C0/E935` (the arena owners $0BC0-0BC7
  // := 80). The sweep below (C0/B0E6) zeroes only an object it admits. menu2_shell_exit.md.
  { uint8_t a = wr[FV_SCRIPT_IMAGE], y = 0;
    do { wr[MR_FIELD_OBJ_STAGED_PASSES + y] = 0; y = (uint8_t)(y + 2); } while (--a);
    memset(wr + FV_ARENA_OWNER, 0x80, 8); }
  // C0/2824 -> C0/286C's first JSR, C0/28E1: the map came back from C0/A33B with every door closed, and the
  // list (C0/01A5 does not run C0/28AA) opens again each one opened before the menu. (The render's copy of
  // the map was never closed, since the reload does not rebuild it, so this is the WRAM.)
  fieldDoorListApply(wram, "reload", ask->frameNo);
  fieldChestPrebumpWram(CtWramSys(wram), CtWramGlb(wram), ask->loc, ask->cols, ask->rows);   // 0A50 -> A712
  // ...and C0/286C's next leg, `286F JSR C0/0A50`: the camera from the saved arrival tile (C0/74A6 -> C0/7506 /
  // C0/7553 on $0102/$0103, not the camera the menu found: a scripted scroll does not survive the menu), C0/74AC's
  // window over the scroll C0/A33B decoded above, and the tilemaps built for that camera (C0/0A73) -- the
  // location load's entry, the $1D page being as fresh as after one.
  CtSceneLoadCameraEntry(vm, wr[MR_FIELD_LEAD_TILE_X], wr[MR_FIELD_LEAD_TILE_Y]);
  ask->tilemaps(ask->ctx);
  fieldPassObjSlots(CtWramSys(wram));                         // C0/2872 JSR C0/6F79
  CtSceneMenuReloadObjects(vm);              // C0/2875-2881: 7155 / E935 / B204 / A7E9 / B0E6 (the list rebuilt)
  return fieldPaletteText(CtWramSys(wram));     // C0/2887 JSR C0/70E9
}

int fieldMenuReloadFrames(uint8_t* wr, int caller, long slot1, const char* slot1Why, int frameNo) {
  long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);
  int loc = (wr[MR_FIELD_LOCATION] | (wr[MR_FIELD_LOCATION + 1] << 8)) & 0x1FF;
  int frames = 0;
  CtReloadCost rc; memset(&rc, 0, sizeof rc);
  long cyc = rimg ? ct_field_reload_cycles_slot1(rimg, rl, wr, loc, caller,
                                                 slot1, slot1Why, &rc) : -1;   // slot 1: the VM's run
  if (cyc > 0) frames = ct_nmi_wait_frames(cyc);   // C0/0B38's wait: + 1 only past the vblank's 37 lines
  else {
    long dma = 0, lc = rimg ? ct_lz_load_cost(rimg, (size_t)rl, loc, &dma, NULL) : 0;
    double lf = (double)(lc + 190L * 1364 + dma) / CT_LOAD_FRAME_CYCLES;
    frames = (int)lf; if ((double)frames < lf) frames++;
  }
  frames = loadLength("room-again", loc, frameNo, frames, NULL, cyc);
  if (getenv("CT_MENUSHELL"))
    printf("menushell: f%d RTL loc %03X, reload %ld cycles (pre %ld, pass %ld, %d drawn) = %d frame(s)%s%s\n",
           frameNo, loc, cyc, rc.pre, rc.pass, rc.objects, frames,
           rc.why ? " -- NOT WALKED, the load estimate: " : "", rc.why ? rc.why : "");
  return frames;
}
