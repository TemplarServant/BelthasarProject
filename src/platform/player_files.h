// player_files.h -- the player's files in a data-free app's folder: which of them this build runs on, and why not.
// One place for the answer: the Android app's start (src/platform/android.c) and its file screen (SetupActivity.java, through
// JNI) both ask here, so the screen opens for every file the start would refuse. docs/ANDROID.md.
#ifndef CT_PLAYER_FILES_H
#define CT_PLAYER_FILES_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

#define CT_PLAYER_ASSETS "ct_assets.dat"
#define CT_PLAYER_TABLES "ct_tables.dat"      // an earlier setup's separate table pack (today's are inside the assets)
#define CT_PLAYER_WIDE   "ct_wide.dat"
#define CT_PLAYER_SAVE   "ct_sram.srm"

// Does the game run on the ct_assets.dat in `dir`? 1, or 0 with the reason in `why`: missing, damaged, one that needs
// the ROM, another version's, or tables the loader (datapack.h) does not take.
int CtPlayerAssetsRun(const char* dir, char* why, size_t whyLen);
// The game starts in this process: from here on that answer reads the tables' header alone and leaves the tables be.
void CtPlayerTablesInUse(void);

// The name a picked file is kept under, known by its content alone; NULL with the reason in `why` for one this build
// does not take. A ct_assets.dat without tables is kept: they may come in a ct_tables.dat (CtPlayerAssetsRun answers
// for the folder).
const char* CtPlayerFileName(const char* path, char* why, size_t whyLen);

// The Steam margins at `path`: 1 = read by this build; 0 with the reason in `why`.
int CtPlayerWideRuns(const char* path, char* why, size_t whyLen);

#ifdef __cplusplus
}
#endif
#endif
