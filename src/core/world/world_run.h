// world_run.h - how the world map runs (world_run.c): its main loop's waits, the screens of its own (the time gauge, the map of the
// world) and the way out of it, to a location or to another world.
#ifndef CT_WORLD_RUN_H
#define CT_WORLD_RUN_H
#include <stdint.h>
#include "world_state.h"   // World
#include "assets.h"        // CtAssets

// Where a screen of the world's own stands (gaugePh, mapPh).
enum {
  WORLD_SCREEN_NONE,
  WORLD_SCREEN_FADE_OUT,   // the world darkens
  WORLD_SCREEN_OPENS,      // black: its data is unpacked
  WORLD_SCREEN_ON,
  WORLD_SCREEN_FADES,      // it darkens
  WORLD_SCREEN_CLOSES,     // black: the world is built again
  WORLD_SCREEN_FADE_IN
};

typedef struct {
  int exitWait;            // the way out through an entrance (C2/2402): frames left of its fade
  int exitOff;             //   ...and the entrance's record
  int exit3Pend;           //   ...asked for while the main loop stands in a sound call: the record + 1
  int enterCd;             // frames after the entry before an entrance is looked at
  int enterReq;            // the lead asked to enter on this frame
  int mainStall;           // frames the main loop still stands in a sound call
  int mainBusy;            //   ...as it was before this frame
  int passHold;            // frames the object pass stands still in a call of its own (world.c obNative)
  int passResume;          //   ...and the rest of it runs on the frame after them
  int entryEarly;          // the loader's NMI was taken at once (C2/23CC in a vblank)
  int vehicleModule;       // the last pass ran a vehicle's module ($027E, world.c obLeadModule)
  int eventModule;         //   ...or an event cell's script ($0280 / $0281)
  int gaugePh;             // the time gauge: WORLD_SCREEN_*
  int gaugeT, gaugeN;      //   frames left, frames shown
  int gaugeEarly;          //   its NMI came back inside the last vblank
  int gaugeTrip;           //   it ends in the Epoch's trip, not back in the same world
  int mapPh;               // the map of the world: WORLD_SCREEN_*
  int mapT, mapEarly;
} CtWorldRun;

// C2/2E23 and C2/2E72: the six blocks of the world's page a screen or a menu borrows, put away and back.
enum { WORLD_STASH_BYTES = 0x60F8 };
#define WORLD_STASH_CYCLES (WORLD_STASH_BYTES * 46L)
void worldStashSave(const uint8_t* wram, uint8_t* stash);
void worldStashLoad(uint8_t* wram, const uint8_t* stash);

void worldRunAbandon(CtWorldRun* r);                               // the reset: nothing of the world goes on
int  worldScreensDark(CtWorldRun* r, uint8_t* wr);                 // the frame's start; 1: a black frame, with no pass
void worldScreensPass(CtWorldRun* r, World* w, CtAssets* a, int haveWorld, uint8_t* stash, int frameNo);
void worldNmiPalette(World* w, int frameNo);                       // the colours the pass before left, to the screen
void worldPassStream(CtWorldRun* r, World* w, int hasLead);        // the map's new columns and rows
void worldPassEnd(CtWorldRun* r, uint8_t* wr, int suspended);      // the sprites built, or the pass held `suspended` frames
// The place the world is left for ($0100), -1 while it is not; *entrance: through one, not by a script.
int  worldExitTake(CtWorldRun* r, uint8_t* wr, int fading, int* entrance);
void worldEntranceTake(CtWorldRun* r, uint8_t* wr, int fading, int wanted);   // C2/35E5: the lead enters where he stands

#endif
