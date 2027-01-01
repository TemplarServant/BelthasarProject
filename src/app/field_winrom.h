// field_winrom.h - the field window from the ROM (field_winrom.c; textbox.md): the saved colour v = $2991 & 7, C0/6E5C's
// tiles, C0/29F7's ten map rows (and C0/2B78's), and the field NMI's two map uploads (C0/EA92's $47 bits). Private to
// the Belthasar program.
#ifndef CT_FIELD_WINROM_H
#define CT_FIELD_WINROM_H
#include <stdint.h>
#include "window_map.h"

extern uint8_t g_winRom[256 * 80 * 3];     // the window's picture in the saved colour
extern int g_winRomColour;                 // the colour it was built in (-1 = none)
void fieldWindowFromRom(const uint8_t* s); // the window's tiles, map and attributes -> g_winRom, tbWinPx

#endif
