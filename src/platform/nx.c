// nx.c - see nx.h. Built only for the Nintendo Switch (CMakeLists.txt's NINTENDO_SWITCH branch, switch/CMakeLists.cmake).
//
// The Switch build is a data-free build, like the Android app (docs/ANDROID.md): the .nro holds no byte of the game.
// Everything it reads is the ct_assets.dat that the desktop Belthasar's ROM screen made from the player's own dump.
#include "nx.h"
#include "assets.h"
#include "datapack.h"
#include "SDL.h"
#include <switch.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define NX_DATA_DIR "sdmc:/switch/BelthasarNX"
static const char* const ASSETS_NAME = "ct_assets.dat";

// ---- the POSIX calls the shared engine names that newlib on the Switch may lack ------------------------------------
// They are reached only by debug switches (CT_ROMVIEW_MISSLOG, CT_SPC_COVERAGE, a trace's quiet copy pass), never by a
// player's run. Weak, so a libsysbase that has them wins.
__attribute__((weak)) pid_t getpid(void) { return 1; }
__attribute__((weak)) int dup(int fd) { (void)fd; errno = ENOSYS; return -1; }
__attribute__((weak)) int dup2(int a, int b) { (void)a; (void)b; errno = ENOSYS; return -1; }
__attribute__((weak)) ssize_t readlink(const char* restrict p, char* restrict b, size_t n) {
  (void)p; (void)b; (void)n; errno = ENOSYS; return -1;
}

static int readable(const char* dir, const char* name) {
  char p[1024];
  snprintf(p, sizeof p, "%s/%s", dir, name);
  FILE* f = fopen(p, "rb");
  if (!f) return 0;
  fclose(f);
  return 1;
}

static int assetsOk(const char* dir) {             // CtAssetsOpen: the header, the directory, every blob in the file
  char p[1024];
  snprintf(p, sizeof p, "%s/%s", dir, ASSETS_NAME);
  CtAssets a;
  if (!CtAssetsOpen(&a, p)) return 0;
  CtAssetsClose(&a);
  return 1;
}

static int tablesThere(const char* dir) {          // inside ct_assets.dat (the current setup), or an older ct_tables.dat
  char p[1024];
  snprintf(p, sizeof p, "%s/%s", dir, ASSETS_NAME);
  if (!CtDataPackFileHasTables(p)) snprintf(p, sizeof p, "%s/ct_tables.dat", dir);
  return CtDataPackFileMatches(p);
}

static void defaultEnv(const char* key, const char* dir, const char* name) {
  if (getenv(key)) return;
  char p[1024];
  snprintf(p, sizeof p, "%s/%s", dir, name);
  setenv(key, p, 1);
}

// No message box on the Switch's SDL: a text screen before SDL starts, left with + (or HOME).
static void nxSay(const char* text) {
  consoleInit(NULL);
  padConfigureInput(1, HidNpadStyleSet_NpadStandard);
  PadState pad;
  padInitializeDefault(&pad);
  printf("\n  Belthasar\n  ---------\n\n%s\n\n  Press + to leave.\n", text);
  while (appletMainLoop()) {
    padUpdate(&pad);
    if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
    consoleUpdate(NULL);
  }
  consoleExit(NULL);
}

int CtSwitchConfigure(int* outArgc, char*** outArgv) {
#ifdef CT_NX_NXLINK
  // A debug build sends its output to `nxlink -s` on the computer that sent it (docs/SWITCH.md).
  if (R_SUCCEEDED(socketInitializeDefault())) nxlinkStdio();
#endif
  const char* data = getenv("CT_DATA_DIR");
  if (!data || !*data) data = NX_DATA_DIR;
  mkdir("sdmc:/switch", 0777);                     // (already there on any console that runs homebrew)
  mkdir(data, 0777);

  // The same checks as Android's (src/platform/android.c): a file copied by hand that is missing, damaged, made by another
  // version or still needing the ROM is refused here, with a message, before the engine reads it.
  char ap[1024];
  snprintf(ap, sizeof ap, "%s/%s", data, ASSETS_NAME);
  const char* bad = !readable(data, ASSETS_NAME) ? "it is not there"
                  : !assetsOk(data) ? "ct_assets.dat is damaged or not one"
                  : !CtAssetsFileRomFree(ap) ? "it is an older ct_assets.dat that needs the ROM -- make a new one"
                  : !tablesThere(data) ? "its tables are missing or from another version -- make a new one with the same Belthasar version"
                  : !CtAssetsFileCurrent(ap) ? "another version's setup made it -- make a new one with the same Belthasar version" : NULL;
  if (bad) {
    char msg[1400];
    snprintf(msg, sizeof msg,
             "  The game needs %s in\n  %s/\n  (%s).\n\n"
             "  Make it on a computer: run the desktop Belthasar of the same\n"
             "  version once with your own Chrono Trigger (USA) dump. Its ROM\n"
             "  screen leaves ct_assets.dat in its data folder. Copy that file\n"
             "  (and ct_wide.dat, ct_sram.srm if you have them) to the folder\n"
             "  above. See docs/SWITCH.md.", ASSETS_NAME, data, bad);
    nxSay(msg);
    return 1;
  }
  defaultEnv("CT_SRAM", data, "ct_sram.srm");
  defaultEnv("CT_SETTINGS", data, "ct_settings.ini");
  if (chdir(data) != 0) return 1;                  // the relative paths the engine still uses (ct_wide.dat, the log)
#ifndef CT_NX_NXLINK
  { char log[1024];
    snprintf(log, sizeof log, "%s/latest.log", data);
    if (freopen(log, "w", stdout)) { freopen(log, "a", stderr); setvbuf(stdout, NULL, _IOLBF, 0); setvbuf(stderr, NULL, _IONBF, 0); } }
#endif
  { AppletType t = appletGetAppletType();
    if (t != AppletType_Application && t != AppletType_SystemApplication)
      printf("[nx] running in applet mode (the album): less memory. Start it from a game held with R for the full amount.\n"); }

  // The controllers: SDL's Switch driver reports them by position (its "Switch Controller" mapping), which is how
  // the SNES pad sits too, so the default bindings (settings.c) are the buttons' own letters.
  SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");

  int argc = *outArgc;
  char** argv = *outArgv;
  char** args = (char**)calloc((size_t)argc + 4, sizeof(char*));
  if (!args) return 1;
  int n = 0, assetsGiven = 0;
  args[n++] = argc > 0 ? argv[0] : (char*)"Belthasar";
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--assets")) assetsGiven = 1;
    args[n++] = argv[i];
  }
  if (!assetsGiven) { args[n++] = (char*)"--assets"; args[n++] = (char*)ASSETS_NAME; }
  if (argc <= 1) args[n++] = (char*)"--boot";          // the cartridge's cold start: the title, then load or new game
  *outArgc = n;
  *outArgv = args;
  return 0;
}
