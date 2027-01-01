// sound/keep_music.c -- the music keeps its voices while sound effects play (keep_music.h; a mod).
#include "sound/keep_music.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define KEEP_ARAM  0x10000       // the sound RAM's size
#define KEEP_AHEAD 0x4000        // samples one side may be ahead of the other (half a second)
#define KEEP_SETTLE 64           // cycles the answer stands before the next store, at most: the driver answers a token ($110E and
                                 // its twins), then reads the ports that came with it, a few instructions on
#define KEEP_WAIT  1024000       // cycles a store waits for the song's machine to answer the one before (a second)

#define KEEP_STATE_VERSION 3      // written before KeepState with its size: count it up when a field changes its meaning
typedef struct KeepEffect {      // an effect of a pack's, a group
  CtEffectAt at;
  int32_t gain;                  // as SndKeepSong's
  int16_t last[2];               // its last sample: a cut file leaves it to die away
  uint8_t on, over;              // the group's effect is the file's; the file has ended
  uint8_t battle, id, pan, took; // which, as it started
} KeepEffect;
typedef struct KeepState {       // what a savestate keeps, beside the song's machine
  CtMixer fx;                    // the effects' own echo and volumes: the first machine's S-DSP registers, its own echo memory
  uint8_t owner;                 // voices whose sound now is an effect's
  uint8_t keyed;                 // ...whose last key-on written was an effect's (the S-DSP takes it a sample or two later)
  uint8_t hold[4], held;         // the CPU's stores to ports 1-3 waiting for port 0's
  uint8_t dropped;               // an effect's command was left out: what the first machine answers it is not waited for
  uint8_t given;                 // the last store to port 0 both machines got
  uint8_t with[4], asked;        // ...the ports 1-3 that came with it; the first machine has not answered it yet
  int     answer;                // the first machine's last store to port 0 since the CPU's last one (-1 none)
  uint64_t answerAt;             // ...and the cycle it first stored it
  uint64_t seenAt[256];          // the song's machine's stores to port 0 since the last one given to it: the cycle after the first of each (0 none)
  uint32_t nSong, nFx;           // samples made and not yet given out (one of the two is 0 after SndKeepRun)
  SndKeepSong f;                 // a pack's songs (SndKeepSetFiles)
  KeepEffect e[2];               // ...and effects:
  uint8_t unheard, unheardKeyed; //   voices whose sound now is a file's instead, and whose last key-on written was (as owner, keyed)
  int32_t dying[2];              //   what is left of the cut ones
} KeepState;

struct SndKeep {
  SndMachine* m;                 // the game's
  SndMachine* song;              // the music's
  KeepState s;
  uint8_t echo[KEEP_ARAM];         // fx's sound RAM: only the echo reads and writes it
  int16_t songBuf[KEEP_AHEAD * 2], fxBuf[KEEP_AHEAD * 2], conBuf[KEEP_AHEAD * 2];
  uint8_t ofFile[KEEP_AHEAD];    // songBuf's sample is a file's
  const CtSongFiles* files; int voices;
  int (*battle)(void*, const uint8_t*); void* battleCtx;
  int16_t newest[1024 * 2]; uint32_t newestPos;
  int lost;                      // the two are out of step
  void (*out)(void*, const int16_t*, int); void* outCtx;
  void (*tap)(void*, const int16_t*, const int16_t*, const int16_t*); void* tapCtx;
  void (*notes)(void*, char, uint8_t, uint8_t, uint64_t); void* notesCtx;
  // m's own, put back at the end
  void (*mSink)(void*, const int16_t*, int); void* mSinkCtx; int mPerSample;
  void (*mObs)(void*, char, uint8_t, uint8_t, uint64_t); void* mObsCtx;
};

static int clamp16(int x) { return x < -0x8000 ? -0x8000 : x > 0x7fff ? 0x7fff : x; }

// ---- a pack's effects (song_files.h): heard in place of the first machine's voices that play them ----
static int32_t toGain(int32_t gain, int32_t to) {      // the way there, in 8 ms
  return gain < to ? (to - gain > 0x100 ? gain + 0x100 : to) : gain - to > 0x100 ? gain - 0x100 : to;
}
static int32_t fadeLevel(uint16_t fade) { return fade >= 0xFF00 ? 0x10000 : (int32_t)fade * 0x100 / 0xFF; }
static void effectCut(SndKeep* k, int g) {
  KeepEffect* e = &k->s.e[g];
  if (e->on) for (int c = 0; c < 2; c++) k->s.dying[c] += e->last[c];
  memset(e, 0, sizeof *e);
}
static void onEffect(void* c, char what) {             // the first machine tells (driver.h SndDrvHost)
  SndKeep* k = (SndKeep*)c;
  const int g = what == 'B' || what == 'b', start = what == 'A' || what == 'B';
  if (!start && what != 'a' && what != 'b') return;
  effectCut(k, g);
  const SndEffectNow now = SndDrvEffectNow(&k->m->d, g);
  if (!start || !now.took) return;
  KeepEffect e; memset(&e, 0, sizeof e);
  e.battle = (uint8_t)(k->battle && k->battle(k->battleCtx, k->m->d.m)); e.id = now.id; e.pan = now.pan; e.took = now.took;
  e.at.loop = 1; e.gain = fadeLevel(now.fade);
  if (k->files->effect(g, e.battle, e.id)) { e.on = 1; k->s.e[g] = e; }
}
static uint8_t effectVoices(const SndKeep* k) { return (uint8_t)((k->s.e[0].on ? 0xC0 : 0) | (k->s.e[1].on ? 0x30 : 0)); }
static void effectSample(SndKeep* k, int g, int32_t sum[2]) {
  KeepEffect* e = &k->s.e[g]; const SndEffectNow now = SndDrvEffectNow(&k->m->d, g);
  int16_t lr[2];
  if (!e->on) return;
  e->last[0] = e->last[1] = 0;
  e->gain = toGain(e->gain, now.paused ? 0 : fadeLevel(now.fade));
  if (e->over || (!e->gain && now.paused)) return;
  if (!(now.voices & e->took)) e->at.loop = 0;         // (the game's has ended: the file plays out)
  if (!k->files->effectAt(g, &e->at, lr)) { e->over = 1; return; }
  e->at.pos += 0x10000 + now.speed * 0x200u;
  if (now.mono) lr[0] = lr[1] = (int16_t)((lr[0] + lr[1]) / 2);
  const int pan[2] = { now.mono ? 127 : 255 - e->pan, now.mono ? 128 : e->pan };   // (80, the middle: the file's own loudness)
  for (int c = 0; c < 2; c++) {
    const int64_t v = (int64_t)lr[c] * pan[c] / (127 + c) * e->gain / 0x10000;
    e->last[c] = (int16_t)clamp16((int)v); sum[c] += e->last[c];
  }
}
static void effectsInto(SndKeep* k, CtMixer* fx) {
  int32_t sum[2] = { 0, 0 };
  for (int g = 0; g < 2; g++) effectSample(k, g, sum);
  for (int c = 0; c < 2; c++) { k->s.dying[c] = k->s.dying[c] * 31 / 32; sum[c] += k->s.dying[c]; }
  fx->mixL = (int16_t)clamp16(fx->mixL + sum[0]); fx->mixR = (int16_t)clamp16(fx->mixR + sum[1]);
}

// ---- the first machine: the effects' voices ----

// Its S-DSP writes go to fx as well, so the echo's place, delay, taps and volumes are the console's. A key-on says whose
// the voice's next sound is.
static void onGame(void* c, char kind, uint8_t a, uint8_t v, uint64_t io) {
  SndKeep* k = (SndKeep*)c;
  if (kind == 'D') {
    ct_mixer_write(&k->s.fx, a, v);
    if (a == 0x4C) {
      const uint8_t its = (uint8_t)(v & SndDrvEffectVoices(&k->m->d));
      k->s.keyed = (uint8_t)((k->s.keyed & ~v) | its);
      k->s.unheardKeyed = (uint8_t)((k->s.unheardKeyed & ~v) | (its & effectVoices(k)));
    }
  } else if (kind == 'P' && a == 0 && !k->s.dropped && !SndDrvMeterOn(&k->m->d)) {
    // Outside an upload only the echo of the store both machines got is an answer to it. The other values are the first
    // machine's alone: the tick's 00 ($02DD), and an effect's command, answered as it is queued ($0892) and again as it runs
    // -- after the song's store, when the game asks for a song right behind an effect.
    if (k->m->d.taking || v == k->s.given) { if (k->s.answer != v) k->s.answerAt = io; k->s.answer = v; if (v == k->s.given) k->s.asked = 0; }
  }
  if (k->mObs) k->mObs(k->mObsCtx, kind, a, v, io);
}
// One sample of it made: the effects' voices summed as voiceSample sums all eight, then fx's echo and volumes.
static void gameSample(void* c, const int16_t* lr, int n) {
  SndKeep* k = (SndKeep*)c;
  (void)n;                                             // (sinkPerSample: 1)
  CtMixer* fx = &k->s.fx;
  const CtMixer* mx = &k->m->mx;
  fx->mixL = fx->mixR = 0; fx->echoInL = fx->echoInR = 0;
  for (int ch = 0; ch < 8; ch++) {
    const CtMixerVoice* v = &mx->v[ch];
    int bit = 1 << ch;
    if (k->s.owner & ~k->s.unheard & mx->voiceMask & bit) {
      int l = (v->out * v->volL) >> 7, r = (v->out * v->volR) >> 7;
      fx->mixL = (int16_t)clamp16(fx->mixL + l); fx->mixR = (int16_t)clamp16(fx->mixR + r);
      if (v->echo) { fx->echoInL = (int16_t)clamp16(fx->echoInL + l); fx->echoInR = (int16_t)clamp16(fx->echoInR + r); }
    }
    // (the key-on was taken in this sample, after the old sound's last one went out)
    if (v->startDelay == 5) {
      k->s.owner = (uint8_t)((k->s.owner & ~bit) | (k->s.keyed & bit));
      k->s.unheard = (uint8_t)((k->s.unheard & ~bit) | (k->s.unheardKeyed & bit));
    }
  }
  ct_mixer_echo_sample(fx);
  if (fx->mute) fx->mixL = fx->mixR = 0;
  if (k->files && k->files->effect) effectsInto(k, fx);
  if (k->s.nFx == KEEP_AHEAD) { k->lost = 1; return; }
  uint32_t at = k->s.nFx++;
  k->fxBuf[at * 2] = fx->mixL; k->fxBuf[at * 2 + 1] = fx->mixR;
  k->conBuf[at * 2] = lr[0]; k->conBuf[at * 2 + 1] = lr[1];
}

// ---- the song's machine ----
static void onSong(void* c, char kind, uint8_t a, uint8_t v, uint64_t io) {
  SndKeep* k = (SndKeep*)c;
  if (kind == 'P' && a == 0 && !k->s.seenAt[v]) k->s.seenAt[v] = io + 1;
  if (k->notes) k->notes(k->notesCtx, kind, a, v, io);
}
// ---- a pack's songs (song_files.h): heard in place of the song's machine, which goes on playing unheard ----
static int32_t fileLevel(const SndKeep* k, const SndSongNow* now) {   // where its loudness goes: the fade's, 0 in a pause and after a stop
  return k->s.f.heard == 2 || now->paused ? 0 : fadeLevel(now->fade);
}
static void fileStart(SndKeep* k, int song, uint32_t pos) {
  SndKeepSong* f = &k->s.f; const SndSongNow now = SndDrvSongNow(&k->song->d);
  f->song = (uint8_t)song; f->pos = pos; f->end = CT_SONG_NEVER;
  f->heard = song != 0xFF && k->files->open(song);
  if (f->heard && k->files->once()) f->end = k->files->passEnd(0);
  f->gain = fileLevel(k, &now);
}
static void onMusic(void* c, char what) {              // the song's machine tells (driver.h SndDrvHost)
  SndKeep* k = (SndKeep*)c; SndKeepSong* f = &k->s.f;
  const int song = SndDrvSongNow(&k->song->d).song;
  if (!k->files || (what | 32) == 'a' || (what | 32) == 'b') return;
  if (what == 's') { f->kept = f->song; f->keptPos = f->pos; }
  else if (what == 'x') { if (f->heard) f->heard = 2; }
  else if (what == 'r' && f->kept == song) { fileStart(k, song, f->keptPos); f->kept = 0xFF; }
  else fileStart(k, song, 0);
}
static void fileSample(SndKeep* k, int16_t o[2]) {
  SndKeepSong* f = &k->s.f; const SndSongNow now = SndDrvSongNow(&k->song->d);
  const int32_t to = fileLevel(k, &now);
  f->gain = toGain(f->gain, to);
  o[0] = o[1] = 0;
  if ((!f->gain && (now.paused || f->heard == 2)) || f->pos >= f->end) return;
  if (f->end == CT_SONG_NEVER && f->heard == 1 && !now.playing) f->end = k->files->passEnd(f->pos);   // (the game's ended by itself)
  if (!k->files->at(f->pos++, o)) { f->heard = 0; return; }
  if (now.mono) o[0] = o[1] = (int16_t)((o[0] + o[1]) / 2);
  for (int c = 0; c < 2; c++) o[c] = (int16_t)((int64_t)o[c] * f->gain / 0x10000);
}
static void songSamples(void* c, const int16_t* lr, int n) {
  SndKeep* k = (SndKeep*)c;
  if (k->s.nSong + (uint32_t)n > KEEP_AHEAD) { k->lost = 1; return; }
  for (int i = 0; i < n; i++, k->s.nSong++) {
    int16_t* o = k->songBuf + k->s.nSong * 2;
    if (k->files && k->s.f.heard) fileSample(k, o);
    k->ofFile[k->s.nSong] = k->files && k->s.f.heard;  // (a file that cannot be read any more: the game's from this sample on)
    if (!k->ofFile[k->s.nSong]) { o[0] = lr[i * 2]; o[1] = lr[i * 2 + 1]; }
  }
}
static void songHook(SndKeep* k) {                     // (a sample at a time: each is of the song as it is at that moment)
  SndMachineSetSink(k->song, songSamples, k);
  k->song->sinkPerSample = k->files != NULL;
  k->song->music = k->files ? onMusic : NULL; k->song->musicCtx = k;
}
void SndKeepSetFiles(SndKeep* k, const CtSongFiles* files, int voices, const SndKeepSong* was) {
  const SndSongNow now = SndDrvSongNow(&k->song->d);
  if (was) k->s.f = *was;
  k->files = files; k->voices = voices || (files && files->effect);   // (an effect's file goes over the whole song)
  songHook(k);
  k->m->music = files && files->effect ? onEffect : NULL; k->m->musicCtx = k;
  for (int g = 0; g < 2; g++) {                        // (one under way in a state: from its place)
    KeepEffect* e = &k->s.e[g];
    if (e->on && !(k->m->music && files->effect(g, e->battle, e->id))) effectCut(k, g);
  }
  if (!effectVoices(k)) k->s.unheard = k->s.unheardKeyed = 0;
  if (!files) { k->s.f.heard = 0; k->s.f.song = k->s.f.kept = 0xFF; return; }
  if (!k->song->d.taking && was && was->song == now.song && was->heard) k->s.f.heard = (uint8_t)files->open(now.song);   // (one that ended, too: its file may go on)
  else if (k->song->d.taking || !now.playing) k->s.f.song = 0xFF, k->s.f.heard = 0;   // (none, or one about to start: it will say so)
  else fileStart(k, now.song, 0);
}
SndKeepSong SndKeepSongs(const SndKeep* k) { return k->s.f; }
void SndKeepSetWhich(SndKeep* k, int (*battle)(void*, const uint8_t*), void* ctx) { k->battle = battle; k->battleCtx = ctx; }

static void songTo(SndKeep* k, uint64_t cyc) {
  uint64_t at = SndMachineCycles(k->song);
  if (at < cyc) SndMachineRun(k->song, (int)(cyc - at));
}

// The CPU's stores, given to the song's machine as the CPU made them: at the same cycle, but never before that machine
// has answered the store before as the first one had (the CPU saw the answer before it went on). The two do not answer
// on the same cycle -- the first has the effects' work on top -- and a token stored over one not yet read would be lost.
void SndKeepPort(SndKeep* k, int port, uint8_t v) {
  KeepState* s = &k->s;
  port &= 3;
  if (port) { s->hold[port] = v; s->held |= (uint8_t)(1 << port); return; }   // (the driver looks at them after port 0)
  if ((v == 0x18 || v == 0x19) && !k->m->d.taking) { s->held = 0; s->dropped = 1; return; }   // an effect starts: not here
  songTo(k, SndMachineCycles(k->m));
  // The CPU makes its four stores again when no answer came in time (C7/0635). The first machine, busy with an effect, has
  // not read them; the song's may have, and would take the second ones for another command.
  int again = s->asked && v == s->given;
  for (int p = 1; p < 4; p++) again = again && (!(s->held & (1 << p)) || s->hold[p] == s->with[p]);
  if (again) { s->held = 0; return; }
  for (int w = 0; s->answer >= 0 && !s->seenAt[s->answer] && !k->lost; w += 16) {
    if (w >= KEEP_WAIT) k->lost = 1;
    else SndMachineRun(k->song, 16);
  }
  // ...and not at once after that answer: in an upload the driver answers a token before it reads the ports 1-3 that came
  // with it, and the CPU's own time until its next stores lets it. A song's machine that is behind would lose them.
  if (s->answer >= 0) {
    uint64_t gap = SndMachineCycles(k->m) - s->answerAt;
    songTo(k, s->seenAt[s->answer] + (gap < KEEP_SETTLE ? gap : KEEP_SETTLE));
  }
  for (int p = 3; p; p--) if (s->held & (1 << p)) { SndMachinePortWrite(k->song, p, s->hold[p]); s->with[p] = s->hold[p]; }
  SndMachinePortWrite(k->song, 0, v);
  memset(s->seenAt, 0, sizeof s->seenAt);
  s->held = 0; s->dropped = 0; s->answer = -1; s->given = v; s->asked = 1;
}

// The song's machine holds from its own first poll of the upload to its own end of it, a little beside m's: turned off here
// only when it is not in one (it ends its hold itself), and made as long as m's in SndKeepRun, so the two sounds stay level.
void SndKeepHold(SndKeep* k, int on) {
  songTo(k, SndMachineCycles(k->m));
  if (on || !k->song->d.taking) SndMachineHold(k->song, on);
}

int SndKeepRun(SndKeep* k) {
  KeepState* s = &k->s;
  uint64_t cyc = SndMachineCycles(k->m);
  songTo(k, cyc);
  if (!k->m->frozen && !k->song->frozen) SndMachineHeldAs(k->song, SndMachineHeld(k->m));
  uint32_t n = s->nSong < s->nFx ? s->nSong : s->nFx;
  for (uint32_t i = 0; i < n; i++) {
    int16_t o[2];
    const int parts = k->voices || k->ofFile[i];
    for (int c = 0; c < 2; c++) {
      o[c] = parts ? (int16_t)clamp16(k->songBuf[i * 2 + c] + k->fxBuf[i * 2 + c]) : k->conBuf[i * 2 + c];
      k->newest[(k->newestPos & 0x3FF) * 2 + c] = o[c];
    }
    k->newestPos++;
    if (k->tap) k->tap(k->tapCtx, k->songBuf + i * 2, k->fxBuf + i * 2, k->conBuf + i * 2);
    k->out(k->outCtx, o, 1);
  }
  s->nSong -= n; s->nFx -= n;
  memmove(k->songBuf, k->songBuf + n * 2, (size_t)s->nSong * 4);
  memmove(k->ofFile, k->ofFile + n, (size_t)s->nSong);
  memmove(k->fxBuf, k->fxBuf + n * 2, (size_t)s->nFx * 4);
  memmove(k->conBuf, k->conBuf + n * 2, (size_t)s->nFx * 4);
  return !k->lost;
}
void SndKeepNewest(const SndKeep* k, int16_t* out, int n) {
  for (int i = 0; i < n; i++) {
    uint32_t r = (k->newestPos - (uint32_t)n + (uint32_t)i) & 0x3FF;
    out[i * 2] = k->newest[r * 2]; out[i * 2 + 1] = k->newest[r * 2 + 1];
  }
}

// ---- start, stop, savestate ----
static SndKeep* keepAlloc(SndMachine* m, void (*out)(void*, const int16_t*, int), void* ctx) {
  SndKeep* k = (SndKeep*)calloc(1, sizeof *k);
  if (!k) return NULL;
  k->m = m; k->out = out; k->outCtx = ctx;
  k->voices = 1; k->s.f.song = k->s.f.kept = 0xFF;
  k->song = SndMachineNew(m->d.clk.tim);
  if (!k->song) { free(k); return NULL; }
  return k;
}
static void keepHook(SndKeep* k) {
  SndMachine* m = k->m;
  k->s.fx.aram = k->echo;
  songHook(k);
  SndMachineSetObserver(k->song, onSong, k);
  SndMachineNewest(m, k->newest, 1024);
  k->mSink = m->sink; k->mSinkCtx = m->sinkCtx; k->mPerSample = m->sinkPerSample;
  k->mObs = m->obs; k->mObsCtx = m->obsCtx;
  SndMachineSetSink(m, gameSample, k); m->sinkPerSample = 1;
  SndMachineSetObserver(m, onGame, k);
}
SndKeep* SndKeepNew(SndMachine* m, void (*out)(void*, const int16_t*, int), void* ctx) {
  if (!m || m->d.taking || m->d.clk.cyc < 1024) return NULL;
  uint8_t* b = NULL; long n = 0;
  SndKeep* k = keepAlloc(m, out, ctx);
  if (!k) return NULL;
  int ok = SndMachineSave(m, &b, &n) && SndMachineLoad(k->song, b, n);   // the same instruction, on the same cycle
  free(b);
  SndMachineSetSink(k->song, songSamples, k);
  uint8_t fxv = SndDrvEffectVoices(&m->d);
  if (ok && fxv) {
    // Effects are playing: they stay the first machine's. The copy runs on without their voices to its main loop's top and
    // they are taken out of it there; the music has those voices back at its next note, as when an effect ends.
    SndMachine* q = k->song;
    q->mx.voiceMask &= (uint8_t)~fxv;
    for (int w = 0; q->d.clk.ip != 0x0299 && ok; w++) { if (w > 200000 || q->d.taking) ok = 0; else SndMachineRun(q, 1); }
    if (ok) {
      SndDrv* d = (SndDrv*)malloc(sizeof *d); CtMixer mx = q->mx;
      if (!d) ok = 0;
      else {
        memcpy(d->m, q->d.m, sizeof d->m);
        SndDrvDropEffects(d);
        mx.voiceMask = m->mx.voiceMask;
        for (int v = 0; v < 8; v++) if (fxv & (1 << v)) { mx.v[v].env = 0; mx.v[v].envMode = 3; mx.v[v].keyOn = 0; mx.v[v].startDelay = 0; mx.v[v].out = 0; }
        SndMachineState st; memset(&st, 0, sizeof st);
        st.cycles = SndMachineCycles(q); st.held = SndMachineHeld(q); st.romReadable = q->romReadable;
        memcpy(st.in, q->in, 4); memcpy(st.out, q->out, 4); memcpy(st.t, q->t, sizeof st.t);
        SndMachineAdopt(q, d->m, &mx, &st);
        free(d);
      }
    }
  }
  if (!ok) { SndMachineFree(k->song); free(k); return NULL; }
  k->s.answer = -1; k->s.given = m->in[0];
  k->s.owner = k->s.keyed = fxv;
  k->s.fx = m->mx;                                     // the registers and the echo's position; its past is the song's
  memset(k->s.fx.firL, 0, sizeof k->s.fx.firL); memset(k->s.fx.firR, 0, sizeof k->s.fx.firR);
  keepHook(k);
  return k;
}
void SndKeepFree(SndKeep* k) {
  if (!k) return;
  SndMachine* m = k->m;
  SndMachineSetSink(m, k->mSink, k->mSinkCtx); m->sinkPerSample = k->mPerSample;
  SndMachineSetObserver(m, k->mObs, k->mObsCtx);
  m->music = NULL;
  SndMachineFree(k->song);
  free(k);
}

// The part of a savestate: the version, KeepState's size, KeepState, the echo's memory, the samples waiting (the song's, whose
// they are, the effects', the console's), the song's machine.
#define KEEP_HEAD 8
long SndKeepAnswerAt(void) { return KEEP_HEAD + (long)offsetof(KeepState, answer); }
int SndKeepSave(SndKeep* k, uint8_t** buf, long* len) {
  uint8_t* sb = NULL; long sn = 0;
  if (!SndMachineSave(k->song, &sb, &sn)) return 0;
  long na = (long)(k->s.nSong * 4), no = (long)k->s.nSong, nf = (long)(k->s.nFx * 4);
  const uint32_t head[2] = { KEEP_STATE_VERSION, (uint32_t)sizeof(KeepState) };
  long n = KEEP_HEAD + (long)sizeof(KeepState) + KEEP_ARAM + na + no + nf * 2 + sn;
  uint8_t* b = (uint8_t*)malloc((size_t)n), *p = b;
  if (!b) { free(sb); return 0; }
  memcpy(p, head, KEEP_HEAD); p += KEEP_HEAD;
  memcpy(p, &k->s, sizeof(KeepState)); p += sizeof(KeepState);
  memcpy(p, k->echo, KEEP_ARAM); p += KEEP_ARAM;
  memcpy(p, k->songBuf, (size_t)na); p += na;
  memcpy(p, k->ofFile, (size_t)no); p += no;
  memcpy(p, k->fxBuf, (size_t)nf); p += nf;
  memcpy(p, k->conBuf, (size_t)nf); p += nf;
  memcpy(p, sb, (size_t)sn);
  free(sb);
  *buf = b; *len = n;
  return 1;
}
SndKeep* SndKeepLoad(SndMachine* m, const uint8_t* buf, long len, void (*out)(void*, const int16_t*, int), void* ctx) {
  uint32_t head[2];
  if (!m || !buf || len < KEEP_HEAD + (long)sizeof(KeepState) + KEEP_ARAM) return NULL;
  memcpy(head, buf, KEEP_HEAD);
  if (head[0] != KEEP_STATE_VERSION || head[1] != sizeof(KeepState)) return NULL;   // (another build's: the mod starts anew)
  SndKeep* k = keepAlloc(m, out, ctx);
  if (!k) return NULL;
  const uint8_t* p = buf + KEEP_HEAD;
  memcpy(&k->s, p, sizeof(KeepState)); p += sizeof(KeepState);
  memcpy(k->echo, p, KEEP_ARAM); p += KEEP_ARAM;
  long na = (long)k->s.nSong * 4, no = (long)k->s.nSong, nf = (long)k->s.nFx * 4, left = len - (long)(p - buf);
  if (k->s.answer < -1 || k->s.answer > 255 || k->s.nSong > KEEP_AHEAD || k->s.nFx > KEEP_AHEAD || na + no + nf * 2 > left) { SndMachineFree(k->song); free(k); return NULL; }
  memcpy(k->songBuf, p, (size_t)na); p += na;
  memcpy(k->ofFile, p, (size_t)no); p += no;
  memcpy(k->fxBuf, p, (size_t)nf); p += nf;
  memcpy(k->conBuf, p, (size_t)nf); p += nf;
  if (!SndMachineLoad(k->song, p, left - na - no - nf * 2)) { SndMachineFree(k->song); free(k); return NULL; }
  keepHook(k);
  return k;
}

void SndKeepSetTap(SndKeep* k, void (*tap)(void*, const int16_t*, const int16_t*, const int16_t*), void* ctx) { k->tap = tap; k->tapCtx = ctx; }
void SndKeepSetSongObserver(SndKeep* k, void (*obs)(void*, char, uint8_t, uint8_t, uint64_t), void* ctx) { k->notes = obs; k->notesCtx = ctx; }
