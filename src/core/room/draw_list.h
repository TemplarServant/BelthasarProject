// draw_list.h -- the field's draw list as the ROM's walk met it (C0/B2A5-B2C2), recorded where an object becomes OAM entries
// (C0/B309): what the OAM cannot say, whose each entry is. disasm/notes/object_list_above_oam.md.
//
// A recording: the walk, the gate and the copy (obj_draw.c CtAnimDrawPass) call it and read nothing back, and the drawers go on
// reading the OAM; the frame's sprite part takes each figure from here (frame.h CtFrameFigure), and the widescreen's sides
// ask it what the ROM draws (field_flow.c). Outside the WRAM. The look-ahead's pass on a copy of the WRAM ends before the
// draw (ct_vm.c, gAheadSpec).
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
int CtFieldDrawn(int obj);                    // does the ROM draw `obj`? Its copy was made in the last pass (0: refused, not walked, no pass yet)
// CT_DRAWLISTASK=1: once a field frame, the list's objects against the walk of the list page the WRAM `r` holds now (NULL: no list there).
void CtDrawListAskCheck(const uint8_t* r, int frame);

// The pass's calls, in its order. `r` is its WRAM.
void CtDrawListBegin(const uint8_t* r);
void CtDrawListPlaced(const uint8_t* r, CtFieldDraw d);   // right after the object's copy
void CtDrawListRefused(int obj);
void CtDrawListEnd(const uint8_t* r);
// Until the next pass the list is empty and says the ROM draws nobody. Wherever the list page $0E00-$0EFF is wiped: a scene's
// start and the menu's reload (C0/B204), a sequence's opening ($7E:3063), the cold reset (C0/000E); and a snapshot's load.
void CtDrawListClear(void);
#endif
