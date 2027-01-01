// map_known.h - which bytes of the room's map in WRAM the port vouches for: what it wrote itself since the map was last forgotten.
// The picture is built from those alone (room_bg.c bgRec); the rest is another program's leavings.
#ifndef CT_MAP_KNOWN_H
#define CT_MAP_KNOWN_H
#include <stdint.h>
#include "field_vm.h"   // FV_MAP_CELLS_BYTES

extern uint8_t g_ctMapVouch[FV_MAP_CELLS_BYTES];          // $7E:3000-$7FFF, a byte each (move.c)
void CtVmBgWramMark(int lo, int hi, int known);           // $7E:lo-hi, the tilemaps' stage and the map's image
void CtVmBgKnownFightEnter(const uint8_t* r);             // a fight takes $7E:C800-$DFFF...
void CtVmBgKnownFightLeave(const uint8_t* r);             // ...and gives it back: the words it left as they were
extern uint8_t* g_ctLzMapVouch;                           // lz.c ct_lz_map_to_wram marks here the cells it writes (NULL: no)
extern void (*g_ctLzMapImageHook)(int lo, int hi);        // ...and tells of the image it lays

#endif
