// fight_figures.h - a fight's figures as a list, made before anything is painted: one piece per OAM entry of the combatants, the
// numbers, the shadows, a program's cloud, the chooser's bracket and the hand, back to front (frame.h CtFramePieces). fight_figures.c
// makes it from the fight's page and host; battle_pieces.c paints it, and the mods read it (battle_hd.c, the widescreen's sides).
#ifndef CT_FIGHT_FIGURES_H
#define CT_FIGHT_FIGURES_H
#include <stdint.h>
#include "battle.h"
#include "frame.h"
#include "motion.h"

typedef struct CtFigureOwner { int key, x, y; } CtFigureOwner;   // a figure whose pieces move together (CtMotSprite's arguments)
typedef struct CtFightFigures {
  CtFramePieces pieces;
  int under;                     // the first so many stand under the arena's priority tiles; the cloud, the bracket and the hand do not
  int hasObjs; CtFrameObjs objs; // the entries as the NMI shipped them, which the pieces of CT_PIECE_SRC_OBJS point at
  int owners; CtFigureOwner owner[CT_MOT_MAXSPR];   // a piece's `owner` is CT_MOT_SPR + its place here, CT_MOT_FIXED: nobody's
} CtFightFigures;

enum { CT_FIG_CLOUD = 1, CT_FIG_BRACKET = 2, CT_FIG_HAND = 4, CT_FIG_MENU = CT_FIG_CLOUD | CT_FIG_BRACKET | CT_FIG_HAND };
typedef struct CtFightFiguresFrom {
  const uint8_t* cmbMem; const CtBattleHost* cmbHost;   // the combatants: as the NMI last uploaded them
  const uint8_t* mem; const CtBattleHost* host;         // the CT_FIG_* after them: as the fight has them now
  const uint8_t* fieldOam;       // the field's live page while its last OAM is still the one on the screen, else NULL
  int extras;                    // CT_FIG_*
  int noNumbers;                 // the defeat's hold shows none
  int priorities;                // the pieces carry their OBJ priorities (a picture with an arena; not the checks' bare shots)
} CtFightFiguresFrom;
void CtFightFiguresMake(CtFightFigures* to, const CtFightFiguresFrom* from);
// The effect sheet whose tile the OBJ name `name` shows, and its place there, 0-31 (fight_obj_vram.c). A name outside the
// effect's slots (0C0-17F), or a tile that is not the one a sheet put there: one of the two below.
enum { CT_OBJ_NO_EFFECT = -1, CT_OBJ_UNKNOWN = -2 };
int  CtBattleObjSheetOf(int name, int* place);
int  CtFightFiguresOwner(CtFightFigures* to, int key, int x, int y);   // a new owner's number for a piece
#endif
