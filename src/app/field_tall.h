// field_tall.h - the field's extra lines and widescreen sides (field_tall.c, mods: settings.h CT_WIDE_DISPLAY,
// docs/ROADMAP.md R2-R6): which pictures get the taller picture's bands, the bands' rows from the map, the world and the
// stages, the boxes and sprites past the view, and the wide picture's sides.
// Private to the Belthasar program; needs field_main.h (FieldMain) before it.
#ifndef CT_FIELD_TALL_H
#define CT_FIELD_TALL_H
#include "field_hd.h"
#include "field_host.h"   // FIELD_WMAX
#include "field_main.h"   // FieldMain

int fieldTallOn(const FieldMain* fm);
int tallNoBattle(void);
int fieldTallBattle(const FieldMain* fm);
int fieldTallPresented(const FieldMain* fm);
int fieldTallViewYOf(const FieldMain* fm, int H);
int fieldTallBright(const CtFrameScreen* s);
int fieldTallShown(const FieldMain* fm);
int tallNoBox(void);
int tallNoWorld(void);
void fieldTallBoxPlace(FieldMain* fm, uint8_t* shown, int w, int band);
int fieldTallWorldOn(const FieldMain* fm);
int fieldTallStageRows(const uint8_t* shown, int w);
int fieldTallWorldRows(const CtFrameWorld* fr, const uint8_t* shown);
int fieldTallViewY(const Field* f, int H, int camy);
void fieldTallSprites(FieldMain* fm, const CtFrameMap* map, const CtFrameWindows* fw, int w, int vy, int side);
extern CtHdLines g_tallLines[2];           // the lines above the view and below it, with the objects they show
void fieldTallObjsFill(FieldMain* fm, const CtFrameMap* map, int w);
const CtFrameSheetObjs* fieldTallObjs(int side);          // 0 above the view, 1 below
int fieldTallRows(FieldMain* fm, const CtFrameMap* map, const CtFrameWindows* fw, const uint8_t* shown, int w);
void fieldWideSides(FieldMain* fm, const CtFrameMap* map, const CtFrameWindows* fw, uint8_t* cover);

// the host's, used here
extern uint8_t* g_tallPic;                 // the taller picture this frame, and its size and the view's row in it
extern size_t g_tallN;
extern int g_tallW, g_tallH, g_tallVy;
extern uint8_t g_tallPal[CT_MOT_W * 448];  // per extra-line pixel: the OBJ palette on top (0xFF = the map)
extern uint8_t g_tallCov[CT_MOT_W * 448];  // a fight's: the arena's layer under each pixel
extern uint8_t g_tallMap[CT_MOT_W * 448];  // 1 where it is the room's map
extern uint8_t g_seqTall[FIELD_WMAX * CAMH * 3];   // a stage's extra lines in the taller picture
extern int g_seqTallW, g_seqTallTop, g_seqTallBottom;
int wideWipeEdge(int e, int w);
int tallNoFx(void);
#endif
