// ct_vm_objload.h -- the OBJ palette allocator (C0/7170 / C0/734C) and the object loaders' WRAM mirrors (ops 0x57-0x6D, 0x80-0x83) (D8, out of ct_vm.c).
#ifndef CT_VM_OBJLOAD_H
#define CT_VM_OBJLOAD_H
#include <stdint.h>
#include "ct_vm.h"
#include "field_vm.h"
#include "ct_vm_priv.h"

int palAlloc7170(Mem* m, int obj);
void palRelease734C(Mem* m, int obj);
void vmObjByteOp(Mem* m, CtVmActor* a, const uint8_t* B, int hdr, int addr, int obj);
void vmPlaceOp(Mem* m, CtVmActor* a, const uint8_t* B, int hdr, int addr, int obj);
void vmLoaderOp(CtScene* sc, Mem* m, CtVmActor* a, const uint8_t* B, int hdr, int addr, int obj);   // 57-6D, 80-83
void vmFadeOp(Mem* m, const uint8_t* B, int hdr, int addr, int obj, CtHRet* h);

#endif
