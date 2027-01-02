// state_file.h - the container of a saved moment of the game (F5): named parts, each skipped by a program that does not know
// it, and one sum over the whole. No game in it and no files: memory in, memory out. Nothing is believed before the sum and
// every length were checked.
//
//   "CTFS"  u32 version  u32 bytes of the whole file  u32 parts          every number low byte first
//   a part: char id[4]  u16 version  u16 flags  u32 bytes  the bytes
//   "END "  u32 CRC-32 of all before it
//
// The first twelve bytes and the last eight stay as they are in every later version: by them an older program tells a newer
// file from a damaged one. Versions 1-6 (programs up to 1.0) were a struct written raw and have only the first eight.
//
// A part may be a list of columns: u16 tag, u8 width (1, 2, 4, 8), u8 0, u32 count, the values. One table of CtStateField both
// writes and reads it. A tag names one thing for good, is never used again and stands once in a part; a column that is missing
// leaves its members at their default, an unknown one is skipped, and a member may grow or shrink without a word, for the file
// says its own width. Only whole numbers are columns: a real number is saved in whole units (a place in sixteenths of a pixel).
#ifndef CT_STATE_FILE_H
#define CT_STATE_FILE_H
#include <stdint.h>
#include <stddef.h>

#define CT_STATE_FILE_VERSION 7u
#define CT_STATE_ID(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
enum { CT_STATE_NEEDED = 1, CT_STATE_PARTS = 32 };         // the flag of a part without which the moment cannot be restored; the most parts

typedef enum CtStateResult {
  CT_STATE_OK,
  CT_STATE_NOT_ONE,                                        // no saved moment at all
  CT_STATE_OLD,                                            // of a version before this container
  CT_STATE_NEWER,                                          // whole, but of a later program
  CT_STATE_DAMAGED
} CtStateResult;

// ---- Writing. Any failure is kept to the end: only CtStateEnd needs to be asked. ----
typedef struct CtStateOut {
  uint8_t* b; size_t n, cap;
  size_t part;                                             // where the open part begins; 0 = none is open
  uint32_t parts;
  int lent, failed;
  const char* bad;                                         // the field whose value is outside its own range or whose tag stands twice, if that is why
} CtStateOut;
void CtStateBegin(CtStateOut* o, uint8_t* lent, size_t cap);   // into `lent`, which is then all there is; NULL: into memory that grows
void CtStatePartOpen(CtStateOut* o, uint32_t id, unsigned version, unsigned flags);
void CtStateBytes(CtStateOut* o, const void* p, size_t n);
void CtStatePartClose(CtStateOut* o);
int  CtStateEnd(CtStateOut* o);                            // 1 = o->b[0..o->n) is a whole file
void CtStateFree(CtStateOut* o);

// ---- Reading. The parts point into the file, which the caller keeps. ----
typedef struct CtStatePart { uint32_t id; unsigned version, flags; const uint8_t* data; uint32_t bytes; } CtStatePart;
typedef struct CtStateDoc { int parts; CtStatePart part[CT_STATE_PARTS]; } CtStateDoc;
typedef struct CtStateKnown { uint32_t id; unsigned version; } CtStateKnown;   // a part this program reads, up to which version
CtStateResult CtStateParse(CtStateDoc* d, const uint8_t* file, size_t n);
CtStateResult CtStateKnows(const CtStateDoc* d, const CtStateKnown* known, int n);   // NEWER: a part it needs is not among them
const CtStatePart* CtStateFind(const CtStateDoc* d, CtStateKnown part);   // NULL: not there, or of a later version

// ---- Columns ----
typedef struct CtStateField {
  uint16_t tag; uint8_t width;                             // the member's own bytes
  uint32_t rows, each;                                     // the array's rows, and the values side by side in one
  size_t at, stride;
  int64_t dflt, lo, hi;                                    // the values allowed; lo below 0 = the member is signed
  const char* name;
} CtStateField;
#define CT_STATE_COUNT(a) ((uint32_t)(sizeof(a) / sizeof((a)[0])))
#define CT_STATE_OF(Type, member) (((const Type*)0)->member)
#define CT_STATE_WIDTH(value) (sizeof(value) + 0 * sizeof((value) % 2))   // its bytes; `%` is there so that only a whole number compiles
// a member; an array of numbers; one member of every row of an array of structs
#define CT_STATE_ONE(tag, Type, member, dflt, lo, hi) \
  { tag, CT_STATE_WIDTH(CT_STATE_OF(Type, member)), 1, 1, offsetof(Type, member), 0, dflt, lo, hi, #member }
#define CT_STATE_ARRAY(tag, Type, member, dflt, lo, hi) \
  { tag, CT_STATE_WIDTH(CT_STATE_OF(Type, member)[0]), 1, CT_STATE_COUNT(CT_STATE_OF(Type, member)), offsetof(Type, member), 0, dflt, lo, hi, #member }
#define CT_STATE_ROWS(tag, Type, array, member, dflt, lo, hi) \
  { tag, CT_STATE_WIDTH(CT_STATE_OF(Type, array)[0].member), CT_STATE_COUNT(CT_STATE_OF(Type, array)), 1, \
    offsetof(Type, array[0].member), sizeof CT_STATE_OF(Type, array)[0], dflt, lo, hi, #array "." #member }

void CtStateFieldsPut(CtStateOut* o, const CtStateField* f, int n, const void* obj);   // into the open part
// Every member of the table is written: from the part, or its default. DAMAGED leaves `obj` half written (read into a copy, never
// into the live game) and `*bad` at the field's name, or NULL.
CtStateResult CtStateFieldsGet(const CtStatePart* p, const CtStateField* f, int n, void* obj, const char** bad);
#endif
