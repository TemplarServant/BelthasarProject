// packzip.c - a pack installed from a .zip (packzip.h). The format is read from its specification (PKWARE's APPNOTE): the
// end record, the directory it names, and each file's own header. Nothing is believed before it is checked.
#include "packzip.h"
#include "artfile.h"
#include "png.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FILE_MAX = 128 << 20, DIR_MAX = 32 << 20, PATH_BYTES = 240, END = 22, ENTRY = 46, LOCAL = 30 };
typedef struct {
  char* name;                              // in the archive, / between its parts
  const char* rest;                        // ...under the pack's folder; NULL = not written
  uint32_t packed, size, crc, at;
  uint16_t flags, method, disk;
  int link;                                // not a plain file (a link, a device)
} Entry;
typedef struct { FILE* f; long len; uint8_t* dir; uint32_t dirAt, dirLen; Entry* e; int n, kept; const char* bad; } Zip;   // `bad`: the file a refusal is about

// What a pack has, and where: the folders src/mods reads, with the endings it reads there and the notes an export leaves. A
// new kind of pack adds a row. (music/: an .ogg goes in, and the songs' reader says what it makes of it.)
static const struct { const char* folder; const char* ends[3]; } KINDS[] = {
  { "field", { ".png" } }, { "map", { ".png", ".txt" } }, { "tech", { ".png", ".txt" } },
  { "music", { ".wav", ".ogg", ".txt" } }, { "sfx", { ".wav", ".txt" } }, { "texts", { ".txt" } } };
enum { KINDS_N = sizeof KINDS / sizeof KINDS[0], PICTURES_N = 3 };   // (the first three need a pack.ini)
static const char* const ROOT_ENDS[3] = { ".txt", ".md" };

static uint32_t rd16(const uint8_t* p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32(const uint8_t* p) { return rd16(p) | rd16(p + 2) << 16; }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int same(const char* a, const char* b, size_t n) {   // `b`, all small, is the n bytes of `a`, whatever their case
  for (size_t i = 0; i < n; i++) if (!b[i] || lower((unsigned char)a[i]) != b[i]) return 0;
  return !b[n];
}
static int endsIn(const char* s, const char* const ends[3]) {
  const size_t n = strlen(s);
  for (int i = 0; i < 3 && ends[i]; i++) if (n > strlen(ends[i]) && same(s + n - strlen(ends[i]), ends[i], strlen(ends[i]))) return 1;
  return 0;
}
static int readAt(Zip* z, uint32_t at, void* to, size_t n) { return !fseek(z->f, (long)at, SEEK_SET) && fread(to, 1, n, z->f) == n; }

// ---- The archive ----
static const char NOT_ZIP[] = "it is not a .zip, or it is cut short", CUT[] = "its directory does not fit the file",
                  BIG64[] = "it is a zip64 archive: make it again with less in it, as a plain .zip";
static const char* endRead(Zip* z) {                       // the end record: where the directory is
  enum { TAIL = END + 65535 };
  if (fseek(z->f, 0, SEEK_END) || (z->len = ftell(z->f)) < 0 || z->len >= 0x7FFFFFFF) return "it has 2 GB or more";
  const size_t n = z->len < TAIL ? (size_t)z->len : TAIL;
  uint8_t* t = (uint8_t*)malloc(n + 1); const char* why = NOT_ZIP;
  if (!t) return "there is not enough memory";
  if (!readAt(z, (uint32_t)(z->len - (long)n), t, n)) { free(t); return "it cannot be read"; }
  for (size_t i = n < END ? 0 : n - END + 1; i-- > 0;) {
    const uint8_t* p = t + i; const uint32_t at = (uint32_t)(z->len - (long)n) + (uint32_t)i;
    if (rd32(p) != 0x06054B50 || i + END + rd16(p + 20) != n) continue;   // (after it, only its own remark)
    z->n = (int)rd16(p + 10); z->dirLen = rd32(p + 12); z->dirAt = rd32(p + 16);
    if (z->n == 0xFFFF || z->dirLen == 0xFFFFFFFF || z->dirAt == 0xFFFFFFFF || (i >= 20 && rd32(p - 20) == 0x07064B50)) why = BIG64;
    else if (rd16(p + 4) || rd16(p + 6) || rd16(p + 8) != rd16(p + 10)) why = "it is one part of a split archive";
    else if (z->dirLen > DIR_MAX) why = "its directory is over 32 MB";
    else why = z->dirAt > at || z->dirLen > at - z->dirAt ? CUT : NULL;
    break;
  }
  free(t);
  return why;
}
static int utf8(const char* s) {
  for (const uint8_t* p = (const uint8_t*)s; *p;) {
    const int more = *p < 0x80 ? 0 : *p >= 0xC2 && *p < 0xE0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : *p >= 0xF0 && *p < 0xF5 ? 3 : -1;
    if (more < 0 || (*p == 0xE0 && p[1] < 0xA0) || (*p == 0xED && p[1] > 0x9F) || (*p == 0xF0 && p[1] < 0x90) || (*p == 0xF4 && p[1] > 0x8F)) return 0;
    p++;
    for (int i = 0; i < more; i++, p++) if ((*p & 0xC0) != 0x80) return 0;
  }
  return 1;
}
// A name as the rest reads it: / between its parts, and none that is a dot (Windows' tar begins every name with ./). In a name of some
// old code page a \ beside a / may be half a letter.
static void tidy(char* s) {
  const char sep = !utf8(s) && strchr(s, '/') ? '_' : '/'; char* to = s;
  for (char* c = s; *c; c++) if (*c == '\\') *c = sep;
  for (const char* p = s; *p;) {
    const size_t n = strcspn(p, "/"), all = n + (p[n] == '/');
    if (n != 1 || *p != '.') { memmove(to, p, all); to += all; }
    p += all;
  }
  *to = 0;
}
static const char* dirRead(Zip* z) {
  z->dir = (uint8_t*)malloc(z->dirLen + 1); z->e = (Entry*)calloc((size_t)z->n + 1, sizeof(Entry));
  if (!z->dir || !z->e) return "there is not enough memory";
  if (!readAt(z, z->dirAt, z->dir, z->dirLen)) return CUT;
  uint32_t at = 0;
  for (int i = 0; i < z->n; i++) {
    Entry* e = &z->e[i]; uint8_t* p = z->dir + at;
    if (z->dirLen - at < ENTRY || rd32(p) != 0x02014B50) return CUT;
    const uint32_t name = rd16(p + 28), all = ENTRY + name + rd16(p + 30) + rd16(p + 32), mode = rd32(p + 38) >> 28;
    if (z->dirLen - at < all) return CUT;
    e->flags = (uint16_t)rd16(p + 8); e->method = (uint16_t)rd16(p + 10); e->disk = (uint16_t)rd16(p + 34);
    e->crc = rd32(p + 16); e->packed = rd32(p + 20); e->size = rd32(p + 24); e->at = rd32(p + 42);
    e->link = mode != 0 && mode != 8;                      // (a Unix mode: 8 is a plain file)
    e->name = (char*)p + ENTRY - 1;                        // (one back, over a field that was read: room for the 0 at its end)
    memmove(e->name, p + ENTRY, name);
    e->name[name] = 0;
    if (strlen(e->name) != name || !name) { z->bad = e->name; return "its name has a zero byte, or is none"; }
    tidy(e->name);
    at += all;
  }
  return NULL;
}

// ---- What is in it ----
static int device(const char* part, size_t n) {            // a name Windows keeps for a device, whatever its ending
  static const char* const NAMES[] = { "con", "prn", "aux", "nul", "conin$", "conout$" };
  size_t stem = 0;
  while (stem < n && part[stem] != '.') stem++;
  while (stem && part[stem - 1] == ' ') stem--;
  for (size_t i = 0; i < sizeof NAMES / sizeof NAMES[0]; i++) if (same(part, NAMES[i], stem)) return 1;
  if (stem < 4 || (!same(part, "com", 3) && !same(part, "lpt", 3))) return 0;
  const uint8_t* d = (const uint8_t*)part + 3;             // (the digit may be a raised 1, 2 or 3)
  return (stem == 4 && *d >= '0' && *d <= '9') || (stem == 5 && *d == 0xC2 && (d[1] == 0xB9 || d[1] == 0xB2 || d[1] == 0xB3));
}
static const char* strays(const char* name) {              // why the name could lead out of a folder; the / that ends a folder's own is none
  for (const char* p = name; *p;) {
    const size_t n = strcspn(p, "/");
    if (!n || (n == 2 && p[0] == '.' && p[1] == '.')) return "its path leads out of the pack";
    p += n + (p[n] == '/');
  }
  return NULL;
}
static const char* badName(const char* name) {             // ...and why it, under the pack's folder, could not be a file's everywhere
  if (strlen(name) > PATH_BYTES) return "its path is over 240 bytes";
  for (const char* p = name; *p; p++) if ((unsigned char)*p < ' ' || *p == 0x7F || strchr("<>:\"|?*", *p)) return "its name has a letter Windows refuses";
  for (const char* p = name; *p;) {
    const size_t n = strcspn(p, "/");
    if (p[n - 1] == '.' || p[n - 1] == ' ') return "its name ends in a dot or a space";
    if (device(p, n)) return "Windows keeps its name for a device";
    p += n + (p[n] == '/');
  }
  return NULL;
}
static int kindOf(const char* part, size_t n) {            // the row of a folder of a pack; -1: none
  for (int k = 0; k < KINDS_N; k++) if (same(part, KINDS[k].folder, n)) return k;
  return -1;
}
static int dotted(const char* name) { return name[0] == '.' || strstr(name, "/."); }
// ---- The pack's folder in it ----
typedef struct { const char* name; size_t len; int deep, two; } Root;   // the first `len` bytes of `name`, the / after them too; `two`: another as shallow
enum { NOWHERE = 1 << 30 };
static void rootSeen(Root* r, const char* name, size_t len, int deep) {
  if (deep == r->deep && (len != r->len || memcmp(name, r->name, len))) r->two = 1;
  if (deep < r->deep) { r->name = name; r->len = len; r->deep = deep; r->two = 0; }
}
// The folder a song, an effect or a text makes a pack's by where it is: the one that has music/, sfx/ or texts/. The pack itself may
// be called that (Music/pack.ini, texts/texts/items.txt): such a folder is passed over.
static void soundSeen(Root* r, const Root* ini, const char* name, int* pictures) {
  static const char* const TXT[3] = { ".txt" };
  const char* p = name; int kind = 0;
  for (int deep = 0; *p; deep++) {
    const size_t n = strcspn(p, "/"), past = (size_t)(p - name) + n + 1; const int k = p[n] && p[n + 1] ? kindOf(p, n) : -1;
    if (k >= 0 && k < PICTURES_N && !kind) *pictures = 1;
    if (k >= PICTURES_N) {
      const char* next = name + past; const size_t m = strcspn(next, "/");
      const int called = (next[m] && kindOf(next, m) >= PICTURES_N) || (past <= ini->len && !memcmp(name, ini->name, past));
      if (!called && endsIn(name, KINDS[k].ends) && (k == KINDS_N - 1 || !endsIn(name, TXT))) { rootSeen(r, name, (size_t)(p - name), deep); return; }   // (a list in music/ is no song)
      kind = 1;
    }
    p += n + (p[n] == '/');
  }
}
// The shallowest folder with a pack.ini; with none in the archive, the shallowest that has sounds or texts.
static const char* rootFind(const Zip* z, Root* root) {
  Root ini = { "", 0, NOWHERE, 0 }, sound = ini; int pictures = 0;
  for (int i = 0; i < z->n; i++) {
    const char* name = z->e[i].name, * last = strrchr(name, '/'); int deep = 0;
    last = last ? last + 1 : name;
    if (dotted(name) || !same(last, "pack.ini", strlen(last))) continue;   // (dotted: a Mac's shadow of each file is)
    for (const char* p = name; *p; p++) deep += *p == '/';
    rootSeen(&ini, name, (size_t)(last - name), deep);
  }
  for (int i = 0; i < z->n; i++) if (!dotted(z->e[i].name)) soundSeen(&sound, &ini, z->e[i].name, &pictures);
  if (ini.deep == NOWHERE && sound.deep == NOWHERE) return pictures ? "it has no pack.ini" : "it holds no pack: no pack.ini, no .wav in music or sfx, and no .txt in texts";
  *root = ini.deep < NOWHERE ? ini : sound;
  if (sound.deep <= root->deep) rootSeen(root, sound.name, sound.len, root->deep);   // (sounds beside the pack.ini's folder, or above it)
  return root->two || (sound.two && sound.deep <= root->deep) ? "it holds more than one pack, or files of one outside its folder" : NULL;
}
static int keeps(const char* rest) {                       // a file of a pack
  const size_t n = strcspn(rest, "/"); const int k = rest[n] ? kindOf(rest, n) : -1;
  if (dotted(rest) || !rest[0] || rest[strlen(rest) - 1] == '/' || !utf8(rest)) return 0;   // (a name of an old code page is a note's: the game's are digits and plain letters)
  const int ini = !rest[n] && same(rest, "pack.ini", n);
  if (rest[n] ? k < 0 || !endsIn(rest, KINDS[k].ends) : !ini && !endsIn(rest, ROOT_ENDS)) return 0;
  return ini || rest[n] ? 2 : 1;                           // (2: to be spelled small)
}
static void spellSmall(char* rest) {                       // as the game asks for it, where a file system minds the case; a dialogue table's six digits stay
  const int table = same(rest, "texts/", 6) && strspn(rest + 6, "0123456789abcdefABCDEF") == 6 && rest[12] == '.';
  for (int i = 0; rest[i]; i++) if (!table || i < 6 || i > 11) rest[i] = (char)lower((unsigned char)rest[i]);
}
static const char* sorted(Zip* z, Root* root) {   // every entry judged, and what to write of them
  uint64_t all = 0;
  for (int i = 0; i < z->n; i++) { const char* why = strays(z->e[i].name); if (why) { z->bad = z->e[i].name; return why; } }
  const char* why = rootFind(z, root);
  if (why) return why;
  for (int i = 0; i < z->n; i++) {
    Entry* e = &z->e[i]; char* rest = e->name + root->len;
    if (strncmp(e->name, root->name, root->len)) continue;
    const int kept = e->link ? 0 : keeps(rest);
    if (!kept) continue;
    z->bad = e->name;
    if ((why = badName(rest))) return why;
    if (e->flags & 1) return "it is encrypted";
    if (e->method != 0 && e->method != 8) return "it is packed in a way the game does not read: make a plain .zip";
    if (e->disk) return "it is in another part of a split archive";
    if (e->size == 0xFFFFFFFF || e->packed == 0xFFFFFFFF || e->at == 0xFFFFFFFF) return BIG64;
    if (e->size > FILE_MAX || e->packed > FILE_MAX + (1 << 20)) return "it is over 128 MB";
    if (!e->method && e->packed != e->size) return "its sizes do not agree";
    if ((all += e->size) > 0x7FFFFFFF) return "the pack is over 2 GB";
    if (kept == 2) spellSmall(rest);
    e->rest = rest; z->kept++; z->bad = NULL;
  }
  return z->kept ? NULL : "it holds no file of a pack";
}
// The pack's name: its folder's, else the file's without its ending.
static const char* nameOf(const Root* root, const char* said, char name[CT_ART_NAME]) {
  const size_t rootLen = root->len; size_t n = rootLen ? rootLen - 1 : strlen(said), from = n;
  const char* s = rootLen ? root->name : said;
  while (from && s[from - 1] != '/' && (rootLen || s[from - 1] != '\\')) from--;
  s += from; n -= from;
  if (!rootLen && n > 4 && same(s + n - 4, ".zip", 4)) n -= 4;
  name[0] = 0;
  if (!n || n >= CT_ART_NAME) return "the pack's name is none, or over 63 bytes: give its folder in the archive another";
  memcpy(name, s, n);
  name[n] = 0;
  const int old = !utf8(name);                             // (an old code page's, and which one is not said: its letters are not known)
  for (char* c = name; *c; c++) if ((unsigned char)*c < ' ' || *c == 0x7F || strchr("<>:\"|?*", *c) || (old && (unsigned char)*c > 0x7F)) *c = '_';
  if (name[n - 1] == '.' || name[n - 1] == ' ') name[n - 1] = '_';
  return name[0] == '.' || device(name, n) || !ctArtNameFits(name) ? "the pack's name does not fit: none that starts with a dot, has ## or a space at an end, or is a device's" : NULL;
}

// ---- Written ----
static const char* fileGet(Zip* z, const Entry* e, uint8_t** to) {   // a file's bytes, free()
  uint8_t h[LOCAL];
  if (!readAt(z, e->at, h, LOCAL) || rd32(h) != 0x04034B50) return "it is not where the directory says";
  const uint64_t at = (uint64_t)e->at + LOCAL + rd16(h + 26) + rd16(h + 28);
  if (at + e->packed > z->dirAt) return "it is not where the directory says";
  uint8_t* in = (uint8_t*)malloc((size_t)e->packed + 1), * out = e->method && in ? (uint8_t*)malloc((size_t)e->size + 1) : in;
  const char* why = !out ? "there is not enough memory for it" : !readAt(z, (uint32_t)at, in, e->packed) ? "it cannot be read" : NULL;
  if (!why && e->method && !ctInflate(in, e->packed, out, e->size)) why = "it is damaged, or not of the size it says";
  if (!why && ctCrc32(0, out, e->size) != e->crc) why = "it is damaged: its checksum is another";
  if (in != out) free(in);
  if (why) free(out); else *to = out;
  return why;
}
static const char* fileWrite(const char* path, const uint8_t* p, size_t n) {
  char folder[CT_ART_PATH];
  snprintf(folder, sizeof folder, "%s", path);
  *strrchr(folder, '/') = 0;
  if (!ctArtFolderMake(folder)) return "its folder cannot be made";
  if (ctArtPathIs(path, 0)) return "it is in the archive twice";
  FILE* f = ctArtNew(path);
  if (!f) return "it cannot be written";
  const int ok = fwrite(p, 1, n, f) == n;
  return fclose(f) || !ok ? "it cannot be written: is the disk full?" : NULL;
}
// The files of a try that failed, and the folders that leaves empty. No other file: whatever else is there stays, and its folder.
static void undo(const Zip* z, const char* tmp) {
  char path[CT_ART_PATH]; const size_t top = strlen(tmp);
  for (int i = z->n; i-- > 0;) {
    if (!z->e[i].rest) continue;
    snprintf(path, sizeof path, "%s/%s", tmp, z->e[i].rest);
    ctArtGone(path);
    for (char* c; (c = strrchr(path, '/')) && (size_t)(c - path) >= top;) { *c = 0; if (!ctArtFolderGone(path)) break; }
  }
  ctArtFolderGone(tmp);
}
static const char* unpacked(Zip* z, const char* tmp, const char* to) {
  char path[CT_ART_PATH]; const char* why = NULL;
  for (int i = 0; !why && i < z->n; i++) {
    const Entry* e = &z->e[i]; uint8_t* p = NULL;
    if (!e->rest) continue;
    snprintf(path, sizeof path, "%s/%s", tmp, e->rest);
    if (!(why = fileGet(z, e, &p))) why = fileWrite(path, p, e->size);
    free(p);
    if (why) z->bad = e->name;
  }
  if (!why) ctArtScaleWhy(tmp, &why);
  if (!why && !ctArtRename(tmp, to)) why = "its folder cannot be given its name: another program may be using it. Try again";
  return why;
}
int CtPackInstall(const char* zip, const char* saidName, const char* packs, char name[CT_ART_NAME], char* say, size_t sayN) {
  Zip z; Root root = { "", 0, 0, 0 }; const char* why = NULL; char tmp[CT_ART_PATH], to[CT_ART_PATH], bad[101] = ""; int taken = 0;
  memset(&z, 0, sizeof z); name[0] = 0;
  z.f = ctArtOpen(zip);
  if (!z.f) why = "it cannot be opened";
  if (!why) why = endRead(&z);
  if (!why) why = dirRead(&z);
  if (!why) why = sorted(&z, &root);
  if (!why) why = nameOf(&root, saidName, name);
  if (!why && strlen(packs) + CT_ART_NAME + PATH_BYTES + 16 > CT_ART_PATH) why = "the path of the packs' folder is too long";
  if (!why) {
    snprintf(to, sizeof to, "%s/%s", packs, name); snprintf(tmp, sizeof tmp, "%s/.new-%s", packs, name);   // (the list shows no name with a dot first)
    taken = ctArtPathIs(to, 1) || ctArtPathIs(to, 0);
    if (!taken && ctArtPathIs(tmp, 1)) undo(&z, tmp);      // (a try that was stopped in the middle)
    if (!taken && (ctArtPathIs(tmp, 1) || ctArtPathIs(tmp, 0))) why = "a folder of an earlier try is in the way: delete the one in packs that starts with .new-";
    else if (!taken && (why = unpacked(&z, tmp, to))) undo(&z, tmp);
  }
  int others = -z.kept;
  for (int i = 0; !why && !taken && i < z.n; i++) { const size_t n = strlen(z.e[i].name); others += n && z.e[i].name[n - 1] != '/'; }
  if (z.bad) snprintf(bad, sizeof bad, "%s", z.bad);
  for (char* c = bad; *c && !utf8(z.bad); c++) if ((unsigned char)*c > 0x7F) *c = '?';
  if (taken) snprintf(say, sayN, "a pack named %s is there already, and stays as it is: to have this one in its place, delete or rename that folder first", name);
  else if (why && z.bad) snprintf(say, sayN, "%s: %s", bad, why);
  else if (why) snprintf(say, sayN, "%s", why);
  else if (others) snprintf(say, sayN, "%d file%s, and %d other%s in the archive left out", z.kept, z.kept == 1 ? "" : "s", others, others == 1 ? "" : "s");
  else snprintf(say, sayN, "%d file%s", z.kept, z.kept == 1 ? "" : "s");
  for (char* c = say; *c; c++) if ((unsigned char)*c < ' ' || *c == 0x7F) *c = '?';   // (a stranger's name on a terminal)
  free(z.dir); free(z.e);
  if (z.f) fclose(z.f);
  return taken ? CT_PACK_TAKEN : why ? CT_PACK_REFUSED : CT_PACK_INSTALLED;
}
int CtPackZipIs(const char* path) {
  uint8_t b[4] = { 0 }; FILE* f = ctArtOpen(path);
  const int got = f && fread(b, 1, 4, f) == 4;
  if (f) fclose(f);
  return got && (rd32(b) == 0x04034B50 || rd32(b) == 0x06054B50);
}

// ---- The ones in packs/ ----
int CtPackZipNamed(const char* name) {
  const size_t n = strlen(name);
  return n > 4 && n < CT_ZIP_NAME && name[0] != '.' && !strstr(name, "##") && same(name + n - 4, ".zip", 4);
}
static struct { char (*names)[CT_ZIP_NAME]; int max, n; } s_zips;
static void zipSeen(void* to, const char* name) {          // (the first `max` by name, kept in order)
  char path[CT_ART_PATH]; int i;
  (void)to;
  if (!CtPackZipNamed(name)) return;
  snprintf(path, sizeof path, "packs/%s", name);
  if (!ctArtPathIs(path, 0)) return;
  for (i = s_zips.n < s_zips.max ? s_zips.n : s_zips.max; i > 0 && strcmp(name, s_zips.names[i - 1]) < 0; i--)
    if (i < s_zips.max) memcpy(s_zips.names[i], s_zips.names[i - 1], CT_ZIP_NAME);
  if (i < s_zips.max) snprintf(s_zips.names[i], CT_ZIP_NAME, "%s", name);
  s_zips.n++;
}
int CtPackZips(char names[][CT_ZIP_NAME], int max) {
  s_zips.names = names; s_zips.max = max; s_zips.n = 0;
  ctArtFolderEach("packs", zipSeen, NULL);
  return s_zips.n;
}
