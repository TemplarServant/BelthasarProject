// crash_report_nx.c - the Switch's stand-in for src/platform/crash_report.c (switch/CMakeLists.cmake). The player's crash report
// catches faults with sigaction / sigaltstack, which newlib on the Switch does not have; a fault there goes to
// Atmosphere's own crash report (sdmc:/atmosphere/crash_reports/), and latest.log holds the game's output.
#include "crash_report.h"

void CtCrashInstall(void) {}
void CtCrashSetContext(int frame, int loc, const char* mode) { (void)frame; (void)loc; (void)mode; }
void CtCrashStop(const char* what) { (void)what; }
void CtCrashSetSaver(CtCrashSaver fn, void* ctx) { (void)fn; (void)ctx; }
