// field_menu_save.h - the room under a menu (field_menu_save.c): what it puts away as one opens (C0/011B) and how it comes back
// (C0/01A5, C0/1A03, C0/286C).
#ifndef CT_FIELD_MENU_SAVE_H
#define CT_FIELD_MENU_SAVE_H
#include <stdint.h>
#include "ct_vm.h"

int  fieldMenuMayOpen(const uint8_t* wr, CtScene* vm);                       // C0/192F: the party may be asked about now
void fieldMenuStash(uint8_t* wr, int tileX, int tileY, int facing);          // C0/0129-01A4

typedef struct {
  int loc, cols, rows;                // the location, its collision plane
  int frameNo;
  const uint8_t* hand;                // the menu font's pointing hand
  const uint8_t* before;              // who the three were as the menu opened (a printed line)
  void* ctx;
  void (*characters)(void* ctx);      // the picture takes the room's BG characters again
  void (*tilemaps)(void* ctx);        //   ...and the tilemaps, for the camera just set
} CtFieldMenuReturn;
// 1: the text colours were put back too, the window wants its picture again. *slot1: what the location's own script took.
int  fieldMenuReturn(CtWram* wram, CtScene* vm, const CtFieldMenuReturn* ask, long* slot1, const char** slot1Why);
int  fieldMenuReloadFrames(uint8_t* wr, int caller, long slot1, const char* slot1Why, int frameNo);   // the black frames of it

#endif
