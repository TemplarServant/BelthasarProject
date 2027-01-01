// window_map.h - the text window's two tilemaps (window_map.c): its frame's rows and its text's.
#ifndef CT_WINDOW_MAP_H
#define CT_WINDOW_MAP_H
#include <stdint.h>

void fieldWin29F7(uint16_t* map);          // C0/29F7's 320 words, write for write
void fieldWin2B78(uint16_t* map);          // C0/2B78's
void fieldWinMapUpload(uint8_t* s, int text);   // the NMI's map upload (bit 0: C0/6EB0; text: the other)
#endif
