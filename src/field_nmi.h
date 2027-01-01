// field_nmi.h - the last of field.c main()'s frame-loop blocks (field_nmi.c): the sprites' order and gather, a location
// change, the event poll, the decision and walk pipe frames, and the fight's and the field's NMI frames. Moved out of
// field.c (docs/ROADMAP.md D8). Private to the Belthasar program; needs field_main.h (FieldMain) before it.
#ifndef CT_FIELD_NMI_H
#define CT_FIELD_NMI_H
#include "field_main.h"   // FieldMain

void fieldSpriteOrder(FieldMain* fm);
void fieldLocChangeFrame(FieldMain* fm, int lc, int lx, int ly, int lf, int lst);
void fieldLeadAnimFrame(FieldMain* fm);
void fieldSpriteOwnersFill(FieldMain* fm);
void fieldSpriteOwners(FieldMain* fm);
void fieldNmiObjs(FieldMain* fm);
void fieldNmiObjsLoad(FieldMain* fm);
void fieldLeadPrioTrace(const FieldMain* fm, int pv, int occl, int vis);
void fieldPollEvents(FieldMain* fm);
void fieldDecisionFrame(FieldMain* fm);
void fieldWalkPipeFrame(FieldMain* fm);
void fieldBattleNmiFrame(FieldMain* fm);
void fieldNmiFrame(FieldMain* fm);

// field.c's, used here
extern int g_padUsed;                  // a controller moved since the last key or touch
void hostCursorEvent(const SDL_Event* e);
#endif
