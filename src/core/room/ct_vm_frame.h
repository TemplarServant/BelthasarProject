// ct_vm_frame.h -- the frame's services around the tick: the box machine C0/1F87, the $0117 bit 5 copy service, C0/21E1's entry 0C, the exit commit (D8, out of ct_vm.c).
#ifndef CT_VM_FRAME_H
#define CT_VM_FRAME_H
#include <stdint.h>
#include "ct_vm.h"
#include "field_vm.h"
#include "ct_vm_priv.h"

void tbMachineTick(CtScene* sc);
void ctObjSlotFrame(CtScene* sc);
void ctXferReorigin(CtScene* sc, int layer);
void ctXferBuild(uint8_t* s, int layer);
void ctXferUpload(const uint8_t* s, int wordAt);
void ctEntry0CBegin(CtScene* sc);
int ctEntry0CFrame(CtScene* sc);
void ctXferStyleFrame(CtScene* sc);
void ctXferAfterVm(CtScene* sc);

#endif
