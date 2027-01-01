// world_lead.c - the lead's visit in the world map's object pass (world_lead.h).
#include "world_lead.h"
#include "ct_owobj.h"
#include "world_ram.h"
#include "menu_ram.h"
#include "battle_ram.h"

OwLeadSlot g_owLead;
void owLeadSlotVisit(void* ctx) {
  OwLeadSlot* L = (OwLeadSlot*)ctx;
  World* w = L->wd;
  if (!w || !w->wram) return;
  uint8_t* ram = w->wram;
  int wdx = 0, wdy = 0;
  uint8_t* LB = ram + CtWorldLeadBlock(ram);
  // (After an event, or stepping out of a vehicle, the pass has just run the block's init, C2/34F8 -- phase 0: C2/340E's and
  // 3419's compares -- from the spot the script or C2/34AD left in `$0283` / `$0285`.)
  *L->eventModule = *L->vehicleModule = 0;
  uint8_t ph0 = LB[2];     // +02: 1 = the input frame C2/3567, 2 = the step C2/36ED
  // C2/3567 `LDA $027C / CMP #01 / BNE C2/35E0`: the pad is read in free roam only -- `$027C` as it stands in this slot.
  const int gate = ram[MR_WORLD_LOOP_STATE] == 1 && !L->fade && !L->menuPhase && !L->exitWait;
  int up = gate && L->up, down = gate && L->down, left = gate && L->left, right = gate && L->right;
  L->gate = gate;
  // C2/3567's other arms (menu2_overworld_entry.md sec. 2.3): on the input frame (phase 1) of free roam the
  // lead reads the held word $00F8 -- A (0x0080, unless `$1B32` is negative: C2/35E5) first, then X (0x0040) -> `$027C =
  // 5` (C2/35F3), then Y (0x0001) with the storyline >= 0x49 -> `$027C = 9` (C2/3605-3614), then Select (0x0004) ->
  // `$027C = 6` (C2/35FC), then the d-pad. The three stores branch to the idle path C2/35B3. Inside a step (phase 2)
  // nothing is read: a press that ends there is lost, one still held is met on the next cell.
  if (ph0 == 1 && gate) {
    uint16_t f8 = (uint16_t)(ram[BR_JOYPAD_HELD_WORD] | (ram[BR_JOYPAD_HELD_WORD + 1] << 8));
    int aArm = (f8 & 0x0080) && !(ram[WR_ENTRANCE_REC_OFFSET + 1] & 0x80);     // 3577 BIT #0080 / 35E5 LDA $1B32 / BMI
    // C2/35EA-35F1 `LDA #03 / STA $027C`: the entrance is taken here, on the lead's input frame, with A held in $00F8
    // (the level, not a fresh press). overworld.md, "Host drawing notes".
    if (aArm) L->enterReq = 1;
    // ...and the store is the handler's own: `$027C` reads 3 from the lead's slot on, so the blocks after it in this pass
    // (the followers, C2/3B1B) take no step, and the lead idles (35F1 BRA ->35B3). overworld.md, "Host drawing notes".
    if (aArm && L->enterOk) { CtWorldEntry en;
      if (CtWorldEntryDecode(ram, (uint16_t)(ram[WR_ENTRANCE_REC_OFFSET] | (ram[WR_ENTRANCE_REC_OFFSET + 1] << 8)), &en) && (en.destLoc < 0x1F0 || en.destLoc == OW_ENTRY_EVENT)) {
        ram[MR_WORLD_LOOP_STATE] = 0x03; up = down = left = right = 0; } }   // 35EC LDA #03 / STA $027C (THE EXIT IS THE LEAD'S)
    if (f8 && !aArm) {
      uint8_t to = (f8 & 0x0040) ? 0x05                                              // 357F / 35F3: X, the menu
                 : ((f8 & 0x0001) && ram[0x10000] >= 0x49) ? 0x09   // 3584 / 3607 CMP #49
                 : (f8 & 0x0004) ? 0x06 : 0;                                          // 358E BIT #0004
      if (to) { ram[MR_WORLD_LOOP_STATE] = to; up = down = left = right = 0; }
    }
  }
  CtWorldMoverFrame(ram, LB, up, down, left, right, &wdx, &wdy);
  CtWorldStreamApply(&w->stm, ram, wdx, wdy);       // C2/36F7, the camera apply of the step
  if (wdx || wdy) {                                          // C2/3725-372E: the lead's +1C / +20 into $1BF1 / $1BF3
    ram[WR_CAM_STEP_X] = (uint8_t)wdx; ram[WR_CAM_STEP_X + 1] = (uint8_t)(wdx >> 8);
    ram[WR_CAM_STEP_Y] = (uint8_t)wdy; ram[WR_CAM_STEP_Y + 1] = (uint8_t)(wdy >> 8);
  }
  // The lead's animation, in the handler's own order: the press installs the walk id, the blocked press the stand id,
  // an idle frame the stand id (or the fidget at $02B1 == $F0), and every path ends in the C2/0E1D tick. `dir` is the
  // ROM's d-pad priority Up > Down > Left > Right (C2/3593-35B0); with `$027C` != 1 the handler only ticks (C2/356C).
  { int dir = up ? 0 : down ? 1 : left ? 2 : right ? 3 : -1;
    if (!gate) dir = -2;
    int blocked = (ph0 == 1 && dir >= 0 && LB[2] == 1);   // (a step taken leaves phase 2)
    CtWorldLeadAnimFrame(ram, dir, ph0, blocked);
    // C2/3745-3757: the frame the step arrives (phase 2 -> 1), the handler pushes the lead's position onto
    // its trail ring -- after its tick (3731), before the followers' blocks read it in the pass.
    if (ph0 == 2 && LB[2] == 1) { CtWorldLeadRingPush(ram); CtWorldLeadArrive(ram); }
  }
  // The commit arms' mirrors (C2/34F3, 352D, 3742, 384F, 38EF): the live position into $0283 / $0285, then C2/3ACB's
  // 8-pixel cells into $0102 / $0103 (the save's record).
  uint16_t x = (uint16_t)(LB[OWOBJ_XPOS] | (LB[OWOBJ_XPOS + 1] << 8)), y = (uint16_t)(LB[OWOBJ_YPOS] | (LB[OWOBJ_YPOS + 1] << 8));
  ram[WR_PARTY_X] = (uint8_t)x; ram[WR_PARTY_X + 1] = (uint8_t)(x >> 8);
  ram[WR_PARTY_Y] = (uint8_t)y; ram[WR_PARTY_Y + 1] = (uint8_t)(y >> 8);
  ram[MR_FIELD_LEAD_TILE_X] = (uint8_t)(x >> 3);
  ram[MR_FIELD_LEAD_TILE_Y] = (uint8_t)(y >> 3);
}
