// draw_list.h -- the field's draw list as the ROM's walk met it (C0/B2A5-B2C2), recorded where an object becomes OAM entries
// (C0/B309): what the OAM cannot say, whose each entry is. disasm/notes/object_list_above_oam.md.
//
// A recording: the walk, the gate and the copy (move.c CtAnimDrawPass) call it and read nothing back, and the drawers go on
// reading the OAM. Outside the WRAM. The look-ahead's pass on a copy of the WRAM ends before the draw (ct_vm.c, gAheadSpec).
#ifndef CT_DRAW_LIST_H
#define CT_DRAW_LIST_H
#include <stdint.h>

typedef struct CtFieldDraw {
  int16_t obj;            // the field object (0-63)
  uint8_t frame;          // its sheet's frame the records hold (0xFF: nobody knows)
  uint8_t first, count;   // its OAM entries: 4, 8, 12 or 24 of them; 0 = refused (C0/B701 SEC), nothing on the screen
} CtFieldDraw;

enum { CT_FIELD_DRAWS = 64 };
typedef struct CtFieldDrawList {
  int n;                  // the objects walked, the first one in front inside its run
  CtFieldDraw e[CT_FIELD_DRAWS];
} CtFieldDrawList;

const CtFieldDrawList* CtFieldDraws(void);    // the last pass's

// The pass's calls, in its order. `r` is its WRAM; `main` the address of the object's first entry ($0700 + 4 * entry).
void CtDrawListBegin(const uint8_t* r);
void CtDrawListPlaced(const uint8_t* r, int obj, int frame, int main, int count);   // right after the object's copy
void CtDrawListRefused(int obj);
void CtDrawListEnd(const uint8_t* r);
#endif
