// player_files_ask.c -- src/platform/player_files.c on a desktop, for tools/player_files_check.py.
//
//   ct_player_files pack <out>        a container this build runs on, of zeros: no byte of the game, every check's fields
//   ct_player_files run <folder>      runs | refused: <why>
//   ct_player_files name <file>       <the name it is kept under> | refused: <why>
//   ct_player_files wide <file>       runs | refused: <why>
//   ct_player_files wide<n> <out>     a Steam margins file of version n with nothing in it
#include "player_files.h"
#include "assets.h"
#include "data_revision.h"
#include "datapack.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t* d; size_t n, cap; } Buf;
static void put(Buf* b, const void* p, size_t n) {
  if (b->n + n > b->cap) {
    b->cap = (b->n + n) * 2;
    b->d = (uint8_t*)realloc(b->d, b->cap);
    if (!b->d) exit(2);
  }
  if (p) memcpy(b->d + b->n, p, n); else memset(b->d + b->n, 0, n);
  b->n += n;
}
static void le(Buf* b, uint64_t v, int bytes) { for (int i = 0; i < bytes; i++) { uint8_t c = (uint8_t)(v >> (8 * i)); put(b, &c, 1); } }

static void name(Buf* b, const char* s) { uint8_t n = (uint8_t)strlen(s); put(b, &n, 1); put(b, s, n); }

// One entry of the container: its blob goes to `blobs`, its line to `dir` (tools/gen/pack_tables.py has the format).
static void entryOf(Buf* dir, Buf* blobs, uint32_t count, uint32_t type, uint32_t id, const Buf* blob) {
  le(dir, type, 4); le(dir, id, 4); le(dir, 12 + 16 * (uint64_t)count + blobs->n, 4); le(dir, blob->n, 4);
  put(blobs, blob->d, blob->n);
}

static int writePack(const char* out) {
  const uint32_t count = (uint32_t)ctTableDescCount + 5;
  Buf dir = { 0 }, blobs = { 0 }, b = { 0 };
  put(&b, "\0\0\0\0", 4); entryOf(&dir, &blobs, count, CT_ASSET_TABLE, 0, &b);
  b.n = 0; le(&b, CT_DATA_REVISION, 8); entryOf(&dir, &blobs, count, CT_ASSET_REVISION, 0, &b);
  b.n = 0; put(&b, "CTTB", 4); le(&b, 1, 4); le(&b, sizeof(void*), 4); le(&b, 1, 4);
  le(&b, (uint64_t)ctTableDescCount, 4); le(&b, (uint64_t)ctTableDefineCount, 4); le(&b, ctTableSetHash, 8);
  entryOf(&dir, &blobs, count, 64, 0, &b);
  for (int t = 0; t < ctTableDescCount; t++) {
    const CtTableDesc* d = &ctTableDescs[t];
    const uint32_t elems = d->elemSize ? (uint32_t)(d->size / d->elemSize) : 0, nrel = elems * (uint32_t)d->nPtr;
    b.n = 0; name(&b, d->name);
    while (b.n & 3) put(&b, "", 1);
    le(&b, d->size, 4); le(&b, d->layout, 8); le(&b, nrel, 4);
    for (uint32_t r = 0; r < nrel; r++) le(&b, (r / d->nPtr) * d->elemSize + d->ptrOffs[r % d->nPtr], 4);
    const size_t at = b.n;
    put(&b, NULL, d->size);
    for (uint32_t r = 0; r < nrel; r++) memset(b.d + at + (r / d->nPtr) * d->elemSize + d->ptrOffs[r % d->nPtr], 0xFF, 8);   // (NULL)
    entryOf(&dir, &blobs, count, 65, (uint32_t)t, &b);
  }
  b.n = 0; put(&b, "", 1); entryOf(&dir, &blobs, count, 66, 0, &b);
  b.n = 0; le(&b, (uint64_t)ctTableDefineCount, 4);
  for (int i = 0; i < ctTableDefineCount; i++) { name(&b, ctTableDefines[i].name); le(&b, (uint64_t)ctTableDefines[i].value, 8); }
  entryOf(&dir, &blobs, count, 67, 0, &b);
  Buf f = { 0 };
  put(&f, "CTAS", 4); le(&f, 1, 4); le(&f, count, 4); put(&f, dir.d, dir.n); put(&f, blobs.d, blobs.n);
  FILE* o = fopen(out, "wb");
  const int ok = o && fwrite(f.d, 1, f.n, o) == f.n;
  if (o) fclose(o);
  return ok;
}

static int writeWide(const char* version, const char* out) {
  Buf f = { 0 };
  put(&f, "CTWD", 4); le(&f, (uint64_t)atoi(version), 4);
  put(&f, NULL, 12);
  FILE* o = fopen(out, "wb");
  const int ok = o && fwrite(f.d, 1, f.n, o) == f.n;
  if (o) fclose(o);
  return ok;
}

int main(int argc, char** argv) {
  char why[700] = "";
  if (argc != 3) { printf("usage: ct_player_files pack|run|name|wide|wide<n> <path>\n"); return 2; }
  if (!strcmp(argv[1], "pack") || (!strncmp(argv[1], "wide", 4) && argv[1][4])) {
    const int ok = argv[1][0] == 'p' ? writePack(argv[2]) : writeWide(argv[1] + 4, argv[2]);
    printf("%s\n", ok ? "written" : "NOT written");
    return !ok;
  }
  const char* yes = "runs";
  int ok = 0;
  if (!strcmp(argv[1], "run")) ok = CtPlayerAssetsRun(argv[2], why, sizeof why);
  else if (!strcmp(argv[1], "wide")) ok = CtPlayerWideRuns(argv[2], why, sizeof why);
  else if (!strcmp(argv[1], "name")) { yes = CtPlayerFileName(argv[2], why, sizeof why); ok = yes != NULL; }
  else return 2;
  if (ok) printf("%s\n", yes); else printf("refused: %s\n", why);
  return 0;
}
