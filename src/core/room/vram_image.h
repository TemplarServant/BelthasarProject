// vram_image.h - the room's VRAM as the port holds it (vram_image.c), and which of its words are known: written by something the port
// follows since another program had the memory. The picture takes the known ones from here.
#ifndef CT_VRAM_IMAGE_H
#define CT_VRAM_IMAGE_H
#include <stdint.h>
#include "frame.h"   // CT_VRAM_BG3_CHARS, CT_BG3_CHAR_WORDS

extern uint16_t g_fieldVram[0x8000];
extern int g_ringForeign;
extern int g_fieldVramFillPending;
void fieldRingForget(void);
void fieldRingSpan(int lo, int hi, int known);
void fieldRingMenuExchChars(const uint8_t* s7, int ok);
void fieldRingForgetRect(const uint8_t* pg, int x0, int y0, int x1, int y1);
extern int   g_seedVramKnown;          // (CT_SEED_VRAM_KNOWN)
extern uint8_t g_lowKnown[0x1000];
extern uint8_t g_bg3CharKnown[CT_BG3_CHAR_WORDS];
void fieldLowKnown(int lo, int n, int known);
void fieldCharsKnown(int known);                  // both character ranges, $1000-$1FFF and $5000-$5FFF
extern int g_bg3Plane;                                 // 1 while the compose draws BG3 from the VRAM image
// ---- shared with field_caption.c ----
extern uint8_t g_ringKnown[0x1800];      // the VRAM words the field's image knows
#define RING_WORD(vram) ((vram) - 0x6000)   // ...a word's place in it, by its VRAM address
#endif
