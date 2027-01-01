// field_snapshot.h -- the player's snapshot, F5 and F9 (field_snapshot.c): the scene's state file and the field's VRAM image.
#ifndef CT_FIELD_SNAPSHOT_H
#define CT_FIELD_SNAPSHOT_H
#include "scene.h"
#include "ct_vm.h"

int fieldStateSave(CtScene* vm, const char* path, const double plr[4]);
int fieldStateLoad(CtScene* vm, const char* path, double plr[4]);
#endif
