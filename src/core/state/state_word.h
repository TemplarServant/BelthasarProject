// Numbers of two and three bytes as the game keeps them, low byte first, for the views of its state (src/core/state/).
//
// A view is a struct of bytes laid over the game's 128 KB, so that code says `sheet->weapon` instead of an address. It holds
// uint8_t, the two types below and other views, nothing wider: then it has no padding, may lie at an odd address and reads the
// same on every machine. A view is reached through its function (ctSheet, party.h), never by adding to the 128 KB: where the
// bytes lie is that function's business alone.
#ifndef CT_STATE_WORD_H
#define CT_STATE_WORD_H
#include <stdint.h>
#include <stddef.h>

typedef struct CtLe16 { uint8_t lo, hi; } CtLe16;
typedef struct CtLe24 { uint8_t lo, mid, hi; } CtLe24;

static inline int  ct16(const CtLe16* w) { return w->lo | w->hi << 8; }                     // 0..65535
static inline int  ct16s(const CtLe16* w) { return (int16_t)(w->lo | w->hi << 8); }         // -32768..32767
static inline void ct16Set(CtLe16* w, int v) { w->lo = (uint8_t)v; w->hi = (uint8_t)(v >> 8); }
static inline int  ct24(const CtLe24* w) { return w->lo | w->mid << 8 | w->hi << 16; }
static inline void ct24Set(CtLe24* w, int v) { w->lo = (uint8_t)v; w->mid = (uint8_t)(v >> 8); w->hi = (uint8_t)(v >> 16); }

// A lone number of two bytes, by the name of its first one: ctWord(mem, MR_FIELD_LOCATION).
static inline int  ctWord(const uint8_t* mem, int at) { return ct16((const CtLe16*)(mem + at)); }
static inline void ctWordSet(uint8_t* mem, int at, int v) { ct16Set((CtLe16*)(mem + at), v); }

// A field's place in its record: a layout that moved it does not compile.
#define CT_VIEW_AT(view, field, at) typedef char view##_##field##_at[offsetof(view, field) == (at) ? 1 : -1]
#define CT_VIEW_SIZE(view, size)    typedef char view##_size[sizeof(view) == (size) ? 1 : -1]

#endif
