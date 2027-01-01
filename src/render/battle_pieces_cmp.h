// battle_pieces_cmp.h - a CHECK, not the picture (disasm/notes/battle_oam_build.md sec. 7): the fight's sprite layer drawn
// from the OAM the port builds (battle_oam.c, the ROM's CE/F066 + CF/E83A on the compose's copy) through the port's OBJ
// VRAM image and its shipped CGRAM, laid pixel for pixel against the pieces the list holds (fight_figures.c). The
// game reads none of it. CT_BATTLE_PIECESCMP=1 prints one line a fight picture (field_bpieces_cmp.c);
// tools/battle_pieces_cmp.py tallies them.
#ifndef CT_BATTLE_PIECES_CMP_H
#define CT_BATTLE_PIECES_CMP_H
#include <stdint.h>
#include "frame.h"
#include "battle.h"
#include "battle_oam_check.h"

// fight_figures.c: the class of each recorded piece (CT_BPCLS_*), indexed like CtFramePieces.e; and the OBJ
// VRAM image the painter reads (words $0000-$17FF; NULL when it is not the cartridge's: CT_BATTLE_OBJVRAM=0, a seed).
enum { CT_BPCLS_NONE = 0, CT_BPCLS_PC = 1, CT_BPCLS_ENEMY = 2, CT_BPCLS_DISSOLVE = 3, CT_BPCLS_ICON = 4, CT_BPCLS_FX = 5,
       CT_BPCLS_POPUP = 6, CT_BPCLS_SHADOW = 7, CT_BPCLS_TRAIL = 8, CT_BPCLS_CLOUD = 9, CT_BPCLS_BRACKET = 10,
       CT_BPCLS_HAND = 11, CT_BPCLS_N = 12 };
const uint8_t* CtBattlePieceClasses(void);
const uint16_t* CtBattleObjVramImage(void);

// field_bpieces_cmp.c: the check itself, on one fight picture's recorded list (`fp`, the painter's) and the list the
// picture draws (`drawn`: the switch's, field_bpieces_oam.c; `switched` / `kept` its counts).
void CtBattlePiecesCmp(const CtFramePieces* fp, const CtFramePieces* drawn, int switched, int kept, const CtBattleHost* live,
                       const CtBattleOamShip* ship, const CtBattleHost* shown);
int CtBattlePiecesCmpOn(void);
#endif
