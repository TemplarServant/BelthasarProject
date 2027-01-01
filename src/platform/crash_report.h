#ifndef CT_CRASH_REPORT_H
#define CT_CRASH_REPORT_H
// The player's crash report (host only; no game behaviour). When Belthasar dies on a fault (a bad memory access, an
// illegal instruction, a division by zero, an abort), it appends what a report needs to ct_crash.txt in the working
// folder -- the time, the executable's path (a release's folder name carries its version), the game data's revision,
// the fault and where it happened, the frame, the location and the mode the game was in -- then, best effort, writes a
// snapshot of the live scene (ct_crash.state, the same file F5 writes) through the saver the game registered, and lets
// the fault take its normal course (a core dump, the system's crash dialog). Windows also writes ct_crash.dmp, a small
// minidump (thread stacks only) that the matching .pdb turns into a call stack.
//
// Nothing is written unless the program faults. CT_CRASH_REPORT=0 leaves the system's own handling alone.

#ifdef __cplusplus
extern "C" {
#endif

// Once, at start, before the main loop. Safe to call more than once.
void CtCrashInstall(void);

// Every frame (cheap: three stores). `mode` must be a string literal ("field", "battle", "world", "menu", ...).
void CtCrashSetContext(int frame, int loc, const char* mode);

// The snapshot writer: returns nonzero when `path` was written. Called at most once, after ct_crash.txt is complete, so
// a second fault inside it loses only the snapshot.
typedef int (*CtCrashSaver)(void* ctx, const char* path);
void CtCrashSetSaver(CtCrashSaver fn, void* ctx);

// The game cannot go on and no fault happened (a room that could not be loaded): the same report, `what` in place of the
// fault and no snapshot -- the scene it would write is the one being torn down. The caller tells the player and leaves.
void CtCrashStop(const char* what);

#ifdef __cplusplus
}
#endif

#endif
