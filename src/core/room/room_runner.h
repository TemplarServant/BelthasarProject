// room_runner.h -- the room's script machine, on the 128 KB alone: who runs this frame and in which order.
#ifndef CT_ROOM_RUNNER_H
#define CT_ROOM_RUNNER_H
#include <stdint.h>

enum { CT_ROOM_OBJECTS = 64 };   // the most objects a room has

// C0/59D9: counts every object's wait down by a frame and writes those whose turn it is to `order`, in the order they run:
// the lead first, then by number. Returns how many. An object whose turn came starts its next wait here.
int ctRoomQueueBuild(uint8_t* ram, int objects, uint8_t order[CT_ROOM_OBJECTS]);

#endif
