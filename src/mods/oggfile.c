// oggfile.c - an OGG Vorbis song, by xiph.org's decoder (oggfile.h). The only file that sees vorbis/minivorbis.h.
//
// The file is a stranger's and the decoder is old C that checks the stream, not the machine: it takes what malloc gives without a look,
// and sizes some arrays on the stack by the file. So:
//   - its memory is counted and listed (oggMalloc): too much, or none left, ends the call at once and all of it is given back;
//   - so is what it reads from the file in one call;
//   - the headers are looked at before anything is made of them: the codebooks' tables are made on the stack (12 bytes an entry; the
//     sound program's stack is 1 MB, src/sound/coro.c).
//
// WHERE A FRAME IS. An OGG says it on every page, and a file that was cut or put from one container to another without encoding it again
// says it wrong, by some frames or by a tenth of a second. So what the pages say is not followed: a frame's place is how many are decoded
// before it. The file is read once when it is opened (pagesOf), its packets' lengths added up and nothing decoded, and some places kept to
// seek to. Straight on or after a seek a place is then the same sound, and a damaged page is known before the song plays, not in the middle.
//
// That leaves vorbisfile, the decoder's upper half, without work: none of its ov_... calls is made. Three of its kind must never be:
// ov_time_tell, ov_crosslap and any ov_..._lap have known faults in libvorbis 1.3.7 (CVE-2026-137078, CVE-2026-137079) and no release
// mends them. tools/ogg_song_check.py holds that, and the decoder's bytes.
#include "oggfile.h"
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
       READ_MAX = 32 << 20,        // ...and read in one call, once the song is open
       CHUNK = 16384,              // ...at a time
       APART = 16384,              // frames between two places kept, at least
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
typedef struct Place { uint32_t at, file; } Place;   // decoding from the page at `file`, the first frame to come out is `at`
struct CtOgg {
  vorbis_info vi; vorbis_comment vc; vorbis_dsp_state vd; vorbis_block vb; ogg_sync_state oy; ogg_stream_state os;
  FILE* f; jmp_buf out;
  Block held; size_t bytes;        // what the decoder holds: a ring
  long left;                       // what it may still read in this call
  uint32_t pageAt, pageEnd;        // the last page read, in the file
  Place* place; int places;
  uint32_t pos, skip, frames;      // the next frame to come out; those before the song's first; the song's. `pos` and the places count from the first packet
  int channels, gone;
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
static void allFree(CtOgg* o) {    // (its own clearing would do, but not after a call that ended in the middle)
  while (o->held.at.next != &o->held) { Block* b = o->held.at.next; o->held.at.next = b->at.next; free(b); }
  o->held.at.prev = &o->held; o->bytes = 0; o->gone = 1;
}
static int nextPage(CtOgg* o, ogg_page* og) {   // 1 a page, 0 the file's end (or a page it cuts), -1 what is there is no page
  for (;;) {
    const long k = ogg_sync_pageseek(&o->oy, og);
    if (k > 0) { o->pageAt = o->pageEnd; o->pageEnd += (uint32_t)k; return 1; }
    if (k < 0 || (o->left -= CHUNK) < 0) return -1;
    const size_t got = fread(ogg_sync_buffer(&o->oy, CHUNK), 1, CHUNK, o->f);
    if (!got) return ferror(o->f) ? -1 : 0;
    ogg_sync_wrote(&o->oy, (long)got);
  }
}
static long blockOf(CtOgg* o, ogg_packet* op) {   // a packet's block, in frames, or 0: no sound. Two in a row give a quarter of both
  op->granulepos = -1; op->e_o_s = 0;             // (or the decoder cuts frames away by what the page says)
  return vorbis_synthesis_trackonly(&o->vb, op) ? 0 : vorbis_info_blocksize(&o->vi, (int)o->vb.W);
}

// ---- its head ----
static const char BAD[] = "a damaged OGG", MANY[] = "it holds more than one stream: save the song alone";
static int booksFit(const vorbis_info* vi) {
  const codec_setup_info* c = (const codec_setup_info*)vi->codec_setup;
  for (int i = 0; i < c->books; i++) if (c->book_param[i]->entries > BOOK_MAX || c->book_param[i]->dim < 1) return 0;
  return 1;
}
static int tag(const char* text, int n, const char* key, int64_t* to) {   // KEY=<a whole number>, its letters large or small: 0 another tag, 1 it is that, -1 no number, -2 said twice, and not the same
  int64_t k = 0; int i = 0;
  for (; key[i]; i++) if (i >= n || (text[i] >= 'a' && text[i] <= 'z' ? text[i] - 32 : text[i]) != key[i]) return 0;
  if (i >= n || text[i++] != '=') return 0;
  while (i < n && text[i] == ' ') i++;
  while (n > i && (text[n - 1] == ' ' || !text[n - 1])) n--;    // (some editors leave a space or a zero behind)
  if (i == n) return -1;
  for (; i < n; i++) { if (text[i] < '0' || text[i] > '9' || k > UINT32_MAX) return -1; k = k * 10 + text[i] - '0'; }
  if (*to >= 0 && *to != k) return -2;
  *to = k;
  return 1;
}
static void loopOf(const vorbis_comment* c, CtOggHead* h) {
  static const char* const KEY[3] = { "LOOPSTART", "LOOPLENGTH", "LOOPEND" };
  int64_t is[3] = { -1, -1, -1 }; int bad = 0;
  for (int i = 0; i < c->comments; i++) for (int k = 0; k < 3; k++) { const int t = tag(c->user_comments[i], c->comment_lengths[i], KEY[k], &is[k]); if (t < bad) bad = t; }
  const int64_t start = is[0], length = is[1]; int64_t end = is[2];
  if (bad == -1) h->loopBad = "its loop's tags are not whole numbers";
  else if (!bad && start < 0 && (length >= 0 || end >= 0)) h->loopBad = "its loop has no LOOPSTART";
  else if (bad || (length >= 0 && end >= 0 && end != start + length)) h->loopBad = "its loop's tags do not agree";
  if (h->loopBad || start < 0 || (!start && length <= 0 && end <= 0)) return;   // (all zeros, as some programs write for no loop: the whole song)
  if (length >= 0) end = start + length;
  if (end < 0) end = h->frames;                                 // (a start alone: to the song's end)
  if (end <= start || end > h->frames) { h->loopBad = "its loop does not fit it"; return; }
  h->loop = 1; h->from = (uint32_t)start; h->to = (uint32_t)end;
}
static const char* made(CtOgg* o) {                             // the three headers are in: the decoder
  if (o->vi.channels < 1 || o->vi.channels > 2) return "it has more than two channels";
  if (o->vi.rate < 8000 || o->vi.rate > 192000) return "its rate is not between 8 and 192 kHz";
  return !booksFit(&o->vi) || vorbis_synthesis_init(&o->vd, &o->vi) || vorbis_block_init(&o->vd, &o->vb) ? BAD : NULL;
}
static void placeKeep(CtOgg* o, int64_t at, uint32_t file) {
  if (o->places && at < (int64_t)o->place[o->places - 1].at + APART) return;
  if (!(o->places & (o->places - 1))) o->place = (Place*)oggRealloc(o->place, (size_t)(o->places ? o->places * 2 : 1) * sizeof *o->place);
  o->place[o->places++] = (Place){ (uint32_t)at, file };
}
// Every page, from the first to the last. One stream of Vorbis is the song; others that begin beside it (a cover picture is one) are passed
// over; one that begins after it is another song.
static const char* pagesOf(CtOgg* o) {
  static char where[64];
  ogg_page og; ogg_packet op; const char* why; int k, ours = 0, begun = 0, heads = 0, over = 0;
  int64_t at = 0, marked = 0, says = 0; long last = 0;          // the frames so far; those up to the last page that says its place, and that place
  int sounds = 0, mark = 0, open = 0, rest = 0, part = 0; uint32_t from = 0;   // open: no packet that begins on the page `from` or after it has ended yet; rest: one from before has to end first
  while ((k = nextPage(o, &og)) > 0) {
    const int serial = ogg_page_serialno(&og);
    if (ogg_page_bos(&og)) {
      const int vorbis = og.body_len >= 7 && !memcmp(og.body, "\1vorbis", 7);
      if (begun || (vorbis && ours) || (ours && serial == (int)o->os.serialno)) return MANY;
      if (!vorbis) continue;
      ogg_stream_init(&o->os, serial); ours = 1;
    } else {
      if (!ours) return "not an OGG Vorbis file";
      begun = 1;
      if (serial != (int)o->os.serialno) continue;
    }
    const int goesOn = part && ogg_page_pageno(&og) == o->os.pageno;
    if (over || (goesOn && !ogg_page_continued(&og))) return BAD;
    if (!open) { open = 1; from = o->pageAt; rest = goesOn; } else if (!goesOn) rest = 0;
    part = og.header_len > 27 && og.header[og.header_len - 1] == 255;
    if (ogg_stream_pagein(&o->os, &og)) return BAD;
    while ((k = ogg_stream_packetout(&o->os, &op))) {
      if (k < 0) continue;                                      // (pages were taken out: it goes on with what is there)
      if (heads < 3) {
        if (vorbis_synthesis_headerin(&o->vi, &o->vc, &op)) return BAD;
        if (++heads == 3 && (why = made(o))) return why;
        continue;
      }
      const long n = blockOf(o, &op); const int first = open && !rest;
      rest = 0;
      if (!n) continue;
      if (last) at += (last + n) / 4;
      last = n; sounds++;
      if (at > INT32_MAX) return "it is too long";
      if (first) { placeKeep(o, at, from); open = 0; }
    }
    const int64_t gran = ogg_page_granulepos(&og); over = ogg_page_eos(&og) != 0;
    if (gran < 0 || !sounds) continue;
    if (over) {                                                 // the last packet is longer than the song: the rest is cut from its end
      const int64_t more = says + (at - marked) - gran;
      if (more > 0) at -= more < at - marked ? more : at - marked;
    } else if (!mark && sounds == 2 && gran < at) o->skip = (uint32_t)(at - gran);   // cut by a program that can: the first page says what is not the song's
    mark = 1; marked = at; says = gran;
  }
  if (!ours) return "not an OGG Vorbis file";
  if (heads < 3 || !sounds) return BAD;
  if (k < 0 && !over) { snprintf(where, sizeof where, "it is damaged at %.1f seconds: save it again", (double)at / o->vi.rate); return where; }
  o->frames = (uint32_t)at - o->skip;
  return NULL;
}
static const char* headOf(CtOgg* o, CtOggHead* h) {
  ogg_sync_init(&o->oy); vorbis_info_init(&o->vi); vorbis_comment_init(&o->vc);
  const char* why = pagesOf(o);
  if (why) return why;
  h->frames = o->frames; h->rate = (uint32_t)o->vi.rate; h->channels = o->channels = o->vi.channels;
  loopOf(&o->vc, h);
  vorbis_comment_clear(&o->vc);                                 // (a cover picture may be in it)
  return NULL;
}

// ---- its sound ----
static long packetOf(CtOgg* o, ogg_packet* op) {   // the next packet of sound: its block, or 0
  for (ogg_page og;;) {
    const int k = ogg_stream_packetout(&o->os, op); long n;
    if (k > 0 && (n = blockOf(o, op))) return n;
    if (k) continue;
    if (nextPage(o, &og) <= 0) return 0;
    if (ogg_page_serialno(&og) == (int)o->os.serialno) ogg_stream_pagein(&o->os, &og);
  }
}
static int decoded(CtOgg* o, ogg_packet* op) { return !vorbis_synthesis(&o->vb, op) && !vorbis_synthesis_blockin(&o->vd, &o->vb); }
static int seekTo(CtOgg* o, uint32_t to) {
  ogg_packet op; int lo = 0, hi = o->places; long last = 0, n;
  while (hi - lo > 1) { const int mid = (lo + hi) / 2; if (o->place[mid].at <= to) lo = mid; else hi = mid; }
  int64_t at = o->place[lo].at;
  if (fseek(o->f, (long)o->place[lo].file, SEEK_SET)) return 0;
  ogg_sync_reset(&o->oy); ogg_stream_reset(&o->os); vorbis_synthesis_restart(&o->vd);
  while ((n = packetOf(o, &op))) {
    if (last) at += (last + n) / 4;
    last = n;
    if (at + (n + vorbis_info_blocksize(&o->vi, 1)) / 4 <= to) continue;   // (the next one begins before the place, too: this one is not needed)
    if (!decoded(o, &op)) return 0;
    o->pos = (uint32_t)at;
    return 1;
  }
  return 0;
}
static int framesOf(CtOgg* o, uint32_t at, uint32_t n, float* lr) {
  const uint32_t has = at >= o->frames ? 0 : o->frames - at < n ? o->frames - at : n, from = at + o->skip;
  memset(lr, 0, (size_t)n * 2 * sizeof *lr);
  if (!has) return 1;
  const uint32_t was = o->pos;
  o->pos = NOWHERE;                                             // (until this has gone well)
  if (was == from) o->pos = was; else if (!seekTo(o, from)) return 0;
  for (uint32_t got = 0; got < has;) {
    float** pcm; ogg_packet op; int k = vorbis_synthesis_pcmout(&o->vd, &pcm);
    if (k <= 0) { if (packetOf(o, &op) && decoded(o, &op)) continue; o->pos = NOWHERE; return 0; }
    const uint32_t before = from + got - o->pos;                // (a seek begins up to two packets before the place)
    if (before) { if ((uint32_t)k > before) k = (int)before; }
    else {
      if ((uint32_t)k > has - got) k = (int)(has - got);
      for (int c = 0; c < 2; c++) {
        const float* in = pcm[c < o->channels ? c : 0]; float* out = lr + (size_t)got * 2 + c;
        for (int i = 0; i < k; i++) out[i * 2] = in[i] > -8 && in[i] < 8 ? in[i] * 32768.0f : 0;   // (no number, or one far too loud: silence)
      }
      got += (uint32_t)k;
    }
    vorbis_synthesis_read(&o->vd, k); o->pos += (uint32_t)k;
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
static const char* tryOpen(CtOgg* o, CtOggHead* h) {
  if (setjmp(o->out)) { allFree(o); return "a damaged OGG, or not enough memory"; }
  return headOf(o, h);
}
const char* CtOggOpen(FILE* f, CtOgg** to, CtOggHead* h) {
  const char* why; long size;
  *to = NULL; memset(h, 0, sizeof *h);
  if (fseek(f, 0, SEEK_END) || (size = ftell(f)) < 0 || fseek(f, 0, SEEK_SET)) return "it cannot be read";
  if (size > FILE_MAX) return "it is over 512 MB";
  CtOgg* o = (CtOgg*)calloc(1, sizeof *o);
  if (!o) return "not enough memory";
  o->f = f; o->held.at.next = o->held.at.prev = &o->held; o->pos = NOWHERE; o->left = size + 2 * CHUNK;
  s_now = o;
  why = tryOpen(o, h);
  if (why) CtOggClose(o); else *to = o;
  return why;
}
