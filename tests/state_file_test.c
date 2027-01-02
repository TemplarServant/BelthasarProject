// state_file_test.c - the container of a saved moment (src/core/saved/state_file.c) with made-up files: what is written comes
// back, a later or an earlier program's file is read as far as it goes, and a damaged one is refused. No game data.
// Run by tests/test_state_file.py; each file is read from a block of exactly its size, so that a read past it is seen.
#include "state_file.h"
#include "crc32.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Row { int32_t x; uint8_t on; int16_t step; } Row;
typedef struct Room { int32_t count; uint8_t table[5]; uint32_t at; Row row[3]; int64_t far; int32_t later; } Room;
enum { X_MAX = 1000 };
#define FIELDS(Xwidth) \
  { 1, 4, 1, 1, offsetof(Room, count), 0, 3, 0, 64, "count" }, CT_STATE_ARRAY(2, Room, table, 9, 0, 255), \
  CT_STATE_ONE(3, Room, at, 0, 0, UINT32_MAX), CT_STATE_ROWS(4, Room, row, x, -1, -X_MAX, X_MAX), \
  CT_STATE_ROWS(5, Room, row, on, 1, 0, 1), CT_STATE_ROWS(6, Room, row, step, 0, INT16_MIN, INT16_MAX), \
  CT_STATE_ONE(7, Room, far, 0, INT64_MIN, INT64_MAX)
static const CtStateField FIELD[] = { FIELDS(4), CT_STATE_ONE(8, Room, later, 77, -5, 77) };
enum { N = (int)(sizeof FIELD / sizeof FIELD[0]), N_BEFORE = N - 1 };   // a program before the last member
static const CtStateKnown ROOM = { CT_STATE_ID('R', 'O', 'O', 'M'), 1 }, NOTE = { CT_STATE_ID('N', 'O', 'T', 'E'), 2 };

static int s_failed, s_checks;
static void check(int ok, const char* what) { s_checks++; if (!ok) { s_failed++; if (s_failed <= 20) printf("state-file: FAIL: %s\n", what); } }

static uint32_t s_seed = 2463534242u;
static uint32_t roll(uint32_t n) { s_seed ^= s_seed << 13; s_seed ^= s_seed >> 17; s_seed ^= s_seed << 5; return s_seed % n; }

static Room made(void) {
  Room r; memset(&r, 0, sizeof r);
  r.count = 64; r.at = 4000000000u; r.far = INT64_MIN + 5; r.later = -5;
  for (int i = 0; i < 5; i++) r.table[i] = (uint8_t)(250 + i);
  for (int i = 0; i < 3; i++) { r.row[i].x = i * 700 - X_MAX; r.row[i].on = (uint8_t)(i & 1); r.row[i].step = (int16_t)(-300 * i); }
  return r;
}
static int same(const Room* a, const Room* b) {
  int ok = a->count == b->count && !memcmp(a->table, b->table, 5) && a->at == b->at && a->far == b->far && a->later == b->later;
  for (int i = 0; i < 3; i++) ok &= a->row[i].x == b->row[i].x && a->row[i].on == b->row[i].on && a->row[i].step == b->row[i].step;
  return ok;
}
static void sealed(uint8_t* f, size_t n) {                 // the sum made right again, as a bad writer would
  const uint32_t c = ctCrc32(0, f, n - 8);
  for (int i = 0; i < 4; i++) f[n - 4 + i] = (uint8_t)(c >> 8 * i);
}
static CtStateOut written(const Room* r, int fields, unsigned noteFlags, unsigned roomVersion) {
  CtStateOut o; CtStateBegin(&o, NULL, 0);
  CtStatePartOpen(&o, NOTE.id, NOTE.version, noteFlags); CtStateBytes(&o, "abc", 3); CtStatePartClose(&o);
  CtStatePartOpen(&o, ROOM.id, roomVersion, CT_STATE_NEEDED); CtStateFieldsPut(&o, FIELD, fields, r); CtStatePartClose(&o);
  check(CtStateEnd(&o), "a file is written");
  return o;
}
static CtStateResult readRoom(const uint8_t* file, size_t n, const CtStateField* f, int fields, Room* out) {
  uint8_t* b = (uint8_t*)malloc(n ? n : 1); CtStateDoc d; const char* bad;
  if (n) memcpy(b, file, n);
  CtStateResult res = CtStateParse(&d, b, n);
  if (res == CT_STATE_OK) res = CtStateKnows(&d, &ROOM, 1);
  const CtStatePart* p = res == CT_STATE_OK ? CtStateFind(&d, ROOM) : NULL;
  if (res == CT_STATE_OK) res = p ? CtStateFieldsGet(p, f, fields, out, &bad) : CT_STATE_DAMAGED;
  free(b);
  return res;
}

static void roundTrip(void) {
  const Room a = made(); Room b; memset(&b, 0x55, sizeof b);
  CtStateOut o = written(&a, N, 0, 1);
  check(readRoom(o.b, o.n, FIELD, N, &b) == CT_STATE_OK && same(&a, &b), "what was written comes back");
  CtStateOut again = written(&b, N, 0, 1);
  check(again.n == o.n && !memcmp(again.b, o.b, o.n), "written again it is the same file");
  static const uint8_t head[16] = { 'C', 'T', 'F', 'S', 7, 0, 0, 0 };
  check(!memcmp(o.b, head, 8) && o.b[8] == (o.n & 255) && o.b[9] == o.n >> 8 && o.b[12] == 2, "the head names version, length and parts");
  CtStateDoc d; CtStateParse(&d, o.b, o.n);
  const CtStatePart* note = CtStateFind(&d, NOTE);
  check(note && note->bytes == 3 && !memcmp(note->data, "abc", 3), "a part of plain bytes comes back");
  uint8_t lent[2048]; CtStateOut l; CtStateBegin(&l, lent, o.n);
  CtStatePartOpen(&l, NOTE.id, 2, 0); CtStateBytes(&l, "abc", 3); CtStatePartClose(&l);
  CtStatePartOpen(&l, ROOM.id, 1, CT_STATE_NEEDED); CtStateFieldsPut(&l, FIELD, N, &a); CtStatePartClose(&l);
  check(CtStateEnd(&l) && l.n == o.n && !memcmp(lent, o.b, o.n), "lent memory of just its size is enough");
  CtStateFree(&again); CtStateFree(&o);
}
static void otherPrograms(void) {
  const Room a = made(); Room b, want;
  CtStateOut o = written(&a, N, 0, 1);                     // a later program's column: unknown, skipped
  want = a; want.later = 0; memset(&b, 0, sizeof b);
  check(readRoom(o.b, o.n, FIELD, N_BEFORE, &b) == CT_STATE_OK && same(&want, &b), "an unknown column is skipped");
  CtStateFree(&o);
  o = written(&a, N_BEFORE, 0, 1); want.later = 77; memset(&b, 0, sizeof b);
  check(readRoom(o.b, o.n, FIELD, N, &b) == CT_STATE_OK && same(&want, &b), "a missing column takes its default");
  CtStateFree(&o);
  o = written(&a, N, CT_STATE_NEEDED, 1);
  check(readRoom(o.b, o.n, FIELD, N, &b) == CT_STATE_NEWER, "an unknown part that is needed: of a later program");
  CtStateFree(&o);
  o = written(&a, N, 0, 2);
  check(readRoom(o.b, o.n, FIELD, N, &b) == CT_STATE_NEWER, "a known part of a later version: of a later program");
  CtStateDoc d; CtStateParse(&d, o.b, o.n);
  check(!CtStateFind(&d, ROOM) && CtStateFind(&d, NOTE), "a part of a later version is not found");
  o.b[4] = 8; sealed(o.b, o.n);
  check(CtStateParse(&d, o.b, o.n) == CT_STATE_NEWER, "a whole file of a later version");
  o.b[o.n - 20] ^= 1;
  check(CtStateParse(&d, o.b, o.n) == CT_STATE_DAMAGED, "...and a damaged one");
  o.b[4] = 6;
  check(CtStateParse(&d, o.b, o.n) == CT_STATE_OLD, "a file of 1.0");
  check(CtStateParse(&d, (const uint8_t*)"P6 1", 4) == CT_STATE_NOT_ONE && CtStateParse(&d, NULL, 0) == CT_STATE_NOT_ONE, "no saved moment at all");
  CtStateFree(&o);

  typedef struct Wide { int64_t x[4]; uint16_t on[2]; int8_t step[3]; } Wide;   // the same tags, other widths and counts
  static const CtStateField WIDE[] = { CT_STATE_ARRAY(4, Wide, x, -9, INT64_MIN, INT64_MAX), CT_STATE_ARRAY(5, Wide, on, 0, 0, 1),
                                       CT_STATE_ARRAY(6, Wide, step, 0, INT8_MIN, INT8_MAX) };
  Room small = a; Wide w; const char* bad = "";
  small.row[1].step = -100; small.row[2].step = 127;
  o = written(&small, N, 0, 1); CtStateParse(&d, o.b, o.n);
  check(CtStateFieldsGet(CtStateFind(&d, ROOM), WIDE, 3, &w, &bad) == CT_STATE_OK && w.x[0] == -1000 && w.x[2] == 400 && w.x[3] == -9 &&
        w.on[1] == 1 && w.step[1] == -100 && w.step[2] == 127, "wider and narrower members, more rows and fewer");
  CtStateFree(&o);
  o = written(&a, N, 0, 1); CtStateParse(&d, o.b, o.n);
  check(CtStateFieldsGet(CtStateFind(&d, ROOM), WIDE, 3, &w, &bad) == CT_STATE_DAMAGED && !strcmp(bad, "step"), "a value that does not fit is named, not cut");
  CtStateFree(&o);
}
static void badWriting(void) {
  Room a = made(); CtStateOut o; uint8_t lent[64];
  a.row[2].x = X_MAX + 1;
  CtStateBegin(&o, NULL, 0); CtStatePartOpen(&o, ROOM.id, 1, 0); CtStateFieldsPut(&o, FIELD, N, &a); CtStatePartClose(&o);
  check(!CtStateEnd(&o) && o.bad && !strcmp(o.bad, "row.x"), "a value out of its range is not written, and is named");
  CtStateFree(&o);
  a = made();
  CtStateBegin(&o, NULL, 0); CtStatePartOpen(&o, ROOM.id, 1, 0);
  CtStateFieldsPut(&o, FIELD, N, &a); CtStateFieldsPut(&o, FIELD + 1, 1, &a); CtStatePartClose(&o);
  check(!CtStateEnd(&o) && o.bad && !strcmp(o.bad, "table"), "the same tag twice is not written, and is named");
  CtStateFree(&o);
  CtStateBegin(&o, lent, sizeof lent); CtStatePartOpen(&o, NOTE.id, 1, 0); CtStateBytes(&o, &a, sizeof a); CtStatePartClose(&o);
  check(!CtStateEnd(&o), "lent memory that is too small");
  CtStateBegin(&o, NULL, 0); CtStatePartOpen(&o, NOTE.id, 1, 0);
  check(!CtStateEnd(&o), "a part left open"); CtStateFree(&o);
  CtStateBegin(&o, NULL, 0); CtStateFieldsPut(&o, FIELD, N, &a); check(!CtStateEnd(&o), "columns outside a part"); CtStateFree(&o);
  CtStateBegin(&o, NULL, 0);
  for (uint32_t i = 0; i <= CT_STATE_PARTS; i++) { CtStatePartOpen(&o, i + 1, 1, 0); CtStatePartClose(&o); }
  check(!CtStateEnd(&o), "a part too many"); CtStateFree(&o);
  CtStateBegin(&o, NULL, 0);
  for (int i = 0; i < 2; i++) { CtStatePartOpen(&o, NOTE.id, 1, 0); CtStatePartClose(&o); }
  CtStateDoc d; CtStateEnd(&o); check(CtStateParse(&d, o.b, o.n) == CT_STATE_DAMAGED, "the same part twice"); CtStateFree(&o);

  o = written(&a, N, 0, 1); CtStateParse(&d, o.b, o.n);    // the last column, one number of four bytes, given the first one's tag
  uint8_t* last = o.b + (CtStateFind(&d, ROOM)->data - o.b) + CtStateFind(&d, ROOM)->bytes - 12;
  check(last[0] == 8 && last[2] == 4, "the last column"); last[0] = 1; sealed(o.b, o.n);
  const char* bad = NULL; Room b; CtStateParse(&d, o.b, o.n);
  check(CtStateFieldsGet(CtStateFind(&d, ROOM), FIELD, N, &b, &bad) == CT_STATE_DAMAGED && bad && !strcmp(bad, "count"), "the same tag twice is not read");
  CtStateFree(&o);
}
static void damage(void) {
  const Room a = made(); Room b; int cuts = 0, bits = 0, whole = 0; enum { RANDOM = 100000 };
  CtStateOut o = written(&a, N, 0, 1);
  for (size_t n = 0; n < o.n; n++) { cuts++; check(readRoom(o.b, n, FIELD, N, &b) != CT_STATE_OK, "a file cut short"); }
  for (size_t i = 0; i < o.n * 8; i++) {
    bits++; o.b[i / 8] ^= (uint8_t)(1 << i % 8);
    check(readRoom(o.b, o.n, FIELD, N, &b) != CT_STATE_OK, "a bit turned");
    o.b[i / 8] ^= (uint8_t)(1 << i % 8);
  }
  uint8_t* f = (uint8_t*)malloc(o.n + 16);
  for (int k = 0; k < RANDOM; k++) {                       // bytes changed under a sum that is right: nothing is read past the file,
    size_t n = o.n;                                        // and what is accepted is within its ranges
    memcpy(f, o.b, n); memset(f + n, 0, 16);
    if (k % 4 == 3) n = n - roll(80) + roll(16);
    for (uint32_t c = 1 + roll(4); c--; ) f[16 + roll((uint32_t)n - 24)] = (uint8_t)(roll(3) ? roll(256) : roll(2) * 255);
    if (n > 24) { memcpy(f + n - 8, "END ", 4); for (int i = 0; i < 4; i++) f[8 + i] = (uint8_t)(n >> 8 * i); sealed(f, n); }
    if (readRoom(f, n, FIELD, N, &b) != CT_STATE_OK) continue;
    whole++; check(b.count >= 0 && b.count <= 64 && b.row[1].x >= -X_MAX && b.row[1].x <= X_MAX && b.row[0].on <= 1 && b.later <= 77, "a value outside its range was let in");
  }
  printf("state-file: a file of %d bytes: %d cuts and %d turned bits refused; %d files with changed bytes read, %d of them whole\n",
         (int)o.n, cuts, bits, RANDOM, whole);
  free(f); CtStateFree(&o);
}

int main(void) {
  roundTrip(); otherPrograms(); badWriting(); damage();
  printf("state-file: %d checks, %d failed\n", s_checks, s_failed);
  return s_failed != 0;
}
