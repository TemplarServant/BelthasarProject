// load_clock.c - the black frames the load of a place takes (load_clock.h).
#include "load_clock.h"
#include <stdio.h>
#include <stdlib.h>
#include "load_lengths.h"
#include "lz.h"
#include "timing_rule.h"

#define CT_OW_LOAD_REST  3087224L   /* 8.90 load frames, measured on world 0 */

void loadClockStart(CtLoadClock* c, const uint8_t* rom, long romLen, int loc, long objects, long wall, CtLoadPrice* out) {
  long dma = 0, cpu = 0;
  // Walked (field_cost.c): every leg of C0/0B5D -> C0/0B38 on the WRAM the load left, the object pass's ops as
  // the VM ran them (g_ctLzSpriteCycles, below) and C0/9DC3's arm (tile). ct_lz_load_cost (the packets and a
  // measured first pass) stays only for a load the walk refuses (walk.why: a leg it does not decide).
  int walked = 0;
  if (rom) {
    if (c->walked >= 0) { cpu = c->walk.total + c->tile; walked = 1; }
    else cpu = ct_lz_load_cost(rom, (size_t)romLen, loc, &dma, NULL);
  }
  // ...and the object pass's own decompressions, which no table can give: WHICH sprite sheets a location
  // loads depends on its objects' load ops and on C0/5C90's per-scene dedup, so the loaders count them as
  // they run (lz.h, g_ctLzSpriteCycles) and the window holds for them like the rest.
  if (loc >= 0) { c->objects = objects; cpu += objects; }
  // Rounded up, as the ROM's arithmetic is: the window ends inside C0/286C at `JSR C0/EC60`, a wait for the next
  // vblank. Two kinds of time: cpu/dma are CPU and DMA work, of which a load frame hands 346888 cycles; the
  // JSLs are priced on the loader clock (wall time, 357368 a frame), so they must not be divided by the CPU share.
  // field_load_cost.md.
  const int fromReset = c->resetCpu != 0;      // this load is the reset's C0:0066
  cpu += c->resetCpu; c->resetCpu = 0;     // a reset's C0/000E ran before this load (and in the same black): its DMA
  long driver = c->resetWall; c->resetWall = 0;   // ...and its JSL C7:0000
  wall += driver;
  if (walked) {
    // The ROM's frames (CLAUDE.md, NMI-off loads): the stretch from C0/0B5A starts at phase 0, so its CPU work W
    // crosses floor(W / F) boundaries before C0/0B38's `LDA $4210 / BPL` (which waits a frame more past the
    // vblank's first 37 lines: ct_nmi_wait_frames), and C0/0B3F's NMI is followed by C0/EC60's wait: the first `INC
    // $19` is ct_nmi_wait_frames(W) + 1 frames after the commit = the port's hold + 2.
    long W = cpu + cpuOfMaster(wall);
    c->hold = ct_nmi_wait_frames(W) - 1;
    c->work = W; c->workHold = c->hold;                // (the queued posts' SPC time joins W when they are flushed)
  } else {
    c->work = 0;
    double lf = (double)(cpu + dma) / CT_LOAD_FRAME_CYCLES + (double)wall / CT_FRAME_MASTER;
    c->hold = (int)lf; if ((double)c->hold < lf) c->hold++;
  }
  // A load's window begins on the frame the load runs; a reset's on the reset's frame (C0/000E), and the port loads
  // one iteration after it, the window's second frame. The power-on's stretch starts on frame 0 and the port loads
  // in that same iteration: one frame more. field_load_cost.md.
  if (c->powerOn) c->hold++;
  else if (fromReset && c->hold > 0) c->hold--;
  c->powerOn = 0;
  out->cpu = cpu; out->dma = dma; out->wall = wall;
}

int loadClockStartWorld(CtLoadClock* c, const uint8_t* rom, long romLen, int world, const uint16_t e3[2], const uint16_t e7[2],
                        long omen, long wall, CtLoadPrice* out) {
  int early = 0;
  int owN = 0;
  // Walked (ct_lz_world_load_cycles): the whole stretch from C0/0B5A to C2/23CC's `STA $4200`, priced over the
  // world's packets and the camera's cells ($E3/$E7 = the camera >> 3), from phase 0. C2/23CC turns the NMI on
  // (the same edge as the field's C0/0B38 poll), so the first world NMI is ct_nmi_wait_frames(W) frames after the
  // commit's and the port's black frames are one less. CT_OW_LOAD_REST stays only for a world the walk refuses.
  const char* owWhy = NULL;
  long owW = ct_lz_world_load_cycles(rom, (size_t)romLen, world, e3, e7, &owN, &owWhy);
  if (owW >= 0) {
    { if (omen && getenv("CT_LOADCOST")) printf("loadwalk: world %d -- C2/2D91 %ld cycles\n", world, omen);
      owW += omen; }   // C2/2D91 (C2/2D6A), story D4 on 1F0 / 1F1 / 1F2 / 1F6
    owW += cpuOfMaster(wall);   // (a world left for another)
    out->cpu = owW;
    c->hold = ct_nmi_wait_frames(owW) - 1;
    // ...and when C2/23CC lands inside that vblank the NMI is taken at once, before C2/23CF's `JSR C2/046E` reads
    // `$4B`: C2/0346 waits for the NEXT change, so the main loop's first look at `$1BEC` (C2/23EF) follows the
    // second NMI, and a request the first pass staged (the Epoch's `86`, C2/4387) is overwritten unposted by the
    // second pass's own (the world's song `10`, C2/18F9) -- the ROM's C2/0454 rule (owNmiOffFrames' *early).
    early = ct_nmi_wait_frames(owW) == (int)(owW / 346886L);
    if (getenv("CT_LOADCOST")) printf("loadwalk: world NMI at C2/23CC %s (%ld into its frame)\n",
                                      early ? "taken at once" : "at the next vblank", owW % 346886L);
    if (getenv("CT_LOADCOST")) printf("loadwalk: world %d -- %ld cycles, %d packet(s), cells %02X/%02X %02X/%02X\n",
                                      world, owW, owN, e3[0], e7[0], e3[1], e7[1]);
  } else {
    if (getenv("CT_LOADCOST")) printf("loadwalk: world %d -- NOT WALKED: %s\n", world, owWhy ? owWhy : "?");
    out->cpu = ct_lz_world_cost(rom, (size_t)romLen, world, &owN) + CT_OW_LOAD_REST + omen;
    c->hold = cpuFramesBegun(out->cpu);
    // Under the rule (NMI-on work never costs frames) the window's last frame is not the load's: C2/23CC turns
    // the NMI on (`LDA #81 / STA $4200`) and waits (C2/23CF JSR C2/046E -> C2/0346), and the first NMI's object
    // pass builds the tilemap (C2/0A5A / C2/0A8D), NMI-on work the rule holds. CT_OW_LOAD_REST was measured
    // without the rule, so it carries that frame.
    if (fieldRuleNmiOnHold() && c->hold > 0) c->hold--;
  }
  return early;
}

// What the ROM still runs after that point of the object pass: on a walked load C0/9DC3's arm (C0/5926), slot 1 and C2/8004
// (C0/56C8 / C0/56CF) and C0/2848's pass to C0/0B38 too.
long loadClockAfter(const CtLoadClock* c, long objects) {
  return c->objects - objects + (c->work > 0 ? c->walk.party + c->walk.pass + c->tile : 0);
}

void loadClockAddPost(CtLoadClock* c, long master) {
  c->work += cpuOfMaster(master);
  const int h = ct_nmi_wait_frames(c->work) - 1;
  loadLengthSound(cpuOfMaster(master), h - c->workHold);
  c->hold += h - c->workHold; c->workHold = h;
}

int loadClockEndIn(CtLoadClock* c, int frames) {
  if (frames < 1 || frames - c->hold > 3 || c->hold - frames > 3) return 0;
  c->hold = frames;
  return 1;
}
