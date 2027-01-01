// fight_end.h - the waits a fight ends with (fight_end.c): the field's sounds put back from inside the fight (C0/1BE6), the room's
// reload and the five passes of the main loop it waits through (C0/0304). battle_end.md.
#ifndef CT_FIGHT_END_H
#define CT_FIGHT_END_H
#include <stdint.h>
#include "ct_vm.h"   // CtScene, CtWram

typedef struct {
  int hold;         // frames the room still waits after the acknowledge
  int wait;         // which of the five C0/00EB this frame ends in (0: the acknowledge's); -1: none
  int stall;        // ...and the frames a sound post inside that leg keeps it
  int exitPoll;     // the module waits for the SPC (CD/0428-0436), before CD/043E's chain
  int tail;         // frames of its exit still to run before the acknowledge
  int bootPostAt;   // the frame a new fight posts its sounds on (C0/1BAB); -1: none
} CtFightEnd;
typedef struct { int loc; long cycles; int frames; } CtFightReturnPrice;   // (what a printed line says)
typedef struct { void (*post)(void* ctx, uint8_t* bs, const char* site); void* ctx; } CtSoundSink;

void fightSoundsBack(uint8_t* bs, const CtSoundSink* sink);
// The acknowledge's frame. 1: the return runs on the main loop's own waits; 0: on the count of its work.
int  fightReturnStart(CtFightEnd* e, CtScene* vm, int outcome, int gameOver, int* irqFirst, CtFightReturnPrice* out);
int  fightReturnSteps(const CtFightEnd* e, CtScene* vm);   // the next held frame runs a leg of C0/0304
void fightReturnFrame(CtFightEnd* e, CtWram* wram, CtScene* vm, int outcome, int frameNo, int* irqFirst);

#endif
