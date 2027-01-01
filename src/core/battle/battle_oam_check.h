// battle_oam_check.h - the fight's OAM as the port builds it (disasm/notes/battle_oam_build.md secs. 5, 7 and 8): what
// laid each entry, and the image the last OAM-shipping NMI sent. The picture reads them (the sprites' tiles and colours,
// field_bpieces_oam.c) and so do the checks; the game's logic reads none of it.
#ifndef CT_BATTLE_OAM_CHECK_H
#define CT_BATTLE_OAM_CHECK_H
#include <stdint.h>
#include "battle.h"

// What laid each OAM entry: kind in the low nibble, the combatant above (the builder's tag; the check's bookkeeping).
enum { CT_BOAMTAG_NONE = 0, CT_BOAMTAG_CELL = 1, CT_BOAMTAG_NUMBER = 2, CT_BOAMTAG_ICON = 3, CT_BOAMTAG_FX = 4,
       CT_BOAMTAG_SHADOW = 5, CT_BOAMTAG_TRAIL = 6, CT_BOAMTAG_CLOUD = 7 };
const uint8_t* CtBattleOamBuildTags(void);       // battle_oam.c: the last build's tag per entry (128)

// battle.c: the image the last OAM-shipping NMI sent (0x220 bytes, $0700-$091F) and its tags; returns the battle frame
// of the compose it holds, or -1 when there is none (no fight, or no NMI has shipped one yet). `live` is the running
// fight's own host, known by its address: a copy of it has no image.
typedef struct CtBattleOamShip { int f; const uint8_t *img, *tags; } CtBattleOamShip;
CtBattleOamShip CtBattleOamShipped(const CtBattleHost* live);
#endif
