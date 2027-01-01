// menu_sfx.h - the menus' sounds (menu_sfx.c): the stager C2/EB03 and its throttle, the name-entry screen's and the in-game menu's
// posts, and the menus' small helpers that go with them (the scrollbar seeds, the equip candidates, the string slot).
// disasm/notes/menu_sfx.md, naming_screen_sfx.md.
#ifndef CT_MENU_SFX_H
#define CT_MENU_SFX_H
#include <stdint.h>

extern int g_menuSfxPosts, g_menuSfxMoves;
extern int g_nameSfxPosts, g_nameSfxEvents, g_nameSfxSilent, g_nameSfxSeen;
extern int g_mnSfxPosts, g_mnSfxEvents, g_mnSfxSilent, g_mnSfxSeen;
extern char g_mnFormLine[256];
extern int g_strN, g_strRun, g_strKind, g_strX, g_strPer;
extern int g_strWait;
extern int g_cfgPhase, g_cfgNameN, g_cfgValN;

int fieldMenuSfx(uint8_t* m, uint8_t id);
void fieldMenuSfxTick(uint8_t* m);
void nameSfx(uint8_t* m, uint8_t id, const char* what);
void nameSfxSilent(const char* what);
void menuSfx(uint8_t* m, uint8_t id, const char* what);
void menuEqSlideDp(uint8_t* m, int init, int climb);
void menuEqScrollbarSeed(uint8_t* m, int count);
void menuMemberScrollbar(uint8_t* m, int* sbTask);
void menuTechColumnSeeds(uint8_t* m);
void menuSfxSilent(const char* what);
void menuPreludePosts(uint8_t* m);     // C2/8096: the five commands of the menu's open
int menuEqCandidates(uint8_t* m, int gearSlot, int charId, uint8_t* cand, uint8_t* cnt);
void menuStrF2F3(uint8_t* m, int id, int kind, int x, int per);
void fieldMenuSfxCmd19(uint8_t* m, uint8_t id, const char* what);
void fieldLoaderStereo(uint8_t* m);

#endif
