// fight_list.h -- the fight's draw list as the compose met it (CF/E83A, from its sorted walk CF/E8B4-E923), recorded where
// a combatant's piece becomes OAM entries: whose each entry is, which the OAM cannot say.
// disasm/notes/object_list_above_oam.md sec. 8.
//
// A recording: the builder (battle_oam.c CtBattleOamBuild) and the image's keeper (battle_nmi.c battleOamBuildCheck) call it
// and read nothing back. Outside the WRAM. The field's is draw_list.h.
#ifndef CT_FIGHT_LIST_H
#define CT_FIGHT_LIST_H
#include <stdint.h>

// One run of entries: what a combatant lays with one pass of a copy loop, in the loop's order.
typedef struct CtFightDraw {
  int8_t cmb;             // the combatant (0-10; -1: a program's cloud, nobody's)
  uint8_t kind;           // battle_oam_check.h CT_BOAMTAG_*
  uint8_t slot;           // which of its runs of that kind: an effect object's row of the matrix `$A3DF` (0-7), an
                          //   afterimage's copy (0-3, the newest first); else 0
  uint8_t first, count;   // the entries: the n-th of the loop is first + n (a shadow takes four and shows one: count 1)
} CtFightDraw;

enum { CT_FIGHT_DRAWS = 128 };   // (the runs share no entry, so there are never more)
typedef struct CtFightDrawList {
  int n;
  CtFightDraw e[CT_FIGHT_DRAWS];
} CtFightDrawList;

// What a piece of the painter's is, in the list's words: the run (its kind follows from the piece's class,
// battle_pieces_cmp.h) and the place in it. The hand's and the bracket's are the menu's entries 0-3, which no build lays:
// `at` is the entry.
typedef struct CtFightKey { int8_t cmb; uint8_t slot, at; } CtFightKey;
const CtFightKey* CtBattlePieceKeys(void);   // fight_figures.c: the recorded pieces', indexed like CtFramePieces.e

// The list of the image the last OAM-shipping NMI sent (battle_oam_check.h CtBattleOamShipped's).
const CtFightDrawList* CtFightDraws(void);
// The entry of the n-th cell (`at`) of a run; -1: this list has none.
int CtFightListEntry(const CtFightDrawList* l, int cmb, int kind, int slot, int at);

// The recording, on the list of the image being built. A build that runs begins a new one; a frame without a build
// (`$A028` held) keeps the last, as the image does.
void CtFightListBegin(void);
void CtFightListLaid(int cmb, int kind, int slot, int cursor, int count);   // cursor: the byte offset from $0700
void CtFightListCloud(void);      // CD/2BFC: everything 16 entries back, the cloud on entries 4-19
void CtFightListShip(void);       // the NMI sent the image: its list is the shipped one
#endif
