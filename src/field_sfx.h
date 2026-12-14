// field_sfx.h - the sound effects the host posts (field_sfx.c): the field's own poster C0/1B90, the menu's stager C2/EB03
// and its throttle, the name-entry screen's and the in-game menu's posts, and the menu's small helpers that go with them
// (the scrollbar seeds, the equip candidates, the string slot). Private to the Belthasar program.
// disasm/notes/menu_sfx.md, naming_screen_sfx.md.
#ifndef CT_FIELD_SFX_H
#define CT_FIELD_SFX_H
#include <stdint.h>

typedef struct CtMenuRepeat { int prev, ctr, idx; } CtMenuRepeat;

extern int g_menuSfxPosts, g_menuSfxMoves;
extern int g_fieldSfxPosts;
extern int g_nameSfxPosts, g_nameSfxEvents, g_nameSfxSilent, g_nameSfxSeen;
extern int g_mnSfxPosts, g_mnSfxEvents, g_mnSfxSilent, g_mnSfxSeen;
extern char g_mnFormLine[256];
extern int g_strN, g_strRun, g_strKind, g_strX, g_strPer;
extern int g_strWait;
extern int g_cfgPhase, g_cfgNameN, g_cfgValN;

int fieldMenuSfx(uint8_t* m, uint8_t id);
void fieldSfxPost(uint8_t* m, uint32_t idAddr, const char* what);
int menuRepeatEdge(CtMenuRepeat* r, int held);
void fieldMenuSfxTick(uint8_t* m);
void nameSfx(uint8_t* m, uint8_t id, const char* what);
void nameSfxSilent(const char* what);
void menuSfx(uint8_t* m, uint8_t id, const char* what);
void menuEqSlideDp(uint8_t* m, int init, int climb);
void menuEqScrollbarSeed(uint8_t* m, int count);
void menuMemberScrollbar(uint8_t* m, int* sbTask);
void menuTechColumnSeeds(uint8_t* m);
void menuSfxSilent(const char* what);
int menuEqCandidates(uint8_t* m, int gearSlot, int charId, uint8_t* cand, uint8_t* cnt);
void menuStrF2F3(uint8_t* m, int id, int kind, int x, int per);
void fieldMenuSfxCmd19(uint8_t* m, uint8_t id, const char* what);
void fieldLoaderStereo(uint8_t* m);
int menuRuleNmiOnHold(void);
int fieldRuleNmiOnHold(void);
int fieldRuleIfast(void);

#endif
