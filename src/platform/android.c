// android.c - see android.h. Built only for Android (CMakeLists.txt's ANDROID branch).
#include "android.h"
#include "packzip.h"
#include "player_files.h"
#include "SDL.h"
#include "SDL_system.h"
#include <jni.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char* const ASSETS_NAME = CT_PLAYER_ASSETS;

// The file screen's questions (SetupActivity.java's native methods; the library is loaded there first, then by SDL's
// activity). Each answer is player_files.h's: the screen has no check of its own to fall behind this build's.
static jstring answer(JNIEnv* env, const char* text) { return text ? (*env)->NewStringUTF(env, text) : NULL; }

// Why the game does not run on this folder's ct_assets.dat; null = it does.
JNIEXPORT jstring JNICALL Java_org_belthasar_ct_SetupActivity_assetsProblem(JNIEnv* env, jclass cls, jstring dir) {
  (void)cls;
  char why[700];
  const char* d = (*env)->GetStringUTFChars(env, dir, NULL);
  if (!d) return NULL;
  const int runs = CtPlayerAssetsRun(d, why, sizeof why);
  (*env)->ReleaseStringUTFChars(env, dir, d);
  return answer(env, runs ? NULL : why);
}

// Why this build does not read the Steam margins at `path`; null = it does.
JNIEXPORT jstring JNICALL Java_org_belthasar_ct_SetupActivity_wideProblem(JNIEnv* env, jclass cls, jstring path) {
  (void)cls;
  char why[300];
  const char* p = (*env)->GetStringUTFChars(env, path, NULL);
  if (!p) return NULL;
  const int runs = CtPlayerWideRuns(p, why, sizeof why);
  (*env)->ReleaseStringUTFChars(env, path, p);
  return answer(env, runs ? NULL : why);
}

// The name the picked file at `path` is kept under; null = not kept, the reason in why[0].
JNIEXPORT jstring JNICALL Java_org_belthasar_ct_SetupActivity_fileName(JNIEnv* env, jclass cls, jstring path, jobjectArray whyOut) {
  (void)cls;
  char why[300] = "";
  const char* p = (*env)->GetStringUTFChars(env, path, NULL);
  if (!p) return NULL;
  const char* name = CtPlayerFileName(p, why, sizeof why);
  (*env)->ReleaseStringUTFChars(env, path, p);
  if (!name) (*env)->SetObjectArrayElement(env, whyOut, 0, (*env)->NewStringUTF(env, why));
  return answer(env, name);
}

// A picked .zip is a pack, installed in the folder `packs`. Names and words cross as bytes: JNI's own strings are not UTF-8.
JNIEXPORT jboolean JNICALL Java_org_belthasar_ct_SetupActivity_packIs(JNIEnv* env, jclass cls, jstring path) {
  (void)cls;
  const char* p = (*env)->GetStringUTFChars(env, path, NULL);
  if (!p) return JNI_FALSE;
  const int is = CtPackZipIs(p);
  (*env)->ReleaseStringUTFChars(env, path, p);
  return is ? JNI_TRUE : JNI_FALSE;
}
static void bytesOut(JNIEnv* env, jobjectArray out, int i, const char* text) {
  const jsize n = (jsize)strlen(text);
  jbyteArray b = (*env)->NewByteArray(env, n);
  if (!b) return;                                  // (out of memory: Java throws as this returns)
  (*env)->SetByteArrayRegion(env, b, 0, n, (const jbyte*)text);
  (*env)->SetObjectArrayElement(env, out, i, b);
  (*env)->DeleteLocalRef(env, b);
}
JNIEXPORT jint JNICALL Java_org_belthasar_ct_SetupActivity_packInstall(JNIEnv* env, jclass cls, jstring path, jbyteArray said,
                                                                       jstring packs, jobjectArray out) {
  (void)cls;
  char saidName[512] = "", name[CT_ART_NAME] = "", say[300] = "";
  jsize n = (*env)->GetArrayLength(env, said);
  if (n >= (jsize)sizeof saidName) n = sizeof saidName - 1;
  (*env)->GetByteArrayRegion(env, said, 0, n, (jbyte*)saidName);
  int r = CT_PACK_REFUSED;
  const char* p = (*env)->GetStringUTFChars(env, path, NULL);
  const char* to = p ? (*env)->GetStringUTFChars(env, packs, NULL) : NULL;
  if (to) r = CtPackInstall(p, saidName, to, name, say, sizeof say);
  if (to) (*env)->ReleaseStringUTFChars(env, packs, to);
  if (p) (*env)->ReleaseStringUTFChars(env, path, p);
  if (!to) return r;
  bytesOut(env, out, 0, name);
  if (!(*env)->ExceptionCheck(env)) bytesOut(env, out, 1, say);
  return r;
}

static void defaultEnv(const char* key, const char* dir, const char* name) {
  if (getenv(key)) return;
  char p[1024];
  snprintf(p, sizeof p, "%s/%s", dir, name);
  setenv(key, p, 1);
}

int CtAndroidConfigure(int* outArgc, char*** outArgv) {
  // The event queue from the start: the app swiped away during the load sends its quit before main's SDL_Init, and a push
  // into a queue not yet there is dropped -- the activity then waited for main for ever. The first poll finds it here.
  SDL_InitSubSystem(SDL_INIT_EVENTS);
  // the phone's sensors are not a controller; the field's picture is landscape
  SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");
  SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
  const char* data = getenv("CT_DATA_DIR");
  if (!data || !*data) data = SDL_AndroidGetExternalStoragePath();
  if (!data || !*data) data = SDL_AndroidGetInternalStoragePath();
  // The file screen asked the same question (assetsProblem above) before it started this activity, and asks it again when
  // the app is next opened: a file refused here -- changed in between, by adb say -- opens that screen, not this message
  // for ever. The app is a data-free build (android/CMakeLists.cmake): it never takes a ROM.
  char bad[700] = "no storage";
  if (!data || !CtPlayerAssetsRun(data, bad, sizeof bad)) {
    char msg[2000];
    snprintf(msg, sizeof msg, "The game needs %s in\n%s\n(%s).\n\nOpen the app again to choose it "
             "(docs/ANDROID.md).", ASSETS_NAME, data ? data : "(no storage)", bad);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Belthasar", msg, NULL);
    return 1;
  }
  CtPlayerTablesInUse();                           // (a second file screen may open beside the game: a launcher's choice)
  defaultEnv("CT_SRAM", data, "ct_sram.srm");
  defaultEnv("CT_SETTINGS", data, "ct_settings.ini");
  if (chdir(data) != 0) return 1;                  // the relative paths the engine still uses (ct_wide.dat, the log)
  { char log[1024];
    snprintf(log, sizeof log, "%s/latest.log", data);
    if (freopen(log, "w", stdout)) { dup2(fileno(stdout), fileno(stderr)); setvbuf(stdout, NULL, _IOLBF, 0); } }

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
