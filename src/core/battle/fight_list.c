// fight_list.c -- see fight_list.h.
#include "fight_list.h"
#include "battle_oam_check.h"
#include <string.h>

enum { ENTRIES = 128, CLOUD_FIRST = 4, CLOUD_COUNT = 16 };   // (CD/2BFC's two MVPs: entries 4-111 to 20-127)

static CtFightDrawList s_built, s_shipped;
const CtFightDrawList* CtFightDraws(void) { return &s_shipped; }

int CtFightListEntry(const CtFightDrawList* l, int cmb, int kind, int slot, int at) {
  for (int i = 0; i < l->n; i++) {
    const CtFightDraw* d = &l->e[i];
    if (d->cmb == cmb && d->kind == kind && d->slot == slot) return at < d->count ? d->first + at : -1;
  }
  return -1;
}

void CtFightListBegin(void) { s_built.n = 0; }
void CtFightListLaid(int cmb, int kind, int slot, int cursor, int count) {
  const int first = cursor >> 2;
  if (first + count > ENTRIES) count = ENTRIES - first;      // (the cursor past the mirror: nothing is laid there)
  if (count <= 0 || s_built.n >= CT_FIGHT_DRAWS) return;
  s_built.e[s_built.n++] = (CtFightDraw){ (int8_t)cmb, (uint8_t)kind, (uint8_t)slot, (uint8_t)first, (uint8_t)count };
}
void CtFightListCloud(void) {
  CtFightDrawList was = s_built;
  s_built.n = 0;
  CtFightListLaid(-1, CT_BOAMTAG_CLOUD, 0, CLOUD_FIRST * 4, CLOUD_COUNT);   // (first: an older cloud, pushed back, is behind it)
  for (int i = 0; i < was.n; i++) {
    const CtFightDraw* d = &was.e[i];
    CtFightListLaid(d->cmb, d->kind, d->slot, (d->first + CLOUD_COUNT) * 4, d->count);
  }
}
void CtFightListShip(void) { s_shipped = s_built; }
