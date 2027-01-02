// packzip.h - a pack installed from a .zip (packzip.c; docs/ART_PACKS.md). The archive is a stranger's: every name, size and
// kind in it is judged before a byte is written, only a pack's own files are, and a bad one leaves nothing behind.
#ifndef CT_PACKZIP_H
#define CT_PACKZIP_H
#include <stddef.h>
#include "artpack.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { CT_PACK_INSTALLED, CT_PACK_REFUSED, CT_PACK_TAKEN };
enum { CT_ZIP_NAME = 128 };
int CtPackZipIs(const char* path);          // the file begins as a .zip does
// Installs the pack of `zip` as `packs`/<name>. `saidName`: the file's own name, for a pack with no folder of its own in the
// archive. `name`: the pack's; `say`: what was done, or why not. Names and words are UTF-8. CT_PACK_TAKEN: a pack of that name
// is there, and stays as it is.
int CtPackInstall(const char* zip, const char* saidName, const char* packs, char name[CT_ART_NAME], char* say, size_t sayN);
int CtPackZipNamed(const char* name);       // a name CtPackZips lists: ends in .zip, and the menu can show it
int CtPackZips(char names[][CT_ZIP_NAME], int max);   // the .zip files in packs/, in order; returns how many there are, `max` or more
#ifdef __cplusplus
}
#endif
#endif
