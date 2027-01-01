// The player's crash report: see crash_report.h. Host code only -- it reads nothing of the game but the three values
// the main loop hands it each frame, and writes only when the program faults.
#include "crash_report.h"
#include "data_revision.h"

#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#  include <dbghelp.h>     // the types only: dbghelp.dll is loaded at the crash, so nothing links against it
#  include <io.h>
#  include <fcntl.h>
#else
#  include <unistd.h>
#  include <fcntl.h>
#  if defined(__GLIBC__) || defined(__APPLE__)
#    include <execinfo.h>
#    define CT_CRASH_HAVE_BACKTRACE 1
#  endif
#  if defined(__APPLE__)
#    include <mach-o/dyld.h>
#  endif
#endif

#define CRASH_TXT   "ct_crash.txt"
#define CRASH_STATE "ct_crash.state"
#define CRASH_DMP   "ct_crash.dmp"

static volatile int g_frame = -1, g_loc = -1;
static const char* volatile g_mode = "start";
static CtCrashSaver g_saver;
static void* g_saverCtx;
static int g_installed;
static volatile long g_inHandler;          // a fault inside the report: the first report stands, the second exits
static char g_exe[1024] = "?";             // resolved at install: no path lookups inside the handler

void CtCrashSetContext(int frame, int loc, const char* mode) {
  g_frame = frame; g_loc = loc; if (mode) g_mode = mode;
}

void CtCrashSetSaver(CtCrashSaver fn, void* ctx) { g_saverCtx = ctx; g_saver = fn; }

// One line into the report. snprintf into a static buffer and a raw write: no stdio buffers that the fault may have
// left half-written.
static int g_fd = -1;
static void say(const char* fmt, ...) {
  static char buf[1024];
  va_list ap; va_start(ap, fmt);
  int n = vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if (n > (int)sizeof buf - 1) n = (int)sizeof buf - 1;
#ifdef _WIN32
  if (g_fd >= 0) _write(g_fd, buf, (unsigned)n);
  { HANDLE h = GetStdHandle(STD_ERROR_HANDLE); DWORD w;   // WriteFile, not _write(2): a GUI program may have no
    if (h && h != INVALID_HANDLE_VALUE) WriteFile(h, buf, (DWORD)n, &w, NULL); }   // stderr, and the CRT faults on it
  OutputDebugStringA(buf);
#else
  if (g_fd >= 0) { ssize_t w = write(g_fd, buf, (size_t)n); (void)w; }
  { ssize_t w = write(2, buf, (size_t)n); (void)w; }
#endif
}

static void openReport(void) {
#ifdef _WIN32
  g_fd = _open(CRASH_TXT, _O_WRONLY | _O_CREAT | _O_APPEND | _O_BINARY, 0644);
#else
  g_fd = open(CRASH_TXT, O_WRONLY | O_CREAT | O_APPEND, 0644);
#endif
}

static void closeReport(void) {
#ifdef _WIN32
  if (g_fd >= 0) _close(g_fd);
#else
  if (g_fd >= 0) close(g_fd);
#endif
  g_fd = -1;
}

// The header every report starts with; `what` names the fault.
static void reportHead(const char* what) {
  char ts[32] = "?";
  time_t t = time(NULL);
  struct tm* lt = localtime(&t);
  if (lt) strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", lt);
  say("\n=== Belthasar crash, %s ===\n", ts);
  say("executable: %s\n", g_exe);
  say("data revision this build expects: %016llX\n", (unsigned long long)CT_DATA_REVISION);
  say("fault: %s\n", what);
  say("frame %d, location %03X, mode %s\n", g_frame, g_loc & 0xFFF, g_mode ? g_mode : "?");
}

static void reportTail(void) {
  if (g_saver) {
    say("snapshot: writing %s ...\n", CRASH_STATE);
    int ok = g_saver(g_saverCtx, CRASH_STATE);
    say("snapshot: %s\n", ok ? "written" : "failed");
  }
  say("Please attach this file (%s) to your report; keep %s for when you are asked for it.\n", CRASH_TXT, CRASH_STATE);
}

void CtCrashStop(const char* what) {
  if (!g_installed) return;
  openReport();
  reportHead(what);
  say("Please attach this file (%s) to your report.\n", CRASH_TXT);
  closeReport();
}

#ifdef _WIN32

typedef BOOL (WINAPI *MiniDumpWriteDumpFn)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                           PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);

static void writeMinidump(EXCEPTION_POINTERS* ep) {
  HMODULE dbg = LoadLibraryA("dbghelp.dll");
  if (!dbg) { say("minidump: dbghelp.dll not found\n"); return; }
  MiniDumpWriteDumpFn fn = (MiniDumpWriteDumpFn)(void*)GetProcAddress(dbg, "MiniDumpWriteDump");
  if (!fn) { say("minidump: MiniDumpWriteDump not found\n"); return; }
  HANDLE f = CreateFileA(CRASH_DMP, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
  if (f == INVALID_HANDLE_VALUE) { say("minidump: cannot create %s\n", CRASH_DMP); return; }
  MINIDUMP_EXCEPTION_INFORMATION mei = { GetCurrentThreadId(), ep, FALSE };
  BOOL ok = fn(GetCurrentProcess(), GetCurrentProcessId(), f, MiniDumpNormal /* stacks only */, &mei, NULL, NULL);
  CloseHandle(f);
  say("minidump: %s %s\n", CRASH_DMP, ok ? "written" : "failed");
}

static const char* exceptionName(DWORD code) {
  switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:      return "access violation";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "array bounds exceeded";
    case EXCEPTION_DATATYPE_MISALIGNMENT: return "misaligned access";
    case EXCEPTION_FLT_DIVIDE_BY_ZERO:    return "float division by zero";
    case EXCEPTION_INT_DIVIDE_BY_ZERO:    return "integer division by zero";
    case EXCEPTION_ILLEGAL_INSTRUCTION:   return "illegal instruction";
    case EXCEPTION_IN_PAGE_ERROR:         return "in-page error";
    case EXCEPTION_STACK_OVERFLOW:        return "stack overflow";
    case EXCEPTION_PRIV_INSTRUCTION:      return "privileged instruction";
    default:                              return "exception";
  }
}

static LONG WINAPI onException(EXCEPTION_POINTERS* ep) {
  if (InterlockedIncrement(&g_inHandler) > 1) return EXCEPTION_CONTINUE_SEARCH;
  openReport();
  char what[256];
  DWORD code = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
  void* addr = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionAddress : NULL;
  char mod[MAX_PATH] = "?"; HMODULE hm = NULL;
  if (addr && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                 (LPCSTR)addr, &hm))
    GetModuleFileNameA(hm, mod, sizeof mod);
  const char* base = strrchr(mod, '\\'); base = base ? base + 1 : mod;
  snprintf(what, sizeof what, "%s (0x%08lX) at %s+0x%llX", exceptionName(code), (unsigned long)code, base,
           (unsigned long long)((const char*)addr - (const char*)hm));
  reportHead(what);
  if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2)
    say("access: %s 0x%llX\n", ep->ExceptionRecord->ExceptionInformation[0] ? "write to" : "read of",
        (unsigned long long)ep->ExceptionRecord->ExceptionInformation[1]);
  writeMinidump(ep);
  if (code != EXCEPTION_STACK_OVERFLOW) reportTail();   // no stack left to save a scene with
  closeReport();
  return EXCEPTION_CONTINUE_SEARCH;                     // the system's own handling follows
}

static void onAbort(int sig) {
  (void)sig;
  if (InterlockedIncrement(&g_inHandler) > 1) _exit(3);
  openReport();
  reportHead("abort (an internal check failed)");
  reportTail();
  closeReport();
  _exit(3);
}

void CtCrashInstall(void) {
  if (g_installed) return;
  const char* e = getenv("CT_CRASH_REPORT");
  if (e && e[0] == '0') return;
  g_installed = 1;
  GetModuleFileNameA(NULL, g_exe, sizeof g_exe);
  SetUnhandledExceptionFilter(onException);
  signal(SIGABRT, onAbort);
}

#else  // POSIX: Linux, macOS, Android

static const char* signalName(int sig) {
  switch (sig) {
    case SIGSEGV: return "SIGSEGV (bad memory access)";
    case SIGBUS:  return "SIGBUS (bad memory access)";
    case SIGFPE:  return "SIGFPE (arithmetic fault)";
    case SIGILL:  return "SIGILL (illegal instruction)";
    case SIGABRT: return "SIGABRT (an internal check failed)";
    default:      return "signal";
  }
}

static void onSignal(int sig, siginfo_t* si, void* uc) {
  (void)uc;
  if (__sync_add_and_fetch(&g_inHandler, 1) > 1) _exit(128 + sig);
  openReport();
  char what[160];
  if (sig == SIGABRT || !si) snprintf(what, sizeof what, "%s", signalName(sig));   // si_addr means nothing for a raise()
  else snprintf(what, sizeof what, "%s, address %p", signalName(sig), si->si_addr);
  reportHead(what);
#ifdef CT_CRASH_HAVE_BACKTRACE
  {
    void* bt[48];
    int n = backtrace(bt, 48);
    say("backtrace (%d frames):\n", n);
    if (g_fd >= 0) backtrace_symbols_fd(bt, n, g_fd);
    backtrace_symbols_fd(bt, n, 2);
  }
#endif
  reportTail();
  closeReport();
#ifdef CT_COVERAGE
  { extern void __gcov_dump(void); __gcov_dump(); }   // tools/covmap.py's build only: a run that faults keeps its counters
#endif
  signal(sig, SIG_DFL);                     // the default action follows: a core dump, the system's crash report
  raise(sig);
}

static char g_altStack[64 * 1024];          // a stack overflow faults with no stack left: the handler runs on this one

void CtCrashInstall(void) {
  if (g_installed) return;
  const char* e = getenv("CT_CRASH_REPORT");
  if (e && e[0] == '0') return;
  g_installed = 1;
#if defined(__linux__)
  { ssize_t n = readlink("/proc/self/exe", g_exe, sizeof g_exe - 1); if (n > 0) g_exe[n] = 0; }
#elif defined(__APPLE__)
  { uint32_t sz = sizeof g_exe; if (_NSGetExecutablePath(g_exe, &sz) != 0) strcpy(g_exe, "?"); }
#endif
  stack_t ss; memset(&ss, 0, sizeof ss);
  ss.ss_sp = g_altStack; ss.ss_size = sizeof g_altStack;
  sigaltstack(&ss, NULL);
  struct sigaction sa; memset(&sa, 0, sizeof sa);
  sa.sa_sigaction = onSignal;
  sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigemptyset(&sa.sa_mask);
  const int sigs[] = { SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT };
  for (unsigned i = 0; i < sizeof sigs / sizeof sigs[0]; i++) sigaction(sigs[i], &sa, NULL);
}

#endif
