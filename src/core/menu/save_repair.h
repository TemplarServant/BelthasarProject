// save_repair.h -- what a save lost to two defects of the versions up to 0.37.0, put back as the save is loaded.
#ifndef CT_SAVE_REPAIR_H
#define CT_SAVE_REPAIR_H
#include <stdint.h>
enum {
  CT_REPAIR_MASAMUNE = 1,    // the sword into the bag
  CT_REPAIR_SHEETS = 2,      // the characters' numbers, and what is worked out from them
  CT_REPAIR_FAIR = 4,        // the Millennial Fair goes on
  CT_REPAIR_QUEEN = 8,       // the queen's rescue goes on
  CT_REPAIR_RETURN = 16,     // the return from 600 A.D.
};
// Repairs the 128 KB WRAM a slot was just unpacked into. Returns what it changed (0 = a sound save, untouched).
unsigned CtSaveRepair(uint8_t* wram);
// The CT_REPAIR_SHEETS rule alone, on the seven sheets as they lie in $7E:2600 and in a slot. 1 = one was wrong.
int CtSaveRepairSheets(uint8_t* sheets);
// The words for the player, a line a repair.
void CtSaveRepairText(unsigned what, char* out, int cap);
// `path` with `.before-repair` ahead of its extension, numbered when that name is taken; copies the file there.
// 1 = the whole copy is on the disk, or there is no file to copy.
int CtSaveRepairKeepOriginal(const char* path, char* copy, int cap);
// The file at `path` replaced whole -- how every save is written: beside it (`path`.new) first, then put in its place, so a
// process or a machine that stops on the way leaves the old file or the new one. 0 = `path` is as it was.
int CtSaveRepairSwapIn(const char* path, const uint8_t* data, int n);
// Up to `n` bytes of the file at `path` into `data`, which stays as it was when there is no file. 0 = there is one and it could not
// be read: nothing may be saved over it.
int CtSaveFileRead(const char* path, uint8_t* data, int n);
#endif
