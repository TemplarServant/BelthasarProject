// harness_vm.c: the asset directory and the VM's run, demo and lockstep diff (--assetinfo, --vm, --vmdemo, --vmdiff) (D8, out of main.c).
#ifndef HARNESS_VM_H
#define HARNESS_VM_H
#include <stdint.h>
#include "ct_cpu_infra.h"

int runAssetInfo(const char* datPath);
int runVm(const char* datPath, int scene, int frames);
int runVmDemo(const char* datPath, int scene);
int runVmDiff(const char* romPath, const char* statePath, const char* datPath,
                     int frames, int withPos);

#endif
