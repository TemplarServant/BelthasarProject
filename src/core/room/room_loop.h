// room_loop.h - the ways into and out of the room's main loop (room_loop.c): a fresh entry and its ramp (C0/286C, C0/2848), the
// defeat (C0/02A0), the reboot an op asks for (C0/3B98, C0/3B4B), op 0xFF's fade (C0/3FBB).
#ifndef CT_ROOM_LOOP_H
#define CT_ROOM_LOOP_H
#include <stdint.h>
#include "ct_vm.h"

enum { DEFEAT_NONE, DEFEAT_WAITS, DEFEAT_FADES };
typedef struct { int phase, bri; } CtDefeat;
int  roomDefeatStep(CtDefeat* d, uint8_t* wr, int* screen);          // 1: the screen is black, the machine resets

void roomRebootPlaces(uint8_t* wr);                                  // C0/3B79-3B8F: $0105-$0109, then $0100-$0104

enum { LEAVE_NONE, LEAVE_FADES, LEAVE_BLACK, LEAVE_JUMPED };         // (LEAVE_BLACK: the jump's own frame)
typedef struct { int step, go; } CtLeaving;                          // go: the program the op jumps to may run
int  roomLeaveFadeStep(CtLeaving* f, int asked, int warps, uint8_t* wr, CtScene* vm, int* screen);   // 1: a frame of it

enum { RAMP_GOES_ON, RAMP_SKIPPED, RAMP_DONE };
int  roomRampStep(uint8_t* wr, CtScene* vm, int skip, int* bri);     // C0/284D: the load's own fade in

typedef struct {
  int loc, cols, rows, frameNo;
  int restored;                       // over a snapshot: what only a load does is left out
  int placed;                         // the lead was put by a harness
  void* ctx;
  void (*window)(void* ctx);          // the text window's picture again
  void (*tilemaps)(void* ctx);        // the picture's tilemaps, for the camera just set
} CtRoomEntry;
void roomFreshEntry(CtWram* wram, CtScene* vm, const CtRoomEntry* ask, double* px, double* py);

#endif
