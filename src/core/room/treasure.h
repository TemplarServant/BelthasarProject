// The location's treasure chests (disasm/notes/field_treasure_chests.md): the records at $F5:F000, the opened bits at
// $7F:0001, the chest plane's pre-bump, the award's AddItem / AddGold leaves and the $DE:FF00 message.
#ifndef CT_TREASURE_H
#define CT_TREASURE_H
#include <stdint.h>

#define CT_TREAS_MAX   16                 /* records in one location (the shipped max is 5)       */
typedef struct { int tile, payload, idx; } CtTreasure;

// C0/A742-A76B (+ the alias re-index C0/A75D-A767): this location's treasure records; returns how many.
int fieldTreasureList(int loc, CtTreasure* out, int cap);
// The OPENED flag bank $7F:0001 + ((idx >> 3) & 0x3F) (C0/A7BC tests it, C0/1E29-1E4C sets it).
int fieldTreasureOpened(const uint8_t* glb, int idx);
void fieldTreasureSetOpened(uint8_t* glb, int idx);
// C0/A712-A7A8: the chest plane $7E:70C0 and the pre-bump of an opened chest's tile; returns the tiles bumped.
int fieldChestPrebumpWram(uint8_t* s, const uint8_t* glb, int loc, int cw, int ch);
// C1/D005 (AddItem) and C1/D0A2 (AddGold, clamped at $98FFFF).
void fieldAddItem(uint8_t* s7, int itemId);
void fieldAddGold(uint8_t* s7, int amount);
// One $DE:FF00 message (0 = "Got 1 {item}!", 1 = "Found {num}G!", 2 = "Empty!") decoded into out; returns its length.
int fieldTreasureMessage(int result, int itemId, int value, char* out, int cap);

extern char g_chestMsg[96];            // the chest's message line (fieldTreasureProbe)
extern int  g_chestMsgLen, g_chestMsgSeq, g_chestUp;
void fieldTreasurePlane(uint8_t* ram, int loc, int cw, int ch);      // C0/A712: where the room's chests stand (cw x ch: the map)
// C0/1DF4: the A button before a chest; the award, its message and the box asked for. 0 item, 1 gold, 2 empty, -1 no chest.
int fieldTreasureProbe(uint8_t* s7, uint8_t* glb, int loc, double px, double py, int pfac, int cw, int ch);
#endif
