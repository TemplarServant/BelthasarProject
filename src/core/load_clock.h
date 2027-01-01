// load_clock.h - the black frames the load of a place takes (load_clock.c): the work the ROM does with the NMI off from C0/0B5A
// on, priced (field_cost.c, lz.c), with the sound driver's time of the posts inside it. disasm/notes/field_load_cost.md.
#ifndef CT_LOAD_CLOCK_H
#define CT_LOAD_CLOCK_H
#include <stdint.h>
#include "field_cost.h"   // CtLoadCost

typedef struct {
  int hold;                // the black frames still to come
  long work;               // a walked load's cycles from the NMI-off, the posts' time with them; 0: an estimate, no cycles
  int workHold;            // the frames `work` gave
  long objects;            // the object pass's share, as the script machine and the decompressions counted it
  CtLoadCost walk;         // the legs, and whether they were walked (walked < 0: not)
  long walked;
  long tile;               // C0/9DC3's arm on the arrival tile
  long resetCpu, resetWall;   // a reset before it: the CPU's time and the driver's upload, owed by this load
  int powerOn;             // the load is the power-on's: its window began on frame 0
} CtLoadClock;
typedef struct { long cpu, dma, wall; } CtLoadPrice;   // (what a printed line says)

// A room's load (loc -1: none, a world's comes after). `wall`: master cycles spent in the driver or before the load.
void loadClockStart(CtLoadClock* c, const uint8_t* rom, long romLen, int loc, long objects, long wall, CtLoadPrice* out);
// Bank C2's, over e3 / e7, the camera's cells; `omen` C2/2D91's cycles. 1: the first NMI is taken at once.
int  loadClockStartWorld(CtLoadClock* c, const uint8_t* rom, long romLen, int world, const uint16_t e3[2], const uint16_t e7[2],
                         long omen, long wall, CtLoadPrice* out);
long loadClockAfter(const CtLoadClock* c, long objects);   // the work left once the object pass has done that much
void loadClockAddPost(CtLoadClock* c, long master);        // a post inside a walked load: the driver's time is the load's
int  loadClockEndIn(CtLoadClock* c, int frames);           // a harness's clock: end there when within three frames of it

#endif
