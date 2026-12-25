// save_repair.c -- saves damaged by a version up to 0.37.0 played without a ROM file, repaired as they are loaded.
//
// Two script ops read tables that ct_assets.dat did not hold, and got zeros. Op D5 (from 0.25.0; fixed by #487) wrote the item
// it equips over the first byte of the character's sheet, the character's number. Op 66 (from 0.36.0; fixed by #491) cleared the eight story flags
// of a byte where the script clears one. The cartridge produces neither state: each rule below says what tells the damage
// apart and why no sound save looks like it. This is the one place where the port departs from the ROM on purpose, for
// harm of its own making (docs/DECISIONS.md, 2026-12-24). disasm/notes/save_write.md, "Repair".
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "battle_ram.h"
#include "menu.h"
#include "save_repair.h"
#ifdef _WIN32
__declspec(dllimport) int __stdcall MoveFileExA(const char* from, const char* to, unsigned long flags);   // (not <windows.h>)
#endif

#define SHEET(p) (BR_CHAR_SHEET + (p) * 0x50)
#define STORY(o) (0x10000 + (o))
enum { FROG = 4, WEAPON = 0x29, MASAMUNE = 0x3D, MASAMUNE_II = 0x42, BAG = 0xF2 };

// Op D5's Masamune (loc 0A3 @006E, `D5 04 3D`): the sword went over Frog's number and the old one stayed in his hand. A 3D in
// that byte is the only trace that it was due, so this runs before the numbers are put back. (The number went to the bag as an
// item, 04, a Lode Sword. It stays: by now he may have sold it, and one in the bag may be his own.)
static int masamune(uint8_t* m) {
  if (m[SHEET(FROG)] != MASAMUNE) return 0;
  const int hand = m[SHEET(FROG) + WEAPON];
  if (hand == MASAMUNE || hand == MASAMUNE_II) return 0;
  int spot = -1;
  for (int i = 0; i < BAG; i++) {
    const int id = m[BR_INVENTORY_ID + i];
    if (id == MASAMUNE || id == MASAMUNE_II) return 0;
    if (!id && spot < 0) spot = i;
  }
  if (spot < 0) return 0;
  m[BR_INVENTORY_ID + spot] = MASAMUNE; m[BR_INVENTORY_COUNT + spot] = 1;   // the bag, not the hand: his weapon is his choice
  return 1;
}

// A sheet's first byte is its character's number, 0-6: the new game's template (FD/B34D) and a fight's return (C1/B472) write
// it and no script does. The attack is worked out from it (C2/916E), so the derived bytes are made again.
int CtSaveRepairSheets(uint8_t* sheets) {
  int n = 0;
  for (int p = 0; p < 7; p++) {
    uint8_t* sheet = sheets + p * 0x50;
    if (sheet[0] == p) continue;
    sheet[0] = (uint8_t)p; CtMenuSheetRecalc(sheet); n = 1;
  }
  return n;
}

// Op 66's flags, by where the story stands. Each byte is one the cartridge has set by then.
static int fair(uint8_t* m) {            // story 06 with Marle not yet met: the cartridge has 60 in $7F0054
  if (m[STORY(0)] != 0x06 || (m[STORY(0x54)] & 0x40)) return 0;
  m[STORY(0x54)] |= 0x60; return 1;
}
static int queen(uint8_t* m) {           // story 1C, both halves of the search done ($7F00A1 bits 0-1): 20 in $7F00A0
  if (m[STORY(0)] != 0x1C || (m[STORY(0xA0)] & 0x20) || (m[STORY(0xA1)] & 0x03) != 0x03) return 0;
  m[STORY(0xA0)] |= 0x20; return 1;
}
static int homeward(uint8_t* m) {        // from story 08 on, $7F0055 has 80 or 08: with neither the Telepod's way back is shut
  if (m[STORY(0)] < 0x08 || (m[STORY(0x55)] & 0x88)) return 0;
  m[STORY(0x55)] |= 0x80; return 1;
}

unsigned CtSaveRepair(uint8_t* m) {
  if (!m) return 0;
  unsigned did = 0;
  if (masamune(m)) did |= CT_REPAIR_MASAMUNE;
  if (CtSaveRepairSheets(m + BR_CHAR_SHEET)) did |= CT_REPAIR_SHEETS;
  if (fair(m)) did |= CT_REPAIR_FAIR;
  if (queen(m)) did |= CT_REPAIR_QUEEN;
  if (homeward(m)) did |= CT_REPAIR_RETURN;
  return did;
}

void CtSaveRepairText(unsigned what, char* out, int cap) {
  static const struct { unsigned bit; const char* line; } kLine[5] = {
    { CT_REPAIR_MASAMUNE, "The Masamune is in your bag." },
    { CT_REPAIR_SHEETS, "The party's status is right again." },
    { CT_REPAIR_FAIR, "The Millennial Fair can go on." },
    { CT_REPAIR_QUEEN, "The queen's rescue can go on." },
    { CT_REPAIR_RETURN, "The way back from 600 A.D. is open." },
  };
  int n = snprintf(out, (size_t)cap, "An older version damaged this save. Repaired:");
  for (int i = 0; i < 5; i++)
    if ((what & kLine[i].bit) && n < cap) n += snprintf(out + n, (size_t)(cap - n), "\n%s", kLine[i].line);
  if (n < cap) snprintf(out + n, (size_t)(cap - n), "\nSave the game to keep this.");
}

static int writeWhole(const char* path, const uint8_t* data, size_t n) {   // the whole file, or none
  FILE* f = fopen(path, "wb");
  if (!f) return 0;
  int ok = fwrite(data, 1, n, f) == n; ok = fclose(f) == 0 && ok;
  if (!ok) remove(path);
  return ok;
}

int CtSaveRepairKeepOriginal(const char* path, char* copy, int cap) {
  static uint8_t buf[65536];
  FILE* f = fopen(path, "rb");
  if (!f) return errno == ENOENT;
  const size_t n = fread(buf, 1, sizeof buf, f);
  const int whole = n < sizeof buf && !ferror(f); fclose(f);
  if (!whole) return 0;
  const char* slash = strrchr(path, '/'); const char* back = strrchr(path, '\\'); const char* dot = strrchr(path, '.');
  if (!dot || (slash && dot < slash) || (back && dot < back)) dot = path + strlen(path);
  for (int k = 1, failed = 0; k < 1000 && failed < 2; k++) {        // a name that cannot be written: one more is tried
    char num[8] = ""; if (k > 1) snprintf(num, sizeof num, "-%d", k);
    snprintf(copy, (size_t)cap, "%.*s.before-repair%s%s", (int)(dot - path), path, num, dot);
    if ((f = fopen(copy, "rb")) != NULL) { fclose(f); continue; }   // never over an earlier copy
    if (writeWhole(copy, buf, n)) return 1;
    failed++;
  }
  return 0;
}

int CtSaveRepairSwapIn(const char* path, const uint8_t* data, int n) {
  char tmp[1200];
  if (snprintf(tmp, sizeof tmp, "%s.new", path) >= (int)sizeof tmp || !writeWhole(tmp, data, (size_t)n)) return 0;
#ifdef _WIN32
  if (MoveFileExA(tmp, path, 1 /* MOVEFILE_REPLACE_EXISTING */)) return 1;
#else
  if (rename(tmp, path) == 0) return 1;
#ifdef __SWITCH__
  if (remove(path) == 0 && rename(tmp, path) == 0) return 1;     // (the SD card's rename does not replace a file)
  FILE* f = fopen(path, "rb");
  if (!f) return 0;                                              // (.new is then the only whole file: it stays)
  fclose(f);
#endif
#endif
  remove(tmp);
  return 0;
}
