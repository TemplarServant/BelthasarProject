// lead_step.c - the one the player walks (lead_step.h): C0/881E's step from the pad to the lead's words.
#include "lead_step.h"
#include <stdio.h>
#include "battle.h"        // CtBattleRom
#include "move.h"          // CtPlayerAnimSelect (C0/9E84)
#include "field_ram.h"
#include "field_vm.h"
#include "menu_ram.h"
#include "battle_ram.h"

void leadPadRead(CtLead* l, const uint8_t* wr) {
  // The direction is the latched pad's high byte: C0/88EE `LDA $00F9 / AND #0F / ASL A / TAX / JSR ($8902,X)`, a
  // 16-entry table (1 right, 2 left, 4 down, 8 up, 5/6/9/A the diagonals). Every nibble that holds an opposed
  // pair (3, 7, B, C-F) points at C0/8924, an RTS: no step at all. fieldPadNmi wrote the byte this frame.
  static const int8_t k8902[16][2] = { {0,0}, {1,0}, {-1,0}, {0,0}, {0,1}, {1,1}, {-1,1}, {0,0},
                                       {0,-1}, {1,-1}, {-1,-1}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0} };
  const int n = wr ? wr[BR_JOYPAD_HELD_WORD + 1] & 0x0F : 0; l->padX = k8902[n][0]; l->padY = k8902[n][1];
  // The run is the Dash row of the button map: C0/8925 `LDA $00F8 / BIT #02`, the held byte C2/8545 decodes from $00F2
  // through the map (bit 1 = C2/8555's `AND $2996 / CMP $2996 / ROR`). fieldPadNmi wrote it this frame.
  // field_dash_run.md.
  l->padRun = wr && (wr[BR_JOYPAD_HELD_WORD] & 0x02) != 0;
}

// C0/881E -> C0/8A6D steps from the lead's own words $1800/$1880,X, so a script op that placed him since the last
// step (8B / 8C / 8D, CtSceneLeadPlaceSeq) is where this step starts; (px, py) is their copy. (keep: a harness's
// placement wins.) field_op8c_place_from_vars.md.
void leadPlacedByScript(CtLead* l, const CtLeadRoom* r, int keep) {
  static int seen = 0; const int q = CtSceneLeadPlaceSeq();
  if (r->vm && r->obj >= 0 && q != seen && !keep) { const uint8_t* lw = CtSceneMem7E(r->vm);
      l->px = (lw[MR_FIELD_OBJ_X + r->obj * 2] | (lw[MR_FIELD_OBJ_X + 1 + r->obj * 2] << 8)) / 16.0;
      l->py = (lw[MR_FIELD_OBJ_Y + r->obj * 2] | (lw[MR_FIELD_OBJ_Y + 1 + r->obj * 2] << 8)) / 16.0;
      l->startX = (int)l->px; l->startY = (int)l->py; l->fromX = l->px; l->fromY = l->py; }   // (the frame's start, as C0/99DE reads it)
  seen = q;
}

void leadWalk(CtLead* l, const CtLeadRoom* r) {
  double stepFromX = l->px, stepFromY = l->py;           // where C0/A810 leaves him if the step's ticket is dropped
  l->moved = fieldPlayerCollide(r->map, r->vm, r->obj, &l->plane, &l->px, &l->py, l->dx, l->dy, l->running, 1, &l->camReqX, &l->camReqY);   // engine 8-way feelers + 9923 actor collision
  // The five ROM bytes C0/9E3F reads, copied out of this host's collision scratch page into the
  // scene's WRAM at their real addresses: the post-collision velocity, the pre-adjust direction intent
  // ($1D2C/$1D2D -- what C0/9EFC's dispatch turns into a follower's facing) and the terrain-shape byte.
  // fieldPlayerCollide zeroes $1D2C/2D/32/33 itself on an idle frame, so these are never stale.
  if (r->vm) { uint8_t* lw = CtSceneMem7E(r->vm);
              lw[FV_LEAD_PREADJ_X] = g_collRam[FV_LEAD_PREADJ_X]; lw[FV_LEAD_PREADJ_X + 1] = g_collRam[FV_LEAD_PREADJ_X + 1];
              lw[FV_LEAD_VEL_X] = g_collRam[FV_LEAD_VEL_X]; lw[FV_LEAD_VEL_X + 1] = g_collRam[FV_LEAD_VEL_X + 1];
              lw[FV_LEAD_SHAPE] = g_collRam[FV_LEAD_SHAPE]; }
  // The lead's facing is C0/9E84's arm (CtPlayerAnimSelect, move.c): reached from his op B0 (C0/3040 -> C0/9E29) on the
  // intent pair $1D2C/$1D2D C0/881E just published, dispatched by `JSR ($9FF7,X)`. Only a visit of the lead's B0 runs
  // it: a lead whose script is elsewhere keeps his facing however the d-pad points. player_anim_9e84.md.
  int leadRan9E84 = 1;
  { long fRomLen = 0; const uint8_t* fRom = CtBattleRom(&fRomLen);
    if (fRom && fRomLen >= 0x10000) {
      // X = $0197 = 02, this host's player slot. The routine starts from the lead's own `$1600,X` (the diagonal arms
      // keep it when it is one of their two, C0/A108), which a script may have turned since the host last took it.
      // player_anim_9e84.md.
      if (r->vm) l->facing = CtSceneMem7E(r->vm)[FV_OBJ_FACING + r->obj * 2] & 3;
      g_collRam[FV_OBJ_FACING + 2] = (uint8_t)(l->facing & 3);
      // ...and its animation: the routine's tails (A171 walk, A18C run / head-shake, A1E9 idle and blink, A254 ladder)
      // set $1680,X and zero $1681,X / $1601,X on a change (A175). They are the VM's WRAM, seeded into this page and
      // copied back only on a visit that reaches 9E84 (op 0xB0's, C0/3002 -> 3040 -> 9E29). player_anim_9e84.md.
      uint8_t* ls = (r->vm && CtSceneActorAtB0(r->vm, r->obj)) ? CtSceneMem7E(r->vm) : NULL;
      if (!ls && r->vm) CtSceneLeadAnimPend(r->vm);   // (his B0's visit runs 9E84 if he parks there this pass)
      if (ls) CtSceneLeadAnimRan(r->vm);              // (this frame's one run: his B0's visit skips it)
      if (r->vm) leadRan9E84 = ls != NULL;           // (a pending visit sets the facing itself: ct_vm.c's B0 arm)
      if (ls) { g_collRam[FV_OBJ_ANIM_MODE + 2] = ls[FV_OBJ_ANIM_MODE + r->obj * 2]; g_collRam[FV_OBJ_ANIM_PHASE + 2] = ls[FV_OBJ_ANIM_PHASE + r->obj * 2];
                g_collRam[FV_OBJ_ANIM_TIMER + 2] = ls[FV_OBJ_ANIM_TIMER + r->obj * 2];
                // ...and the two DP bytes 9E84's arms keep: the idle counter $0158/$0159 (A171 / A18C `STZ $58` on a
                // step, A22A `TSB $58` #8000 at the blink's roll; C0/EC60 counts it) and the $FE00 cursor $01F8 the
                // roll advances (A231 INC $F8) -- the scene's, which every other reader shares.
                g_collRam[BR_FIELD_IDLE_COUNTER] = ls[BR_FIELD_IDLE_COUNTER]; g_collRam[BR_FIELD_IDLE_COUNTER + 1] = ls[BR_FIELD_IDLE_COUNTER + 1]; g_collRam[FR_RANDOM_CURSOR] = ls[FR_RANDOM_CURSOR];
                g_collRam[FR_PLAYER_CONTROL] = ls[FR_PLAYER_CONTROL]; g_collRam[FR_DECISION_STATE] = ls[FR_DECISION_STATE]; }   // (A1E9's `LDA $62` / A1F7's `LDA $1F`)
      // ...and `$0197`: 9E84 runs with Y = the lead's own index and its tails test `CPY $97` (A19A the run's
      // head-shake, A1E9 the idle's decision pose), so on this page, where the lead is slot 2, `$97` is 02 for the call
      // (the page holds the scene's for C0/9923's collision). player_anim_9e84.md.
      { const uint8_t lead97 = g_collRam[FV_PARTY_LEAD]; g_collRam[FV_PARTY_LEAD] = 2;
        CtPlayerAnimSelect(g_collRam, fRom, (int)fRomLen, 2);   // C0/9E29's head: JSR C0/9E84
        g_collRam[FV_PARTY_LEAD] = lead97; }
      if (ls) { ls[FV_OBJ_ANIM_MODE + r->obj * 2] = g_collRam[FV_OBJ_ANIM_MODE + 2]; ls[FV_OBJ_ANIM_PHASE + r->obj * 2] = g_collRam[FV_OBJ_ANIM_PHASE + 2];
                ls[FV_OBJ_ANIM_TIMER + r->obj * 2] = g_collRam[FV_OBJ_ANIM_TIMER + 2];
                ls[BR_FIELD_IDLE_COUNTER] = g_collRam[BR_FIELD_IDLE_COUNTER]; ls[BR_FIELD_IDLE_COUNTER + 1] = g_collRam[BR_FIELD_IDLE_COUNTER + 1]; ls[FR_RANDOM_CURSOR] = g_collRam[FR_RANDOM_CURSOR]; }
      if (leadRan9E84) l->facing = g_collRam[FV_OBJ_FACING + 2] & 3;
    } else { static int once; if (!once++)
      fprintf(stderr, "[lead] no ROM image: C0/9E84's facing arm cannot run -- the lead's facing will hold\n"); } }
  if (r->vm && (l->dx || l->dy) && leadRan9E84) CtSceneActorSetFacing(r->vm, r->obj, l->facing);   // the lead's own facing (a follower's
                                                             // comes from the velocity it is handed, not
                                                             // from a history of the lead's facing)
  if (r->vm && (l->px != stepFromX || l->py != stepFromY)) CtSceneLeadStepFrom(r->vm, stepFromX, stepFromY);   // (ct_vm.c, the ticket)
  if (r->vm) CtSceneSetActorPosF(r->vm, r->obj, l->px, l->py);   // the lead PC tracks the player so a later
                                                             // script that drives Crono (the curtain
                                                             // activate -> raise-arms) doesn't snap
                                                             // him back to the bed-exit position
  // Touch: C0/9923's scan (inside fieldPlayerCollide, by CtPlayerControl) records the object in $01EB, which op 0xB0's
  // lead branch (C0/3054 -> C0/3154) consumes in the VM -- during an exit's fade too: the latch is the scan's alone
  // (0A1's exit object runs its `E8 FF` on the lead's last steps into the fade, playthrough leg 137j f677).
}

void leadAsk(CtLead* l, const CtLeadRoom* r, int held) {
  // Camera pan while the lead is script-locked (leadBusy): the request is computed without moving the lead; the VM
  // camera's 99DE deadzone decides. The step is computed on copies, with C0/881E's bytes ($1D2C-$1D34) published, and
  // handed to his B0 (C0/3040 -> 9E29; ct_vm_party.c CtSceneLeadDeferStep), which takes it or drops it.
  if (!held) {
    // ...and his animation: 3040's `JSR C0/9E29` opens with 9E84 on every B0 visit of the lead, so a function that
    // returns onto his B0 this pass runs the facing / anim arm there, d-pad or not. player_anim_9e84.md.
    CtSceneLeadAnimPend(r->vm);
    double dpx = l->px, dpy = l->py; int dpz = l->plane;
    fieldPlayerCollide(r->map, r->vm, r->obj, &dpz, &dpx, &dpy, l->padX, l->padY, l->padRun, 1, &l->camReqX, &l->camReqY);
    { uint8_t* lw = CtSceneMem7E(r->vm);
      lw[FV_LEAD_PREADJ_X] = g_collRam[FV_LEAD_PREADJ_X]; lw[FV_LEAD_PREADJ_X + 1] = g_collRam[FV_LEAD_PREADJ_X + 1];
      lw[FV_LEAD_VEL_X] = g_collRam[FV_LEAD_VEL_X]; lw[FV_LEAD_VEL_X + 1] = g_collRam[FV_LEAD_VEL_X + 1];
      lw[FV_LEAD_SHAPE] = g_collRam[FV_LEAD_SHAPE]; }
    l->plane = dpz;                                            // the commit's $0155 (C0/9D54) stands either way
    if (dpx != l->px || dpy != l->py) CtSceneLeadDeferStep(r->vm, dpx, dpy);
  } else
  fieldPlayerCollide(r->map, r->vm, r->obj, &l->plane, &l->px, &l->py, l->padX, l->padY, l->padRun, 0, &l->camReqX, &l->camReqY);
}

void leadCarried(CtLead* l, const CtLeadRoom* r) {
  // C0/881E with explore off: 8833 skips only the d-pad (C0/88EE); `8840 LDA $0120 / BEQ ->884C / JSR C0/8A6D` runs the
  // collision, whose head C0/88E5 copies the momentum $1D2A/$1D2B into the scroll request $2E/$30. C0/8A6D works on the
  // lead's words $1800/$1880,X, which a placing op (8B, C0/5709's family) changes: read them back first.
  { const uint8_t* lw = CtSceneMem7E(r->vm);
    l->px = (lw[MR_FIELD_OBJ_X + r->obj * 2] | (lw[MR_FIELD_OBJ_X + 1 + r->obj * 2] << 8)) / 16.0;
    l->py = (lw[MR_FIELD_OBJ_Y + r->obj * 2] | (lw[MR_FIELD_OBJ_Y + 1 + r->obj * 2] << 8)) / 16.0; }
  // The step stands on the ticket the lead's op B0 arms (C0/3040), which A810 integrates (AB06 `LDA $1A01,X / BEQ`). A
  // function another object installs on him (the blade's `CALLpc0 fn3` in 0A7: C0/6031-6034 `STZ $1A80,X / STZ
  // $1A01,X`, X = the lead) drops the ticket armed earlier in that pass -- the tick takes the step back
  // (CtSceneLeadStepFromLocked) -- and has his next visit run that function, not B0: no step that frame.
  int atB0 = CtSceneActorAtB0(r->vm, r->obj) && !CtSceneLeadInstalled(r->vm);
  double stepFromX = l->px, stepFromY = l->py;
  // A lead not on his B0 when the frame starts may return onto it within this pass (op 00's return C0/5F74 -> B0 ->
  // C0/3040 -> 9E29, whose 9E53/9E5D copy this frame's `$1D32/$1D33` into `$1900/$1980,X`), so the step is computed on
  // copies and handed to his B0 (CtSceneLeadDeferStep), as the explore-on busy branch does.
  double dpx = l->px, dpy = l->py;
  if (atB0) fieldPlayerCollide(r->map, r->vm, r->obj, &l->plane, &l->px, &l->py, 0, 0, 0, 1, &l->camReqX, &l->camReqY);
  else { fieldPlayerCollide(r->map, r->vm, r->obj, &l->plane, &dpx, &dpy, 0, 0, 0, 1, &l->camReqX, &l->camReqY);
         if (dpx != l->px || dpy != l->py) CtSceneLeadDeferStep(r->vm, dpx, dpy); }
  // ...and C0/881E's bytes are the scene's here too: the momentum's velocity C0/9175 leaves in $1D32/$1D33 (with the
  // intent and shape bytes) is what the lead's B0 pushes into the ring and what the followers' gap test reads (A275
  // `LDA $1D32 / ORA $1D33`: 0x18 behind a moving lead, 0x10 behind a standing one). party_follower_ring.md.
  { uint8_t* lw = CtSceneMem7E(r->vm);
    lw[FV_LEAD_PREADJ_X] = g_collRam[FV_LEAD_PREADJ_X]; lw[FV_LEAD_PREADJ_X + 1] = g_collRam[FV_LEAD_PREADJ_X + 1];
    lw[FV_LEAD_VEL_X] = g_collRam[FV_LEAD_VEL_X]; lw[FV_LEAD_VEL_X + 1] = g_collRam[FV_LEAD_VEL_X + 1];
    lw[FV_LEAD_SHAPE] = g_collRam[FV_LEAD_SHAPE]; }
  if (atB0) {
    if (l->px != stepFromX || l->py != stepFromY) CtSceneLeadStepFromLocked(r->vm, stepFromX, stepFromY);
    CtSceneSetActorPosF(r->vm, r->obj, l->px, l->py);
  }
}
