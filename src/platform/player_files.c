// player_files.c -- see player_files.h. No SDL and no JNI: tests/player_files_ask.c runs it on a desktop.
#include "player_files.h"
#include "assets.h"
#include "datapack.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { SAVE_BYTES = 8192, ROM_BYTES = 4 * 1024 * 1024, COPIER_HEADER = 512 };
enum { WIDE_VERSION = 4, WIDE_HEADER = 20 };       // ct_wide.dat's, as src/mods/widext.c reads it (tools/player_files_check.py: the same)
enum { PACK_FIRST = 64, PACK_LAST = 67 };          // the table pack's entry types (datapack.c)

static int s_tablesInUse;                          // the game runs in this process: its tables are not to be filled again
void CtPlayerTablesInUse(void) { s_tablesInUse = 1; }


static int no(char* why, size_t whyLen, const char* text) {
  if (why && whyLen) snprintf(why, whyLen, "%s", text);
  return 0;
}

static long fileBytes(const char* path) {          // -1: not there
  FILE* f = fopen(path, "rb");
  if (!f) return -1;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fclose(f);
  return n;
}

// The container alone, its tables aside.
static int containerRuns(const char* path, char* why, size_t whyLen) {
  CtAssets a;
  if (!CtAssetsOpen(&a, path)) return no(why, whyLen, "it is damaged, or not a " CT_PLAYER_ASSETS);
  const int romFree = CtAssetsRomFree(&a);
  CtAssetsClose(&a);
  if (!romFree) return no(why, whyLen, "it is an older " CT_PLAYER_ASSETS " that needs the ROM: make a new one with this version of Belthasar");
  if (!CtAssetsFileCurrent(path)) return no(why, whyLen, "another version of Belthasar made it: make a new one with this version");
  return 1;
}

int CtPlayerAssetsRun(const char* dir, char* why, size_t whyLen) {
  char assets[1024], tables[1024], err[512];
  snprintf(assets, sizeof assets, "%s/" CT_PLAYER_ASSETS, dir);
  if (fileBytes(assets) < 0) return no(why, whyLen, "it is missing");
  if (!containerRuns(assets, why, whyLen)) return 0;
  snprintf(tables, sizeof tables, "%s/" CT_PLAYER_TABLES, dir);
  const char* pack = CtDataPackFileHasTables(assets) ? assets : tables;   // (CtDataPackLoadForArgs's own order)
  if (pack == tables && fileBytes(tables) < 0) return no(why, whyLen, "it has no tables: make a new one with this version of Belthasar");
  // (the loader itself, so nothing it refuses at the start passes here; beside a running game its header alone)
  if (s_tablesInUse) return CtDataPackFileMatches(pack) ? 1 : no(why, whyLen, "its tables are not this version's");
  if (CtDataPackLoad(pack, err, sizeof err)) return 1;
  if (why && whyLen) snprintf(why, whyLen, "its tables are not this version's (%s): make a new one with this version of Belthasar", err);
  return 0;
}

int CtPlayerWideRuns(const char* path, char* why, size_t whyLen) {
  unsigned char h[8];
  const long n = fileBytes(path);
  FILE* f = n >= WIDE_HEADER ? fopen(path, "rb") : NULL;
  const int is = f && fread(h, 1, sizeof h, f) == sizeof h && !memcmp(h, "CTWD", 4);
  if (f) fclose(f);
  if (!is) return no(why, whyLen, "it is damaged, or not a " CT_PLAYER_WIDE);
  const unsigned version = h[4] | h[5] << 8 | h[6] << 16 | (unsigned)h[7] << 24;
  if (version != WIDE_VERSION)
    return no(why, whyLen, "it is a " CT_PLAYER_WIDE " made by another version of Belthasar: make a new one with this version");
  return 1;
}

static int starts(const char* path, const char* magic) {
  char h[4];
  FILE* f = fopen(path, "rb");
  const int is = f && fread(h, 1, sizeof h, f) == sizeof h && !memcmp(h, magic, sizeof h);
  if (f) fclose(f);
  return is;
}

static uint32_t le32(const uint8_t* p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

// The container at `path` holds a table pack and nothing else (a ct_tables.dat).
static int tablesAlone(const char* path) {
  uint8_t h[12], e[16];
  FILE* f = fopen(path, "rb");
  int only = f && fread(h, 1, sizeof h, f) == sizeof h;
  const uint32_t n = only ? le32(h + 8) : 0;
  for (uint32_t i = 0; only && i < n; i++)
    only = fread(e, 1, sizeof e, f) == sizeof e && le32(e) >= PACK_FIRST && le32(e) <= PACK_LAST;
  if (f) fclose(f);
  return only && CtDataPackFileHasTables(path);
}

const char* CtPlayerFileName(const char* path, char* why, size_t whyLen) {
  const long n = fileBytes(path);
  if (starts(path, "CTAS")) {
    if (tablesAlone(path)) {
      if (CtDataPackFileMatches(path)) return CT_PLAYER_TABLES;
      no(why, whyLen, "it is a " CT_PLAYER_TABLES " made by another version of Belthasar");
      return NULL;
    }
    if (!containerRuns(path, why, whyLen)) return NULL;
    if (CtDataPackFileHasTables(path) && !CtDataPackFileMatches(path)) {
      no(why, whyLen, "its tables are another version's: make a new one with this version of Belthasar");
      return NULL;
    }
    return CT_PLAYER_ASSETS;
  }
  if (starts(path, "CTWD")) return CtPlayerWideRuns(path, why, whyLen) ? CT_PLAYER_WIDE : NULL;
  if (n == SAVE_BYTES) return CT_PLAYER_SAVE;
  if (n == ROM_BYTES || n == ROM_BYTES + COPIER_HEADER)
    no(why, whyLen, "it looks like the ROM; the app takes the " CT_PLAYER_ASSETS " a computer made from it");
  else
    no(why, whyLen, "it is not a " CT_PLAYER_ASSETS ", a " CT_PLAYER_WIDE " or an 8192-byte battery save, and a pack has to be a .zip");
  return NULL;
}
