// harness_census.c: the location load's write census (--loadcensus) and the shadow check (--shadow) (D8, out of main.c).
#ifndef HARNESS_CENSUS_H
#define HARNESS_CENSUS_H
#include <stdint.h>
#include "ct_cpu_infra.h"

int runLoadCensus(const char* romPath, const char* statePath, const char* script,
                         int teleScene, int teleX, int teleY, int teleFace,
                         int pre, int post, uint32_t atOff, int atOn, int spanCap,
                         int nullRun, const char* outPath);
int runShadow(int argc, char** argv);

#endif
