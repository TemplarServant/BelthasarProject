// field_canvas.h - the surface the host's compositor (field.c) offers the drawers that live in their own files: the
// picture's size, the plot every sprite pixel goes through, the per-pixel records a plot keeps (who owns the pixel, its
// OBJ palette and priority) and the field's VRAM image. Private to the Belthasar program; the engine does not include it.
#ifndef CT_FIELD_CANVAS_H
#define CT_FIELD_CANVAS_H
#include <stdint.h>
#include "motion.h"

// The SNES picture the compositors draw: 256 x 224.
#define CAMW 256
#define CAMH 224

/* The battle results/message window's two anchors -- the HDMA band presets put it on the side the HUD
   strip is not on (preset $13: window renderY 8..31 + strip 160..207; preset $12: strip 8..55 + window
   renderY 184..207). See battleResultsRender + disasm/notes/battle_hud_strip_position.md. */
#define CT_BRESULT_Y_TOP     8
#define CT_BRESULT_Y_BOTTOM  184
#define CT_BRESULT_H         24   // the cnt=$18 of the preset's second ch0/ch4/ch5 entry

// The battle windows' side is the layout installed now, $CA22 (1 = the strip at the bottom): D1/F1DF latches the boot's
// `$EC = ($2989 & 2) >> 1` into it, and the NMI's Y toggle CD/092F-0972 flips $CA21, which D1/FE4C copies into $CA22 as
// it installs the other preset (CE/EE6E): the picture follows the tables, not the battle's flags byte.
static inline int battleWindowsBottom(const uint8_t* mem) { return mem[0xCA22] & 1; }

// One pixel of the picture being composed (its width is the compositor's: 256, or wider under the widescreen mod). It
// honours the OBJ line limits of the cell opened by battleObjCellBegin, mixes a battle sprite's pixel with the sub screen
// when the scene's colour math asks, and stamps the per-pixel records below.
void plot(uint8_t* fb, int x, int y, int r, int g, int b);

// What the next plots are, set by the drawer around its plots:
extern uint8_t* g_bObjPalMask;       // the OBJ palette on top per pixel while a colour pass is on (0xFF: no sprite's); NULL = not kept
extern int g_bObjPalCur;            // the OBJ palette (attribute bits 1-3) of the sprite being plotted; -1 = not a sprite
extern int g_bObjSubPrio;           // its OBJ priority (attribute bits 4-5); -1 = not a battle sprite
extern uint8_t* g_bObjPrioMask;     // when set: the OBJ priority on top, per pixel of a fight's picture
extern CtMotFrame* g_mot;           // the picture's owners while a compositor draws (motion.h); NULL = not recorded
extern int g_motOwn;                // the owner plot() stamps: the object being drawn
extern uint8_t g_bBoxRow[CAMH];     // the view's rows the battle's screen-fixed boxes drew, whole

// The PPU's per-line OBJ limits in a fight: every OAM entry the painter recorded is opened and closed through these (the
// listing walk and the drawing walk are the pieces' backend's, battle_pieces.c; see the comment in field.c).
extern const uint8_t* g_bCellKeep;   // (between Begin and End: per row of the entry, the 8-pixel slivers drawn; NULL: all)
int battleObjCellBegin(int x, int y, int size);   // 0 = listing walk: draw nothing
void battleObjCellEnd(void);
extern int g_bCellMode;                           // 0 = off, 1 = the listing walk, 2 = the drawing walk
extern int g_bCellN, g_bCellSeq;                  // the entries listed, and the drawing walk's next one
void battleObjCellLimits(void);                   // the slivers each listed entry keeps, line by line

// The bottom lines drawn (a mod, settings.h fillBottomLines): the Y offset of the screen-fixed box being drawn.
extern int g_overscanCutBottom;
extern CtMotFrame g_motBuf[2];
extern int g_motIdx;
extern int g_motViewX;
extern int g_fillBoxOn;
extern int g_fillBoxDy;

// The field's VRAM image (word-addressed) and what is known of it.
extern uint16_t g_fieldVram[0x8000];
void fieldLowKnown(int lo, int n, int known);     // words lo..lo+n-1 of the image: (not) known
void fieldCharsKnown(int known);                  // both character ranges, $1000-$1FFF and $5000-$5FFF
int fieldPrioLayer(int pv);

extern const uint8_t* menuFont;     // CT_ASSET_MENUFONT: raw 2bpp, tile = char code

#endif
