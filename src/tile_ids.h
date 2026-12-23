// tile_ids.h -- which picture of the ROM each character of the field's map is (docs/DECOUPLING_PLAN.md, P6 step 8;
// disasm/notes/field_tile_ids.md). An id names a character of a graphics packet ($F6:2220's table): the packet and the
// place in it. It belongs to the character, not to the cell: whatever puts a word in a cell (the map, a script's copy, a
// door, a word the tilemap kept), the cell's art is its character's, and only a DMA over the character changes that.
#ifndef CT_TILE_IDS_H
#define CT_TILE_IDS_H
#include <stdint.h>

#define CT_TILE_NONE (-1)                          // nobody knows
#define CT_TILE_ID(packet, place) ((int32_t)(packet) << 12 | (place))
#define CT_TILE_PACKET(id) ((id) >> 12)
#define CT_TILE_PLACE(id)  ((id) & 0xFFF)

typedef struct CtTileIds {
  int32_t bg12[768];                               // BG1 / BG2's characters 256-1023 (VRAM $2000-$4FFF)
  int32_t bg3[256];                                // BG3's (VRAM $5000-$57FF)
  uint8_t dma[768];                                // 1 = a DMA wrote it since the load
  int set12, set3;                                 // whose metatiles the map's are: the tileset, BG3's packet; -1 = none
  int anim[2];                                     // the packets at $7F:6000 and $7F:7000 (FD/E022's pictures), -1 = none
  int animN[2];                                    // ...and how many characters each holds
} CtTileIds;

// The ids as the location's load leaves VRAM (C0/0960, C0/6DCF). `rec` = the location's 14 bytes.
void CtTileIdsLoad(CtTileIds* t, const uint8_t* rec);
// `bytes` DMA'd to VRAM word `vramWord`: from $7F:src when that is a picture of the animated tiles, else (src < 0) nobody's.
void CtTileIdsDma(CtTileIds* t, int vramWord, int bytes, int src);
#endif
