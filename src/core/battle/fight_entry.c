// fight_entry.c - a room's side of a fight's start (fight_entry.h).
#include "fight_entry.h"
#include <stdio.h>
#include <stdlib.h>
#include "field_vm.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"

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
