// omp_policy.c -- gcc builds only (CMakeLists.txt, CT_OPENMP): park the picture threads between pictures (issue #6).
//
// The option pictures (the frames between, the internal resolution, the widescreen: mods) use `omp parallel for`, one
// region per present. libgomp's workers spin after each region unless OMP_WAIT_POLICY=PASSIVE, and libgomp reads that
// variable in its own constructor (default priority), before main() -- so main()'s setenv (the host), which is in
// time for MSVC's delay-loaded runtime and for Android's libomp, is too late here. libgomp is linked statically into
// the executable, so this constructor's lower priority number runs it first. A value already in the environment wins.
// The game's simulation is untouched: this is the host's thread pool.
#include <stdlib.h>

__attribute__((constructor(101))) static void ctOmpWaitPolicy(void) {
  setenv("OMP_WAIT_POLICY", "PASSIVE", 0);
}
