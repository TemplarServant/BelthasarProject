// artfile.c - the files of a pack's folder (artfile.h): the one place that opens, lists and writes them.
#include "artfile.h"
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

// ---- Files and folders ----
// A pack may come from anywhere: only regular files are opened, and as much of them is read as they can need. The names are
// UTF-8; Windows takes them as UTF-16 (a command line's may be in the system's code page).
#ifdef _WIN32
static const wchar_t* wide(const char* path, wchar_t* w) {
  if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, w, CT_ART_PATH) && !MultiByteToWideChar(CP_ACP, 0, path, -1, w, CT_ART_PATH)) w[0] = 0;
  return w;
}
int ctArtPathIs(const char* path, int folder) {
  wchar_t w[CT_ART_PATH]; const DWORD a = GetFileAttributesW(wide(path, w));
  return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY) == !folder;
}
FILE* ctArtOpen(const char* path) { wchar_t w[CT_ART_PATH]; return ctArtPathIs(path, 0) ? _wfopen(wide(path, w), L"rb") : NULL; }
FILE* ctArtNew(const char* path) {                   // a file that is not there yet: whatever has its name stays
  wchar_t w[CT_ART_PATH];
  return GetFileAttributesW(wide(path, w)) != INVALID_FILE_ATTRIBUTES ? NULL : _wfopen(w, L"wb");
}
void ctArtGone(const char* path) { wchar_t w[CT_ART_PATH]; _wremove(wide(path, w)); }
static void folderMakeOne(const char* path) { wchar_t w[CT_ART_PATH]; _wmkdir(wide(path, w)); }
int ctArtFolderGone(const char* path) { wchar_t w[CT_ART_PATH]; return RemoveDirectoryW(wide(path, w)) != 0; }
int ctArtRename(const char* from, const char* to) { wchar_t w[CT_ART_PATH], v[CT_ART_PATH]; return MoveFileExW(wide(from, w), wide(to, v), 0) != 0; }
void ctArtSaid(const char* arg, char out[CT_ART_PATH]) {
  wchar_t w[CT_ART_PATH];
  if (!WideCharToMultiByte(CP_UTF8, 0, wide(arg, w), -1, out, CT_ART_PATH, NULL, NULL)) out[0] = 0;
}
void ctArtFolderEach(const char* path, void (*each)(void* to, const char* name), void* to) {
  char all[CT_ART_PATH], name[1024]; wchar_t w[CT_ART_PATH]; WIN32_FIND_DATAW fd;
  snprintf(all, sizeof all, "%s/*", path);
  const HANDLE h = FindFirstFileW(wide(all, w), &fd);
  for (int more = h != INVALID_HANDLE_VALUE; more; more = FindNextFileW(h, &fd))
    if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof name, NULL, NULL)) each(to, name);
  if (h != INVALID_HANDLE_VALUE) FindClose(h);
}
#else
int ctArtPathIs(const char* path, int folder) {
  struct stat st;
  return !stat(path, &st) && (folder ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode));
}
FILE* ctArtOpen(const char* path) { return ctArtPathIs(path, 0) ? fopen(path, "rb") : NULL; }
FILE* ctArtNew(const char* path) { return fopen(path, "wbx"); }   // a file that is not there yet: whatever has its name stays
void ctArtGone(const char* path) { remove(path); }
static void folderMakeOne(const char* path) { mkdir(path, 0777); }
int ctArtFolderGone(const char* path) { return !rmdir(path); }
int ctArtRename(const char* from, const char* to) {        // (rename() would take an empty folder's place)
  struct stat st;
  return lstat(to, &st) && !rename(from, to);
}
void ctArtSaid(const char* arg, char out[CT_ART_PATH]) { snprintf(out, CT_ART_PATH, "%s", arg); }
void ctArtFolderEach(const char* path, void (*each)(void* to, const char* name), void* to) {
  DIR* d = opendir(path);
  for (const struct dirent* e; d && (e = readdir(d));) each(to, e->d_name);
  if (d) closedir(d);
}
#endif
int ctArtFolderMake(const char* path) {                  // ...with the ones above it
  char p[CT_ART_PATH];
  snprintf(p, sizeof p, "%s", path);
  for (char* c = p; *c; c++) {
    if ((*c != '/' && *c != '\\') || c == p) continue;
    const char was = *c;
    *c = 0;
    if (!ctArtPathIs(p, 1)) folderMakeOne(p);
    *c = was;
  }
  if (!ctArtPathIs(path, 1)) folderMakeOne(path);
  return ctArtPathIs(path, 1);
}
