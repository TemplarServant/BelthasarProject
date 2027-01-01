// world_cost.h - the CPU cost of bank C2's NMI-off stretches (world_cost.c), priced under the NMI-off load rule (CLAUDE.md).
#ifndef CT_WORLD_COST_H
#define CT_WORLD_COST_H
#include <stddef.h>
#include <stdint.h>

// C2/03EF + C2/2C93, the world rebuilt after a screen of its own (the time gauge's C2/2665, the world map's C2/25F0);
// the Black Omen's packets (C2/2D91) are priced apart (owBlackOmenCyc). The cycle counts:
// disasm/notes/ow_time_gauge.md.
#define CT_OW_2C93_REST (1733474L - 303976L)
int owNmiOffFrames(long cyc, int* early);           // the frames with no NMI; *early: the NMI comes inside the last vblank
long owRebuildCycles(int world);
long owMapLzCycles(const uint8_t* rom, size_t rl, int world);   // the map screen's seven packets

long worldReturnCycles(int world);                 // back from a menu: the blocks put back, the world built again

#endif
