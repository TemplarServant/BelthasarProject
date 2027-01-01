// world_lead.h - the lead's visit in the world map's object pass (world_lead.c).
#ifndef CT_WORLD_LEAD_H
#define CT_WORLD_LEAD_H
#include "world_state.h"

// ---- The lead's visit in the overworld's object pass ----
// The lead (class $3404) is a block of the pass (C2/0535) and its handler C2/3404 runs in its slot, after the blocks
// before it. Its free roam -- module 0, `$0280` = 0: the input frame C2/3567 and the step C2/36ED -- is the host's mover,
// and world.c CtWorldAmbientFrame calls it HERE, in that slot. What an earlier block wrote in this pass is what the
// handler reads: the frame the world's script opens free roam (`13 7C 02 01`) the lead already takes its input frame
// (measured, the rule's cartridge: leg 68's start with Right held across the opening -- `$0283` moves on the frame
// `$027C` turns 1, and `$02B1` is 01 there with no button).
// The main loop fills the pad the iteration latched and its own states before the pass, and reads `enterReq` after it.
typedef struct {
  World* wd;
  int up, down, left, right;          // the d-pad of this iteration (C2/031B's latch), before the handler's own gate
  int fade, menuPhase, exitWait;      // the host's states under which the handler only ticks
  int* eventModule; int* vehicleModule;   // the main loop's "the last visit was an event's / a vehicle's module"
  int enterReq;                       // out: C2/35E5, the input frame read A held on an entrance
  int enterOk;                        // in: the main loop will take an entrance this iteration (its debounce is over)
  int gate;                           // out: the visit read the pad (`$027C` = 1 in its slot)
} OwLeadSlot;

extern OwLeadSlot g_owLead;
void owLeadSlotVisit(void* ctx);
#endif
