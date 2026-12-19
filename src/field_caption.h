// field_caption.h - the caption plane (field_caption.c; disasm/notes/field_caption_plane.md): BG3 from the VRAM image
// that the endings' staff roll (ops 0x2A / 0x2B / 0x32) and the font upload (op 0x29) write. Private to Belthasar.
#ifndef CT_FIELD_CAPTION_H
#define CT_FIELD_CAPTION_H
#include <stdint.h>
#include "fieldnative.h"
#include "frame.h"        // CtFramePalette, CtFrameCaption

extern int g_bg3Plane;                                 // 1 while the compose draws BG3 from the VRAM image
// The field's VRAM sink: `bytes` of src stored at VRAM word `word` (the image, and what it shows of the caption plane).
void fieldVramSink(int word, const uint8_t* src, int bytes);
extern CtFrameCaption g_frameCaption;                 // this frame's caption plane (frame.h): fieldBg3PlaneFrame fills it
// One screen row of BG3 from the VRAM image at priority pr into fb row y (BG3 line cap->vofs + y, scroll cap->hofs);
// covRow limits it to the bake's backdrop (NULL = every pixel).
void fieldBg3PlaneRow(uint8_t* fb, int y, int pr, const CtFrameCaption* cap, const CtFramePalette* pal,
                      const uint8_t* covRow, int covW, int covX0);
// The caption plane's whole picture for the native frames between.
void fieldCaptionPlaneImage(const CtFrameCaption* cap, const CtFramePalette* pal, CtFieldNativeFx* fx);

#endif
