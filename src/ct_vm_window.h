// ct_vm_window.h -- the field's window effects: the wipe, the iris, the colour-window and fixed circles, the quad window (D8, out of ct_vm.c).
#ifndef CT_VM_WINDOW_H
#define CT_VM_WINDOW_H
#include <stdint.h>
#include "ct_vm.h"
#include "field_vm.h"
#include "ct_vm_priv.h"

int ctWipeOp(CtScene* sc, int sub);
void ctWipeFrame(CtScene* sc);
void ctIrisCircle(Mem* m, uint8_t arg);
void ctIrisFrame(CtScene* sc);
void ctColCircleFrame(CtScene* sc);
void ctFixedCircleFrame(CtScene* sc);
void ctLineFrame(CtScene* sc);

#endif
