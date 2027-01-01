// battle_draw.h - the battle's picture (src/render/battle_draw.c), as the host (field.c) calls it on the frames a fight is on
// screen. Each drawer paints over the picture the host composed, through field_canvas.h. Private to the Belthasar program.
#ifndef CT_BATTLE_DRAW_H
#define CT_BATTLE_DRAW_H
#include <stddef.h>
#include <stdint.h>
#include "battle.h"
#include "field_canvas.h"
#include "frame.h"

// ---- The drawers ----
void CtBattleHudRender(uint8_t* fb, const uint8_t* mem, const uint8_t* vram);          // the HUD strip, from its VRAM image
// The sprite painters RECORD their OAM entries into a piece list (frame.h CtFramePieces), which battle_pieces.c draws.
void battleCombatantsRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h);   // the ROM's OAM order (CF/E83F)
void battleBracketRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h);
void battleTargetCursorRender(CtFramePieces* fp, const uint8_t* mem, const CtBattleHost* h);
void battleFxCloudRender(CtFramePieces* fp, const CtBattleHost* h);
void battleResultsRender(uint8_t* fb, const CtBattleHost* h, const uint8_t* font, const uint8_t* rom, long romLen);
void battleMosaicApply(uint8_t* fb, int W, int vx, const uint8_t* above, uint8_t* pre, const uint8_t* size, const int16_t* src);
void battleMosaicArenaRows(const uint8_t* band);
void battleMosaicTop(uint8_t* top, int n, int W, int vx);

// ---- The fight's OBJ characters over the field's VRAM (C0/0918's save and the return) ----
void battleObjVramEnter(void);
void battleObjVramLeave(void);

void battleHudSeedName7E(uint8_t* s7, int id, const char* nm);
int pcStanceIdx(int charId, int facing);

// ---- Self-checks the headless modes print ----
int ctAnimengSelfcheck(void);
int ctEnemyStageSelfcheck(void);

// ---- State the host sets or reads around the drawers ----
extern const uint8_t* g_bFieldOam;      // the field's OAM the fight's picture draws under it (NULL: none this frame)
extern int g_bNoPopups;                 // the defeat's hold draws no popup
extern uint8_t g_bMosSize[CAMH];        // the flee mosaic per row (CtBattleLinesFill): block size, source row, on
extern int16_t g_bMosSrc[CAMH];
extern int g_bMosOn;
extern uint8_t g_bMosArenaSize[CAMH];   // ...and for an arena drawn on the HUD band's rows (battleMosaicArenaRows)
extern int16_t g_bMosArenaSrc[CAMH];
extern uint8_t g_bMosWideLast[];           // ...the wide arena's last picture row under it, before the effect layer
extern char g_bhudShotBand[32];         // the iris band measured on the live compose (CT_BATTLESHOT_FIELD)
extern CtBattleHost g_bOamHost;         // the host's copy the OAM pass draws from, and the strip's image as last shown
extern uint8_t g_bStripShown[sizeof ((CtBattleHost*)0)->stripVram];
extern int g_bStripOn;
extern int g_fieldVramReal;             // 0: a WRAM seed with no VRAM (CT_SEED_VRAM) -- the image is not the cartridge's

// A combatant's art reach from its foot (battle_stance.md ADDENDUM 8, A8.1's table): anchor = footScreen + extent.
#define CT_EXT_GATO_X   (-32)
#define CT_EXT_GATO_Y   (-48)
#define CT_EXT_HETAKE_X (-16)
#define CT_EXT_HETAKE_Y (-28)

#endif
