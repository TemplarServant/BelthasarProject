// field_bpieces_oam.h - the fight's sprite pieces take their tiles and colours from the OAM the NMI shipped
// (docs/DECOUPLING_PLAN.md "The battle's sprites", P3; disasm/notes/battle_oam_build.md sec. 8). Port-only.
#ifndef CT_FIELD_BPIECES_OAM_H
#define CT_FIELD_BPIECES_OAM_H
#include <stdint.h>
#include "frame.h"
#include "battle.h"
#include "battle_oam_check.h"

// The OBJ VRAM word `a` as the fight's sprites read it: the fight's image (fight_obj_vram.c g_bObjVram, `obj`) below word
// $1800, the field's image (the boot's sheet CC/E1B0 at $1800) above it.
uint16_t CtBattleObjVramWord(const uint16_t* obj, int a);
// The 4bpp colour index of OBJ name `n` (9 bits: the second table at word $1000), pixel (x, y) of its 8x8.
int CtBattleObjPix(const uint16_t* obj, int n, int x, int y);

// One OAM entry as the PPU reads it: entries 4-127 from the shipped image ($0700-$091F, `img`), entries 0-3 from the
// host's latch of the menu's hand / bracket (the port keeps them there). `cls` is the pieces check's class
// (battle_pieces_cmp.h CT_BPCLS_*) of what laid it. Returns 0 when the entry is not on (a menu entry nobody wrote).
typedef struct { int x, y, name, attr, size, cls, cmb; } CtBattleOamEnt;
int CtBattleOamEntryAt(const CtBattleHost* live, const uint8_t* img, const uint8_t* tags, int e, CtBattleOamEnt* out);
int CtBattleOamTagClass(uint8_t tag);

// The source switch: publishes the shipped OAM as the fight's sprite part `fo` (frame.h CtFrameObjs: the entries, tilePx
// from the fight's OBJ VRAM image, pal from the shipped CGRAM's OBJ rows), and points each OBJ piece the painter recorded
// at its entry there, the one the fight's list names (fight_list.h) for its combatant, kind and place in the run
// (CT_PIECE_SRC_OBJS; its place in the list, its OBJ priority context, its owner and the SNAP / STAMP
// marks around it stay): the piece is drawn with the entry's tiles, colours, palette and priority. A piece
// the list does not name, or of a class the OAM path does not draw (field_bpieces_oam.c), keeps the painter's
// pixels. `pcls` = the painter's class of each piece (CtBattlePieceClasses); `shown` = the host the painter drew the
// combatants from. Returns the pieces switched (0: `fo` not filled); *kept = the OBJ pieces left the painter's (NULL: not
// wanted). CT_BATTLE_PIECES_SRC=painter turns the switch off (a measurement switch: the painter's pieces, as before).
int CtBattlePiecesFromOam(CtFramePieces* fp, CtFrameObjs* fo, const uint8_t* pcls, const CtBattleHost* live,
                          const CtBattleOamShip* ship, const CtBattleHost* shown, int* kept);
int CtBattlePiecesSrcOam(void);
#endif
