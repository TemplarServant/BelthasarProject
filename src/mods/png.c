// png.c - PNG pictures read, and those of up to 16 colours written. See png.h.
#include "png.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t SIGNATURE[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
enum { PNG_MORE = 1 << 20 };                               // what a file may have besides its pixels (a profile, notes)

static uint32_t rd32be(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void wr32be(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
uint32_t ctCrc32(uint32_t c, const uint8_t* p, size_t n) {
  static uint32_t t[256];                                  // (t[255] is none of a made table's zeros: the last one written says it is made)
  for (uint32_t i = 0, v; !t[255] && i < 256; t[i++] = v) { v = i; for (int b = 0; b < 8; b++) v = v >> 1 ^ (v & 1 ? 0xEDB88320u : 0); }
  c = ~c;
  for (size_t i = 0; i < n; i++) c = c >> 8 ^ t[(c ^ p[i]) & 255];
  return ~c;
}

// ---- Inflate (RFC 1951) ----
typedef struct { const uint8_t* in; size_t n, at; uint32_t buf; int have; uint8_t* out; size_t cap, len; } Inflate;
typedef struct { uint16_t count[16], sym[288]; } Huffman;   // codes per length, and the symbols in the codes' order

static int infBits(Inflate* s, int need) {                 // -1: the data ran out
  while (s->have < need) {
    if (s->at >= s->n) return -1;
    s->buf |= (uint32_t)s->in[s->at++] << s->have; s->have += 8;
  }
  const int v = (int)(s->buf & ((1u << need) - 1));
  s->buf >>= need; s->have -= need;
  return v;
}
// 0 where the lengths name more codes than there are (an incomplete set is met at the code that is missing).
static int huffBuild(Huffman* h, const uint8_t* len, int n) {
  uint16_t at[16];
  memset(h, 0, sizeof *h);
  for (int i = 0; i < n; i++) h->count[len[i]]++;
  h->count[0] = 0;
  int left = 1;
  for (int l = 1; l < 16; l++) if ((left = left * 2 - h->count[l]) < 0) return 0;
  at[1] = 0;
  for (int l = 1; l < 15; l++) at[l + 1] = (uint16_t)(at[l] + h->count[l]);
  for (int i = 0; i < n; i++) if (len[i]) h->sym[at[len[i]]++] = (uint16_t)i;
  return 1;
}
static int huffSym(Inflate* s, const Huffman* h) {         // (a code's bits come from its top one down; codes of a length are consecutive)
  int code = 0, first = 0, base = 0;
  for (int l = 1; l < 16; l++) {
    const int b = infBits(s, 1);
    if (b < 0) return -1;
    code = code << 1 | b;
    if (code - first < h->count[l]) return h->sym[base + code - first];
    base += h->count[l]; first = (first + h->count[l]) << 1;
  }
  return -1;
}
static int infStored(Inflate* s) {
  s->buf = 0; s->have = 0;                                 // (the rest of the byte)
  if (s->n - s->at < 4) return 0;
  const size_t n = s->in[s->at] | (size_t)s->in[s->at + 1] << 8, inv = s->in[s->at + 2] | (size_t)s->in[s->at + 3] << 8;
  s->at += 4;
  if (n != (~inv & 0xFFFF) || s->n - s->at < n || s->cap - s->len < n) return 0;
  memcpy(s->out + s->len, s->in + s->at, n); s->at += n; s->len += n;
  return 1;
}
static int infCodes(Inflate* s, const Huffman* lit, const Huffman* dst) {
  static const uint16_t LEN[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
  static const uint8_t LENX[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
  static const uint16_t DST[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
                                    4097, 6145, 8193, 12289, 16385, 24577 };
  for (;;) {
    int v = huffSym(s, lit);
    if (v < 0) return 0;
    if (v < 256) { if (s->len == s->cap) return 0; s->out[s->len++] = (uint8_t)v; continue; }
    if (v == 256) return 1;
    if ((v -= 257) >= 29) return 0;
    int x = infBits(s, LENX[v]);
    if (x < 0) return 0;
    const size_t n = (size_t)LEN[v] + (size_t)x;
    if ((v = huffSym(s, dst)) < 0 || v >= 30 || (x = infBits(s, v < 2 ? 0 : v / 2 - 1)) < 0) return 0;
    const size_t back = (size_t)DST[v] + (size_t)x;
    if (back > s->len || s->cap - s->len < n) return 0;
    for (size_t i = 0; i < n; i++, s->len++) s->out[s->len] = s->out[s->len - back];
  }
}
static int infDynamic(Inflate* s) {
  static const uint8_t ORDER[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
  Huffman lit, dst; uint8_t len[288 + 32] = { 0 };
  const int nl = infBits(s, 5) + 257, nd = infBits(s, 5) + 1, nc = infBits(s, 4) + 4;
  if (nl < 257 || nl > 286 || nd < 1 || nd > 30 || nc < 4) return 0;
  for (int i = 0; i < nc; i++) { const int v = infBits(s, 3); if (v < 0) return 0; len[ORDER[i]] = (uint8_t)v; }
  if (!huffBuild(&lit, len, 19)) return 0;
  memset(len, 0, 19);
  for (int i = 0; i < nl + nd;) {
    const int v = huffSym(s, &lit);
    if (v < 0) return 0;
    if (v < 16) { len[i++] = (uint8_t)v; continue; }
    if (v == 16 && !i) return 0;
    const int x = infBits(s, v == 16 ? 2 : v == 17 ? 3 : 7);
    if (x < 0) return 0;
    int n = x + (v == 18 ? 11 : 3);
    const uint8_t of = v == 16 ? len[i - 1] : 0;
    if (i + n > nl + nd) return 0;
    while (n--) len[i++] = of;
  }
  return huffBuild(&dst, len + nl, nd) && huffBuild(&lit, len, nl) && infCodes(s, &lit, &dst);
}
static int infFixed(Inflate* s) {
  static Huffman lit, dst; static int made;                // (once: a stream may be nothing but the ends of such blocks)
  if (!made) {
    uint8_t len[288];
    for (int i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
    huffBuild(&lit, len, 288);
    memset(len, 5, 30);
    huffBuild(&dst, len, 30);
    made = 1;
  }
  return infCodes(s, &lit, &dst);
}
int ctInflate(const uint8_t* in, size_t n, uint8_t* out, size_t cap) {
  Inflate s = { in, n, 0, 0, 0, out, cap, 0 };
  for (int last = 0; !last;) {
    last = infBits(&s, 1);
    const int type = infBits(&s, 2);
    if (last < 0 || type < 0 || type == 3) return 0;
    if (!(type == 0 ? infStored(&s) : type == 1 ? infFixed(&s) : infDynamic(&s))) return 0;
  }
  return s.len == cap;
}
static int zlibInflate(const uint8_t* in, size_t n, uint8_t* out, size_t cap) {   // ...behind a zlib stream's two bytes
  return n >= 2 && (in[0] & 0x0F) == 8 && !(in[1] & 0x20) && !((in[0] << 8 | in[1]) % 31) && ctInflate(in + 2, n - 2, out, cap);
}

// ---- The picture ----
// A row's filter undone in place; `up` is the row above it, undone (NULL: the first), `bpp` the bytes of a pixel (1 for less).
static int pngUnfilter(int type, uint8_t* row, const uint8_t* up, size_t n, size_t bpp) {
  if (type > 4) return 0;
  for (size_t i = 0; i < n; i++) {
    const int a = i >= bpp ? row[i - bpp] : 0, b = up ? up[i] : 0, c = i >= bpp && up ? up[i - bpp] : 0;
    int add = 0;
    if (type == 1) add = a;
    if (type == 2) add = b;
    if (type == 3) add = (a + b) / 2;
    if (type == 4) {                                       // the nearest of the three to a + b - c, in this order
      const int pa = abs(b - c), pb = abs(a - c), pc = abs(a + b - 2 * c);
      add = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
    }
    row[i] = (uint8_t)(row[i] + add);
  }
  return 1;
}
enum { PNG_GREY = 0, PNG_RGB = 2, PNG_INDEXED = 3, PNG_GREY_A = 4, PNG_RGBA = 6 };
typedef struct { int kind, depth, samples, keyed; uint8_t alpha[256]; int key[3]; } PngHead;   // `key`: the clear colour of a kind with no alpha
static int pngKind(PngHead* q, int kind, int depth) {
  q->kind = kind; q->depth = depth;
  q->samples = kind == PNG_RGB ? 3 : kind == PNG_GREY_A ? 2 : kind == PNG_RGBA ? 4 : 1;
  if (kind != PNG_GREY && kind != PNG_RGB && kind != PNG_INDEXED && kind != PNG_GREY_A && kind != PNG_RGBA) return 0;
  if (depth == 8 || (depth == 16 && kind != PNG_INDEXED)) return 1;
  return (depth == 1 || depth == 2 || depth == 4) && q->samples == 1;
}
static void pngClear(PngHead* q, const uint8_t* p, size_t n) {   // the tRNS chunk
  if (q->kind == PNG_INDEXED) memcpy(q->alpha, p, n < 256 ? n : 256);
  if ((q->kind == PNG_GREY || q->kind == PNG_RGB) && n >= 2 * (size_t)q->samples) {
    q->keyed = 1;
    for (int z = 0; z < q->samples; z++) q->key[z] = p[z * 2] << 8 | p[z * 2 + 1];
  }
}
// The row's pixel x as RGBA; 0 = an index its palette does not have.
static int pngPixel(const PngHead* q, const CtPng* o, const uint8_t* row, int x, uint8_t rgba[4], uint8_t* index) {
  int v[4], keyed = q->keyed;
  for (int z = 0; z < q->samples; z++) {
    const size_t at = (size_t)x * q->samples + z;
    if (q->depth == 16) v[z] = row[at * 2] << 8 | row[at * 2 + 1];
    else if (q->depth == 8) v[z] = row[at];
    else v[z] = row[at * q->depth / 8] >> (8 - q->depth - at * q->depth % 8) & ((1 << q->depth) - 1);
    if (keyed && v[z] != q->key[z]) keyed = 0;
  }
  if (q->kind == PNG_INDEXED) {
    if (v[0] >= o->colours) return 0;
    *index = (uint8_t)v[0];
    memcpy(rgba, o->plte + v[0] * 3, 3); rgba[3] = q->alpha[v[0]];
    return 1;
  }
  for (int z = 0; z < q->samples; z++) v[z] = q->depth == 16 ? v[z] >> 8 : v[z] * 255 / ((1 << q->depth) - 1);
  const int grey = q->samples < 3;
  for (int z = 0; z < 3; z++) rgba[z] = (uint8_t)v[grey ? 0 : z];
  rgba[3] = q->kind == PNG_GREY_A ? (uint8_t)v[1] : q->kind == PNG_RGBA ? (uint8_t)v[3] : keyed ? 0 : 255;
  return 1;
}
static const char* pngDecode(const uint8_t* d, size_t n, int w, int h, CtPng* o, int got[2]) {
  static const char* const DAMAGED = "a damaged PNG";
  if (n < 8 || memcmp(d, SIGNATURE, 8)) return "not a PNG";
  uint8_t* z = (uint8_t*)malloc(n);                        // the IDAT chunks' data, one stream
  PngHead q = { 0 }; size_t zn = 0; int end = 0; const char* why = NULL;
  if (!z) return "no memory";
  memset(q.alpha, 255, sizeof q.alpha);
  for (size_t at = 8; !why && !end;) {
    if (n - at < 12) { why = DAMAGED; break; }
    const size_t l = rd32be(d + at); const uint8_t* id = d + at + 4, * p = id + 4;
    if (l > n - at - 12 || rd32be(p + l) != ctCrc32(0, id, l + 4)) { why = DAMAGED; break; }
    at += l + 12;
    if (!q.depth) {                                        // IHDR is the first
      if (memcmp(id, "IHDR", 4) || l != 13) { why = DAMAGED; break; }
      const uint32_t pw = rd32be(p), ph = rd32be(p + 4);
      if (pw != (uint32_t)w || ph != (uint32_t)h) {
        got[0] = pw > 99999 ? 99999 : (int)pw; got[1] = ph > 99999 ? 99999 : (int)ph;
        why = "another size"; break;
      }
      if (!pngKind(&q, p[9], p[8]) || p[10] || p[11]) { why = DAMAGED; break; }
      if (p[12]) { why = "an interlaced PNG"; break; }
    } else if (!memcmp(id, "IDAT", 4)) { memcpy(z + zn, p, l); zn += l; }
    else if (!memcmp(id, "IEND", 4)) end = 1;
    else if (!memcmp(id, "PLTE", 4)) {
      if (l % 3 || l > sizeof o->plte) { why = DAMAGED; break; }
      memcpy(o->plte, p, l); o->colours = (int)(l / 3);
    } else if (!memcmp(id, "tRNS", 4)) { pngClear(&q, p, l); o->clears = 1; }
    else if (!(id[0] & 0x20)) why = DAMAGED;               // (a chunk a reader must know)
  }
  const size_t bits = (size_t)q.samples * q.depth, row = (w * bits + 7) / 8, raw = (row + 1) * h;
  if (!why && zn > raw + raw / 8 + 1024) why = "more data than a picture of its size has";   // (blocks that hold nothing)
  uint8_t* r = why ? NULL : (uint8_t*)malloc(raw), none;
  if (!why) o->rgba = (uint8_t*)malloc((size_t)w * h * 4);
  if (!why && q.kind == PNG_INDEXED) o->index = (uint8_t*)malloc((size_t)w * h);
  if (!why && (!r || !o->rgba || (q.kind == PNG_INDEXED && !o->index))) why = "no memory";
  if (!why && !zlibInflate(z, zn, r, raw)) why = DAMAGED;
  for (int y = 0; !why && y < h; y++) {
    uint8_t* s = r + (row + 1) * y;
    if (!pngUnfilter(s[0], s + 1, y ? s - row : NULL, row, bits < 8 ? 1 : bits / 8)) { why = DAMAGED; break; }
    for (int x = 0; x < w && !why; x++) {
      const size_t at = (size_t)y * w + x;
      if (!pngPixel(&q, o, s + 1, x, o->rgba + at * 4, o->index ? o->index + at : &none)) why = "a colour its palette does not have";
    }
  }
  free(r); free(z);
  return why;
}
void CtPngFree(CtPng* p) { free(p->rgba); free(p->index); p->rgba = p->index = NULL; }
const char* CtPngRead(FILE* f, int w, int h, CtPng* out, int got[2]) {
  got[0] = got[1] = 0;
  memset(out, 0, sizeof *out);
  fseek(f, 0, SEEK_END); const long n = ftell(f); rewind(f);
  uint8_t* d = n > 0 && n <= PNG_MORE + (long)w * h * 8 ? (uint8_t*)malloc((size_t)n) : NULL;
  const char* why = !d ? "an empty or too large file" : fread(d, 1, (size_t)n, f) != (size_t)n ? "a read error" : NULL;
  if (!why) why = pngDecode(d, (size_t)n, w, h, out, got);
  if (why) CtPngFree(out);
  free(d);
  return why;
}

static int pngChunk(FILE* f, const char* id, const uint8_t* p, size_t n) {
  uint8_t b[8], c[4];
  wr32be(b, (uint32_t)n); memcpy(b + 4, id, 4);
  wr32be(c, ctCrc32(ctCrc32(0, b + 4, 4), p, n));
  return fwrite(b, 1, 8, f) == 8 && fwrite(p, 1, n, f) == n && fwrite(c, 1, 4, f) == 4;
}
// `row`: the bytes a row takes in the file, its filter among them; `depth`: 8 a pixel a byte, 4 two.
static int pngWrite(FILE* f, int w, int h, const uint8_t* px, int depth, const uint8_t* rgb, int colours, const uint8_t* alpha, int alphas) {
  const size_t row = 1 + (depth == 8 ? (size_t)w : ((size_t)w + 1) / 2), raw = row * h, blocks = (raw + 65534) / 65535;
  uint8_t* z = (uint8_t*)calloc(1, 2 + raw + blocks * 5 + 4), * p = z;
  if (!z) return 0;
  uint32_t a = 1, b = 0;                                   // (Adler-32)
  *p++ = 0x78; *p++ = 0x01;
  for (size_t at = 0; at < raw; at++) {                    // stored blocks: no compression, an editor's own save has it
    if (at % 65535 == 0) {
      const size_t n = raw - at < 65535 ? raw - at : 65535;
      *p++ = at + n == raw; *p++ = (uint8_t)n; *p++ = (uint8_t)(n >> 8); *p++ = (uint8_t)~n; *p++ = (uint8_t)(~n >> 8);
    }
    const size_t y = at / row, x = at % row;               // a row: its filter (0, none), then its pixels
    const uint8_t* s = px + y * w + (x ? (x - 1) * (depth == 8 ? 1 : 2) : 0);
    const uint8_t v = !x ? 0 : depth == 8 ? s[0] : (uint8_t)((s[0] & 15) << 4 | ((x - 1) * 2 + 1 < (size_t)w ? s[1] & 15 : 0));
    *p++ = v; a = (a + v) % 65521; b = (b + a) % 65521;
  }
  wr32be(p, b << 16 | a); p += 4;
  uint8_t head[13] = { 0 };
  wr32be(head, (uint32_t)w); wr32be(head + 4, (uint32_t)h); head[8] = (uint8_t)depth; head[9] = 3;
  const int ok = fwrite(SIGNATURE, 1, 8, f) == 8 && pngChunk(f, "IHDR", head, 13) && pngChunk(f, "PLTE", rgb, (size_t)colours * 3) &&
           pngChunk(f, "tRNS", alpha, (size_t)alphas) && pngChunk(f, "IDAT", z, (size_t)(p - z)) && pngChunk(f, "IEND", head, 0);
  free(z);
  return ok;
}
int CtPngWrite(FILE* f, int w, int h, const uint8_t* px, const uint8_t rgb[48]) {
  const uint8_t clear = 0;
  return pngWrite(f, w, h, px, 4, rgb, 16, &clear, 1);
}
int CtPngWriteMany(FILE* f, int w, int h, const uint8_t* px, const uint8_t* rgb, int colours, int clear) {
  uint8_t alpha[256];
  for (int i = 0; i < 256; i++) alpha[i] = i % clear ? 255 : 0;
  return pngWrite(f, w, h, px, 8, rgb, colours, alpha, colours);
}
