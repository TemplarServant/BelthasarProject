// room_runner.c - the room's script machine (room_runner.h).
#include "room_runner.h"
#include <string.h>
#include "field_vm.h"

// The order is also the order of the random rolls. The original links the list through $0174, $0175 and $1080,X and can leave
// part of it for the next frame when the screen's beam is late; here it is whole and empty again every frame, so those
// bytes stay as they are.
int ctRoomQueueBuild(uint8_t* r, int objects, uint8_t order[CT_ROOM_OBJECTS]) {
  int count = 0;
  for (int n = 0; n < objects && n < CT_ROOM_OBJECTS; n++) {
    const int x = n * 2, period = r[FV_OBJ_SCHED_PERIOD + x], mode = r[FV_OBJ_STATE + x];
    if (period & 0x80) continue;                                   // paused (op 0x0B)
    if (r[FV_OBJ_SCHED_COUNTDOWN + x] && --r[FV_OBJ_SCHED_COUNTDOWN + x]) continue;
    if (mode & 0x80) continue;                                     // removed, or a PC who is not in the party
    r[FV_OBJ_SCHED_COUNTDOWN + x] = (uint8_t)period;
    if (mode == 0) { memmove(order + 1, order, (size_t)count); order[0] = (uint8_t)n; }   // the lead goes in front
    else order[count] = (uint8_t)n;
    count++;
  }
  return count;
}
