// obj_limits.h -- the PPU's sprite limits of one line, for every picture backend.
//
// The SNES draws at most 32 sprites a line and fetches at most 34 of their 8-pixel slivers (snes/ppu.c
// ppu_evaluateSprites): past that, pieces of a big figure go missing for a frame. That is the vanilla picture. The mod "No
// sprite limits" (settings.h noSpriteLimits) draws them all; the picture's part alone -- the engine's OAM does not change.
#ifndef CT_OBJ_LIMITS_H
#define CT_OBJ_LIMITS_H

#define CT_OBJ_LINE    32              // the PPU's sprites a line (range over)
#define CT_OBJ_SLIVERS 34              // ... and their 8-pixel slivers (time over)
#define CT_OBJ_ALL     128             // OAM's entries: what a line can hold with no limit

extern int g_objNoLimits;              // the mod; 0 (the default, and always headless) = the PPU's limits
static inline int CtObjLineMax(void)    { return g_objNoLimits ? CT_OBJ_ALL : CT_OBJ_LINE; }
static inline int CtObjSliverMax(void)  { return g_objNoLimits ? 0x7FFFFFFF : CT_OBJ_SLIVERS; }
#endif
