// field_menuloop.h - field.c main()'s frame-loop blocks around the X menu (field_menuloop.c): the menu's sound count
// (CT_MENUSFX_COUNT), the walk script, the menu open's frames, a pending outcome, the menu close's frames and the
// menu's own frame. Moved out of field.c (docs/ROADMAP.md D8). Private to the Belthasar program; needs field_main.h.
#ifndef CT_FIELD_MENULOOP_H
#define CT_FIELD_MENULOOP_H
#include "field_main.h"   // FieldMain

void fieldMenuSfxCount(FieldMain* fm);
void fieldWalkScriptFrame(FieldMain* fm);
void fieldMenuOpenFrame(FieldMain* fm);
void fieldPendingFrame(FieldMain* fm);
void fieldMenuCloseFrame(FieldMain* fm);
void fieldMenuFrame(FieldMain* fm);

// field.c's, used here
extern int g_sndPaced;                 // a paced real-time host: the SPC runs one frame per displayed frame
void mtSnapshot(CtScene* vm, double px, double py, int pz, int pfac, MtSnap* o);
void menuShellPrelude(uint8_t* m, const char* who);
int menuExchBusy(void);
long loadSinkWall(int sp);
int hostSyncFree(void);
void fieldRingMenuOpen(int exch, int loader, int mb);
void fieldRingMenuExchChars(const uint8_t* s7, int ok);
void costSig(const char* what, int frame, int arg);
int costBiased(const char* cls, int frame, int v, int floor);
#endif
