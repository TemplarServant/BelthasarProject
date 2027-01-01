// lead_step.h - the one the player walks (lead_step.c): where the host's copy of the lead stands and what this frame asks of the
// controller C0/881E -> C0/8A6D. The object's own words are $7E:1800 / $1880 / $1600; px / py are their copy.
#ifndef CT_LEAD_STEP_H
#define CT_LEAD_STEP_H
#include <stdint.h>
#include "ct_vm.h"
#include "lead_collide.h"

typedef struct {
  double px, py;                      // the foot, in pixels (the words are sixteenths)
  int plane, facing;                  // $0155; $1600 (0 up, 1 down, 2 left, 3 right)
  int padX, padY, padRun;             // the latched pad: a direction (C0/8902's table), the Dash button
  int dx, dy, running, moved;         // what the step took of it, and whether it went
  int camReqX, camReqY;               // the scroll the step asks of the camera
  int startX, startY;                 // where the frame found the lead: whole pixels for the camera (C0/99DE)...
  double fromX, fromY;                //   ...and exact, for the doors (C0/9C5C -> 9CA1)
  int touchSeq;                       // g_touchLatchSeq as the frame found it
} CtLead;

typedef struct { CtScene* vm; const Coll* map; int obj; } CtLeadRoom;   // the scene, its collision planes, the lead's object

void leadPadRead(CtLead* l, const uint8_t* wr);                           // C0/88EE: the direction and the run
void leadPlacedByScript(CtLead* l, const CtLeadRoom* r, int keep);        // an op put the object elsewhere since the last step
void leadWalk(CtLead* l, const CtLeadRoom* r);                            // the step, with the lead's own animation
void leadAsk(CtLead* l, const CtLeadRoom* r, int held);                   // the script holds the lead: the camera's request, a step on copies
void leadCarried(CtLead* l, const CtLeadRoom* r);                         // control off: the floor alone moves the lead

#endif
