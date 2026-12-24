// draw_list.h -- the field's draw list as the ROM's walk met it (C0/B2A5-B2C2), recorded where an object becomes OAM entries
// (C0/B309): what the OAM cannot say, whose each entry is. disasm/notes/object_list_above_oam.md.
//
// A recording: the walk, the gate and the copy (move.c CtAnimDrawPass) call it and read nothing back, and the drawers go on
// reading the OAM; the frame's sprite part takes each figure from here (frame.h CtFrameFigure). Outside the WRAM. The look-ahead's pass on a copy of the WRAM ends before the draw (ct_vm.c, gAheadSpec).
#ifndef CT_DRAW_LIST_H
#define CT_DRAW_LIST_H
#include <stdint.h>

typedef struct CtFieldDraw {
  int16_t obj;            // the field object (0-63)
  int16_t by;             // whose sheet its records show: the object that wrote them last, almost always itself; -1: nobody knows
  uint8_t frame, unit;    // ...that sheet's frame and the first entry's 16x16 unit of it; the next entries' follow
  uint8_t first, count;   // its OAM entries: 4, 8, 12 or 24 of them; 0 = refused (C0/B701 SEC), nothing on the screen
} CtFieldDraw;

enum { CT_FIELD_DRAWS = 64 };
typedef struct CtFieldDrawList {
  int n;                  // the objects walked, the first one in front inside its run
  CtFieldDraw e[CT_FIELD_DRAWS];
} CtFieldDrawList;

const CtFieldDrawList* CtFieldDraws(void);    // the last pass's

// The pass's calls, in its order. `r` is its WRAM.
void CtDrawListBegin(const uint8_t* r);
void CtDrawListPlaced(const uint8_t* r, CtFieldDraw d);   // right after the object's copy
void CtDrawListRefused(int obj);
void CtDrawListEnd(const uint8_t* r);
void CtDrawListClear(void);                   // the OAM is no longer that pass's: a scene's start, a snapshot
#endif
