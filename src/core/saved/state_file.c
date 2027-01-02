// state_file.c - see state_file.h.
#include "state_file.h"
#include "crc32.h"
#include <stdlib.h>
#include <string.h>

enum { HEAD = 16, PART_HEAD = 12, COLUMN_HEAD = 8, TAIL = 8 };

static uint64_t rd(const uint8_t* p, int width) {
  uint64_t v = 0;
  for (int i = width; i--; ) v = v << 8 | p[i];
  return v;
}
static void wr(uint8_t* p, uint64_t v, int width) { for (int i = 0; i < width; i++) p[i] = (uint8_t)(v >> 8 * i); }

// ---- Writing ----
static uint8_t* room(CtStateOut* o, size_t n) {            // n more bytes, or NULL
  if (o->failed) return NULL;
  if (n > o->cap - o->n) {
    size_t cap = o->cap * 2 + n;
    uint8_t* b = o->lent ? NULL : (uint8_t*)realloc(o->b, cap);
    if (!b) { o->failed = 1; return NULL; }
    o->b = b; o->cap = cap;
  }
  o->n += n;
  return o->b + o->n - n;
}
static void number(CtStateOut* o, uint64_t v, int width) { uint8_t* p = room(o, (size_t)width); if (p) wr(p, v, width); }
void CtStateBytes(CtStateOut* o, const void* p, size_t n) { uint8_t* to = room(o, n); if (to && n) memcpy(to, p, n); }

void CtStateBegin(CtStateOut* o, uint8_t* lent, size_t cap) {
  memset(o, 0, sizeof *o);
  if (lent) { o->b = lent; o->cap = cap; o->lent = 1; }
  CtStateBytes(o, "CTFS", 4); number(o, CT_STATE_FILE_VERSION, 4); number(o, 0, 8);   // (its length and parts: CtStateEnd)
}
void CtStatePartOpen(CtStateOut* o, uint32_t id, unsigned version, unsigned flags) {
  if (o->part || o->parts == CT_STATE_PARTS) o->failed = 1;
  o->part = o->n; o->parts++;
  number(o, id, 4); number(o, version, 2); number(o, flags, 2); number(o, 0, 4);
}
void CtStatePartClose(CtStateOut* o) {
  if (!o->part) o->failed = 1;
  if (!o->failed) wr(o->b + o->part + 8, o->n - o->part - PART_HEAD, 4);
  o->part = 0;
}
int CtStateEnd(CtStateOut* o) {
  if (o->part || o->n + TAIL > UINT32_MAX) o->failed = 1;
  if (!o->failed) { wr(o->b + 8, o->n + TAIL, 4); wr(o->b + 12, o->parts, 4); }
  const uint32_t sum = o->failed ? 0 : ctCrc32(0, o->b, o->n);
  CtStateBytes(o, "END ", 4); number(o, sum, 4);
  return !o->failed;
}
void CtStateFree(CtStateOut* o) { if (!o->lent) free(o->b); memset(o, 0, sizeof *o); }

// ---- Reading ----
CtStateResult CtStateParse(CtStateDoc* d, const uint8_t* file, size_t n) {
  d->parts = 0;
  if (n < 4 || memcmp(file, "CTFS", 4)) return CT_STATE_NOT_ONE;
  if (n < 8) return CT_STATE_DAMAGED;
  const uint32_t version = (uint32_t)rd(file + 4, 4);
  if (version < CT_STATE_FILE_VERSION) return CT_STATE_OLD;
  if (n < HEAD + TAIL || rd(file + 8, 4) != n) return CT_STATE_DAMAGED;
  const uint8_t* p = file + HEAD;
  const uint8_t* end = file + n - TAIL;
  if (memcmp(end, "END ", 4) || rd(end + 4, 4) != ctCrc32(0, file, n - TAIL)) return CT_STATE_DAMAGED;
  const uint32_t parts = (uint32_t)rd(file + 12, 4);
  if (version > CT_STATE_FILE_VERSION || parts > CT_STATE_PARTS) return CT_STATE_NEWER;
  for (uint32_t i = 0; i < parts; i++) {
    if (end - p < PART_HEAD) return CT_STATE_DAMAGED;
    const CtStatePart part = { (uint32_t)rd(p, 4), (unsigned)rd(p + 4, 2), (unsigned)rd(p + 6, 2), p + PART_HEAD, (uint32_t)rd(p + 8, 4) };
    if (part.bytes > (size_t)(end - part.data)) return CT_STATE_DAMAGED;
    for (uint32_t k = 0; k < i; k++) if (d->part[k].id == part.id) return CT_STATE_DAMAGED;
    d->part[i] = part;
    p = part.data + part.bytes;
  }
  if (p != end) return CT_STATE_DAMAGED;
  d->parts = (int)parts;
  return CT_STATE_OK;
}
CtStateResult CtStateKnows(const CtStateDoc* d, const CtStateKnown* known, int n) {
  for (int i = 0; i < d->parts; i++) {
    const CtStatePart* p = &d->part[i];
    int reads = !(p->flags & CT_STATE_NEEDED);
    for (int k = 0; k < n; k++) reads |= known[k].id == p->id && known[k].version >= p->version;
    if (!reads) return CT_STATE_NEWER;
  }
  return CT_STATE_OK;
}
const CtStatePart* CtStateFind(const CtStateDoc* d, CtStateKnown part) {
  for (int i = 0; i < d->parts; i++)
    if (d->part[i].id == part.id) return d->part[i].version <= part.version ? &d->part[i] : NULL;
  return NULL;
}

// ---- Columns ----
static int64_t asSigned(uint64_t v, int width) {           // the value of a signed number of `width` bytes
  const uint64_t top = (uint64_t)1 << (8 * width - 1);
  return (int64_t)((v ^ top) - top);
}
static int64_t memberGet(const uint8_t* m, const CtStateField* f) {
  uint8_t b1; uint16_t b2; uint32_t b4; uint64_t v;
  switch (f->width) {
    case 1: memcpy(&b1, m, 1); v = b1; break;
    case 2: memcpy(&b2, m, 2); v = b2; break;
    case 4: memcpy(&b4, m, 4); v = b4; break;
    default: memcpy(&v, m, 8);
  }
  return f->lo < 0 ? asSigned(v, f->width) : (int64_t)v;
}
static void memberSet(uint8_t* m, const CtStateField* f, int64_t v) {
  const uint8_t b1 = (uint8_t)v; const uint16_t b2 = (uint16_t)v; const uint32_t b4 = (uint32_t)v;
  switch (f->width) {
    case 1: memcpy(m, &b1, 1); break;
    case 2: memcpy(m, &b2, 2); break;
    case 4: memcpy(m, &b4, 4); break;
    default: memcpy(m, &v, 8);
  }
}
static size_t memberAt(const CtStateField* f, uint32_t i) { return f->at + i / f->each * f->stride + (size_t)(i % f->each) * f->width; }
static int hasColumn(const uint8_t* at, const uint8_t* end, unsigned tag) {   // among the columns from `at` to `end`
  while (end - at >= COLUMN_HEAD) {
    if (rd(at, 2) == tag) return 1;
    const uint64_t bytes = rd(at + 2, 2) * rd(at + 4, 4);
    at += COLUMN_HEAD;
    if (bytes > (uint64_t)(end - at)) return 0;
    at += bytes;
  }
  return 0;
}

void CtStateFieldsPut(CtStateOut* o, const CtStateField* f, int n, const void* obj) {
  if (!o->part) o->failed = 1;
  for (; n--; f++) {
    const uint32_t count = f->rows * f->each;
    if (!o->failed && hasColumn(o->b + o->part + PART_HEAD, o->b + o->n, f->tag)) { o->failed = 1; o->bad = f->name; }
    number(o, f->tag, 2); number(o, f->width, 2); number(o, count, 4);
    uint8_t* to = room(o, (size_t)count * f->width);
    for (uint32_t i = 0; to && i < count; i++, to += f->width) {
      const int64_t v = memberGet((const uint8_t*)obj + memberAt(f, i), f);
      if (v < f->lo || v > f->hi) { o->failed = 1; if (!o->bad) o->bad = f->name; }
      wr(to, (uint64_t)v, f->width);
    }
  }
}
CtStateResult CtStateFieldsGet(const CtStatePart* p, const CtStateField* f, int n, void* obj, const char** bad) {
  *bad = NULL;
  for (int k = 0; k < n; k++)
    for (uint32_t i = 0; i < f[k].rows * f[k].each; i++) memberSet((uint8_t*)obj + memberAt(&f[k], i), &f[k], f[k].dflt);
  for (const uint8_t* at = p->data, *end = at + p->bytes; at != end; ) {
    const uint8_t* const column = at;
    if (end - at < COLUMN_HEAD) return CT_STATE_DAMAGED;
    const unsigned tag = (unsigned)rd(at, 2); const int width = (int)rd(at + 2, 2); const uint32_t count = (uint32_t)rd(at + 4, 4);
    at += COLUMN_HEAD;
    if ((width != 1 && width != 2 && width != 4 && width != 8) || count > (size_t)(end - at) / (size_t)width) return CT_STATE_DAMAGED;
    for (int k = 0; k < n; k++) {
      if (f[k].tag != tag) continue;
      if (hasColumn(p->data, column, tag)) { *bad = f[k].name; return CT_STATE_DAMAGED; }
      for (uint32_t i = 0; i < count && i < f[k].rows * f[k].each; i++) {
        const uint64_t u = rd(at + (size_t)i * (size_t)width, width);
        const int64_t v = f[k].lo < 0 ? asSigned(u, width) : (int64_t)u;
        if (v < f[k].lo || v > f[k].hi) { *bad = f[k].name; return CT_STATE_DAMAGED; }
        memberSet((uint8_t*)obj + memberAt(&f[k], i), &f[k], v);
      }
    }
    at += (size_t)count * (size_t)width;
  }
  return CT_STATE_OK;
}
