// artfile.h - the files of a pack (artfile.c), and what artpack.c knows of the one that is on. For artpack.c, artmap.c, soundpack.c.
#ifndef CT_ARTFILE_H
#define CT_ARTFILE_H
#include <stdio.h>
enum { CT_ART_PATH = 1024 + 64 };                          // a file of the pack's folder
int ctArtPathIs(const char* path, int folder);             // a folder (1) or a regular file (0) is there
FILE* ctArtOpen(const char* path);                         // a regular file, to read
FILE* ctArtNew(const char* path);                          // one that is not there yet, to write
void ctArtGone(const char* path);
int ctArtFolderMake(const char* path);                     // ...with the ones above it; 1 = it is there
int ctArtFolderGone(const char* path);                     // one that is empty; 1 = it is gone
int ctArtRename(const char* from, const char* to);         // a folder, to a name nothing has; 1 = done
void ctArtSaid(const char* arg, char out[CT_ART_PATH]);    // a command line's word, as UTF-8
void ctArtFolderEach(const char* path, void (*each)(void* to, const char* name), void* to);
int ctArtIni(const char* folder, int scale);               // the scale of the pack there, or a new one's pack.ini written (0: refused, and said)
int ctArtScaleWhy(const char* folder, const char** why);   // ...and why it is none; 0 and NULL: a pack with no pictures
int ctArtNameFits(const char* name);                       // the options can keep it, and the list show it
int ctArtScaleOf(const char* folder);                      // the scale of the pack there; 0 = it is none
const char* ctArtFolder(void);                             // the folder of the pack that is on
int ctPackPicked(char folder[CT_ART_PATH]);                 // the folder of the pack to show ("" = none), whether it has pictures or not; returns
                                                           // a number that changes with it and when it is picked again
const char* ctArtDataFile(void);                           // the player's data file
#endif
