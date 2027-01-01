// fight_figures_priv.h -- what the files that make a fight's list of figures share and nothing else reads.
#ifndef CT_FIGHT_FIGURES_PRIV_H
#define CT_FIGHT_FIGURES_PRIV_H
#include <stdint.h>
#include "battle.h"
#include "tables/animeng_e3_pc.h"
#include "tables/animeng_sheet_pc.h"
#include "fight_figures.h"

// ---- Battle entry stance (disasm/notes/battle_stance.md part 2) ----
// The battle builds its own OAM $7E0700 of combatant sprites (the boot clears the field object arrays, C1:CE04),
// drawn here over the field BG and under the HUD strip. A dead combatant is not drawn ($AF02[slot] == 0xFF, writer
// C1:B2C3; dead flag block+0x1D bit 7, C1/ED04).
// CT_BATTLE_COMBAT_LIVE_F: the frames after the module boot at which the HUD and stance have settled.
#define CT_BATTLE_COMBAT_LIVE_F 82
// A combatant the walk is not at (g_bDrawOnly, -1: everyone is drawn).
#define BATTLE_ZSKIP(cmb) (g_bDrawOnly >= 0 && (cmb) != (g_bDrawOnly))
#define BPCLS_CALL(c, call) do { const int k_ = g_bPieceCls; g_bPieceCls = (c); call; g_bPieceCls = k_; } while (0)
// ...and where the figure really is, which the entry's bytes do not say: the compose's sums before the cut (CF/EB4F-EB7F,
// CF/EF42-EF8A). A cell over the picture's top (Y under FFF0) stands on a line of its low byte with X bit 8 set, out of the
// screen's columns; the widescreen's sides show those, so they place a piece by the sums (field_bcompose.c battleSideSprites).
typedef struct CtFigurePlace { int on; int16_t x, y; } CtFigurePlace;
// Per-charId PC pose-engine binding: E3 records, sheet and the internal gather-buffer base vt0 (charId 0 Crono /
// 1 Marle / 2 Lucca / 4 Frog; battle_3pc_lucca_frog.md sec. 1.1). vt0 is a self-contained buffer index (each blit
// re-gathers), not the real per-combatant VRAM slot. Unknown charId -> 0.
typedef struct { const CtAnimengPcRec* e3; int e3n; const CtAnimengPcSheetTile* sheet; int sheetn; int vt0; } CtPcPoseBind;
// ENEMY_BLOCK slot->WRAM offset (battle.c's own macro, mirrored here for the render side -- ROM CC/4700
// staging, FD/B438: $5FAD + slot*0x80; battle_scenario2.md T4.1).
#define CT_ENEMY_BLOCK(slot) (0x5FADu + (unsigned)(slot) * 0x80u)
// The Hetake is drawn by the generic enemy renderer (battleEnemyGenRender / battleDissolveRender's generic branch): its
// idle walk publishes poses 00 / 01 / 02 / 07 into $9907 (C1:1C69) like every other enemy's, and the generic chain
// (E4:F600 -> the E3 record -> the LZ sheet, the published pose, the live foot + $A4A4/$A4AF) is what the cartridge
// draws for any id (tools/enemy_cells_cmp.py).

// General enemy idle render (battle_facing_engine.md sec. 5), for every staged enemy id without a dedicated
// renderer: the published pose -> the E3 record -> tiles from the enemy's CT-LZ ROM sheet (battle_sheet_decomp.md) ->
// blit at the live foot with the ROM palette E4:0000 + rec[+2]*24. A cell word names a sheet tile in 11 bits
// (C1/1D4A), so a sheet may hold 0x800 tiles = 0x10000 bytes. battle_enemy_cells.md, Host drawing notes.
typedef struct CtEnemySheet { int id; int nbytes; uint8_t px[0x10000]; } CtEnemySheet;

// fight_figures.c
extern int g_recPrio, g_recPal, g_recOwn, g_recPriorities;
extern CtFightFigures* g_recOwners;
extern int g_bPieceCls;
extern int g_bDrawOnly;
extern int g_bRunSlot, g_bRunAt;
void bpFigure(CtFramePieces* fp, int sheet, int frame, int unit);
extern CtFigurePlace g_bAt;
void bpBegin(CtFramePieces* fp, int x, int y, int size, int order, int hf, int vf, const uint16_t* palw);
void bpPix(int x, int y, int v);
void bpEnd(void);
const uint16_t* battleFlashPalFor(const CtBattleHost* h, int idx);
void battleEnemyPalTail(const CtBattleHost* h, int cmb, uint16_t* pal);
const uint16_t* battleFleeObjPal(const CtBattleHost* h, int cmb, const uint16_t* src, uint16_t* tmp);
int battleHopX(const CtBattleHost* h, int cmb);
int battleHopY(const CtBattleHost* h, int cmb);
// fight_members.c
void battleStatusIconRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h, int cmb, int footX, int footY);
void battleStanceRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h);
void battleBlitCell(CtFramePieces* fp, const uint8_t (*tiles)[32], int ntile, int tile, int bx, int by, const uint16_t* palw, int hf, int vf);
const CtAnimengPcRec* ctAnimengPcRec(const CtAnimengPcRec* t, int n, int idx);
const uint8_t* ctAnimengPcSheet(const CtAnimengPcSheetTile* s, int n, int src);
void ctAnimengPcGather(const CtAnimengPcRec* r, const CtAnimengPcSheetTile* sheet, int nsheet, int vt0, uint8_t win[0x40][32]);
int ctPcPoseBind(int charId, CtPcPoseBind* b);
void battleBlitCellEB60(CtFramePieces* fp, const uint8_t (*tiles)[32], int ntile, int tile, int X, int Y, const uint16_t* palw);
// fight_enemies.c
void battleEnemyLiveDelta(const uint8_t* mem, const CtBattleHost* h, int slot, int* dx, int* dy);
extern int g_bTrailMode;
uint8_t ctAnimengRev8(uint8_t b);
extern CtEnemySheet ctEnemyShCache[8];
extern const uint8_t* g_bEnemyMem;
const uint8_t* battleEnemySheetTile(int slot, int id, int src);
void battleEnemyGenRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h);
// fight_sprites_fx.c
void battleDissolveRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h);
extern int g_bNoPopups;
void battleFxPopupRender(CtFramePieces* fp, const CtBattleHost* h, int i);
void battleFxObjRender(CtFramePieces* fp, const CtBattleHost* h, int cmb, int bit);
void battleFxCloudRender(CtFramePieces* fp, const CtBattleHost* h);
// fight_obj_vram.c
extern uint16_t g_bObjVram[0x1800];
extern uint8_t g_bObjVramDirty[0x1800];
extern int g_bObjVramOn;
extern int16_t g_bObjPoseUp[11];
#endif
