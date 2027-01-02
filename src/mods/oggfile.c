// oggfile.c - an OGG Vorbis song, by xiph.org's decoder (oggfile.h). The only file that sees vorbis/minivorbis.h.
//
// The file is a stranger's and the decoder is old C that checks the stream, not the machine: it takes what malloc gives without a look,
// and sizes some arrays on the stack by the file. So:
//   - its memory is counted and listed (oggMalloc): too much, or none left, ends the call at once and all of it is given back;
//   - so is what it reads from the file in one call: its searches go round and round in a file of noise;
//   - the headers are read first (ov_test_callbacks) and looked at before anything is made of them: the codebooks, whose tables are
//     made on the stack (12 bytes an entry; the sound program's stack is 1 MB, src/sound/coro.c), and the number of streams, for which
//     it calls itself once each.
// NEVER call ov_time_tell, ov_crosslap or any ov_..._lap: libvorbis 1.3.7 has known faults there (CVE-2026-137078, CVE-2026-137079)
// and no release mends them. tools/ogg_song_check.py holds that, and the decoder's bytes.
#include "oggfile.h"
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <setjmp.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <malloc.h>
#else
#include <alloca.h>
#endif

enum { HELD_MAX = 48 << 20,        // bytes the decoder may hold: a song needs 1 to 2 million, and its cover picture
       READ_MAX = 32 << 20,        // ...and read in one call
       BOOK_MAX = 16384,           // entries of a codebook; libvorbis's own encoder writes 6,561 at most (tools/ogg_song_check.py)
       FILE_MAX = 512 << 20 };
typedef union Block { struct { union Block* next,* prev; size_t n; } at; double align[4]; } Block;
static CtOgg* s_now;               // the one whose call is under way
static void* oggMalloc(size_t n);
static void* oggCalloc(size_t n, size_t size);
static void* oggRealloc(void* p, size_t n);
static void  oggFree(void* p);

#define OGG_IMPL
#define VORBIS_IMPL
#define OV_EXCLUDE_STATIC_CALLBACKS
#undef ANALYSIS                    // (the decoder's own workshop, which writes files: never)
#undef TRAIN_RES
#undef TRAIN_RESAUX
#undef TRAIN_FLOOR1
#define malloc  oggMalloc
#define calloc  oggCalloc
#define realloc oggRealloc
#define free    oggFree
#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include "../../vorbis/minivorbis.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#undef malloc
#undef calloc
#undef realloc
#undef free

#define NOWHERE 0xFFFFFFFFu
struct CtOgg {
  OggVorbis_File v; FILE* f; jmp_buf out;
  Block held; size_t bytes;        // what the decoder holds: a ring
  long left;                       // what it may still read in this call
  uint32_t at, frames; int channels, gone;
};

// ---- its memory and its file ----
static void* oggMalloc(size_t n) {
  CtOgg* o = s_now;
  Block* b = n <= HELD_MAX - o->bytes ? (Block*)malloc(sizeof *b + n) : NULL;
  if (!b) longjmp(o->out, 1);      // (the decoder would use it unseen)
  b->at.n = n; b->at.prev = &o->held; b->at.next = o->held.at.next;
  b->at.next->at.prev = b; o->held.at.next = b; o->bytes += n;
  return b + 1;
}
static void* oggCalloc(size_t n, size_t size) {
  if (size && n > HELD_MAX / size) longjmp(s_now->out, 1);
  return memset(oggMalloc(n * size), 0, n * size);
}
static void oggFree(void* p) {
  if (!p) return;
  Block* b = (Block*)p - 1;
  b->at.prev->at.next = b->at.next; b->at.next->at.prev = b->at.prev; s_now->bytes -= b->at.n;
  free(b);
}
static void* oggRealloc(void* p, size_t n) {
  void* to = oggMalloc(n); const size_t was = p ? ((Block*)p - 1)->at.n : 0;
  if (p) memcpy(to, p, was < n ? was : n);
  oggFree(p);
  return to;
}
static void allFree(CtOgg* o) {    // (ov_clear would do, but not after a call that ended in the middle)
  while (o->held.at.next != &o->held) { Block* b = o->held.at.next; o->held.at.next = b->at.next; free(b); }
  o->held.at.prev = &o->held; o->bytes = 0; o->gone = 1;
}
static size_t fileRead(void* to, size_t size, size_t n, void* of) {
  CtOgg* o = (CtOgg*)of; const size_t want = size * n;
  if (want > (size_t)o->left) { errno = EIO; return 0; }        // (errno is how the decoder tells an error from the end)
  o->left -= (long)want;
  const size_t got = fread(to, 1, want, o->f);
  if (!got && ferror(o->f)) errno = EIO; else errno = 0;
  return got;
}
static int fileSeek(void* of, ogg_int64_t to, int from) { return to < -(ogg_int64_t)FILE_MAX || to > FILE_MAX ? -1 : fseek(((CtOgg*)of)->f, (long)to, from); }
static long fileTell(void* of) { return ftell(((CtOgg*)of)->f); }

// ---- its head ----
static int booksFit(const vorbis_info* vi) {
  const codec_setup_info* c = (const codec_setup_info*)vi->codec_setup;
  for (int i = 0; i < c->books; i++) if (c->book_param[i]->entries > BOOK_MAX || c->book_param[i]->dim < 1) return 0;
  return 1;
}
// One stream, from the first page to the last, as the decoder will look for them: with two it calls itself for each, and a file may
// hold thousands. And the first page of sound is the song's own and whole: its search back for the start of a packet ends there.
static const char* oneStream(OggVorbis_File* v, long size) {
  static const char BAD[] = "a damaged OGG", MANY[] = "it holds more than one stream: save the song alone";
  ogg_page og; int serial = (int)v->os.serialno; ogg_int64_t gran = -1;
  if (v->serialnos[1] != 1) return MANY;
  if (_get_next_page(v, &og, -1) != v->dataoffsets[0] || ogg_page_bos(&og) || ogg_page_continued(&og) || (ogg_page_granulepos(&og) != -1 && !ogg_page_packets(&og))) return BAD;
  if (ogg_page_serialno(&og) != serial) return MANY;
  if (_get_prev_page_serial(v, size, v->serialnos + 2, 1, &serial, &gran) < 0) return BAD;
  if (serial != (int)v->os.serialno) return MANY;
  return _seek_helper(v, v->dataoffsets[0]) ? BAD : NULL;
}
static int tag(const char* text, int n, const char* key, int64_t* to) {   // KEY=<a whole number>, its letters large or small: 1 it is that, -1 it makes no sense
  int64_t k = 0; int i = 0;
  for (; key[i]; i++) if (i >= n || (text[i] >= 'a' && text[i] <= 'z' ? text[i] - 32 : text[i]) != key[i]) return 0;
  if (i >= n || text[i++] != '=') return 0;
  if (i == n) return -1;
  for (; i < n; i++) { if (text[i] < '0' || text[i] > '9' || k > UINT32_MAX) return -1; k = k * 10 + text[i] - '0'; }
  if (*to >= 0 && *to != k) return -1;                          // (said twice, and not the same)
  *to = k;
  return 1;
}
static void loopOf(const vorbis_comment* c, CtOggHead* h) {
  int64_t start = -1, length = -1, end = -1; int bad = 0;
  for (int i = 0; i < c->comments; i++) {
    const char* t = c->user_comments[i]; const int n = c->comment_lengths[i];
    bad |= tag(t, n, "LOOPSTART", &start) < 0 || tag(t, n, "LOOPLENGTH", &length) < 0 || tag(t, n, "LOOPEND", &end) < 0;
  }
  if (!bad && start < 0 && length < 0 && end < 0) return;
  if (length >= 0 && start >= 0) { if (end >= 0 && end != start + length) bad = 1; end = start + length; }
  if (end < 0) end = h->frames;                                 // (a start alone: to the song's end)
  h->loop = bad || start < 0 || end <= start || end > h->frames ? -1 : 1;
  if (h->loop > 0) { h->from = (uint32_t)start; h->to = (uint32_t)end; }
}
static const char* headOf(CtOgg* o, long size, CtOggHead* h) {
  const ov_callbacks own = { fileRead, fileSeek, NULL, fileTell }; OggVorbis_File* v = &o->v;
  int no = ov_test_callbacks(o, v, NULL, 0, own);
  if (no) return no == OV_ENOTVORBIS ? "not an OGG Vorbis file" : "a damaged OGG";
  const char* why; const vorbis_info* vi = v->vi;
  if (vi->channels < 1 || vi->channels > 2) return "it has more than two channels";
  if (vi->rate < 8000 || vi->rate > 192000) return "its rate is not between 8 and 192 kHz";
  if (!booksFit(vi)) return "a damaged OGG";
  if ((why = oneStream(v, size))) return why;
  if (ov_test_open(v) || v->links != 1) return "a damaged OGG";
  const ogg_int64_t n = ov_pcm_total(v, -1);
  vi = v->vi;                                                   // (it was moved)
  if (n < 0 || n > INT32_MAX) return "a damaged OGG";
  h->frames = o->frames = (uint32_t)n; h->rate = (uint32_t)vi->rate; h->channels = o->channels = vi->channels;
  loopOf(v->vc, h);
  return NULL;
}

// ---- its sound ----
static int framesOf(CtOgg* o, uint32_t at, uint32_t n, float* lr) {
  const uint32_t has = at >= o->frames ? 0 : o->frames - at < n ? o->frames - at : n;
  memset(lr, 0, (size_t)n * 2 * sizeof *lr);
  if (has && o->at != at) {        // (a seek decodes up to two packets before the place: not where the last read ended)
    o->at = NOWHERE;
    if (ov_pcm_seek(&o->v, at) || ov_pcm_tell(&o->v) != (ogg_int64_t)at) return 0;
    o->at = at;
  }
  for (uint32_t got = 0; got < has;) {
    float** pcm; const long k = ov_read_float(&o->v, &pcm, (int)(has - got), NULL);
    if (k <= 0) { o->at = NOWHERE; return 0; }                  // (a hole, or it ends before it says)
    for (int c = 0; c < 2; c++) {
      const float* in = pcm[c < o->channels ? c : 0]; float* out = lr + (size_t)got * 2 + c;
      for (long i = 0; i < k; i++) out[i * 2] = in[i] > -8 && in[i] < 8 ? in[i] * 32768.0f : 0;   // (no number, or one far too loud: silence)
    }
    got += (uint32_t)k; o->at += (uint32_t)k;
  }
  return 1;
}
int CtOggRead(CtOgg* o, uint32_t at, uint32_t n, float* lr) {
  if (o->gone) return 0;
  s_now = o; o->left = READ_MAX;
  if (setjmp(o->out)) { allFree(o); return 0; }
  return framesOf(o, at, n, lr);
}
void CtOggClose(CtOgg* o) {
  if (!o) return;
  allFree(o); free(o);
}
static const char* tryOpen(CtOgg* o, long size, CtOggHead* h) {
  if (setjmp(o->out)) { allFree(o); return "a damaged OGG, or not enough memory"; }
  return headOf(o, size, h);
}
const char* CtOggOpen(FILE* f, CtOgg** to, CtOggHead* h) {
  const char* why; float end[32 * 2]; long size;
  *to = NULL; memset(h, 0, sizeof *h);
  if (fseek(f, 0, SEEK_END) || (size = ftell(f)) < 0 || fseek(f, 0, SEEK_SET)) return "it cannot be read";
  if (size > FILE_MAX) return "it is over 512 MB";
  CtOgg* o = (CtOgg*)calloc(1, sizeof *o);
  if (!o) return "not enough memory";
  o->f = f; o->held.at.next = o->held.at.prev = &o->held; o->at = NOWHERE; o->left = READ_MAX;
  s_now = o;
  why = tryOpen(o, size, h);
  // its last frames and its first: what is said of its length is true, and its tables can be made
  if (!why && h->frames >= 32 && (!CtOggRead(o, h->frames - 32, 32, end) || !CtOggRead(o, 0, 32, end))) why = "a damaged OGG";
  if (why) CtOggClose(o); else *to = o;
  return why;
}
