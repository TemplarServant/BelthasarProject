// main.c -- ct.exe, the oracle harness: the LakeSnes oracle (running the ROM) beside the C port, and the CLI
// modes that compare them. docs/DEBUG_SURFACE.md documents every mode and debug variable.
// With no mode flag it runs the M0 self-check: the oracle loads the ROM as HiROM, two oracles stay
// identical, the game boots far enough to render, the comparator catches one flipped byte, and the port
// copy-stub wiring is in place.
// Usage: ct[.exe] [rom-path] [--frames N] [--dump]
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "rom_verify.h"
#include "ct_cpu_infra.h"
#include "../snes/dma.h"
#include "ct_lake_state.h"
#include "ct_shadow.h"
#include "harness_drive.h"
#include "harness_sweep_field.h"
#include "boot.h"
#include "lz.h"
#include "romview.h"
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "oam.h"
#include "move.h"
#include "input.h"
#include "player.h"
#include "collision.h"
#include "world.h"
#include "audio.h"
#include "battle.h"   // --sweepaitarget: C1/B8BB's resolvers (CtBattleAiResolveList)
#include "statehandler.h"

// ---- Button-script cursor, shared by every drive mode ----
// Grammar: "hexbtn:frames,hexbtn:frames,..." (`--input` / `--btnscript`, and --followtest's "80:60"
// default). Parsed straight off the caller's argv string, with no copy and no length cap: a truncated
// script would feed zero input for the rest of the run, which looks like the game freezing.
typedef struct { const char* p; } CtBtnScript;
static int ctBtnNext(CtBtnScript* s, uint16_t* btn, int* frames) {
  if (!s->p || !*s->p) return 0;
  char* q;
  *btn = (uint16_t)strtol(s->p, &q, 16);
  if (q == s->p) { s->p = NULL; return 0; }        // malformed token: stop, never spin
  s->p = q;
  *frames = 1;
  if (*s->p == ':') { *frames = (int)strtol(s->p + 1, &q, 10); s->p = q; }
  if (*s->p == ',') s->p++;
  return 1;
}

// Print the directory of a ct_assets.dat container.
static int runAssetInfo(const char* datPath) {
  CtAssets a;
  if (!CtAssetsOpen(&a, datPath)) { printf("FAIL: cannot open assets '%s'\n", datPath); return 2; }
  printf("ct_assets.dat: version %u, %u entries, %d bytes\n", a.version, a.count, a.len);
  const char* names[3] = { "?", "scene_palette", "sprite_palette" };
  const uint8_t* dir = a.data + 12;
  uint32_t shown = 0;
  for (uint32_t i = 0; i < a.count && shown < 6; i++, shown++) {
    const uint8_t* e = dir + (size_t)i * 16;
    uint32_t t = e[0] | (e[1] << 8) | (e[2] << 16) | (e[3] << 24);
    uint32_t id = e[4] | (e[5] << 8) | (e[6] << 16) | (e[7] << 24);
    uint32_t ln = e[12] | (e[13] << 8) | (e[14] << 16) | (e[15] << 24);
    printf("  [%u] type=%u (%s) id=%u len=%u\n", i, t, t < 3 ? names[t] : "?", id, ln);
  }
  CtAssetsClose(&a);
  return 0;
}

// Run the C scene-script VM (ct_vm.c) over the packed bytecode and check it reproduces
// the Python-packed actor placement (CT_ASSET_ACTORS). With --scene N: detail one scene;
// else cross-check all 512 byte-for-byte.
static int runVm(const char* datPath, int scene, int frames) {
  CtAssets a;
  if (!CtAssetsOpen(&a, datPath)) { printf("FAIL: cannot open '%s'\n", datPath); return 2; }
  CtVmActor acts[64];
  uint32_t ln, rl;
  if (scene >= 0) {
    const uint8_t* hdr = CtAssetGet(&a, CT_ASSET_SCENE_HEADER, (uint32_t)scene, &ln);
    int si = hdr ? (hdr[8] | (hdr[9] << 8)) : 0;
    const uint8_t* raw = CtAssetGet(&a, CT_ASSET_SCRIPT, (uint32_t)si, &rl);
    // Live scheduler: build the scene, tick `frames`, dump the placed actors.
    CtScene* sc = raw ? CtSceneCreate(raw, (int)rl, NULL, scene) : 0;
    if (!sc) { printf("scene %d: no script\n", scene); CtAssetsClose(&a); return 0; }
    int prevMv[64], tog[64]; for (int i = 0; i < 64; i++) { prevMv[i] = 0; tog[i] = 0; }
    for (int f = 0; f < frames; f++) {
      CtSceneTick(sc);
      int nn = CtSceneActorCount(sc); if (nn > 64) nn = 64;
      for (int i = 0; i < nn; i++) { int mv = CtSceneActorMoving(sc, i); if (mv != prevMv[i]) { tog[i]++; prevMv[i] = mv; } }
    }
    int totTog = 0; for (int i = 0; i < 64; i++) totTog += tog[i];
    printf("  walk-anim mv-flag toggles over %d frames: %d (lower=smoother; blips = flicker)\n", frames, totTog);
    int n = CtSceneActorCount(sc), placed = 0;
    printf("scene %d (script %d): %d objects, ticked %d frames\n", scene, si, n, frames);
    for (int i = 0; i < n; i++) {
      int pl, sp, x, y, fa; CtSceneActor(sc, i, &pl, &sp, &x, &y, &fa);
      if (pl) { printf("  obj %d sprite %d pos (%d,%d) facing %d\n", i, sp, x, y, fa); placed++; }
    }
    printf("  placed=%d\n", placed);
    { int po = CtScenePlayerObj(sc); printf("  playerObj=obj%d hidden=%d (1 = field hides the lead PC sprite)\n",
                                            po, CtSceneActorHidden(sc, po)); }
    CtSceneFree(sc);
    CtAssetsClose(&a);
    return 0;
  }
  int okScenes = 0, mismatch = 0, totC = 0, totP = 0;
  for (int s = 0; s < 512; s++) {
    const uint8_t* hdr = CtAssetGet(&a, CT_ASSET_SCENE_HEADER, (uint32_t)s, &ln);
    if (!hdr) continue;
    int si = hdr[8] | (hdr[9] << 8);
    const uint8_t* raw = CtAssetGet(&a, CT_ASSET_SCRIPT, (uint32_t)si, &rl);
    int n = raw ? CtVmResolveActors(raw, (int)rl, NULL, acts, 64) : 0;
    const uint8_t* pa = CtAssetGet(&a, CT_ASSET_ACTORS, (uint32_t)s, &ln);
    int pn = pa ? pa[0] : 0;
    int ci = 0, match = 1;
    for (int i = 0; i < n; i++)
      if (acts[i].defined && acts[i].draw == 0 && !acts[i].dead && acts[i].hasPos) {
        if (ci < pn) {
          const uint8_t* p = pa + 1 + (size_t)ci * 8;
          int obj = p[0], spr = p[1] | (p[2] << 8), x = p[3] | (p[4] << 8), y = p[5] | (p[6] << 8), fac = p[7];
          if (obj != i || spr != (acts[i].sprite & 0xFFFF) || x != (acts[i].x & 0xFFFF) ||
              y != (acts[i].y & 0xFFFF) || fac != (acts[i].facing & 0xFF)) match = 0;
        }
        ci++;
      }
    totC += ci; totP += pn;
    if (ci == pn && match) okScenes++;
    else { mismatch++; if (mismatch <= 6) printf("  MISMATCH scene %d (script %d): C=%d packed=%d\n", s, si, ci, pn); }
  }
  printf("C VM vs packed actors over 512 scenes: %d OK, %d mismatch; total placed C=%d packed=%d\n",
         okScenes, mismatch, totC, totP);
  // Note: the packed actor table this sweep compares against is built by assets/script.py from its own
  // copy of the one-byte PC loaders' op -> char-id map, so one mistake in both copies would still pass.
  // Printing the engine's map (C0:5D6E + each handler's immediate) lets it be checked against the ROM.
  // The map is not monotonic in the handler address: 0x68 -> C0/41FC `LDA #04`, 0x6A -> C0/4204 `LDA #03`.
  printf("pcloader map (C0:5D6E + each handler's immediate):");
  { static const int OPS[7] = { 0x57, 0x5C, 0x62, 0x68, 0x6A, 0x6C, 0x6D };
    for (int k = 0; k < 7; k++) printf(" %02X=%d", OPS[k], CtScenePcLoaderId(OPS[k])); }
  printf("\n");
  CtAssetsClose(&a);
  return mismatch ? 1 : 0;   /* exit 0 only when every scene matched packed actors */
}

// Headless trace of the scene-8 Telepod demo through the VM (CtSceneTick + CtSceneTouch, no rendering), to
// compare its timeline with the oracle frame by frame. Fires obj12's touch, auto-advances the early
// textboxes and logs Crono's animation index, his reappear, each sparkle's vanish and the "ALL: Oh wow"
// textbox (str 0x68), all relative to the reappear (the oracle anchor).
static int runVmDemo(const char* datPath, int scene) {
  CtAssets a; uint32_t ln = 0, rl = 0;
  if (!CtAssetsOpen(&a, datPath)) { printf("FAIL: cannot open '%s'\n", datPath); return 2; }
  const uint8_t* hdr = CtAssetGet(&a, CT_ASSET_SCENE_HEADER, (uint32_t)scene, &ln);
  int si = hdr ? (hdr[8] | (hdr[9] << 8)) : 0;
  const uint8_t* raw = CtAssetGet(&a, CT_ASSET_SCRIPT, (uint32_t)si, &rl);
  uint8_t gmem[0x200] = {0}; const uint8_t* gp = NULL;          // story flags: demo gate IFFLAG glb[86]
  { const char* fp = getenv("VMDEMO_FLAGS"); FILE* gf = fp ? fopen(fp, "rb") : NULL;
    if (gf) { if (fread(gmem, 1, 0x200, gf) == 0x200) gp = gmem; fclose(gf); } }
  CtScene* sc = raw ? CtSceneCreate(raw, (int)rl, gp, scene) : 0;  // gp = the player's $7F0000 (demo available)
  if (!sc) { printf("scene %d: no script\n", scene); CtAssetsClose(&a); return 0; }
  for (int f = 0; f < 10; f++) CtSceneTick(sc);                  // settle
  int pObj = CtScenePlayerObj(sc);
  CtSceneTouch(sc, 12);                                          // fire the demo touch (obj12 fn2)
  printf("demo trace: scene %d, playerObj=obj%d\n", scene, pObj);
  int reappearF = -1, anim9F = -1, anim29F = -1, owF = -1, prevAnim = -999;
  int hideF = -1, app15F = -1, prevPCpl = 0;                     // Crono hide vs sparkle appear
  int prevY10 = -999, prevS10 = -1;                             // Taban (obj10) post-teleport south move (fn11 MOVETO 6,7)
  int prevPlaced[64]; for (int i = 0; i < 64; i++) prevPlaced[i] = 0;
  for (int f = 0; f < 520; f++) {
    CtSceneTick(sc);
    { int to = 10; { const char* e = getenv("VMDEMO_TRACKOBJ"); if (e) to = atoi(e); }
      int p10, s10, x10, y10, f10; CtSceneActor(sc, to, &p10, &s10, &x10, &y10, &f10);
      int scr10 = CtSceneActorScripted(sc, to);
      if (x10 != prevY10 || scr10 != prevS10) {        // prevY10 reused to track X changes here
        printf("  f%-3d  obj%d pos=(%dpx,%dpx) Xtile=%d Ytile=%d scripted=%d placed=%d\n", f, to, x10, y10, x10 >> 4, y10 >> 4, scr10, p10);
        prevY10 = x10; prevS10 = scr10; } }
    int tt = 0, ti = 0;                                          // auto-advance early textboxes; mark "Oh wow"
    if (CtSceneTextbox(sc, &tt, &ti)) {
      if (ti == 0x68 && owF < 0) { owF = f; printf("  f%-3d  >>> 'ALL: Oh wow' (str104) textbox OPENS\n", f); }
      CtSceneAdvance(sc);
    }
    int mode = 0, idx = 0, il = 0, loops = 0, stf = 0;
    CtSceneActorAnim(sc, pObj, &mode, &idx, &il, &loops, &stf);
    if (idx != prevAnim) {
      printf("  f%-3d  Crono anim index=%d (mode %d)\n", f, idx, mode);
      if (idx == 9 && anim9F < 0) anim9F = f;
      if (idx == 29 && anim29F < 0) anim29F = f;
      prevAnim = idx;
    }
    int pl, sp, x, y, fa; CtSceneActor(sc, pObj, &pl, &sp, &x, &y, &fa);
    if (hideF < 0 && prevPCpl && !pl) { hideF = f; printf("  f%-3d  Crono HIDES\n", f); }   // placed 1->0 = HIDE
    prevPCpl = pl;
    if (reappearF < 0 && (x >> 4) > 150) { reappearF = f; printf("  f%-3d  Crono REAPPEARS at x=%d (tile %d)\n", f, x >> 4, (x >> 4) / 16); }
    for (int o = 15; o <= 20; o++) {
      int p2, s2, x2, y2, f2; CtSceneActor(sc, o, &p2, &s2, &x2, &y2, &f2);
      if (!prevPlaced[o] && p2) { if (o == 15 && app15F < 0) app15F = f; printf("  f%-3d  sparkle obj%d APPEARS at (%d,%d)\n", f, o, x2 >> 4, y2 >> 4); }
      if (prevPlaced[o] && !p2) printf("  f%-3d  sparkle obj%d VANISHES at (%d,%d)\n", f, o, x2 >> 4, y2 >> 4);
      prevPlaced[o] = p2;
    }
    if (f % 30 == 0) { int p3, s3, x3, y3, f3; CtSceneActor(sc, 20, &p3, &s3, &x3, &y3, &f3);
      printf("  f%-3d  [obj20 placed=%d pos=(%d,%d)]\n", f, p3, x3 >> 4, y3 >> 4); }
  }
  printf("SYNC CHECK: Crono HIDE=f%d, sparkle15 APPEAR=f%d -> APPEAR is %+d frames vs HIDE (oracle: +5)\n",
         hideF, app15F, app15F - hideF);
  int r = reappearF;
  printf("SUMMARY (frames, and offset from reappear f%d):\n", r);
  printf("  reappear=%d  anim9(open-arms)=%d(+%d)  anim29(hand-down)=%d(+%d)  ohwow=%d(+%d)\n",
         r, anim9F, anim9F - r, anim29F, anim29F - r, owF, owF - r);
  printf("  (oracle ref, offsets from reappear: anim9=+83 anim29=+116 sparkle-vanish=+86..+110 ohwow=~+110)\n");
  CtSceneFree(sc); CtAssetsClose(&a);
  return 0;
}

static Snes* ctLoadStateOracle(const char* romPath, const char* statePath, uint8_t** romOut);  // fwd

// --vmdiff <state> [--datf <dat>] [--frames N] [--withpos]: the lockstep oracle differential. Seeds the
// VM's per-object scheduler from the oracle's WRAM, steps both one frame at a time and reports the first
// frame/object/field that diverges ($1180 IP body-relative, $1C00 priority). The env switches are in
// docs/DEBUG_SURFACE.md.
// Headless anime-once completion (field.c animTickActor, mode-2 path only): ops 0xAB/0xB7 block until the
// renderer signals CtSceneAnimFinished, and this mode has no renderer. Enabled by VMDIFF_ANIM=1.
typedef struct { int gen, ai, frame, delay, loops; } VdAnim;
static const uint8_t* vdAnimFrames(const uint8_t* an, uint32_t al, int ai, int* n) {
  *n = 0; if (!an || al < 2) return NULL;
  int nA = an[0]; if (ai < 0 || ai >= nA) ai = 0;
  const uint8_t* p = an + 1; const uint8_t* end = an + al;
  for (int k = 0; k < ai; k++) { if (p >= end) return NULL; p += 1 + p[0] * 5; }
  if (p >= end || p + 1 + p[0] * 5 > end) return NULL;
  *n = p[0]; return p + 1;
}
// Returns 1 when a mode-2 (anime-once) play has finished this frame.
// seedFrame: $1681 resume step from a mid-AB WRAM seed (-1/0 = start at frame 0).
static int vdAnimTick(VdAnim* ap, const uint8_t* an, uint32_t al,
                      int mode, int index, int il, int loops0, int walking, int facing, int seedFrame) {
  (void)facing;
  if (mode != 2) return 0;                            // only AB/B7 are blocking
  // gen change resets the play (matches animTickActor gen!=ap->gen)
  // (caller passes a stable gen; we mirror the reset on first-arm via loops0)
  int want = il; (void)index; (void)walking;
  if (want != ap->ai) {
    ap->ai = want;
    ap->frame = (seedFrame > 0) ? seedFrame : 0;
    ap->delay = 0; ap->loops = loops0;
  }
  int n = 0; const uint8_t* fr = vdAnimFrames(an, al, want, &n);
  if (!fr || n <= 0) return 1;                        // no frames -> instant done
  if (ap->frame >= n) { ap->frame = n - 1; ap->delay = 0; return 1; }  // seed past end
  int adv = 0;
  if (ap->delay == 0) adv = 1; else { ap->delay--; if (ap->delay == 0) adv = 1; }
  if (adv) {
    ap->frame++;
    if (ap->frame < n) ap->delay = fr[ap->frame * 5 + 4];
    else if (ap->loops > 0) {
      if (ap->loops <= 2) { ap->loops = 1; ap->frame = n - 1; ap->delay = 0; return 1; }
      else { ap->loops -= 2; ap->frame = 0; ap->delay = fr[4]; }
    } else { ap->frame = 0; ap->delay = fr[4]; }
  }
  return 0;
}

// The NPC map-collision hook (C0/ACFD), the one field.c gives the VM. `mv` is CT_ASSET_COLLISION's third
// plane, prop byte 2, whose bit 7 the ROM streams to $7E7040,X (C0/A630) and tests at C0/AEE1 (`LDA
// $7E7040,X / BMI`): when taken the step's velocity is zeroed (AF29/AF2B) and republished at AF18, so a mover
// aimed into a wall stands still for its whole ticket. The asset packs that bit into bit 0
// (extract_assets.pack_collision).
typedef struct { const uint8_t* mv; int cw, ch; } VdMoverPlane;
static int vdTileSolid(void* ctx, int tx, int ty) {
  const VdMoverPlane* p = (const VdMoverPlane*)ctx;
  if (!p || !p->mv || tx < 0 || ty < 0 || tx >= p->cw || ty >= p->ch) return 0;
  return (p->mv[ty * p->cw + tx] & 1) != 0;
}

// --vmdiff's sound sink: a CtAudio seeded from the savestate's APU (SPC, DSP, ARAM), so the VM's sound ops
// run the transfer the oracle is about to run and the loader clock prices it; the VM then loses the frames
// the ROM's parked main loop does. VMDIFF_NOAUDIO=1 installs the unpriced sink.
static int vdSoundPost(void* ctx, uint8_t* mem7E, int startLine) {
  CtAudio* a = (CtAudio*)ctx; int fr = 0, el = startLine;
  // (the rule: a field scene -- its V-IRQ C0/ECCC at line 211 unless $010F bit 7, as field.c says it per frame)
  if (CtAudioRuleOn()) CtAudioSetRuleIrq(a, (mem7E && !(mem7E[0x010F] & 0x80)) ? 211 : -1);
  CtAudioSetPostLine(a, startLine); CtAudioService(a, mem7E); CtAudioLastPostRaster(a, &fr, &el, NULL);
  if (getenv("VMDIFF_SNDTRACE")) printf("  [snd] JSL $C7:0004 from line %d: %d frame(s) lost, returns on line %d\n", startLine, fr, el);
  return fr * 1024 + el;
}
static uint8_t vdSoundPort(void* ctx, int k) { uint8_t in[4], out[4]; CtAudioPorts((CtAudio*)ctx, in, out); return out[k & 3]; }
static int runVmDiff(const char* romPath, const char* statePath, const char* datPath,
                     int frames, int withPos) {
  int trackObj = -1; { const char* t = getenv("VMDIFF_TRACK"); if (t) trackObj = atoi(t); }
  int animTick = getenv("VMDIFF_ANIM") != NULL;
  if (!statePath) { printf("FAIL: --vmdiff needs <savestate>\n"); return 2; }
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* w = s->ram;                         // live oracle WRAM (updates each frame)
  int loc = w[0x100] | (w[0x101] << 8), scene = loc & 0x1FF;
  CtAssets a; uint32_t ln = 0, rl = 0;
  if (!CtAssetsOpen(&a, datPath)) { printf("FAIL: cannot open dat '%s'\n", datPath); CtOracleDestroy(s); free(rom); return 2; }
  const uint8_t* hdr = CtAssetGet(&a, CT_ASSET_SCENE_HEADER, (uint32_t)scene, &ln);
  int si = hdr ? (hdr[8] | (hdr[9] << 8)) : 0;
  const uint8_t* raw = CtAssetGet(&a, CT_ASSET_SCRIPT, (uint32_t)si, &rl);
  // Give the VM the ROM image, as field.c does: ct_vm.c gates every ROM-table read on it, so without it
  // this harness would run a different engine than the live one.
  CtAudio* vdAudio = NULL;
  static CtSoundSink vsink;
  { int rlv = 0; uint8_t* rimg = CtReadFile(romPath, &rlv); if (rimg) free(rimg);
    CtSceneSetRomImage(rom, rlv);
    if (!getenv("VMDIFF_NOAUDIO")) { vdAudio = CtAudioInit(rom, rlv);
      if (vdAudio) { CtAudioSeedFromApu(vdAudio, s->apu);
        vsink.ctx = vdAudio; vsink.post = vdSoundPost; vsink.port = vdSoundPort; } } }
  // The mover tables, for the same reason: without CT_ASSET_MOVER ct_vm.c falls back to formula tables
  // within 1 LSB of the ROM, and one LSB of velocity becomes a position divergence a few frames later.
  { uint32_t ml = 0; const uint8_t* mv = CtAssetGet(&a, CT_ASSET_MOVER, 0, &ml);
    CtSceneSetMoverTables(mv, (int)ml); }
  CtScene* sc = raw ? CtSceneCreate(raw, (int)rl, w + 0x10000, scene) : 0;
  if (!sc) { printf("FAIL: scene %d (loc %03X) has no script\n", scene, loc); CtAssetsClose(&a); CtOracleDestroy(s); free(rom); return 2; }
  // The sink is installed only after the seed scene exists: CtSceneCreate (C0/1B53) posts the location
  // load's `81 00 FF FF` (C0/1B77), which the APU seeded from the state has already consumed.
  if (vdAudio) CtSceneSetSoundSink(&vsink);
  // ...and the map-collision hook: without it sc->tileSolid is NULL, ct_vm.c's ACFD test is skipped and
  // movers walk through walls the oracle stops them at.
  // Not modelled: the runtime plane mutation ops 0xE4/0xE5 (C0/AF4E bits 3-5); this reads the asset.
  static VdMoverPlane vdmv; vdmv.mv = NULL; vdmv.cw = vdmv.ch = 0;
  { uint32_t cl = 0; int mi = hdr ? (hdr[4] | (hdr[5] << 8)) : 0;
    const uint8_t* col = CtAssetGet(&a, CT_ASSET_COLLISION, (uint32_t)mi, &cl);
    if (col) { int cw = col[0], ch = col[1], plane = cw * ch;
      if (cl >= (uint32_t)(2 + 3 * plane)) { vdmv.mv = col + 2 + 2 * plane; vdmv.cw = cw; vdmv.ch = ch; } } }
  CtSceneSetTileSolid(sc, vdTileSolid, &vdmv);
  printf("vmdiff: loc=%03X scene=%d script=%d, %d objects | storyline $7F0000=%02X\n", loc, scene, si, CtSceneActorCount(sc), w[0x10000]);
  int fd = -1, sdiff = CtSceneScriptDiffWram(sc, w, &fd);   // [sanity] our script == oracle $7F2000?
  printf("  script vs $7F2000 image: %s (%d byte diffs)\n", sdiff ? "MISMATCH" : "identical", sdiff);
  if (sdiff && fd >= 0) printf("    first diff at $7F2000+%X (oracle=%02X)\n", fd, w[0x12000 + fd]);
  // Seed phase: snes_runFrame runs from wherever the CPU is to the start of the next vblank, so from a
  // savestate captured mid-frame the first call runs only the rest of that frame. One settle frame (the
  // default) reaches the boundary; the absolute frame of a first divergence then no longer depends on the
  // settle count. VMDIFF_SETTLE=N sets the count (0 = seed mid-frame).
  { const char* sv = getenv("VMDIFF_SETTLE"); int nq = sv ? atoi(sv) : 1;
    for (int q = 0; q < nq; q++) { s->input1->currentState = 0; CtOracleRunFrame(s); } }
  CtSceneSeedFromWram(sc, w);                         // seed our VM from the oracle, then verify round-trip
  CtVmDiff d[64];
  int nd0 = CtSceneDiffWram(sc, w, withPos, d, 64);
  printf("  seed fidelity (frame 0): %d divergence(s)%s\n", nd0, nd0 ? ":" : " (clean)");
  // The draw compare's own coverage, printed as a count when it is armed: "0 divergences" from a compare
  // that grades nothing would read like a clean port.
  { const char* e = getenv("VMDIFF_DRAW");
    if (e && *e != '0') { int tot = 0, g = CtSceneDrawGraded(sc, w, &tot);
      printf("  draw compare ($1A81 vs `draw`): %d of %d objects graded (C0/B0F3 class guard)\n", g, tot); } }
  for (int k = 0; k < nd0 && k < 12; k++)
    printf("    obj%-2d %-4s ours=%04X oracle=%04X\n", d[k].obj, d[k].field, d[k].ours, d[k].oracle);
  printf("  oracle active objects at seed (prio<7):\n");          // the scheduler state we start from
  for (int o = 0; o < CtSceneActorCount(sc); o++) {
    int x = o * 2, pr = w[0x1C00 + x] & 7;
    if (pr >= 7) continue;
    int ip = w[0x1180 + x] | (w[0x1181 + x] << 8);
    printf("    obj%-2d prio=%d ip=%04X op=%02X wait=%d\n", o, pr, ip,
           (0x12001 + ip < 0x20000) ? w[0x12001 + ip] : 0, w[0x10980 + x]);
  }
  VdAnim vdan[64]; int vdGen[64];
  for (int i = 0; i < 64; i++) { vdan[i].gen = -1; vdan[i].ai = -1; vdan[i].frame = 0; vdan[i].delay = 0; vdan[i].loops = 0; vdGen[i] = -1; }
  int firstDivF = -1;
  // ---- VMDIFF_BTNSCRIPT: a per-frame drive script, and the liveness count ----
  // A held CT_BTN cannot advance anything the ROM advances on a button edge (a textbox, a decision box),
  // so a scripted scene would freeze and the run would compare two stopped machines. VMDIFF_BTNSCRIPT takes
  // the `hexbtn:frames,...` grammar of --btnscript, in CT_BTN's $00F2 layout (A=0x80 X=0x40 L=0x20 R=0x10
  // B=0x08 Y=0x04 Sel=0x02 St=0x01), through the shared ctBtnNext cursor, so both sides get the same edges
  // on the same frames. It replaces CT_BTN when set and holds 0 once it runs out.
  const char* vdScript = getenv("VMDIFF_BTNSCRIPT");
  CtBtnScript vdBs = { vdScript };
  uint16_t vdBtn = 0; int vdHold = 0;
  // Liveness: how many frames the oracle's scheduler moved an object's IP, and how many ours did. A CLEAN
  // line with oracle steps 0 is a stopped machine, not an agreement.
  int oraIpPrev[64], ourIpPrev[64];
  long oraIpSteps = 0, ourIpSteps = 0;
  for (int o = 0; o < 64; o++) { oraIpPrev[o] = -1; ourIpPrev[o] = -1; }
  // The oracle's lead position as of the end of the previous frame, the phase the ROM's event VM reads
  // (see the lead sync below); seeded from the state, i.e. pre-frame-1.
  // The same for the two followers: the party-slot table $0197 names the objects the player layer drives,
  // and the ROM writes all three from C0/93E1 inside C0/881E (at 00A7), which this mode does not run, so
  // the followers are injected like the lead.
  int prevPcX[3] = { -1, -1, -1 }, prevPcY[3] = { -1, -1, -1 }, pcObj[3] = { -1, -1, -1 };
  { for (int k = 0; k < 3; k++) {
      int slot = w[0x0197 + k * 2] | (w[0x0198 + k * 2] << 8);
      if (slot & 0x80) continue;                        // 0x80 = the slot is empty (the op-0xB6 gate's datum)
      int o = slot / 2; if (o < 0 || o >= CtSceneActorCount(sc)) continue;
      pcObj[k] = o;
      prevPcX[k] = w[0x1800 + slot] | (w[0x1801 + slot] << 8);
      prevPcY[k] = w[0x1880 + slot] | (w[0x1881 + slot] << 8);
    } }
  // VMDIFF_OAM=1: build the OAM from our image each frame and compare it with the oracle's. Unlike
  // verifyframe-oam-ourlist (oracle upstream copied in every frame), the upstream here is ours: seeded once,
  // then our scheduler, movement, legs and drain.
  // The build writes scratch buffers, not $7E:0700, so the write mask and its pinned counts are unaffected.
  int oamOn = 0; { const char* e = getenv("VMDIFF_OAM"); oamOn = e && *e != '0'; }
  long oamBad = 0, oamHigh = 0, oamFrames = 0, oamOurs = 0, oamOra = 0;
  long oamByte[4] = { 0, 0, 0, 0 };   // which of X/Y/tile/attr diverges
  long oamEnt[128][4]; memset(oamEnt, 0, sizeof oamEnt);   // ...and of which OAM entry (VMDIFF_OAM_SLOTS=1 prints them)
  int oamFirstF = -1;
  static uint8_t oamMain[0x200], oamHighB[0x20];
  int wmFirstF = -1, wmDiffs = 0;   // the write-mask compare keeps its own latch,
                                    // so it can never move firstDivF (the pinned signal)
  // Arm the mask after the seed. CtSceneSeedFromWram is bulk memcpys, not w8 calls, so the mask starts
  // empty; the reset also records the oracle's seed image, the denominator for the coverage number
  // ("addresses the ROM drives that we never write").
  CtVmWmaskEnable(-1);                                // reads VMDIFF_WMASK; off by default
  CtVmWmaskReset(sc, w);
  for (int f = 1; f <= frames; f++) {
    uint16_t injBtn = 0; { const char* b = getenv("CT_BTN"); if (b) injBtn = (uint16_t)strtol(b, 0, 16); }   // held-button word injected each frame
    if (vdScript && *vdScript) {                    // VMDIFF_BTNSCRIPT wins: a real per-frame drive
      if (vdHold <= 0 && !ctBtnNext(&vdBs, &vdBtn, &vdHold)) { vdBtn = 0; vdHold = frames; }
      vdHold--; injBtn = vdBtn;
    }
    // The textbox dismiss is the field layer's job, which this mode does not run (in the engine field.c's
    // A-press handler calls CtSceneAdvance once the box is revealed); without it an open box parks our
    // scheduler while the ROM's walks on. Drive it with a slow mash (e.g. `80:4,0:86`) so the ROM's
    // typewriter has finished before the press lands.
    // CT_BTN is in CT's $00F2 layout (A=0x80 X=0x40 L=0x20 R=0x10 B=0x08 Y=0x04 Sel=0x02 St=0x01), what
    // CtSceneSetButtons takes. The oracle's Input.currentState is in serial shift order, LSB first: B=0x001
    // Y=0x002 Sel=0x004 St=0x008 Up=0x010 Down=0x020 Left=0x040 Right=0x080 A=0x100 X=0x200 L=0x400 R=0x800
    // (snes/input.c), so the word is translated bit by bit.
    static const uint16_t kF2ToSerial[8] = {   // $00F2 bit index -> currentState bit
      0x008,   // $00F2 0x01 Start  -> serial Start
      0x004,   // $00F2 0x02 Select -> serial Select
      0x002,   // $00F2 0x04 Y      -> serial Y
      0x001,   // $00F2 0x08 B      -> serial B
      0x800,   // $00F2 0x10 R      -> serial R
      0x400,   // $00F2 0x20 L      -> serial L
      0x200,   // $00F2 0x40 X      -> serial X
      0x100,   // $00F2 0x80 A      -> serial A
    };
    uint16_t oracleBtn = 0;
    for (int b = 0; b < 8; b++) if (injBtn & (1u << b)) oracleBtn |= kF2ToSerial[b];
    // The d-pad rides in bits 8..11 in CT's $00F3 order (Right=0x100 Left=0x200 Down=0x400 Up=0x800).
    // Our side gets the direction by the lead sync (our lead is set to the oracle's lead position each
    // frame, as --followtest does), not by a player controller, so a divergence under a walk is the
    // scheduler's; the controller is graded by --playermove.
    if (injBtn & 0x100) oracleBtn |= 0x080;   // $00F3 Right -> serial Right
    if (injBtn & 0x200) oracleBtn |= 0x040;   // $00F3 Left  -> serial Left
    if (injBtn & 0x400) oracleBtn |= 0x020;   // $00F3 Down  -> serial Down
    if (injBtn & 0x800) oracleBtn |= 0x010;   // $00F3 Up    -> serial Up
    s->input1->currentState = oracleBtn;
    CtOracleRunFrame(s);
    if (vdAudio && !CtAudioRuleOn()) CtAudioFrame(vdAudio);   // our driver keeps the oracle's pace (debited after a priced JSL)
    // The textbox dismiss mirrors the oracle's own accept. The box machine C0/1F87 belongs to the field
    // layer (state 7 waits for input; a press in state 6 only finishes the reveal), so fire CtSceneAdvance
    // on the oracle's $0129 7 -> 0x0D transition, the ROM accepting the press.
    // Note: it must be this edge, not our own button. The word injected for frame f reaches the ROM on
    // frame f+1 (the joypad auto-read latches at vblank), so keying on our press fires one frame early and
    // makes the verdict depend on the phase of the input. VMDIFF_BOXTRACE prints both edges.
    { static int p29 = -1;
      int now29 = w[0x0129];
      if (p29 == 0x07 && now29 == 0x0D) { int tt = 0, ti = 0;
        if (CtSceneTextbox(sc, &tt, &ti)) CtSceneAdvance(sc); }
      // The typewriter's end is mirrored the same way: this harness has no string, so the oracle's 6 -> 7
      // (C0/21D8) is taken from its byte, together with $0215, the control code the text engine stopped
      // on, which state 7 reads to decide whether a decision box's cursor may arm (C0/2024).
      if (p29 == 0x06 && now29 == 0x07) CtSceneTextboxRevealDone(sc, w[0x0215]);
      if (getenv("VMDIFF_BOXTRACE") && now29 != p29)
        fprintf(stderr, "  [box f%d] oracle $0129 %02X -> %02X  $0127=%02X\n", f, p29 & 0xFF, now29, w[0x0127]);
      p29 = now29; }
    if (injBtn) CtSceneSetButtons(sc, (uint16_t)(injBtn & 0xFF));   // ours: the $00F2 byte only
    if (injBtn & 0xFF00) {                     // LEAD SYNC (see above): our lead := the oracle's lead
      // The followers first, on the same previous-frame phase (see prevPcX): C0/93E1 writes them inside
      // C0/881E, which this mode does not run. Slot 0 is the lead, handled below (CtScenePlayerObj).
      for (int k = 1; k < 3; k++) {
        int o = pcObj[k]; if (o < 0) continue;
        int ox2 = o * 2;
        int px = prevPcX[k], py = prevPcY[k];
        prevPcX[k] = w[0x1800 + ox2] | (w[0x1801 + ox2] << 8);
        prevPcY[k] = w[0x1880 + ox2] | (w[0x1881 + ox2] << 8);
        if (px < 0) { px = prevPcX[k]; py = prevPcY[k]; }
        CtSceneSetActorPosF(sc, o, px / 16.0, py / 16.0);
        { uint8_t* sm = CtSceneMem7E(sc);                // ...and their words, as the pass reads them (C0/65B2)
          sm[0x1800 + ox2] = (uint8_t)px; sm[0x1801 + ox2] = (uint8_t)(px >> 8);
          sm[0x1880 + ox2] = (uint8_t)py; sm[0x1881 + ox2] = (uint8_t)(py >> 8); }
        CtVmWmaskExclude(0x7E1800 + (uint32_t)ox2, 2);   // emitted BY the injector, like the lead's
        CtVmWmaskExclude(0x7E1880 + (uint32_t)ox2, 2);
      }
      int lead = CtScenePlayerObj(sc);
      if (lead >= 0) {
        int lx = lead * 2;                     // per-actor tables are obj*2 strided
        // The phase: the ROM's frame runs C0/00A7 `JSR $881E` (velocity), C0/00C4 `JSR $5A46` (the event
        // VM), then C0/00D3 `JSR $A810` -> AAFD -> AB25 (the position commit; the lead's $1800 is written by
        // C0:AB28). So the VM reads $1801 as of the end of the previous frame. `w` is already post-commit
        // for this frame, so the previous frame's position is injected (prev is seeded from the state).
        int ox = prevPcX[0], oy = prevPcY[0];                   // slot 0 of the $0197 table is the lead
        prevPcX[0] = w[0x1800 + lx] | (w[0x1801 + lx] << 8);
        prevPcY[0] = w[0x1880 + lx] | (w[0x1881 + lx] << 8);
        if (ox < 0) { ox = prevPcX[0]; oy = prevPcY[0]; }       // frame 1 with no seed captured
        CtSceneSetActorPosF(sc, lead, ox / 16.0, oy / 16.0);    // sub-pixel: $1800 is the position
        { uint8_t* sm = CtSceneMem7E(sc);                       // ...and the words themselves: op 0x22 / 0x21 read
          sm[0x1800 + lx] = (uint8_t)ox; sm[0x1801 + lx] = (uint8_t)(ox >> 8);   // $1801 / $1881 (C0/65B2), the
          sm[0x1880 + lx] = (uint8_t)oy; sm[0x1881 + lx] = (uint8_t)(oy >> 8); } // commit the pass sees
        // The tick mirrors fx/fy back into these bytes (mode < 3), so they would compare equal by
        // construction; the code that injects them excludes them from the mask.
        CtVmWmaskExclude(0x7E1800 + (uint32_t)lx, 2);
        CtVmWmaskExclude(0x7E1880 + (uint32_t)lx, 2);
      }
      // ...and the touch latch $01EB from the oracle, for the same reason. The player layer produces it
      // (C0/881E resets it to 0x80, the C0/9923 scan stores the hit index) and the event VM consumes it
      // later in the frame, so taking the oracle's keeps the comparison on the VM's response to a touch
      // rather than on our proximity scan. 0x80 = nothing -> -1.
      CtSceneSetTouchHit(sc, (w[0x01EB] & 0x80) ? -1 : (w[0x01EB] >> 1));
      // ...and the camera cells, for the same reason: the player layer drives the scroll (field.c feeds
      // CtSceneCameraInput) and runVmDiff never calls it, so our $1D0A would stay at the seed value. The
      // C0/A810 activation pass judges every object against these four cells, so they come from the oracle.
      { uint8_t* ms = CtSceneMem7E(sc);
        if (ms) { ms[0x1D0A] = w[0x1D0A]; ms[0x1D0C] = w[0x1D0C];
                  ms[0x1D0E] = w[0x1D0E]; ms[0x1D10] = w[0x1D10];
                  // ...and the step counters $1D87/$1D89, the camera's per-step phase (ct_vm.c camPut16,
                  // +-1 per scroll step). C0/AB45 reads `$1D87 & 7` / `$1D89 & 7` as the fine part of the
                  // screen position it writes to $0A00,X, so without them every sprite's screen X is off.
                  ms[0x1D87] = w[0x1D87]; ms[0x1D88] = w[0x1D88];
                  ms[0x1D89] = w[0x1D89]; ms[0x1D8A] = w[0x1D8A]; } }
      CtVmWmaskExclude(0x7E1D0A, 1); CtVmWmaskExclude(0x7E1D0C, 1);  // same argument
      CtVmWmaskExclude(0x7E1D0E, 1); CtVmWmaskExclude(0x7E1D10, 1);
      CtVmWmaskExclude(0x7E1D87, 2); CtVmWmaskExclude(0x7E1D89, 2);   // same argument
      // $01D9 is a direct-page scratch byte with many writers in one frame (C0/5614's |velX| at 5638, the
      // PC loader's 44A9, the anim family), so its value at the frame boundary depends on an intra-frame
      // order the port does not reproduce. Excluded for that reason, not because ours is right.
      CtVmWmaskExclude(0x7E01D9, 1);
      // ...and the same for the rest of the scratch the jump / compare handlers spill ($DA-$DD, and $C3/$C4, which the
      // OAM emitters C0/B7AF / C750 rewrite with the screen X every frame): the live VM writes them since
      // CtVmJumpCmpFamily, and their boundary value is the frame's last writer's.
      CtVmWmaskExclude(0x7E01DA, 4); CtVmWmaskExclude(0x7E01C3, 2);
    }
    CtVmWmaskFramePre(sc);       // shadow := our image, after every harness injection
    CtSceneTick(sc);
    // Under the rule (CtAudioRuleOn) the frame's SPC slice runs from its vblank to the next and the VM's
    // posts are at its start (the NMI's pad latch; the oracle's frame runs its iteration's JSLs from the
    // vblank the state stands on), so the slice runs after the tick, not before it.
    if (vdAudio && CtAudioRuleOn()) CtAudioFrame(vdAudio);
    CtVmWmaskFramePost(sc, w);   // fold this frame's RAW-pointer writes into the mask
    if (getenv("VMDIFF_CAMPROBE")) { uint8_t* MS = CtSceneMem7E(sc); static int shown = 0; int dA = MS[0x1D0A] != w[0x1D0A], dE = MS[0x1D0E] != w[0x1D0E], d87 = MS[0x1D87] != w[0x1D87], d89 = MS[0x1D89] != w[0x1D89]; if ((dA|dE|d87|d89) && shown++ < 12) printf("  [cam] f%-4d $1D0A ours=%02X ora=%02X | $1D0E %02X/%02X | $1D87 %02X/%02X | $1D89 %02X/%02X\n", f, MS[0x1D0A], w[0x1D0A], MS[0x1D0E], w[0x1D0E], MS[0x1D87], w[0x1D87], MS[0x1D89], w[0x1D89]); }
    if (animTick) {                                    // mirror the renderer's anime-once completion
      int nA = CtSceneActorCount(sc); if (nA > 64) nA = 64;
      for (int i = 0; i < nA; i++) {
        int mode, idx, il, loops, stat;
        int gen = CtSceneActorAnim(sc, i, &mode, &idx, &il, &loops, &stat);
        if (gen != vdGen[i]) {
          vdGen[i] = gen; vdan[i].ai = -1;
          vdan[i].frame = (mode == 2 && stat > 0) ? stat : 0;  // mid-AB $1681 resume
          vdan[i].delay = 0; vdan[i].loops = loops;
        }
        int pl, sp, ax, ay, fa; CtSceneActor(sc, i, &pl, &sp, &ax, &ay, &fa);
        uint32_t al = 0; const uint8_t* an = CtAssetGet(&a, CT_ASSET_SPRITEANIM, (uint32_t)sp, &al);
        int wlk = CtSceneActorMoving(sc, i);
        { const char* dbgo = getenv("VMDIFF_ANIMDBG");            // debug: per-frame mirror state for one object
          if (dbgo && atoi(dbgo) == i)
            fprintf(stderr, "[andbg f%d obj%d] mode=%d idx=%d il=%d loops=%d gen=%d sp=%d an=%p al=%u | vd ai=%d frame=%d delay=%d loops=%d\n",
                    f, i, mode, idx, il, loops, gen, sp, (void*)an, al, vdan[i].ai, vdan[i].frame, vdan[i].delay, vdan[i].loops); }
        if (vdAnimTick(&vdan[i], an, al, mode, idx, il, loops, wlk, fa, stat)) CtSceneAnimFinished(sc, i);
      }
    }
    if (trackObj >= 0) {                               // VMDIFF_TRACK=K: per-frame IP/prio/pos of obj K (ours vs oracle)
      int x = trackObj * 2, op2 = trackObj, mp = 0;
      int myIp = CtSceneObjIp(sc, trackObj, &mp);
      int oIp = w[0x1180 + x] | (w[0x1181 + x] << 8), oPr = w[0x1C00 + x] & 7;
      int mop = (myIp >= 0 && 0x12001 + myIp < 0x20000) ? w[0x12001 + myIp] : 0;
      int oop = (0x12001 + oIp < 0x20000) ? w[0x12001 + oIp] : 0;
      int pl, sp, mx, my, fa; CtSceneActor(sc, trackObj, &pl, &sp, &mx, &my, &fa);
      int ox = w[0x1800 + x] | (w[0x1801 + x] << 8), oy = w[0x1880 + x] | (w[0x1881 + x] << 8);
      int oDraw = (w[0x0F00 + x] != 0);                 // oracle visible? ($0F00 low byte != 0 = shown)
      int oFa = w[0x1600 + x];                          // oracle facing $1600 (0=U/N,1=D/S,2=L/W,3=R/E)
      printf("    [trk f%-3d obj%d] ours ip=%04X(op %02X) pr%d pos(%d,%d) shown=%d fa=%d | oracle ip=%04X(op %02X) pr%d pos(%d,%d) shown=%d fa=%d%s%s%s\n",
             f, op2, myIp & 0xFFFF, mop, mp, mx * 16, my * 16, pl, fa, oIp, oop, oPr, ox, oy, oDraw, oFa,
             (myIp >= 0 && (myIp & 0xFFFF) != oIp) ? "  <-- IP-DIFF" : "",
             (pl != oDraw) ? "  <-- DRAW-DIFF" : "",
             (pl && oDraw && fa != oFa) ? "  <-- FACE-DIFF" : "");
      if (getenv("VMDIFF_MVFLAGS")) {                  // the ROM mover smooth-vs-clamp gate (C0/AA07): the
        int b1b80 = w[0x1B80 + x] | (w[0x1B81 + x] << 8);   // per-object $1B80,X gate + $7F0B00,X clamp arm +
        int b0b00 = w[0x10B00 + x];                    // the $1A00/$1A01 ticket + the $1900/$1980 frame velocity
        int t1a00 = w[0x1A00 + x], t1a01 = w[0x1A01 + x];
        int vx = (int8_t)w[0x1900 + x], vy = (int8_t)w[0x1980 + x];
        printf("    [mvf f%-3d obj%d] $1100=%02X $1B80=%04X $7F0B00=%02X $1A00=%02X $1A01=%02X vel=%d,%d | $1000/01=%02X/%02X prio=%d subpos=%d,%d\n",
               f, op2, w[0x1100 + x], b1b80, b0b00, t1a00, t1a01, vx, vy, w[0x1000 + x], w[0x1001 + x], w[0x1C00 + x] & 7, ox, oy);
      }
    }
    // Liveness counters (see VMDIFF_BTNSCRIPT above): one step per object whose IP moved this frame, on
    // both machines. If the oracle's count is 0 the scene never ran and a CLEAN verdict is vacuous.
    { int nobj = CtSceneActorCount(sc); if (nobj > 64) nobj = 64;
      for (int o = 0; o < nobj; o++) {
        int oIp2 = w[0x1180 + o * 2] | (w[0x1181 + o * 2] << 8);
        int pr2 = 0, mIp2 = CtSceneObjIp(sc, o, &pr2);
        if (oraIpPrev[o] >= 0 && oIp2 != oraIpPrev[o]) oraIpSteps++;
        if (ourIpPrev[o] >= 0 && (mIp2 & 0xFFFF) != ourIpPrev[o]) ourIpSteps++;
        oraIpPrev[o] = oIp2; ourIpPrev[o] = mIp2 & 0xFFFF;
      } }
    int nd = CtSceneDiffWram(sc, w, withPos, d, 64);
    if (nd && firstDivF < 0) {
      firstDivF = f;
      printf("  >>> FIRST divergence at frame %d: %d field(s)\n", f, nd);
      for (int k = 0; k < nd && k < 16; k++) {
        if (!strcmp(d[k].field, "ip")) {
          int oo = (0x12001 + d[k].ours < 0x20000) ? w[0x12001 + d[k].ours] : 0;
          int oc = (0x12001 + d[k].oracle < 0x20000) ? w[0x12001 + d[k].oracle] : 0;
          printf("    obj%-2d ip   ours=%04X(op %02X) oracle=%04X(op %02X)\n", d[k].obj, d[k].ours, oo, d[k].oracle, oc);
        } else
          printf("    obj%-2d %-4s ours=%04X oracle=%04X\n", d[k].obj, d[k].field, d[k].ours, d[k].oracle);
      }
    }
    if (CtVmWmaskOn()) {                     // byte compare over what WE claim to own
      CtVmByteDiff bd[16];
      int nb = CtSceneDiffWramMasked(sc, w, f, bd, 16);
      for (int k = 0; k < nb; k++) {
        if (wmFirstF < 0) wmFirstF = f;
        wmDiffs++;
        printf("  [wmask] f%-4d $%06X m=%02X ours=%02X oracle=%02X seed=%02X\n",
               bd[k].frame, bd[k].addr, bd[k].mask, bd[k].ours, bd[k].oracle, bd[k].seed);
      }
    }
    if (oamOn) {               // our image -> our OAM, in the ROM's own persistent buffer
      uint8_t* R = CtSceneMem7E(sc);
      CtBuildFieldOAM(R, R + 0x0700, R + 0x0900, NULL, NULL);   // C0/B309 stage 2, into $7E:0700/0900
      int fb = 0;
      for (int q = 0; q < 0x200; q++)
        if (R[0x0700 + q] != w[0x0700 + q]) { oamBad++; fb++; oamByte[q & 3]++; oamEnt[q >> 2][q & 3]++; }
      for (int q = 0; q < 0x20; q++) if (R[0x0900 + q] != w[0x0900 + q]) { oamHigh++; fb++; }
      for (int sp = 0; sp < 128; sp++) {
        if (R[0x0700 + sp * 4 + 1] < 0xE0) oamOurs++;
        if (w[0x0700 + sp * 4 + 1] < 0xE0) oamOra++;
      }
      if (fb) { oamFrames++; if (oamFirstF < 0) oamFirstF = f; }
    }
  }
  if (CtVmWmaskOn()) {
    int mk, ex, oc, un, dr; CtVmWmaskStats(&mk, &ex, &oc, &un, &dr);
    printf("  [wmask] scope=CtScene.mem 0x10400 B -- the field VM ONLY (ct.exe links neither"
           " field.c nor battle.c, so battle staging/boot are structurally invisible here)\n");
    if (wmFirstF < 0) printf("  [wmask] no masked divergence over %d frames\n", frames);
    else printf("  [wmask] first masked divergence at frame %d; %d address(es) over %d frames\n",
                wmFirstF, wmDiffs, frames);
    // VMDIFF_CENSUS: the list of unmodelled bytes behind the `unmodelled` count below.
    if (getenv("VMDIFF_CENSUS")) CtVmWmaskCensusReport(1);
    printf("  [wmask] mask %d addr / excluded %d / oracle-changed %d / unmodelled %d / dropped %d\n",
           mk, ex, oc, un, dr);
  if (oamOn) {
    printf("  [oam] OUR image -> CtBuildFieldOAM vs the oracle's OAM over %d frames -> %ld main + %ld high "
           "byte mismatches in %ld frames%s\n", frames, oamBad, oamHigh, oamFrames,
           oamFirstF < 0 ? "" : "");
    if (oamFirstF >= 0) printf("  [oam] first differing frame %d\n", oamFirstF);
    printf("  [oam] visible sprites: ours %ld / oracle %ld over the run -- a zero-mismatch line with a "
           "zero sprite count would be vacuous\n", oamOurs, oamOra);
    printf("  [oam] mismatches by byte: X=%ld Y=%ld tile=%ld attr=%ld\n",
           oamByte[0], oamByte[1], oamByte[2], oamByte[3]);
    if (getenv("VMDIFF_OAM_SLOTS"))                   // the entries that carry them: one sprite or many?
      for (int e = 0; e < 128; e++)
        if (oamEnt[e][0] + oamEnt[e][1] + oamEnt[e][2] + oamEnt[e][3])
          printf("  [oam] entry %d: X=%ld Y=%ld tile=%ld attr=%ld\n", e, oamEnt[e][0], oamEnt[e][1], oamEnt[e][2], oamEnt[e][3]);
  }
  }
  printf("  liveness: oracle ip-steps=%ld ours=%ld over %d frames%s\n", oraIpSteps, ourIpSteps, frames,
         oraIpSteps == 0 ? "  <-- NOTHING RAN: this comparison is vacuous" : "");
  if (firstDivF < 0) printf("  CLEAN: no scheduler divergence over %d frames\n", frames);
  else printf("  (first divergence frame = %d of %d)\n", firstDivF, frames);
  CtSceneSetSoundSink(NULL); if (vdAudio) CtAudioFree(vdAudio);
  CtSceneFree(sc); CtAssetsClose(&a); CtOracleDestroy(s); free(rom);
  /* CLEAN only if seed + script image + all frames matched. */
  return (firstDivF < 0 && nd0 == 0 && sdiff == 0) ? 0 : 1;
}

// Read the packed field assets (actors/collision/exits/sprite-anim/font) for a scene via the C loader
// and summarize them.
static int runDatField(const char* datPath, int scene) {
  CtAssets a;
  if (!CtAssetsOpen(&a, datPath)) { printf("FAIL: cannot open '%s'\n", datPath); return 2; }
  uint32_t ln = 0;
  const uint8_t* hdr = CtAssetGet(&a, CT_ASSET_SCENE_HEADER, (uint32_t)scene, &ln);
  uint32_t mi = hdr ? (uint32_t)(hdr[4] | (hdr[5] << 8)) : 0;
  const uint8_t* act = CtAssetGet(&a, CT_ASSET_ACTORS, (uint32_t)scene, &ln);
  const uint8_t* exi = CtAssetGet(&a, CT_ASSET_EXITS, (uint32_t)scene, &ln);
  const uint8_t* col = CtAssetGet(&a, CT_ASSET_COLLISION, mi, &ln);
  uint32_t flen = 0; const uint8_t* fnt = CtAssetGet(&a, CT_ASSET_FONT, 0, &flen);
  int nact = act ? act[0] : 0, nexi = exi ? exi[0] : 0;
  int cw = col ? col[0] : 0, ch = col ? col[1] : 0;
  printf("scene %d (map %u): %d actors, %d exits, collision %dx%d, font %u bytes\n",
         scene, mi, nact, nexi, cw, ch, fnt ? flen : 0);
  for (int i = 0; i < nact && i < 8; i++) {
    const uint8_t* p = act + 1 + (size_t)i * 8;
    uint32_t spr = p[1] | (p[2] << 8), x = p[3] | (p[4] << 8), y = p[5] | (p[6] << 8);
    uint32_t aln = 0; const uint8_t* an = CtAssetGet(&a, CT_ASSET_SPRITEANIM, spr, &aln);
    printf("  actor obj=%u sprite=%u pos=(%u,%u) facing=%u  idle=%df walk=%df\n",
           p[0], spr, x, y, p[7], an ? an[0] : 0, an ? an[1 + an[0] * 5] : 0);
  }
  for (int i = 0; i < nexi; i++) {                      // every exit, with its box (the packed record's +4 / +6)
    const uint8_t* p = exi + 1 + (size_t)i * 16;
    uint32_t x = p[0] | (p[1] << 8), y = p[2] | (p[3] << 8), dest = p[9] | (p[10] << 8);
    printf("  exit at (%u,%u) size %ux%u -> %s %u\n", x, y, p[4] | (p[5] << 8), p[6] | (p[7] << 8),
           p[8] ? "scene" : "world", dest);
  }
  CtAssetsClose(&a);
  return 0;
}

// ---- field demo: consume the packed field (actors/collision/exits/font) in C ----
static void fbPlot(uint8_t* px, int W, int H, int x, int y, int r, int g, int b) {
  if (x >= 0 && x < W && y >= 0 && y < H) {
    size_t o = ((size_t)y * W + x) * 3; px[o] = r; px[o + 1] = g; px[o + 2] = b;
  }
}
static void fbBox(uint8_t* px, int W, int H, int x0, int y0, int w, int h, int r, int g, int b, int fill) {
  for (int y = y0; y < y0 + h; y++)
    for (int x = x0; x < x0 + w; x++)
      if (fill || x == x0 || x == x0 + w - 1 || y == y0 || y == y0 + h - 1)
        fbPlot(px, W, H, x, y, r, g, b);
}
static int cSolidShape(int s, int sx, int sy) {     // engine shape (C0/9AD3), pixel -> subpixel
  return CtCollisionShapeSolid(s, sx << 4, sy << 4);
}
static int cZSolid(int z, int pz) {                  // engine._zsolid (C0/9C3B)
  if (z == 0) return 1;
  if (z == 3 || z == pz || pz == 3) return 0;
  return 1;
}
static int cGlyph(int ch) {                          // ASCII -> dialogue-font glyph index
  if (ch >= 'A' && ch <= 'Z') return ch - 'A';
  if (ch >= 'a' && ch <= 'z') return 26 + ch - 'a';
  if (ch >= '0' && ch <= '9') return 52 + ch - '0';
  switch (ch) { case '!': return 62; case '?': return 63; case '/': return 64; case ':': return 67;
    case '(': return 69; case ')': return 70; case '\'': return 71; case '.': return 72;
    case ',': return 73; case '-': return 75; default: return -1; }
}
static int cGlyphW(const uint8_t* font, int gi) {
  if (gi < 0) return 5;
  int w = 0; const uint8_t* g = font + gi * 24;
  for (int y = 0; y < 12; y++) {
    int b0 = g[y * 2], b1 = g[y * 2 + 1];
    for (int x = 7; x >= 0; x--) if (((b0 >> (7 - x)) & 1) | ((b1 >> (7 - x)) & 1)) { if (x + 1 > w) w = x + 1; break; }
  }
  return w ? w : 5;
}
static int cDrawGlyph(uint8_t* px, int W, int H, const uint8_t* font, int gi, int x, int y) {
  if (gi < 0) return 5;
  const uint8_t* g = font + gi * 24;
  for (int ry = 0; ry < 12; ry++) {
    int b0 = g[ry * 2], b1 = g[ry * 2 + 1];
    for (int rx = 0; rx < 8; rx++) {
      int c = ((b0 >> (7 - rx)) & 1) | (((b1 >> (7 - rx)) & 1) << 1);
      if (c) fbPlot(px, W, H, x + rx + 1, y + ry + 1, 24, 24, 56);          // drop shadow
    }
  }
  for (int ry = 0; ry < 12; ry++) {
    int b0 = g[ry * 2], b1 = g[ry * 2 + 1];
    for (int rx = 0; rx < 8; rx++) {
      int c = ((b0 >> (7 - rx)) & 1) | (((b1 >> (7 - rx)) & 1) << 1);
      if (c) fbPlot(px, W, H, x + rx, y + ry, c == 2 ? 64 : 248, c == 2 ? 72 : 248, c == 2 ? 120 : 248);
    }
  }
  return cGlyphW(font, gi) + 1;
}
static void cText(uint8_t* px, int W, int H, const uint8_t* font, const char* s, int x0, int y) {
  int x = x0;
  for (; *s; s++) {
    if (*s == '\n') { x = x0; y += 16; continue; }
    x += cDrawGlyph(px, W, H, font, cGlyph((unsigned char)*s), x, y);
  }
}

// `ct.exe --field <dat> [--scene N] [--out f.raw]`: render a field scene, place its actors, walk a
// player with collision and render text, all from ct_assets.dat (no ROM).
static int runField(const char* datPath, int scene, const char* outPath) {
  CtAssets a;
  if (!CtAssetsOpen(&a, datPath)) { printf("FAIL: cannot open '%s'\n", datPath); return 2; }
  int W = 0, H = 0;
  uint8_t* px = CtRenderSceneFromAssets(&a, scene, 0, 1, 1, &W, &H);   // full map, blended
  if (!px) { printf("FAIL: render scene %d\n", scene); CtAssetsClose(&a); return 3; }
  uint32_t ln = 0;
  const uint8_t* hdr = CtAssetGet(&a, CT_ASSET_SCENE_HEADER, (uint32_t)scene, &ln);
  int mi = hdr ? (hdr[4] | (hdr[5] << 8)) : 0;
  const uint8_t* act = CtAssetGet(&a, CT_ASSET_ACTORS, (uint32_t)scene, &ln);
  int nact = act ? act[0] : 0;
  uint8_t* sidx = (uint8_t*)malloc(CT_SPR_W * CT_SPR_H); uint8_t spal[48]; int withSprite = 0;
  for (int i = 0; i < nact; i++) {                                    // real composited sprites
    const uint8_t* p = act + 1 + (size_t)i * 8;
    int spr = p[1] | (p[2] << 8), x = p[3] | (p[4] << 8), y = p[5] | (p[6] << 8), facing = p[7];
    uint32_t sl = 0, al = 0;
    const uint8_t* sb = CtAssetGet(&a, CT_ASSET_SPRITE, (uint32_t)spr, &sl);
    const uint8_t* an = CtAssetGet(&a, CT_ASSET_SPRITEANIM, (uint32_t)spr, &al);
    int af = (an && al && an[0] && facing < 4) ? an[1 + facing] : 0;  // standing frame by facing
    if (sb && CtComposeSprite(sb, sl, af, sidx, spal)) {
      withSprite++;
      for (int sy = 0; sy < CT_SPR_H; sy++)
        for (int sx = 0; sx < CT_SPR_W; sx++) {
          uint8_t v = sidx[sy * CT_SPR_W + sx];
          if (v) fbPlot(px, W, H, x - CT_SPR_OX + sx, y - CT_SPR_OY + sy, spal[v * 3], spal[v * 3 + 1], spal[v * 3 + 2]);
        }
    } else {
      fbBox(px, W, H, x - 5, y - 13, 10, 13, 255, 90, 90, 0);         // fallback marker
    }
  }
  free(sidx);
  const uint8_t* exi = CtAssetGet(&a, CT_ASSET_EXITS, (uint32_t)scene, &ln);
  int nexi = exi ? exi[0] : 0;
  for (int i = 0; i < nexi; i++) {
    const uint8_t* p = exi + 1 + (size_t)i * 16;
    if (!p[8]) continue;                                              // scene exits only
    fbBox(px, W, H, p[0] | (p[1] << 8), p[2] | (p[3] << 8), p[4] | (p[5] << 8), p[6] | (p[7] << 8), 90, 200, 255, 0);
  }
  int walked = 0;
  const uint8_t* col = CtAssetGet(&a, CT_ASSET_COLLISION, (uint32_t)mi, &ln);
  if (col) {
    int cw = col[0], ch = col[1];
    const uint8_t* shp = col + 2; const uint8_t* zb = col + 2 + cw * ch;
    int pz = 1, fx = -1, fy = -1;
    for (int ty = ch / 2; ty < ch && fx < 0; ty++)                    // spawn on a walkable tile
      for (int tx = cw / 2; tx < cw; tx++) {
        int idx = ty * cw + tx;
        if (shp[idx] == 0 && (zb[idx] & 3) != 0) { fx = tx * 16 + 8; fy = ty * 16 + 16; pz = zb[idx] & 3; break; }
      }
    for (int step = 0; fx >= 0 && step < 240; step++) {               // walk right, collide
      fbBox(px, W, H, fx - 2, fy - 11, 4, 11, 60, 255, 60, 1);
      walked++;
      int nx = fx + 2, tx = nx / 16, ty = (fy - 1) / 16;
      if (tx < 0 || ty < 0 || tx >= cw || ty >= ch) break;
      int idx = ty * cw + tx, z = zb[idx] & 3;
      if (cZSolid(z, pz) || cSolidShape(shp[idx], nx % 16, (fy - 1) % 16)) break;
      fx = nx; pz = z;
    }
  }
  // crop to the scroll mask (camera view)
  if (hdr && hdr[10] != 0x80) {
    int cx0 = hdr[10] * 16, cy0 = hdr[11] * 16, cx1 = (hdr[12] + 1) * 16, cy1 = (hdr[13] + 1) * 16;
    if (cx0 < 0) cx0 = 0; if (cy0 < 0) cy0 = 0; if (cx1 > W) cx1 = W; if (cy1 > H) cy1 = H;
    int cwp = cx1 - cx0, chp = cy1 - cy0;
    if (cwp > 0 && chp > 0 && (cwp != W || chp != H)) {
      uint8_t* cr = (uint8_t*)malloc((size_t)cwp * chp * 3);
      for (int y = 0; y < chp; y++)
        memcpy(cr + (size_t)y * cwp * 3, px + ((size_t)(cy0 + y) * W + cx0) * 3, (size_t)cwp * 3);
      free(px); px = cr; W = cwp; H = chp;
    }
  }
  // font: a status line + the first packed dialogue string, rendered with the CT font
  const uint8_t* font = CtAssetGet(&a, CT_ASSET_FONT, 0, &ln);
  if (font) {
    char label[80];
    snprintf(label, sizeof label, "SCENE %d  %d ACTORS  %d EXITS  WALK %d", scene, nact, nexi, walked);
    cText(px, W, H, font, label, 8, 6);
    const uint8_t* dir = a.data + 12; int dlen = 0; const char* line = NULL;
    for (uint32_t i = 0; i < a.count; i++) {
      const uint8_t* e = dir + (size_t)i * 16;
      uint32_t t = e[0] | (e[1] << 8) | (e[2] << 16) | (e[3] << 24);
      uint32_t id = e[4] | (e[5] << 8) | (e[6] << 16) | (e[7] << 24);
      if (t == CT_ASSET_DIALOGUE) { line = CtAssetString(&a, t, id, 0, &dlen); break; }
    }
    if (line) {
      char rb[256]; int rn = CtResolveNames(line, dlen, rb, sizeof rb, NULL);  // expand name vars
      char buf[64]; int n = rn < 63 ? rn : 63; memcpy(buf, rb, n); buf[n] = 0;
      for (int i = 0; i < n; i++) if (buf[i] == '\n') buf[i] = ' ';
      cText(px, W, H, font, buf, 8, H - 20);
    }
  }
  printf("scene %d (map %d): %d actors (%d real sprites), %d exits, walked %d px from .dat -> %dx%d%s\n",
         scene, mi, nact, withSprite, nexi, walked, W, H, outPath ? "" : " (no out)");
  if (outPath) {
    FILE* f = fopen(outPath, "wb");
    if (f) { uint32_t w = W, hh = H; fwrite(&w, 4, 1, f); fwrite(&hh, 4, 1, f);
             fwrite(px, (size_t)W * H * 3, 1, f); fclose(f); }
  }
  free(px); CtAssetsClose(&a);
  return 0;
}

// Render a field scene with the C engine to a raw file ([W u32][H u32][RGB]) and
// print an FNV-1a/32 hash of the pixels (for cross-checking against assets/maps.py).
// If `datPath` is given, the base scene palette is taken from ct_assets.dat
// (the Python->C asset bridge) instead of decoded from the ROM.
static int runScene(const char* romPath, int index, int aframe, int full, const char* outPath,
                    const char* datPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  const uint8_t* pal_override = NULL;
  CtAssets assets; int have_assets = 0;
  if (datPath && CtAssetsOpen(&assets, datPath)) {
    have_assets = 1;
    int pal_i = rom[0x360000 + index * 14 + 3];
    uint32_t plen = 0;
    const uint8_t* p = CtAssetGet(&assets, CT_ASSET_SCENE_PALETTE, (uint32_t)pal_i, &plen);
    if (p && plen == 128 * 3) pal_override = p;
  }
  int W = 0, H = 0;
  uint8_t* px = CtRenderScene(rom, len, index, aframe, 1, full, pal_override, &W, &H);
  uint32_t fnv = 2166136261u;
  for (size_t i = 0; i < (size_t)W * H * 3; i++) fnv = (fnv ^ px[i]) * 16777619u;
  if (outPath) {
    FILE* f = fopen(outPath, "wb");
    if (f) { uint32_t w = W, hh = H; fwrite(&w, 4, 1, f); fwrite(&hh, 4, 1, f);
             fwrite(px, (size_t)W * H * 3, 1, f); fclose(f); }
  }
  printf("scene %d frame %d -> %dx%d  fnv32=%08X  pal=%s%s%s\n", index, aframe, W, H, fnv,
         pal_override ? "ct_assets.dat" : "rom",
         outPath ? "  -> " : "", outPath ? outPath : "");
  if (have_assets) CtAssetsClose(&assets);
  free(px); free(rom);
  return 0;
}

// Render a scene from ct_assets.dat alone (no ROM) and print the pixel FNV, to compare with the
// ROM-direct render.
static int runSceneFromDat(const char* datPath, int index, int aframe, int full, const char* outPath) {
  CtAssets a;
  if (!CtAssetsOpen(&a, datPath)) { printf("FAIL: cannot open assets '%s'\n", datPath); return 2; }
  int W = 0, H = 0;
  uint8_t* px = CtRenderSceneFromAssets(&a, index, aframe, 1, full, &W, &H);
  uint32_t fnv = 2166136261u;
  for (size_t i = 0; i < (size_t)W * H * 3; i++) fnv = (fnv ^ px[i]) * 16777619u;
  if (outPath) {
    FILE* f = fopen(outPath, "wb");
    if (f) { uint32_t w = W, hh = H; fwrite(&w, 4, 1, f); fwrite(&hh, 4, 1, f);
             fwrite(px, (size_t)W * H * 3, 1, f); fclose(f); }
  }
  printf("scene %d frame %d -> %dx%d  fnv32=%08X  src=ct_assets.dat(no ROM)%s%s\n",
         index, aframe, W, H, fnv, outPath ? "  -> " : "", outPath ? outPath : "");
  free(px); CtAssetsClose(&a);
  return 0;
}

static uint32_t fnv32(const uint8_t* p, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
  return h;
}

// Check that every scene renders identically from the ROM and from ct_assets.dat over a few
// animation ticks.
static int runDatVerify(const char* romPath, const char* datPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  CtAssets a;
  if (!CtAssetsOpen(&a, datPath)) { printf("FAIL: cannot open '%s'\n", datPath); free(rom); return 2; }
  int ok = 0, diff = 0, ticks[3] = { 0, 30, 77 };
  for (int s = 0; s < 512; s++)
    for (int t = 0; t < 3; t++) {
      int f = ticks[t], W1 = 0, H1 = 0, W2 = 0, H2 = 0;
      uint8_t* r = CtRenderScene(rom, len, s, f, 1, 0, NULL, &W1, &H1);
      uint8_t* d = CtRenderSceneFromAssets(&a, s, f, 1, 0, &W2, &H2);
      uint32_t hr = fnv32(r, (size_t)W1 * H1 * 3), hd = fnv32(d, (size_t)W2 * H2 * 3);
      if (W1 == W2 && H1 == H2 && hr == hd) ok++;
      else { diff++; if (diff <= 12) printf("  MISMATCH scene %d tick %d: ROM %dx%d %08X | DAT %dx%d %08X\n", s, f, W1, H1, hr, W2, H2, hd); }
      free(r); free(d);
    }
  printf("dat-verify: %d/%d match, %d mismatch (512 scenes x 3 ticks)\n", ok, ok + diff, diff);
  CtAssetsClose(&a); free(rom);
  return diff == 0 ? 0 : 1;
}

// Read decoded text back out of ct_assets.dat: the packed dictionary / item / world / location /
// dialogue strings, without the ROM.
static int runTextDump(const char* datPath) {
  CtAssets a;
  if (!CtAssetsOpen(&a, datPath)) { printf("FAIL: cannot open '%s'\n", datPath); return 2; }
  int l;
  printf("dictionary[0..6]:");
  for (int i = 0; i < 7; i++) { const char* s = CtAssetString(&a, CT_ASSET_STRINGS, 0, i, &l); if (s) printf(" '%.*s'", l, s); }
  printf("\n");
  for (int i = 1; i <= 5; i++) { const char* s = CtAssetString(&a, CT_ASSET_STRINGS, 1, i, &l); if (s) printf("item %d: %.*s\n", i, l, s); }
  for (int i = 0; i < 6; i++) { const char* s = CtAssetString(&a, CT_ASSET_STRINGS, 2, i, &l); if (s) printf("world %d: %.*s\n", i, l, s); }
  for (int i = 1; i <= 4; i++) { const char* s = CtAssetString(&a, CT_ASSET_STRINGS, 3, i, &l); if (s) printf("loc %d: %.*s\n", i, l, s); }
  int ntables = 0;
  const uint8_t* dir = a.data + 12;
  for (uint32_t i = 0; i < a.count; i++) {
    const uint8_t* e = dir + (size_t)i * 16;
    uint32_t t = e[0] | (e[1] << 8) | (e[2] << 16) | (e[3] << 24);
    if (t == CT_ASSET_DIALOGUE) ntables++;
  }
  printf("dialogue tables: %d\n", ntables);
  uint32_t bl;
  char nb[2048];
  if (CtAssetGet(&a, CT_ASSET_DIALOGUE, 0x18D000, &bl))
    for (int i = 0; i < 2; i++) { const char* s = CtAssetString(&a, CT_ASSET_DIALOGUE, 0x18D000, i, &l);
      if (s) { CtResolveNames(s, l, nb, sizeof nb, NULL); printf("dlg@0x18D000[%d]: %s\n", i, nb); } }
  // Character-name variables: dialogue carries '\x01'+code markers for the name codes
  // 0x13-0x20; CtResolveNames expands them (new-game party default = Crono only). E.g. the
  // Millennial Fair's "FRITZ: Welcome, {pt1}!" must resolve party-slot-1 -> "Crono".
  if (CtAssetGet(&a, CT_ASSET_DIALOGUE, 0x370000, &bl)) {
    const char* s = CtAssetString(&a, CT_ASSET_DIALOGUE, 0x370000, 124, &l);
    if (s) { CtResolveNames(s, l, nb, sizeof nb, NULL); printf("dlg@0x370000[124]: %s\n", nb); }
  }
  CtAssetsClose(&a);
  return 0;
}

static const char* DEFAULT_ROM = "Chrono_Trigger_USA_SNES.sfc";

// Decompress a ROM block with the C LZ port and report size + FNV-1a/32 hash
// (matches assets/lz.py for cross-implementation validation).
static int runLzTest(const char* romPath, long offset) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  uint8_t* out = (uint8_t*)malloc(1 << 18);   // 256 KB output buffer
  size_t n = ct_lz_decompress(rom, out, (size_t)offset);
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) h = (h ^ out[i]) * 16777619u;
  printf("LZ @0x%lX: decompressed %zu bytes, fnv32=%08X\n", offset, n, h);
  free(out);
  free(rom);
  return 0;
}

// The baked GATO sheet, kept only as the check datum --sheetcheck diffs the ROM-decompressed sheet against.
#include "data/animeng_sheet_gato.h"

// enemy `gfxid` -> compressed battle-sheet ROM file offset, via the chain derived in
// disasm/notes/battle_sheet_decomp.md: E4:F600[id*10 + 0] (battle-sheet index) -> E4:2000[idx*3]
// (24-bit ptr). Duplicated here (ct.exe does not link battle.c) so the check is ROM-only. -1 = out of range.
static long ctSheetSrc(const uint8_t* rom, long romLen, int gfxid) {
  long rec = 0x24F600L + (long)gfxid * 10;                    // E4:F600 + id*10
  if (rec + 10 > romLen) return -1;
  int bidx = rom[rec + 0];                                    // +0 = battle-sheet index
  long ent = 0x242000L + (long)bidx * 3;                      // E4:2000 + idx*3
  if (ent + 3 > romLen) return -1;
  int bank = rom[ent + 2], a16 = rom[ent] | (rom[ent + 1] << 8);
  if (bank < 0xC0) return -1;                                 // HiROM code/data bank
  return ((long)(bank - 0xC0) << 16) | a16;
}

// --sheetcheck: the enemy-sheet decompressor and pointer chain end to end (battle_sheet_decomp.md). For each
// listed enemy resolve gfxid -> source, decompress with lz.c and print src/size/FNV; for GATO diff the
// sheet against the baked fixture (animeng_sheet_gato.h). Passes when every chain decompresses and the
// GATO diff is clean.
static int runSheetCheck(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  static const struct { const char* name; int id; } E[] = {
    { "GATO",      0x92 }, { "Naga-ette", 0x1E }, { "Hetake", 0x5E }, { "Diablos", 0x48 } };
  uint8_t* out = (uint8_t*)malloc(1 << 18);
  int clean = 0, gatoMatch = -1;
  const int gatoN = CT_ANIMENG_SHEET_GATO_N * 32;             // fixture bytes (0x160 tiles)
  printf("sheetcheck: enemy sheet decompressor (E4:F600[+0] -> E4:2000 -> ct_lz_decompress)\n");
  for (int e = 0; e < 4; e++) {
    long src = ctSheetSrc(rom, len, E[e].id);
    if (src < 0) { printf("  %-9s id 0x%02X: chain UNRESOLVED\n", E[e].name, E[e].id); continue; }
    size_t n = ct_lz_decompress(rom, out, (size_t)src);
    uint32_t h = 2166136261u; for (size_t i = 0; i < n; i++) h = (h ^ out[i]) * 16777619u;
    printf("  %-9s id 0x%02X src $%02X:%04X size 0x%zX fnv32=%08X\n",
           E[e].name, E[e].id, 0xC0 + (int)(src >> 16), (int)(src & 0xFFFF), n, h);
    if (n >= 0x400) clean++;
    if (E[e].id == 0x92) {                                    // GATO: byte-diff vs the baked fixture
      const uint8_t* fx = (const uint8_t*)ctAnimengSheetGato;
      int lim = (int)n < gatoN ? (int)n : gatoN, m = 0;
      for (int i = 0; i < lim; i++) if (out[i] == fx[i]) m++;
      gatoMatch = m;
    }
  }
  printf("=== sheetcheck: %d/4 sources CT-LZ; GATO fixture %d/%d byte-exact ===\n", clean, gatoMatch, gatoN);
  free(out); free(rom);
  return (clean == 4 && gatoMatch == gatoN) ? 0 : 1;
}

#ifndef CT_ORACLE_ONLY   // modes main() dispatches only outside the oracle build (see main)
// --lzpack <list> <out> [skipped]: the LZ streams at the listed file offsets (hex, one a line; tools/gen/lz_pack.py
// makes the list from the ROM's pointer tables) decompressed by src/lz.c with both of C3/0557's costs, for
// assets/extract_assets.py (CT_ASSET_LZ). `lzpack: N streams (M bytes), K skipped`.
static int runLzPack(int argc, char** argv, int i) {
  long rl = 0; const uint8_t* rimg = CtRomImage(&rl);
  FILE* li = fopen(argv[i + 1], "r"); FILE* lo = fopen(argv[i + 2], "wb");
  FILE* ls = (i + 3 < argc && argv[i + 3][0] != '-') ? fopen(argv[i + 3], "w") : NULL;   // the offsets that are not streams
  if (!li || !lo) { printf("lzpack: cannot open the list or the output\n"); return 2; }
  static uint8_t buf[0x40000];
  uint32_t count = 0; long bytes = 0, skipped = 0; char line[64];
  fwrite("CTLZ", 1, 4, lo); fwrite(&count, 4, 1, lo);
  while (fgets(line, sizeof line, li)) {
    if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
    uint32_t off = (uint32_t)strtoul(line, NULL, 16);
    size_t n = ct_lz_decompress_bounded(rimg, (size_t)rl, buf, sizeof buf, off);
    if (!n) { skipped++; if (ls) fprintf(ls, "%06X\n", off); continue; }
    int32_t c0 = (int32_t)ct_lz_rom_cycles(rimg, (size_t)rl, off, 0), c1 = (int32_t)ct_lz_rom_cycles(rimg, (size_t)rl, off, 1);
    uint32_t nn = (uint32_t)n;
    fwrite(&off, 4, 1, lo); fwrite(&nn, 4, 1, lo); fwrite(&c0, 4, 1, lo); fwrite(&c1, 4, 1, lo); fwrite(buf, 1, n, lo);
    count++; bytes += (long)n;
  }
  fseek(lo, 4, SEEK_SET); fwrite(&count, 4, 1, lo);
  fclose(li); fclose(lo); if (ls) fclose(ls);
  printf("lzpack: %u streams (%ld bytes), %ld skipped (not a stream)\n", count, bytes, skipped);
  return 0;
}

// --animoplen <out>: the battle anim interpreter's opcode lengths (CtBattleAnimOpLens), one signed byte per op 00-FF
// (-1 = none) -- tools/gen/anim_oplen.py's saves/anim_oplen.bin, the anim scripts' closure walks with it.
static int runAnimOpLen(int argc, char** argv, int i) {
  if (!CtBattleLoadRom("Chrono_Trigger_USA_SNES.sfc")) { printf("animoplen: no ROM\n"); return 1; }
  int len[256]; uint8_t b[256]; int n = 0; CtBattleAnimOpLens(len);
  for (int k = 0; k < 256; k++) { b[k] = (uint8_t)(len[k] < 0 ? 0xFF : len[k]); if (len[k] > 0) n++; }
  FILE* f = fopen(argv[i + 1], "wb"); if (!f) { printf("animoplen: cannot write %s\n", argv[i + 1]); return 1; }
  fwrite(b, 1, 256, f); fclose(f);
  printf("animoplen: %d opcodes sized\n", n);
  return 0;
}

// --lzassets <ct_assets.dat>: every CT_ASSET_LZ entry against the ROM's own stream at its offset -- the bytes and
// both costs. `lz-data: N streams identical (bytes and both costs)`, or the first that is not.
static int runLzAssets(int argc, char** argv, int i) {
  CtAssets as; long rl = 0; const uint8_t* rimg = CtRomImage(&rl);
  if (!CtAssetsOpen(&as, argv[i + 1])) { printf("lz-data: cannot open %s\n", argv[i + 1]); return 2; }
  static uint8_t buf[0x40000];
  long n = 0;
  for (uint32_t k = 0; k < as.count; k++) {
    const uint8_t* e = as.data + 12 + (size_t)k * 16;
    uint32_t type = (uint32_t)(e[0] | e[1] << 8 | e[2] << 16 | (uint32_t)e[3] << 24);
    uint32_t off = (uint32_t)(e[4] | e[5] << 8 | e[6] << 16 | (uint32_t)e[7] << 24);
    if (type != CT_ASSET_LZ) continue;
    ct_lz_use_assets(&as, NULL);                       // read the container's entry, not the ROM's
    size_t an = 0; long a0 = 0, a1 = 0; const uint8_t* ab = ct_lz_asset(off, &an, &a0, &a1);
    ct_lz_use_assets(NULL, NULL);
    size_t rn = ct_lz_decompress_bounded(rimg, (size_t)rl, buf, sizeof buf, off);
    long r0 = ct_lz_rom_cycles(rimg, (size_t)rl, off, 0), r1 = ct_lz_rom_cycles(rimg, (size_t)rl, off, 1);
    if (!ab || an != rn || memcmp(ab, buf, rn) || a0 != r0 || a1 != r1) {
      printf("lz-data: the stream at %06X differs: container %zu bytes / %ld / %ld, ROM %zu / %ld / %ld\n",
             off, an, a0, a1, rn, r0, r1);
      return 1;
    }
    n++;
  }
  printf("lz-data: %ld streams identical (bytes and both costs)\n", n);
  return 0;
}

// --tabassets <ct_assets.dat>: every CT_ASSET_TABLE (the ROM's small tables, src/romview.h) byte for byte against
// the ROM. `tab-data: N tables, M bytes identical`.
static int runTabAssets(int argc, char** argv, int i) {
  CtAssets as; long rl = 0; const uint8_t* rimg = CtRomImage(&rl);
  if (!CtAssetsOpen(&as, argv[i + 1])) { printf("tab-data: cannot open %s\n", argv[i + 1]); return 2; }
  long nb = CtRomViewCompare(rimg, rl, &as);
  if (nb < 0) return 1;
  int nt = 0;
  for (uint32_t k = 0; k < as.count; k++) {
    const uint8_t* e = as.data + 12 + (size_t)k * 16;
    if ((uint32_t)(e[0] | e[1] << 8 | e[2] << 16 | (uint32_t)e[3] << 24) == CT_ASSET_TABLE) nt++;
  }
  printf("tab-data: %d tables, %ld bytes identical\n", nt, nb);
  return 0;
}
#endif

static void dumpWram(const Snes* s) {
  // under build/ (the tree's root stays clean, docs/ROADMAP.md T6); the current directory when there is no build/
  const char* path = "build/dump.bin";
  FILE* f = fopen(path, "wb");
  if (!f) { path = "dump.bin"; f = fopen(path, "wb"); }
  if (!f) { printf("    (could not open dump.bin)\n"); return; }
  fwrite(s->ram, CT_WRAM_SIZE, 1, f);
  fwrite(s->ppu->vram, CT_VRAM_SIZE, 1, f);
  fwrite(s->ppu->cgram, CT_CGRAM_SIZE, 1, f);
  fclose(f);
  printf("    wrote %s (WRAM+VRAM+CGRAM)\n", path);
}

// Capture buffer for the C port's register writes during --portcheck.
static CtWrite g_portLog[1024];
static int     g_portN = 0;
static void appendPortWrite(void* ctx, uint16_t reg, uint8_t val) {
  (void)ctx;
  if (g_portN < 1024) { g_portLog[g_portN].adr = reg; g_portLog[g_portN].val = val; g_portN++; }
}

// Validate the C boot register-init against the original by comparing the exact
// sequence of hardware-register writes (oracle vs. CtBootHwInit).
static int runPortCheck(const char* romPath) {
  printf("=== Port check: boot HW register init ($FD:C000..C0D3) ===\n");
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }

  // Record every CPU write from reset up to the init's exit ($C0:000E).
  CtOracleInstallWriteHook(s);
  CtWriteLogStart();
  int ops = CtOracleRunToPC(s, 0xC0, 0x000E, 1000000);
  CtWriteLogStop();
  if (ops < 0) { printf("FAIL: never reached $C0:000E\n"); CtOracleDestroy(s); free(rom); return 4; }

  // Keep only hardware-register writes ($2100-$21FF, $4200-$420F).
  static CtWrite ref[1024]; int refN = 0;
  const CtWrite* log = CtWriteLogData();
  int n = CtWriteLogCount();
  for (int i = 0; i < n && refN < 1024; i++) {
    uint16_t a = (uint16_t)(log[i].adr & 0xFFFF);
    if ((a >= 0x2100 && a <= 0x21FF) || (a >= 0x4200 && a <= 0x420F))
      { ref[refN].adr = a; ref[refN].val = log[i].val; refN++; }
  }

  // Run the C port and capture its intended writes.
  g_portN = 0;
  CtBootHwInit(appendPortWrite, NULL);

  printf("oracle: %d ops to $C0:000E, %d CPU writes (%d to registers)\n", ops, n, refN);
  printf("port  : %d register writes\n", g_portN);

  int mism = 0, maxN = refN > g_portN ? refN : g_portN;
  for (int i = 0; i < maxN; i++) {
    int re = i < refN, pe = i < g_portN;
    int bad = !re || !pe || ref[i].adr != g_portLog[i].adr || ref[i].val != g_portLog[i].val;
    if (bad) {
      if (mism < 16) {
        printf("  [%3d] oracle ", i);
        if (re) printf("$%04X=$%02X", ref[i].adr, ref[i].val); else printf("   --    ");
        printf("   port ");
        if (pe) printf("$%04X=$%02X", g_portLog[i].adr, g_portLog[i].val); else printf("   --    ");
        printf("\n");
      }
      mism++;
    }
  }
  int ok = (mism == 0 && refN == g_portN);
  printf("\n=== Port check %s === (%d mismatches)\n", ok ? "PASS" : "FAIL", mism);
  CtOracleDestroy(s);
  free(rom);
  return ok ? 0 : 1;
}

// Validate the C port of the $C0:000E WRAM init by diffing the oracle's WRAM at
// $C0:0053 against CtBootInitMain. The SNES stack region ($7E:0508-06FF) is
// expected to differ (JSR/RTS leave return-address detritus the C port doesn't
// model); everything else must match.
#define CT_STACK_LO 0x0508
#define CT_STACK_HI 0x06FF
static int runBootCheck(const char* romPath) {
  printf("=== Boot check: $C0:000E WRAM init (handlers + RAM clears) ===\n");
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  int ops = CtOracleRunToPC(s, 0xC0, 0x0053, 2000000);
  if (ops < 0) { printf("FAIL: never reached $C0:0053\n"); CtOracleDestroy(s); free(rom); return 4; }

  memset(g_ram, 0, CT_WRAM_SIZE);
  CtBootInitMain(g_ram);

  const uint8_t* o = s->ram;
  int total = 0, ranges = 0, stackOnly = 0, i = 0;
  printf("oracle reached $C0:0053 in %d ops. Diff ranges (port vs oracle):\n", ops);
  while (i < CT_WRAM_SIZE) {
    if (g_ram[i] != o[i]) {
      int start = i;
      while (i < CT_WRAM_SIZE && g_ram[i] != o[i]) { total++; i++; }
      int end = i - 1;
      int isStack = (start >> 16) == 0 && start >= CT_STACK_LO && end <= CT_STACK_HI;
      if (isStack) stackOnly += (end - start + 1);
      if (ranges < 24)
        printf("  $%02X:%04X-$%02X:%04X  (%d bytes)%s\n",
               (start >> 16) ? 0x7F : 0x7E, start & 0xFFFF,
               (end >> 16) ? 0x7F : 0x7E, end & 0xFFFF, end - start + 1,
               isStack ? "  [stack - expected]" : "");
      ranges++;
    } else i++;
  }
  int nonStack = total - stackOnly;
  printf("total diff bytes: %d (%d in stack region, %d elsewhere) in %d range(s)\n",
         total, stackOnly, nonStack, ranges);
  int ok = (nonStack == 0);
  printf("\n=== Boot check %s === (%d non-stack diffs)\n", ok ? "PASS" : "FAIL", nonStack);
  CtOracleDestroy(s);
  free(rom);
  return ok ? 0 : 1;
}

// Boot N frames in the oracle, then dump its CGRAM (512 bytes), the palette the game loaded, for
// assets/palettes.py to render.
static int runDumpCgram(const char* romPath, int frames, const char* outPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < frames; f++) CtOracleRunFrame(s);
  FILE* fp = fopen(outPath, "wb");
  if (!fp) { printf("FAIL: cannot write '%s'\n", outPath); CtOracleDestroy(s); free(rom); return 5; }
  fwrite(s->ppu->cgram, CT_CGRAM_SIZE, 1, fp);
  fclose(fp);
  printf("wrote %d-byte CGRAM after %d frames -> %s\n", CT_CGRAM_SIZE, frames, outPath);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --aram [--from STATE] [--frames N] [--out FILE] [--at ADDR[+N]]: the audio observation surface. Prints
// the SPC700 core state, the four APU I/O ports (the command channel $2140-2143), an ARAM fingerprint and
// the DSP's live voice state (a correct upload with no key-ons is silence). Bank $C7 uploads the sound
// driver into ARAM over the IPL handshake (disasm/notes/apu_upload.md).
static int runAramDump(const char* romPath, const char* statePath, int frames,
                       const char* outPath, const char* atSpec) {
  uint8_t* rom = NULL;
  Snes* s;
  if (statePath) {
    s = ctLoadStateOracle(romPath, statePath, &rom);
    if (!s) return 2;
  } else {
    int len = 0;
    rom = CtReadFile(romPath, &len);
    if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
    s = CtOracleCreate(rom, len, NULL);
    if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  }
  for (int f = 0; f < frames; f++) CtOracleRunFrame(s);

  Apu* apu = s->apu;
  const uint8_t* ar = apu->ram;
  int nz = 0; for (int i = 0; i < 0x10000; i++) if (ar[i]) nz++;
  printf("aram: src=%s frames=%d\n", statePath ? statePath : "(ROM boot)", frames);
  printf("aram: spc pc=%04X a=%02X x=%02X y=%02X sp=%02X %s  apuCycles=%u romReadable=%d\n",
         apu->spc->pc, apu->spc->a, apu->spc->x, apu->spc->y, apu->spc->sp,
         apu->spc->stopped ? "STOPPED" : "running", apu->cycles, (int)apu->romReadable);
  printf("aram: ports cpu->spc $2140-43 = %02X %02X %02X %02X | spc->cpu = %02X %02X %02X %02X\n",
         apu->inPorts[0], apu->inPorts[1], apu->inPorts[2], apu->inPorts[3],
         apu->outPorts[0], apu->outPorts[1], apu->outPorts[2], apu->outPorts[3]);
  printf("aram: fnv32=%08X nonzero=%d/65536 first16@0200=", fnv32(ar, 0x10000), nz);
  for (int i = 0; i < 16; i++) printf("%02X", ar[0x0200 + i]);
  printf("\n");

  Dsp* d = apu->dsp;
  int keyed = 0; for (int c = 0; c < 8; c++) if (d->channel[c].gain) keyed++;
  printf("aram: dsp mvol=%d/%d dir=$%04X evol=%d/%d flg=%02X voicesWithGain=%d\n",
         d->masterVolumeL, d->masterVolumeR, d->dirPage, d->echoVolumeL, d->echoVolumeR,
         d->ram[0x6C], keyed);
  for (int c = 0; c < 8; c++) {
    DspChannel* ch = &d->channel[c];
    printf("aram:  v%d srcn=%02X pitch=%04X gain=%04X adsrState=%d decodeOff=$%04X%s\n",
           c, ch->srcn, ch->pitch, ch->gain, ch->adsrState, ch->decodeOffset,
           ch->gain ? "  <-- SOUNDING" : "");
  }

  if (atSpec) {                                   // --at ADDR[+N]: hexdump an ARAM window
    unsigned a0 = 0, n = 16; const char* plus = strchr(atSpec, '+');
    a0 = (unsigned)strtoul(atSpec, NULL, 16);
    if (plus) n = (unsigned)strtoul(plus + 1, NULL, 0);
    if (n > 0x1000) n = 0x1000;
    for (unsigned i = 0; i < n; i += 16) {
      printf("aram: %04X ", (a0 + i) & 0xFFFF);
      for (unsigned k = 0; k < 16 && i + k < n; k++) printf("%02X", ar[(a0 + i + k) & 0xFFFF]);
      printf("\n");
    }
  }
  if (outPath) {
    FILE* fp = fopen(outPath, "wb");
    if (!fp) { printf("FAIL: cannot write '%s'\n", outPath); CtOracleDestroy(s); free(rom); return 5; }
    fwrite(ar, 0x10000, 1, fp);
    fclose(fp);
    printf("aram: wrote 65536-byte ARAM -> %s\n", outPath);
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --audiotest: does the port's bank-$C7 driver upload (src/audio.c) reproduce the oracle's? As in
// disasm/notes/audio_boot.md sec. 7, run both uploads and compare only the six per-block ARAM destination
// ranges: the rest of ARAM is the driver's runtime state (stack, sequencer scratch, echo buffer).
// The block tables are read from the ROM ($C7:0010 / $C7:001C), so a port that hardcoded them is caught.
static int runAudioTest(const char* romPath, int frames) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < frames; f++) CtOracleRunFrame(s);      // the oracle runs the ROM's own upload

  CtAudio* a = CtAudioInit(rom, len);                        // the port runs ours
  if (!a) { printf("audiotest: FAIL (CtAudioInit returned NULL)\n"); CtOracleDestroy(s); free(rom); return 3; }
  const uint8_t* pa = CtAudioAram(a);
  const uint8_t* oa = s->apu->ram;

  int totalBytes = 0, mism = 0, firstBad = -1, badBlock = -1;
  uint32_t h = 2166136261u;
  printf("audiotest: block  src     dest    size   result\n");
  for (int b = 0; b < 6; b++) {
    long sp = 0x70000 + 0x0010 + b * 2, dp = 0x70000 + 0x001C + b * 2;
    unsigned src = rom[sp] | (rom[sp + 1] << 8), dst = rom[dp] | (rom[dp + 1] << 8);
    long blk = 0x70000 + src;
    unsigned size = rom[blk] | (rom[blk + 1] << 8);
    int bad = 0;
    for (unsigned i = 0; i < size; i++) {
      uint8_t pv = pa[(dst + i) & 0xFFFF], ov = oa[(dst + i) & 0xFFFF];
      h = (h ^ pv) * 16777619u;
      if (pv != ov) { bad++; if (firstBad < 0) { firstBad = (int)((dst + i) & 0xFFFF); badBlock = b; } }
    }
    totalBytes += (int)size; mism += bad;
    printf("audiotest:   %d    $%04X   $%04X   %5u   %s\n", b, src, dst, size,
           bad ? "MISMATCH" : "match");
  }
  printf("audiotest: %d/%d bytes byte-exact over 6 blocks, %d mismatch%s (port fnv32=%08X)\n",
         totalBytes - mism, totalBytes, mism,
         firstBad >= 0 ? "" : "es", h);
  if (firstBad >= 0) printf("audiotest: first divergence in block %d at ARAM $%04X\n", badBlock, firstBad);
  uint8_t pin[4], pout[4];
  CtAudioPorts(a, pin, pout);
  printf("audiotest: port ports in=%02X %02X %02X %02X out=%02X %02X %02X %02X | oracle in=%02X %02X %02X %02X\n",
         pin[0], pin[1], pin[2], pin[3], pout[0], pout[1], pout[2], pout[3],
         s->apu->inPorts[0], s->apu->inPorts[1], s->apu->inPorts[2], s->apu->inPorts[3]);
  printf("audiotest: %s\n", mism == 0 ? "PASS -- the $C7 upload is byte-exact vs the oracle" : "FAIL");
  // The comparison window is bounded: the oracle's upload completes around frame 23, and from about
  // frame 28 its driver mutates its own scratch inside the uploaded region (block 0, from ARAM $109B up).
  // So the check samples at frame 25 unless --frames overrides it.
  CtAudioFree(a);
  CtOracleDestroy(s); free(rom);
  return mism == 0 ? 0 : 1;
}

// --songdirs [--from STATE]: check the port's song directory (src/audio.c), which resolves a song id to
// its ROM blocks through bank $C7's eight tables, against the oracle's ARAM: the sequence at ARAM $2000
// must be one song's block, with the length taken from the block's own header.
static int runSongDirs(const char* romPath, const char* statePath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  CtAudio* a = CtAudioInit(rom, len);
  if (!a) { printf("songdirs: FAIL (CtAudioInit)\n"); free(rom); return 3; }
  int nsong = CtAudioSongCount(a), ninst = CtAudioInstrumentCount(a);
  unsigned heap = CtAudioHeapBase(a);
  printf("songdirs: songs=%d instruments=%d heapBase=$%04X (all DERIVED: rom[$C7:0AE9], table extent,"
         " rom16($C7:40B4)+$4700)\n", nsong, ninst, heap);

  // every song's sequence block must resolve inside the ROM, and every instrument's sample block too
  int seqOk = 0, instOk = 0;
  for (int i = 0; i < nsong; i++) { int n = 0; if (CtAudioSeqBlock(a, i, &n) && n > 0) seqOk++; }
  for (int i = 1; i <= ninst; i++) { int n = 0; if (CtAudioSampleBlock(a, i, &n) && n > 0) instOk++; }
  printf("songdirs: sequence blocks resolve %d/%d, sample blocks %d/%d\n", seqOk, nsong, instOk, ninst);

  int rc = (seqOk == nsong && instOk == ninst) ? 0 : 1;
  if (statePath) {
    // $7E29AE does not name the resident song: it is the shadow, what to restore (C0/1B59 reuses it on a
    // return, C0/1C2E replays it after a battle), and it differs from ARAM when a location sets no song or
    // a battle is in progress. So search every song and require exactly one to match ARAM $2000, with the
    // length from the block's own header.
    uint8_t* r2 = NULL;
    Snes* st2 = ctLoadStateOracle(romPath, statePath, &r2);
    if (st2) {
      const uint8_t* ar = st2->apu->ram;
      int hit = -1, nhit = 0, hitLen = 0;
      for (int sid = 0; sid < nsong; sid++) {
        int n = 0; const uint8_t* seq = CtAudioSeqBlock(a, sid, &n);
        if (!seq || n <= 0 || 0x2000 + n > 0x10000) continue;
        if (!memcmp(seq, ar + 0x2000, (size_t)n)) { nhit++; if (hit < 0) { hit = sid; hitLen = n; } }
      }
      int shadow = st2->ram[0x29AE], edl = 0, scal = 0;
      if (hit >= 0) CtAudioSongRecord(a, hit, &edl, &scal);
      printf("songdirs: %s shadow$29AE=$%02X | ARAM $2000 == song $%02X (%d B, %d match) edl=%d esa=$%02X scalar=$%02X%s\n",
             statePath, shadow, hit < 0 ? 0 : hit, hitLen, nhit, edl,
             hit < 0 ? 0 : CtAudioEchoBase(a, hit), scal,
             hit == shadow ? "  (shadow agrees)" : "  (shadow differs -- it is the RESTORE target)");
      if (nhit != 1) { printf("songdirs: expected exactly ONE resident song, found %d\n", nhit); rc = 1; }
      CtOracleDestroy(st2); free(r2);
    }
  }
  printf("songdirs: %s\n", rc == 0 ? "PASS -- the song directory resolves the ROM's own blocks" : "FAIL");
  CtAudioFree(a); free(rom);
  return rc;
}

// --songload <songId>[,id...] [--from STATE]: run the ported song loader ($C7:01A1) and diff the ARAM
// against the oracle's. The port boots its own SPC700 (the $C7 IPL upload), seeds the $1E00 page as the
// upload tail does and issues the song through the game's mailbox. The regions the ROM writes are
// compared and reported separately, so a partial match localises the defect: the sequence at $2000, the
// DSP sample directory at $1E80, the parameter blocks at $1F40 / $1FC0, the per-song block at $F120 and
// the BRR heap from $4901.
// Note: a single cold load never fragments the instrument-set heap, so the `$C7:025A` defragmenter is
// unreachable from one id. `--songload A,B,C` runs a sequence on one SPC700 and prints the allocator's
// occupancy after each load.
static int runSongLoad(const char* romPath, const char* songSpec, const char* statePath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM\n"); return 2; }
  CtAudio* a = CtAudioInit(rom, len);
  if (!a || !CtAudioReady(a)) { printf("songload: FAIL (driver upload)\n"); free(rom); return 3; }

  int seq[32], nseq = 0;
  for (const char* p = songSpec; *p && nseq < 32; ) {
    seq[nseq++] = (int)strtol(p, (char**)&p, 0);
    while (*p == ',' || *p == ' ') p++;
  }
  if (!nseq) { printf("songload: FAIL (no song ids in '%s')\n", songSpec); free(rom); return 2; }
  int songId = seq[nseq - 1];

  static uint8_t mem[0x20000];
  memset(mem, 0, sizeof mem);
  CtAudioSeedMailboxPage(a, mem);
  // CT_SONGLOAD_SEEDPAGE=1 with --from: run the loader on the oracle's own driver page ($1E00-$1FFF: the
  // resident-set tables $1E20/$1E40/$1E60, the echo delay $1EF0, the mode $1E10) instead of a cold one, so
  // its transfer decisions can be compared with what the oracle streamed from that state. The $81 pre-post
  // below is the field loader's (C0/1B5F); event op EA (C0/3C2F) posts $10 directly, so the seeded run
  // skips it too. CT_SONGLOAD_MODE / CT_SONGLOAD_LINE: see docs/DEBUG_SURFACE.md.
  if (getenv("CT_SONGLOAD_MODE")) CtAudioSetEngineMode(a, atoi(getenv("CT_SONGLOAD_MODE")));
  if (getenv("CT_SONGLOAD_LINE")) CtAudioSetPostLine(a, atoi(getenv("CT_SONGLOAD_LINE")));
  // CT_SONGLOAD_RULEPOST=<postAt>,<nmiWait>[,<irqLine>]: the caller's side of CtAudioSetRulePost /
  // CtAudioSetRuleIrq under the rule (docs/DEBUG_SURFACE.md).
  { const char* rp = getenv("CT_SONGLOAD_RULEPOST"); long pa = 0, nw = 0; int il = -1;
    if (rp && sscanf(rp, "%ld,%ld,%d", &pa, &nw, &il) >= 2) { CtAudioSetRulePost(a, pa, nw); CtAudioSetRuleIrq(a, il); } }
  int seededPage = 0;
  if (statePath && getenv("CT_SONGLOAD_SEEDPAGE")) {
    uint8_t* rom2 = NULL; Snes* sx = ctLoadStateOracle(romPath, statePath, &rom2);
    if (sx) { memcpy(mem + 0x1E00, sx->ram + 0x1E00, 0x200);
              if (getenv("CT_SONGLOAD_SEEDAPU")) { CtAudioSeedFromApu(a, sx->apu); printf("songload: SPC/DSP/ARAM seeded from the state's APU\n");
                // CT_SONGLOAD_APUFRAMES=n: run the seeded driver n frames before the post (the state may predate the post)
                if (getenv("CT_SONGLOAD_APUFRAMES")) { int nf = atoi(getenv("CT_SONGLOAD_APUFRAMES")); for (int q = 0; q < nf; q++) CtAudioFrame(a); } }
              snes_free(sx); free(rom2); seededPage = 1;
              printf("songload: driver page $1E00-$1FFF seeded from %s (no $81 pre-post)\n", statePath); }
  }

  // C0/1B5F-1B73 sends cmd $81 (00,FF,FF), "stop / prepare", before the play command on every location
  // load. Without it some songs load into ARAM but never start ($01, $1E).
  if (!seededPage) { mem[0x1E01] = 0x00; mem[0x1E02] = 0xFF; mem[0x1E03] = 0xFF; mem[0x1E00] = 0x81;
    CtAudioService(a, mem); }
  mem[0x1E01] = (uint8_t)songId;
  mem[0x1E00] = 0x10;                                   // the field play command (C0/1B86)
  // Call the loader directly, not through CtAudioService: the service gates song commands off by default
  // (CT_AUDIO_SONGLOAD), and through that gate this check would measure an all-zero ARAM.
  int rc = 0;
  for (int q = 0; q < nseq; q++) {
    mem[0x1E01] = (uint8_t)seq[q];
    mem[0x1E00] = 0x10;
    // CT_SONGLOAD_CMD=<hex> posts that command instead of $10 (the field's EA op); the battle entry
    // C0/1BC9 posts $14, and C0/1BC1 first writes $1E10 = $FF -- CT_SONGLOAD_1E10=<hex> stages that byte.
    { const char* ec = getenv("CT_SONGLOAD_CMD"); const char* e10 = getenv("CT_SONGLOAD_1E10");
      uint8_t cmd = (uint8_t)(ec ? strtol(ec, NULL, 16) : 0x10);
      if (e10) mem[0x1E10] = (uint8_t)strtol(e10, NULL, 16);
      mem[0x1E01] = (uint8_t)seq[q]; mem[0x1E00] = cmd;
      rc = CtAudioService(a, mem); }                     // through the service, so the loader clock brackets it
    // The occupancy after each load says whether the heap fragmented. firstFree is the first zeroed slot
    // in $1E20 and lastOcc the last non-zero one; the ROM skips the defragmenter when firstFree ==
    // lastOcc + 1, so any other pair means a hole.
    int firstFree = 0, lastOcc = -1;
    while (firstFree < 16 && (mem[0x1E20 + firstFree * 2] | (mem[0x1E21 + firstFree * 2] << 8)))
      firstFree++;
    for (int sl = 0; sl < 16; sl++)
      if (mem[0x1E20 + sl * 2] | (mem[0x1E21 + sl * 2] << 8)) lastOcc = sl;
    printf("songload: [%d/%d] song $%02X rc=%d  firstFree=%d lastOcc=%d%s\n",
           q + 1, nseq, seq[q], rc, firstFree, lastOcc,
           (firstFree == lastOcc + 1) ? "" : "   <-- FRAGMENTED (needs $C7:025A)");
    { long ub = 0, blk = 0, spc = 0, stl = 0, mv = 0, un = CtAudioLastLoadUnits(&ub, &blk, &spc, &stl, &mv);
      printf("songload: song $%02X transfer -> %ld token round-trips ($C7:09DA), %ld streamed bytes, %ld command blocks, %ld SPC cycles stepped (%.2f frames at 17038/frame), of which %ld settle; defrag moved %ld bytes\n", seq[q], un, ub, blk, spc, (double)spc / 17038.0, stl, mv); }
    { int fr = 0, el = 0; long pl = 0; long long mc = CtAudioLastPostRaster(a, &fr, &el, &pl);
      printf("  clock: %lld master cycles = %.2f frames; %d NMIs crossed, returned on line %d; %ld polls of $2140\n",
             mc, (double)mc / (1364.0 * 262.0), fr, el, pl); }
  }
  printf("songload: song $%02X service rc=%d  $1E05=%02X $1E84=%02X $1EF0=%02X $1EF2=%02X $1EF6=%04X\n",
         songId, rc, mem[0x1E05], mem[0x1E84], mem[0x1EF0], mem[0x1EF2],
         mem[0x1EF6] | (mem[0x1EF7] << 8));
  // ---- The heap invariant, checked against the ROM ----
  // A sequence has no cold-boot oracle state to diff against, so two things are checked after every load:
  //   1. the slots are contiguous: $1E60[s+1] == $1E60[s] + $1E40[s]
  //   2. the ARAM at $1E60[s] for $1E40[s] bytes is the ROM's own sample block for id $1E20[s]
  // A defragmenter that updated the tables but did not move the samples passes (1) and fails (2).
  int invBad = 0, invSlots = 0;
  { const uint8_t* ar = CtAudioAram(a);
    for (int sl = 0; sl < 16; sl++) {
      unsigned id = (unsigned)(mem[0x1E20 + sl * 2] | (mem[0x1E21 + sl * 2] << 8));
      if (!id) continue;
      unsigned base = (unsigned)(mem[0x1E60 + sl * 2] | (mem[0x1E61 + sl * 2] << 8));
      unsigned ln   = (unsigned)(mem[0x1E40 + sl * 2] | (mem[0x1E41 + sl * 2] << 8));
      unsigned nxt  = (unsigned)(mem[0x1E62 + sl * 2] | (mem[0x1E63 + sl * 2] << 8));
      invSlots++;
      if (nxt != base + ln) {
        printf("songload: INVARIANT slot %2d id $%04X: fence $%04X != base $%04X + len $%04X\n",
               sl, id, nxt, base, ln); invBad++;
      }
      int rl = 0;
      const uint8_t* blk = CtAudioSampleBlock(a, (int)id, &rl);
      if (!blk || rl <= 0) continue;
      unsigned n = (unsigned)rl < ln ? (unsigned)rl : ln;
      if (base + n > 0x10000) { printf("songload: INVARIANT slot %2d id $%04X runs off ARAM\n", sl, id);
                                invBad++; continue; }
      unsigned first = 0xFFFFFFFFu, ndiff = 0;
      for (unsigned q = 0; q < n; q++)
        if (ar[base + q] != blk[q]) { if (first == 0xFFFFFFFFu) first = q; ndiff++; }
      if (ndiff) {
        printf("songload: INVARIANT slot %2d id $%04X @ $%04X: %u/%u bytes differ from the ROM"
               " block, first at +%u\n", sl, id, base, ndiff, n, first);
        invBad++;
      }
    }
    // Note: the denominator is checked too. "0 violations over 0 resident slots" is what a total collapse
    // looks like (a driver that refuses the command and a rebuild that wipes the tables), so assert that
    // every instrument in the song's own set ($1F00, filled by the loader) is resident in $1E20.
    int want = 0, missing = 0;
    for (int k = 0; k < 16; k++) {
      unsigned id = (unsigned)(mem[0x1F00 + k * 2] | (mem[0x1F01 + k * 2] << 8));
      if (!id) break;
      want++;
      int res = 0;
      for (int sl = 0; sl < 16; sl++)
        if ((unsigned)(mem[0x1E20 + sl * 2] | (mem[0x1E21 + sl * 2] << 8)) == id) { res = 1; break; }
      if (!res) { printf("songload: INVARIANT song $%02X instrument $%04X NOT RESIDENT\n", songId, id);
                  missing++; }
    }
    if (rc == 1 && want == 0) {
      printf("songload: INVARIANT song $%02X loaded but declares NO instruments -- the set list is"
             " empty, so the residency test below is vacuous\n", songId);
      invBad++;
    }
    invBad += missing;
    printf("songload: heap invariant -- %d resident slot(s), %d/%d of song $%02X's set resident,"
           " %d violation(s)\n", invSlots, want - missing, want, songId, invBad);
  }

  // Snapshot the ARAM before running a single frame: once released the driver mutates its working areas
  // (the $1E80 directory, the $1F40/$1FC0 parameter blocks, the sequence cursor), so a later compare would
  // measure the driver running, not the upload. The voice count below is a separate, later sample.
  static uint8_t snap[0x10000];
  memcpy(snap, CtAudioAram(a), 0x10000);
  for (int f = 0; f < 120; f++) CtAudioFrame(a);         // let the driver pick the sequence up
  printf("songload: voices sounding after 120 frames = %d\n", CtAudioVoicesSounding(a));

  int bad = 0;
  if (statePath) {
    uint8_t* r2 = NULL;
    Snes* s = ctLoadStateOracle(romPath, statePath, &r2);
    if (s) {
      const uint8_t* oa = s->apu->ram;
      const uint8_t* pa = snap;   // the pre-release image, not the live one
      struct { const char* n; unsigned at; int n2; } reg[5];
      int nseq = 0; CtAudioSeqBlock(a, songId, &nseq);
      reg[0].n = "seq   $2000"; reg[0].at = 0x2000; reg[0].n2 = nseq;
      reg[1].n = "dir   $1E80"; reg[1].at = 0x1E80; reg[1].n2 = 0x40;
      reg[2].n = "parm  $1F40"; reg[2].at = 0x1F40; reg[2].n2 = 32;
      reg[3].n = "parm  $1FC0"; reg[3].at = 0x1FC0; reg[3].n2 = 32;
      reg[4].n = "song  $F120"; reg[4].at = 0xF120; reg[4].n2 = 36;
      for (int i = 0; i < 5; i++) {
        int m = 0, first = -1;
        for (int k = 0; k < reg[i].n2; k++) {
          unsigned ad = (reg[i].at + k) & 0xFFFF;
          if (pa[ad] != oa[ad]) { m++; if (first < 0) first = k; }
        }
        printf("songload:   %s %5d B -> %s%s\n", reg[i].n, reg[i].n2,
               m == 0 ? "BYTE-EXACT" : "MISMATCH", m ? "" : "");
        if (m) {
          printf("songload:      %d differ, first at +%d:", m, first);
          int shown = 0;
          for (int k = 0; k < reg[i].n2 && shown < 8; k++) {
            unsigned ad = (reg[i].at + k) & 0xFFFF;
            if (pa[ad] != oa[ad]) { printf(" +%d(%02X/%02X)", k, pa[ad], oa[ad]); shown++; }
          }
          printf("\n"); bad++;
        }
      }
      unsigned heap = CtAudioHeapBase(a), hw = (unsigned)(mem[0x1EF6] | (mem[0x1EF7] << 8));
      if (hw > heap) {
        int m = 0, first = -1;
        for (unsigned ad = heap; ad < hw; ad++)
          if (pa[ad] != oa[ad]) { m++; if (first < 0) first = (int)(ad - heap); }
        printf("songload:   heap  $%04X %5u B -> %s\n", heap, hw - heap, m == 0 ? "BYTE-EXACT" : "MISMATCH");
        if (m) {
          printf("songload:      %d differ, first at +%d:", m, first);
          int shown = 0;
          for (unsigned ad = heap; ad < hw && shown < 8; ad++)
            if (pa[ad] != oa[ad]) { printf(" +%u(%02X/%02X)", ad - heap, pa[ad], oa[ad]); shown++; }
          printf("\n"); bad++;
        }
      }
      CtOracleDestroy(s); free(r2);
    }
  }
  // The verdict names what it compared: without --from there is no oracle ARAM in play, so it says which
  // evidence it has.
  int okAll = (rc == 1 && bad == 0 && invBad == 0);
  printf("songload: %s\n",
         !okAll                ? "FAIL"
         : statePath           ? "PASS -- the ported loader reproduces the oracle ARAM"
                               : "PASS (no --from: NOTHING was compared against the oracle) -- only"
                                 " the heap invariant vs the ROM was checked");
  CtAudioFree(a); free(rom);
  return okAll ? 0 : 1;
}

#ifndef CT_ORACLE_ONLY   // modes main() dispatches only outside the oracle build (see main)
// --mixreplay <capture>: the native mixer (src/sound/mixer.c) against the vendored S-DSP, sample for sample, over a
// CT_MIXER_CAPTURE of a real run (src/sound/mixer_replay.c; tools/mixer_replay.py).
static int runMixReplay(int argc, char** argv) {
  extern int CtMixerReplayMain(const char* path); return CtMixerReplayMain(argv[2]);
}

// --mixfuzz <cases> [seed]: the same comparison over random state, RAM and writes from power-on (GAIN, saturation).
static int runMixFuzz(int argc, char** argv) {
  extern int CtMixerFuzzMain(int cases, uint32_t seed);
  return CtMixerFuzzMain(atoi(argv[2]), argc == 4 ? (uint32_t)strtoul(argv[3], NULL, 0) : 1u);
}

// --snddrvfuzz <actions> [seed] (with CT_AUDIO_SPC=lockstep): the sound machine in C against the original on a
// constructed command stream (src/sound/fuzz.c); the lockstep's report is the verdict.
static int runSndDrvFuzz(int argc, char** argv) {
  extern int CtSndFuzz(const uint8_t* rom, long romLen, long actions, uint32_t seed);
  long rl = 0; const uint8_t* rom = CtRomImage(&rl);
  return CtSndFuzz(rom, rl, strtol(argv[2], NULL, 0), argc == 4 ? (uint32_t)strtoul(argv[3], NULL, 0) : 1u);
}

// --snddrvsongs <cmd> <id|id+id...>... (with CT_AUDIO_SPC=lockstep): the game's song loader called directly on a fresh
// CtAudio per argument, each load's ARAM against its ROM blocks and the driver playing it (src/sound/fuzz.c).
static int runSndDrvSongs(int argc, char** argv) {
  extern int CtSndSongs(const uint8_t* rom, long romLen, uint8_t cmd, int nspec, char** spec);
  long rl = 0; const uint8_t* rom = CtRomImage(&rl);
  return CtSndSongs(rom, rl, (uint8_t)strtol(argv[2], NULL, 16), argc - 3, argv + 3);
}

// --sndassets <ct_assets.dat>: every datum the sound loader takes, from the ROM and from the container's CT_ASSET_SND_*
// entries side by side (src/audio.c CtAudioDataCompare) -- `snd-data: N items identical`, or the first difference.
static int runSndAssets(int argc, char** argv, int i) {
  CtAssets as; long rl = 0; const uint8_t* rimg = CtRomImage(&rl);
  if (!CtAssetsOpen(&as, argv[i + 1])) { printf("snd-data: cannot open %s\n", argv[i + 1]); return 2; }
  long n = CtAudioDataCompare(rimg, rl, &as);
  if (n < 0) { printf("snd-data: DIFFERS (stderr says where)\n"); return 1; }
  printf("snd-data: %ld items identical (the ROM's and the container's)\n", n);
  return 0;
}

// --sndtiming <out>: the sound machine's cost table from the ROM (CT_ASSET_SND_TIMING; src/sound/timing.h), the setup's
// generator tools/gen/snd_timing.py -- the reachable instructions of block 0 and the boot ROM timed on the vendored SPC700.
static int runSndTiming(int argc, char** argv, int i) {
  long rl = 0; const uint8_t* rimg = CtRomImage(&rl);
  int n = CtAudioTimingExport(rimg, rl, argv[i + 1]);
  if (!n) { printf("snd-timing: FAILED\n"); return 1; }
  printf("snd-timing: %d bytes -> %s\n", n, argv[i + 1]);
  return 0;
}
#endif

// Boot N frames, then dump the rendered framebuffer (512x480, 4 B/px, byte layout [pad,B,G,R]: R=+3, G=+2,
// B=+1) for assets/palettes.py to convert to PNG.
/* ROM-boot drive: HarnessDriveScript in harness_drive.c */
static int runDumpFb(const char* romPath, int frames, int script, const char* outPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (script && HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  { const char* nav = getenv("DRIVE_NAV");   // post-script input drive "d:120,r:20,a:1,.." (u/d/l/r/a + frames)
    if (nav) { char buf[512]; size_t bn = strlen(nav); if (bn >= sizeof buf) bn = sizeof buf - 1;
      memcpy(buf, nav, bn); buf[bn] = 0;
      for (char* tok = strtok(buf, ","); tok; tok = strtok(NULL, ",")) {
        uint16_t btn = tok[0]=='u'?0x10:tok[0]=='d'?0x20:tok[0]=='l'?0x40:tok[0]=='r'?0x80:tok[0]=='a'?0x100:0;
        int fr = (tok[1]==':') ? atoi(tok+2) : 0;
        for (int f = 0; f < fr; f++) { s->input1->currentState = btn; CtOracleRunFrame(s); }
        s->input1->currentState = 0;
      } } }
  for (int f = 0; f < frames; f++) CtOracleRunFrame(s);
  size_t fbsize = 512 * 480 * 4;
  uint8_t* fb = (uint8_t*)malloc(fbsize);
  snes_setPixels(s, fb);
  FILE* fp = fopen(outPath, "wb");
  if (!fp) { printf("FAIL: cannot write '%s'\n", outPath); free(fb); CtOracleDestroy(s); free(rom); return 5; }
  fwrite(fb, fbsize, 1, fp);
  fclose(fp);
  { char wp[600]; snprintf(wp, sizeof wp, "%s.wram", outPath);
    FILE* wf = fopen(wp, "wb");
    if (wf) { fwrite(s->ram, 0x20000, 1, wf); fclose(wf); } }
  { const char* saveTo = getenv("PEEK_SAVE");
    if (saveTo) {
      StateHandler* sh = sh_init(true, NULL, 0);
      snes_handleState(s, sh);
      if (CtLakeStateSavePath(saveTo, sh->data, sh->offset) == 0)
        printf("fb: savestate (CTLS) -> %s (%d payload B)\n", saveTo, sh->offset);
      sh_free(sh);
    } }
  printf("wrote 512x480 [pad,B,G,R] framebuffer after %d frames -> %s\n", frames, outPath);
  free(fb); CtOracleDestroy(s); free(rom);
  return 0;
}

// Boot N frames, then dump the oracle's VRAM (64 KB), the loaded tile data.
static int runDumpVram(const char* romPath, int frames, const char* outPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < frames; f++) CtOracleRunFrame(s);
  FILE* fp = fopen(outPath, "wb");
  if (!fp) { printf("FAIL: cannot write '%s'\n", outPath); CtOracleDestroy(s); free(rom); return 5; }
  fwrite(s->ppu->vram, CT_VRAM_SIZE, 1, fp);
  fclose(fp);
  printf("wrote %d-byte VRAM after %d frames -> %s\n", CT_VRAM_SIZE, frames, outPath);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// Boot N frames, then dump the oracle's global story flags ($7F0000-$7F0200, 0x200 bytes), the event bits
// the field scripts gate NPC placement on. The Python field engine seeds these (SceneEngine gmem) so a
// scene populates at a real game state.
static int runDumpFlags(const char* romPath, int frames, const char* outPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < frames; f++) CtOracleRunFrame(s);
  const uint8_t* g = s->ram + 0x10000;          // WRAM bank $7F = $7F0000
  int nset = 0; for (int i = 0; i < 0x200; i++) if (g[i]) nset++;
  FILE* fp = fopen(outPath, "wb");
  if (!fp) { printf("FAIL: cannot write '%s'\n", outPath); CtOracleDestroy(s); free(rom); return 5; }
  fwrite(g, 0x200, 1, fp); fclose(fp);
  printf("wrote 0x200 global flags ($7F0000) after %d frames (%d non-zero bytes) -> %s\n", frames, nset, outPath);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// Drive the oracle with a button mash (Start to begin a new game, A to advance text, Down
// to walk) for N frames, then dump the global story flags ($7F0000). Self-contained way to
// reach a real in-game story state (vs. the boot/title state) without a user savestate.
static int runPlayFlags(const char* romPath, int frames, const char* outPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < frames; f++) {
    int ph = (f / 8) % 4;                            // 8-frame phases: Start / A / Down / release
    // LakeSnes currentState is in serial order (bit0=B): Start=0x08, A=0x100, Down=0x20.
    uint16_t btn = ph == 0 ? 0x08 : ph == 1 ? 0x100 : ph == 2 ? 0x20 : 0x0000;
    s->input1->currentState = btn;
    CtOracleRunFrame(s);
  }
  const uint8_t* g = s->ram + 0x10000;
  int nset = 0; for (int i = 0; i < 0x200; i++) if (g[i]) nset++;
  if (outPath) { FILE* fp = fopen(outPath, "wb"); if (fp) { fwrite(g, 0x200, 1, fp); fclose(fp); } }
  printf("played %d frames (mashing): %d non-zero global flag bytes%s%s\n",
         frames, nset, outPath ? " -> " : "", outPath ? outPath : "");
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --checkstage1: stage 1 of the field sprite engine (C0/B788). For each live sprite object recompute the
// assembled OAM bytes (finalX/finalY per OBJ tile + the high byte) from its X/Y ($0A00/$0A80) and the
// per-tile offset template ($7F4Bxx), and compare them with the oracle's ($7F4BC0[0]/[1] + $7F4F00) over
// many gameplay frames.
static int runCheckStage1(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 180, objs = 0, tiles = 0, badX = 0, badY = 0, badH = 0, shown = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 8) ? 0x20 : 0;       // walk so sprites move + reassemble
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;                           // $7E=0x00000.., $7F=0x10000..
    for (int idx = 0; idx < 0x100; idx += 2) {
      int base = r[0x1700 + idx] | (r[0x1700 + idx + 1] << 8);
      if (base < 0x20 || (base & 0x1F) || base + 0x20 > 0x540) continue;  // real OBJ slots are 0x20-aligned
      if (r[0x14BC0 + base + 6] == 0 && r[0x14BC0 + base + 0xE] == 0) continue;  // a real assembled OBJ (tile != 0)
      if (f == 0 && shown < 8) { printf("  obj idx %02X base %03X $1201=%02X X=%d Y=%d tile0=%02X\n", idx, base, r[0x1201 + idx],
        r[0x0A00 + idx] | (r[0x0A00 + idx + 1] << 8), (r[0x0A80 + idx] | (r[0x0A80 + idx + 1] << 8)) & 0x1FF, r[0x14BC0 + base + 6]); shown++; }
      int objX = r[0x0A00 + idx] | (r[0x0A00 + idx + 1] << 8);
      int objY = (r[0x0A80 + idx] | (r[0x0A80 + idx + 1] << 8)) & 0x1FF;
      int e5 = 0, ok = 1;
      for (int t = 3; t >= 0; t--) {                     // B7AA loop runs tile 3..0
        int o = 0x14BC0 + base + t * 8;                  // $7F4BC0 + base + t*8
        int xoff = (int16_t)(r[o + 2] | (r[o + 3] << 8));
        int fx = (objX + xoff) & 0xFFFF;
        int x8 = (fx >> 8) & 1;
        e5 = ((e5 << 2) | x8) & 0xFF;
        int yoff = (int8_t)r[o + 4];
        int fy = (objY + yoff) & 0xFF;
        tiles++;
        if ((fx & 0xFF) != r[o]) { badX++; ok = 0; }
        if (fy != r[o + 1]) { badY++; ok = 0; }
      }
      int myHigh = 0xAA | e5;
      if (myHigh != r[0x14F00 + idx]) badH++;
      objs++;
      if (!ok && shown < 6) {
        shown++;
        printf("  MISMATCH obj idx %02X base %03X objXY(%d,%d): tile0 mineX=%d oraX=%d mineY=%d oraY=%d\n",
               idx, base, objX, objY, (objX + (int16_t)(r[0x14BC0 + base + 2] | (r[0x14BC0 + base + 3] << 8))) & 0xFF,
               r[0x14BC0 + base], (objY + (int8_t)r[0x14BC0 + base + 4]) & 0xFF, r[0x14BC0 + base + 1]);
      }
    }
  }
  printf("checkstage1: %d objects, %d tiles over %d frames -> X mismatches=%d Y=%d high=%d\n",
         objs, tiles, frames, badX, badY, badH);
  CtOracleDestroy(s); free(rom);
  return (badX || badY || badH) ? 1 : 0;
}

// Validate the tilemap -> sprite-priority pipeline (movement layer 4 / position-based priority):
// the velocity handler reads the scene collision/prop map at the actor's (next) cell and derives the
// per-actor priority bytes $0C00/$0C01 (which feed the OBJ attr in CtDecodeSpriteAssembly):
//   cell = ((tileY<<8) | tileX) & $1D1E ; tileX/tileY = high bytes of the world X/Y at frame end
//   $0C00[idx] = (($7E7000[cell] & 0x40) >> 2) | 0x20    (0x20 = prio2, 0x30 = prio3 on a fg tile)
//   $0C01[idx] = (($7E7040[cell] & 0x40) >> 2) | 0x20
static int runCheckPrio(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 180, chk = 0, bad0 = 0, bad1 = 0, shown = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 8) ? 0x20 : 0;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    int mask = r[0x1D1E] | (r[0x1D1F] << 8);
    for (int Y = 0x7E; Y >= 0; Y -= 2) {                 // live sprites (the $0E00/$0E81 chains)
      int obj = r[0x0E00 + Y];
      if (obj & 0x80) continue;
      for (;; obj = r[0x0E81 + obj]) {
        if (obj & 0x80) break;
        int idx = obj;
        int p = r[0x0F80 + idx];
        int e0, e1;
        if (p & 0x80) {                                  // bit7 set: tilemap-cell priority (C0/AE0D)
          // Note: $0C00/$0C01 are stateful: the velocity handler recomputes them only at a step issue (from
          // the tentative cell ((world+vel)>>8) of that frame) and idle actors keep their last value, so a
          // stateless recompute leaves the residual below; matching it needs the move handler's step timing.
          int cell = (((r[0x1881 + idx] << 8) | r[0x1801 + idx]) & mask);
          if (0x7000 + cell >= 0x10000 || 0x7040 + cell >= 0x10000) continue;
          e0 = ((r[0x7000 + cell] & 0x40) >> 2) | 0x20;
          e1 = ((r[0x7040 + cell] & 0x40) >> 2) | 0x20;
        } else {                                          // bit7 clear: fixed from $0F80 (C0/ADD7)
          e0 = (p << 4) & 0x30;
          e1 = p & 0x30;
        }
        chk++;
        if (e0 != r[0x0C00 + idx]) { bad0++; if (shown < 6) { shown++; printf("  idx %02X $0F80=%02X exp0C00=%02X got=%02X\n",
          idx, p, e0, r[0x0C00 + idx]); } }
        if (e1 != r[0x0C01 + idx]) bad1++;
      }
    }
  }
  printf("checkprio: %d samples -> $0C00 mismatches=%d $0C01 mismatches=%d\n", chk, bad0, bad1);
  CtOracleDestroy(s); free(rom);
  return (bad0 || bad1) ? 1 : 0;
}

// signed (speed * |F800[..]|) >> 8 with the sign of the table value (the velocity handler's math).
static int ctSignedMulShift(int sp, int t) {
  int m = (sp * (t < 0 ? -t : t)) >> 8;
  return t < 0 ? -m : m;
}

// --checkstep: the move-step handler CtActorMoveStep (the 0xA0 step issue, C0/5129), checked statefully.
// For every 0xA0 actor whose counter was 0 last frame, run the handler over the previous frame's WRAM (its
// input) and compare its outputs with the oracle this frame: velocity $1900/$1980, priority $0C00/$0C01 and
// the reloaded counter $1A01 (the move duration $1000, less the one integration decrement).
static int runCheckStep(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  static uint8_t prev[0x20000], work[0x20000];
  int havePrev = 0;
  int frames = 240, issues = 0, okVel = 0, okPrio = 0, okCnt = 0, badVel = 0, badPrio = 0, badCnt = 0, shown = 0;
  static const uint16_t dirs[4] = { 0x10, 0x80, 0x20, 0x40 };   // cycle directions -> frequent step re-issues
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = dirs[(f / 12) % 4];
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    if (havePrev) {
      for (int idx = 0; idx < 0x80; idx += 2) {
        int ip = prev[0x1180 + idx] | (prev[0x1181 + idx] << 8);
        int oa = 0x12001 + ip;
        if (oa + 2 >= 0x20000 || prev[oa] != 0xA0) continue;     // only the 0xA0 move-to-target command
        if (prev[0x1A01 + idx] != 0) continue;                    // a step issues only when the counter was 0
        if (r[0x1A01 + idx] == 0) continue;                       // ...and the oracle actually reloaded it this
                                                                  // frame = a real step issue (else it was idle /
                                                                  // not scheduled this frame; see --porttick)
        memcpy(work, prev, 0x20000);                              // the handler's input = the previous frame
        if (CtActorMoveStep(work, rom, idx)) continue;            // arrived (no step) -> skip
        issues++;
        if (work[0x1900 + idx] == r[0x1900 + idx] && work[0x1980 + idx] == r[0x1980 + idx]) okVel++;
        else { badVel++; if (shown < 8) { shown++; printf("  vel idx %02X C(%d,%d) ora(%d,%d)\n", idx,
          (int8_t)work[0x1900 + idx], (int8_t)work[0x1980 + idx], (int8_t)r[0x1900 + idx], (int8_t)r[0x1980 + idx]); } }
        if (work[0x0C00 + idx] == r[0x0C00 + idx] && work[0x0C01 + idx] == r[0x0C01 + idx]) okPrio++;
        else { badPrio++; if (shown < 8) { shown++; printf("  prio idx %02X C(%02X,%02X) ora(%02X,%02X)\n", idx,
          work[0x0C00 + idx], work[0x0C01 + idx], r[0x0C00 + idx], r[0x0C01 + idx]); } }
        int cnt = work[0x1A01 + idx];                             // reload value ($1000); oracle = reload - 1 decrement
        if (cnt == r[0x1A01 + idx] || cnt == ((r[0x1A01 + idx] + 1) & 0xFF)) okCnt++;
        else { badCnt++; if (shown < 8) { shown++; printf("  cnt idx %02X C=%02X ora=%02X ($1000=%02X)\n", idx,
          cnt, r[0x1A01 + idx], prev[0x1000 + idx]); } }
      }
    }
    memcpy(prev, r, 0x20000); havePrev = 1;
  }
  printf("checkstep: %d step-issues (C0/5129 handler) -> velocity %d/%d, priority %d/%d, counter %d/%d\n",
         issues, okVel, issues, okPrio, issues, okCnt, issues);
  CtOracleDestroy(s); free(rom);
  return (badVel || badPrio || badCnt) ? 1 : 0;
}

static int ctSchedQualifies(const uint8_t* cram, int idx);
// --porttick: the stateful movement tick. The port owns a 0xA0 actor's movement state from a step issue
// through arrival: each frame it runs CtActorMoveStep (yield / re-issue) and the AAFD integration over its
// own state, with the inputs it does not own (script IP, target, speed, tilemap) taken from the oracle.
// Ownership starts on a real step issue (the oracle reloaded the counter) and ends on arrival, an opcode
// change or any divergence.
static int runPortTick(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  static uint8_t cram[0x20000];
  static const int OFF[9] = { 0x1800, 0x1801, 0x1880, 0x1881, 0x1900, 0x1980, 0x1A01, 0x0C00, 0x0C01 };
  int own[0x80], prevCnt[0x80], runLen[0x80];
  for (int i = 0; i < 0x80; i++) { own[i] = 0; prevCnt[i] = 0; runLen[i] = 0; }
  memcpy(cram, s->ram, 0x20000);
  int frames = 360, chk = 0, ok = 0, moves = 0, shown = 0, maxRun = 0;
  static const uint16_t dirs[4] = { 0x10, 0x80, 0x20, 0x40 };
  for (int f = 0; f < frames; f++) {
    uint8_t sav[0x80][9];
    for (int idx = 0; idx < 0x80; idx += 2) if (own[idx]) for (int k = 0; k < 9; k++) sav[idx][k] = cram[OFF[k] + idx];
    memcpy(cram, s->ram, 0x20000);                          // stub un-owned <- oracle (post-(f-1))
    for (int idx = 0; idx < 0x80; idx += 2) if (own[idx]) for (int k = 0; k < 9; k++) cram[OFF[k] + idx] = sav[idx][k];
    int arrived[0x80]; for (int i = 0; i < 0x80; i++) arrived[i] = 0;
    for (int idx = 0; idx < 0x80; idx += 2) if (own[idx]) {  // C tick: step-issue then integration (AAFD)
      // The ROM reaches the op handler only when C0/59D9 qualifies the actor.
      if (ctSchedQualifies(cram, idx) && CtActorMoveStep(cram, rom, idx)) arrived[idx] = 1;
      // C0/A81E-A82A, the four-arm dispatch: `st < 3` -> AAFD; `st == 8` -> skipped; `st == 7` -> C0/A947,
      // which touches $0F00 but not the position, so skipping the integrate is its behaviour here;
      // everything else (3..6, st >= 9 and the bit-7 states) reaches AA07.
      int st = cram[0x1100 + idx];
      if (st == 8 || st == 7) { /* A822 / A826: no position change */ }
      else if (st >= 3) CtActorIntegrate(cram, idx);       // A82A JSR C0/AA07, with the tile clamp
      else if (cram[0x1A01 + idx]) {                       // A870 JSR C0/AAFD, the plain add
        cram[0x1A01 + idx]--;
        int x = (cram[0x1800 + idx] | (cram[0x1801 + idx] << 8)) + (int8_t)cram[0x1900 + idx];
        cram[0x1800 + idx] = (uint8_t)x; cram[0x1801 + idx] = (uint8_t)(x >> 8);
        int y = (cram[0x1880 + idx] | (cram[0x1881 + idx] << 8)) + (int8_t)cram[0x1980 + idx];
        cram[0x1880 + idx] = (uint8_t)y; cram[0x1881 + idx] = (uint8_t)(y >> 8);
      }
    }
    s->input1->currentState = dirs[(f / 12) % 4];
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    for (int idx = 0; idx < 0x80; idx += 2) {
      if (own[idx]) {
        int cx = cram[0x1800 + idx] | (cram[0x1801 + idx] << 8), cy = cram[0x1880 + idx] | (cram[0x1881 + idx] << 8);
        int ox = r[0x1800 + idx] | (r[0x1801 + idx] << 8), oy = r[0x1880 + idx] | (r[0x1881 + idx] << 8);
        int match = (cx == ox && cy == oy && cram[0x1900 + idx] == r[0x1900 + idx] && cram[0x1980 + idx] == r[0x1980 + idx]
                     && cram[0x1A01 + idx] == r[0x1A01 + idx] && cram[0x0C00 + idx] == r[0x0C00 + idx]);
        chk++;
        if (match) { ok++; if (++runLen[idx] > maxRun) maxRun = runLen[idx]; }
        else {
          if (shown < 10) { shown++; printf("  idx %02X f%d diverge C(%04X,%04X v%d,%d c%02X) ora(%04X,%04X v%d,%d c%02X)\n",
            idx, f, cx, cy, (int8_t)cram[0x1900 + idx], (int8_t)cram[0x1980 + idx], cram[0x1A01 + idx],
            ox, oy, (int8_t)r[0x1900 + idx], (int8_t)r[0x1980 + idx], r[0x1A01 + idx]); }
          own[idx] = 0; runLen[idx] = 0;
        }
        int ip = r[0x1180 + idx] | (r[0x1181 + idx] << 8), oa = 0x12001 + ip;
        if (arrived[idx] || oa + 2 >= 0x20000 || r[oa] != 0xA0) { own[idx] = 0; runLen[idx] = 0; }
      }
      if (!own[idx]) {                                       // start owning on a real step-issue
        int ip = r[0x1180 + idx] | (r[0x1181 + idx] << 8), oa = 0x12001 + ip;
        if (oa + 2 < 0x20000 && r[oa] == 0xA0 && prevCnt[idx] == 0 && r[0x1A01 + idx] != 0) {
          own[idx] = 1; moves++;
          for (int k = 0; k < 9; k++) cram[OFF[k] + idx] = r[OFF[k] + idx];   // seed from the oracle's just-issued state
        }
      }
      prevCnt[idx] = r[0x1A01 + idx];
    }
  }
  printf("porttick: stateful autonomous C move tick -> %d/%d owned-actor-frames match (%d moves tracked, longest unbroken run %d frames)\n",
         ok, chk, moves, maxRun);
  CtOracleDestroy(s); free(rom);
  return (chk > 0 && ok == chk) ? 0 : 1;
}

// C0/59D9's qualify condition, the scheduler gate. DP = $1000 throughout that routine, so its `$00,X` /
// `$01,X` are $1000,X / $1001,X:
//   59EE  $1000,X bit7 set      -> paused, skip
//   59F2  $1001,X == 0          -> qualifies
//   59F6  --$1001,X == 0        -> qualifies (the countdown lands this frame)
//   5A04  $1100,X == 0          -> a different arm (5A31), not this one
//   5A06  $1100,X bit7 set      -> skip
//   5A08  X == $0175            -> skip
//   5A0F  $1080,X bit7 clear    -> skip
// The harness does not perform 59F4's `DEC $01,X`: $1001 is re-fed from the oracle every frame, so the
// value read here is the one before this frame's decrement and `<= 1` means "already 0, or reaches 0 now".
// $0175 ($80, a "none" sentinel) and $1080,X ($80 on every object) are inert on the captured states but
// modelled, so a state that clears $1080 is still handled.
static int ctSchedQualifies(const uint8_t* cram, int idx) {
  if (cram[0x1000 + idx] & 0x80) return 0;                                   // 59EE
  if (cram[0x1001 + idx] > 1) return 0;                                      // 59F2 / 59F6
  int st = cram[0x1100 + idx];
  if (st & 0x80) return 0;                                                   // 5A06
  // One queue with two insertion ends: C0/5A46 pops a single list (`5A66 LDA $74 / BMI ->5A90` for empty,
  // `5A6D CMP $75` for the last element), so $0174 is its head and $0175 its tail. A state-0 object (5A04
  // `BEQ ->5A31`) does not skip: it inserts at the head (5A3B `STA $80,X` / 5A3D `STX $0174`), while 5A11
  // appends at the tail, as C0/C98A's $0176/$0177 pair does (CtAnimTimerTick). The head arm has no $1080
  // precondition and reloads the cadence (`LDA $00,X / STA $01,X`). $1080,X is the link field: bit 7 set
  // means "not in the list", the draw list's convention for $0E01.
  if (st == 0) return idx != cram[0x0174];                                   // 5A31 / 5A34
  if (idx == cram[0x0175]) return 0;                                         // 5A08
  if (!(cram[0x1080 + idx] & 0x80)) return 0;                                // 5A0F
  return 1;
}

// --portrun's writer probe. PORTRUN_HOOKW=<hex WRAM addr> [PORTRUN_HOOKF=<lo>-<hi>] reports, per opcode,
// every ROM write that changes the watched byte, with the writer PC and the four inputs C0/CB3A's frame
// lookup reads ($1600 facing / $1680 mode / $1681 phase / $1601 timer) on both sides. It lives inside
// --portrun's stepping loop so that the probe and the divergence lines count frames with the same counter.
static struct { int addr, lo, hi, on, idx; uint8_t prev; } g_prHook = { -1, 0, 0, 0, 0, 0 };
static void ctPortrunHookInit(void) {
  const char* a = getenv("PORTRUN_HOOKW");
  if (!a) return;
  g_prHook.addr = (int)strtol(a, NULL, 16);
  g_prHook.idx = (g_prHook.addr - 0x0F01) & 0xFF;          // $0F01,X -- the object index this byte is
  g_prHook.lo = 0; g_prHook.hi = 1 << 30;
  const char* fr = getenv("PORTRUN_HOOKF");
  if (fr) { g_prHook.lo = atoi(fr); const char* d = strchr(fr, '-'); g_prHook.hi = d ? atoi(d + 1) : g_prHook.lo; }
  printf("portrun: WRITER PROBE on $%05X (idx %02X) over frames %d..%d\n",
         g_prHook.addr, g_prHook.idx, g_prHook.lo, g_prHook.hi);
}
// The six bytes C0/CB3A reads, printed the same way for the oracle and the port. $1480/$1500/$1680 are not
// in --portrun's owned set, so the port takes them from the oracle's end-of-previous-frame state; if the
// ROM moves one mid-frame, this print shows the stale value.
static void ctPrLookupVec(const char* who, const uint8_t* m, int i, int extra) {
  printf("%s[cfg%02X fc%02X 1480=%04X 1500=%04X ph%02X mod%02X]", who,
         m[0x1780 + i], m[0x1600 + i], m[0x1480 + i] | (m[0x1481 + i] << 8),
         m[0x1500 + i] | (m[0x1501 + i] << 8), m[0x1681 + i], m[0x1680 + i]);
  if (extra >= 0) printf(" fb=%02X", extra);
}
// PORTRUN_OPTRACE=<hex obj idx>: tally every VM opcode the oracle dispatches for that object. The dispatch
// is `5AB1 JSR ($5D6E,X)` with X = opcode*2 and $6D already latched at 5A9C, so one PC hook reads both.
// This lists what the port would have to execute to follow the actor, which differs from what it traps
// on: an actor the port never claims never traps.
static int g_opTrace = -2, g_opHist[256], g_opFirst[256], g_opLast[256];
static void ctOpTraceStep(Snes* s, int f, int pc) {
  if (g_opTrace == -2) {
    const char* e = getenv("PORTRUN_OPTRACE");
    g_opTrace = e ? (int)strtol(e, NULL, 16) : -1;
    for (int i = 0; i < 256; i++) { g_opHist[i] = 0; g_opFirst[i] = -1; g_opLast[i] = -1; }
  }
  if (g_opTrace < 0 || pc != 0x5AB1) return;
  if (s->ram[0x016D] != (uint8_t)g_opTrace) return;
  int op = (s->cpu->x >> 1) & 0xFF;               // X = opcode * 2 (5AAD ASL A / 5AAE TAX)
  if (!g_opHist[op]) g_opFirst[op] = f;
  g_opLast[op] = f;
  g_opHist[op]++;
  // The tally cannot say how many opcodes a visit ran, which separates a wrong budget from a wrong
  // handler. With PORTRUN_HOOKF set, print the sequence inside that window with the ROM's budget pair:
  // $0167 is the live counter and $0168 its reload (5A93 LDA $68 / 5A95 STA $67), DP = $0100.
  if (f >= g_prHook.lo && f <= g_prHook.hi && g_prHook.addr >= 0)
    printf("  DISP   f%-3d op %02X  $0167=%02X $0168=%02X\n", f, op, s->ram[0x0167], s->ram[0x0168]);
}

static void ctPortrunHookStep(Snes* s, const uint8_t* cram, int f, int bk, int pc) {
  if (!g_prHook.on) return;
  const uint8_t* r0 = s->ram; int i0 = g_prHook.idx;
  // Entry hooks: C0/CB3A is the frame lookup, C0/CA76 the FIFO drain, C0/CAD9 the drain's per-object
  // visit; filtering on `$6D` (the object index they read) isolates the player. C0/A810 and C0/00D3 are
  // hooked without the filter ($6D is not set on entry): they say whether the movement loop ran this frame.
  // The stage heads of the field body are printed separately because C0/00BF is straight-line (`00C1 JSR
  // 59D9 / 00C4 JSR 5A46 / 00C7 JSL FDC2C1 / 00CD JSL FDFFF7 / 00D3 JSR A810 / 00D6 JSR CA76`): "00C1
  // visited, 00D3 not" can only mean the harness's frame boundary fell inside the body.
  // C0/3CC6 is op 0xEE's `LDA $2143`, the one input the field VM takes from outside WRAM. The port gets a
  // sample taken at the frame boundary while the ROM reads it mid-frame from the free-running SPC, so
  // both are printed to tell a sampling skew from a wrong handler.
  if (bk == 0xC0 && pc == 0x3CC6)
    printf("  EEread f%-3d $2143=%02X (&0F=%X) port-was=%02X  obj=%02X\n",
           f, s->apu->outPorts[3], s->apu->outPorts[3] & 0x0F, g_ctApuPort3, s->ram[0x016D]);
  if (bk == 0xC0 && (pc == 0xA810 || pc == 0x00C1 || pc == 0x00C4 || pc == 0x00D3 || pc == 0x00D6))
    printf("  %s f%-3d\n", pc == 0xA810 ? "A810in" : pc == 0x00C1 ? "00C1sc" :
                           pc == 0x00C4 ? "00C4vm" : pc == 0x00D3 ? "00D3mv" : "00D6dr", f);
  if (bk == 0xC0 && r0[0x016D] == (uint8_t)i0 &&
      (pc == 0xCB3A || pc == 0xCA76 || pc == 0xCAD9 || pc == 0xC98A ||
       pc == 0xA81B || pc == 0xA88D || pc == 0xA8E5 || pc == 0xA910)) {
    printf("  %s f%-3d %04X  ", pc == 0xCB3A ? "LOOKUP" : pc == 0xCA76 ? "DRAIN " :
                                pc == 0xCAD9 ? "VISIT " : pc == 0xC98A ? "TICK  " :
                                pc == 0xA81B ? "A810it" : pc == 0xA88D ? "GATE  " :
                                pc == 0xA8E5 ? "ACTIV " : "DEACT ", f, pc);
    ctPrLookupVec("ora", r0, i0, -1);
    printf("  t%02X 0F%02X  q[hd%02X tl%02X nx%02X]\n", r0[0x1601 + i0], r0[0x0F01 + i0],
           r0[0x0176], r0[0x0177], r0[0x1081 + i0]);
  }
  uint8_t v = s->ram[g_prHook.addr];
  if (v == g_prHook.prev) return;
  const uint8_t* r = s->ram; int i = g_prHook.idx;
  printf("  W f%-3d $%05X %02X->%02X @ %02X/%04X  $6D=%02X  ora[fc%02X md%02X ph%02X t%02X st%02X base%04X]  C[fc%02X ph%02X t%02X 0F%02X]\n",
         f, g_prHook.addr, g_prHook.prev, v, bk, pc, r[0x016D],
         r[0x1600 + i], r[0x1680 + i], r[0x1681 + i], r[0x1601 + i], r[0x1100 + i],
         r[0x1700 + i] | (r[0x1701 + i] << 8),
         cram[0x1600 + i], cram[0x1681 + i], cram[0x1601 + i], cram[0x0F01 + i]);
  g_prHook.prev = v;
}

// --portrun: like --porttick, but drives the actor's script via CtFieldRunner (the C0/5A93 loop + opcode
// dispatch) instead of calling the 0xA0 handler directly, so the port follows the script IP through
// command transitions (arrival -> advance IP -> next opcode). Checks the IP ($1180) and facing ($1600) on
// top of the movement state, and tallies the trap opcodes (handlers not ported).
static int runPortRun(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  ctPortrunHookInit();
  static uint8_t cram[0x20000];
  static uint8_t cTplAttr[0x80][4];                 // the port-maintained template priority attr per actor
  static const int OFF[15] = { 0x1800, 0x1801, 0x1880, 0x1881, 0x1900, 0x1980, 0x1A01, 0x0C00, 0x0C01, 0x1180, 0x1181, 0x1600, 0x1601, 0x1681, 0x0F01 };
  enum { NOFF = 15 };
  int own[0x80], prevCnt[0x80], runLen[0x80], trapCount[256], prev0F[0x80], everOwned[0x80];
  for (int i = 0; i < 0x80; i++) { own[i] = 0; prevCnt[i] = 0; runLen[i] = 0; prev0F[i] = -1; everOwned[i] = 0; }
  for (int i = 0; i < 256; i++) trapCount[i] = 0;
  memcpy(cram, s->ram, 0x20000);
  int frames = 360, chk = 0, ok = 0, moves = 0, shown = 0, maxRun = 0, decOk = 0, decBad = 0, tplOk = 0, tplBad = 0;
  int skipped = 0;                                   // frames on which the ROM ran no field frame
  int straddleTwo = 0, straddleTail = 0;             // body split across the harness frame boundary
  static const uint16_t dirs[4] = { 0x10, 0x80, 0x20, 0x40 };
  for (int f = 0; f < frames; f++) {
    uint8_t sav[0x80][NOFF];
    for (int idx = 0; idx < 0x80; idx += 2) if (own[idx]) for (int k = 0; k < NOFF; k++) sav[idx][k] = cram[OFF[k] + idx];
    memcpy(cram, s->ram, 0x20000);
    for (int idx = 0; idx < 0x80; idx += 2) if (own[idx]) for (int k = 0; k < NOFF; k++) cram[OFF[k] + idx] = sav[idx][k];
    // ---- C0/EB8C (the NMI) JSR C0/B1B2: the VRAM upload, where the frame starts ----
    // B1B2 is the only thing that clears $09A0, C0/CA76's whole-pass gate. The harness reseeds cram from
    // the oracle's end-of-frame WRAM, the one instant $09A0 is set (C0/CCAC, the drain's append, raises it;
    // the next frame's NMI lowers it at C0/B201), so without this the drain would refuse every frame after
    // an upload. NULL = walk the queue and clear the gate without copying (see CtAnimUploadFlush).
    CtAnimUploadFlush(cram, NULL);
    // Note: the snapshot point cannot move past the NMI. The joypad reaches $00F9 through the NMI
    // (auto-read at vblank start -> $4218 -> C2/8545), so a snapshot at the start of vblank sees a d-pad
    // nibble one frame stale; but the main loop is free-running, so when vblank ends the CPU can be anywhere
    // in C0/0097's body (often inside 00D3's object loop), and a snapshot there splices half a frame into
    // the port's start state. The start of vblank is phase-shifted but consistent; the poll below closes it.
    // ---- C2/84F0 + C2/8545: the joypad poll ----
    // The input the ROM decodes this frame is in the auto-joypad register, latched at the start of vblank
    // (snes/snes.c), the instant snes_runFrame stopped, so portAutoRead[0] is the word the oracle's NMI is
    // about to read. That is the harness supplying input, the boundary of the port's scope (unlike
    // re-feeding $1D32, which would read back an engine result).
    CtJoypadPoll(cram, s->portAutoRead[0]);
    // ---- $2143: the SPC700's output mailbox, the one input op 0xEE (C0/3CC5) takes from outside WRAM ----
    // snes.c serves the CPU's read of $2140-3 from apu->outPorts[adr & 3], so this is what `LDA $2143`
    // returns in the oracle. An input, on the same boundary as the joypad word.
    g_ctApuPort3 = s->apu->outPorts[3];
    // ---- C0/00A7 JSR C0/881E: the player controller, three JSRs ahead of C0/00BF ----
    // It produces bytes the compare set claims: $1D32/$1D33 (C0/9175 at 884C), $0C00/$0C01 (C0/9D62/9D67
    // inside C0/9C5C <- C0/8AFE <- C0/8A6D at 8847) and the facing. CtPlayerControl is the whole 881E body
    // in the ROM's order: 88E5 seed, intent clear, the $0162/$011F gate, 88EE, the $0120-gated 8A6D, then
    // 9175's publish.
    CtPlayerControl(cram);
    int trap[0x80]; for (int i = 0; i < 0x80; i++) trap[i] = -1;
    // C0/A810's loop bound: A810 sets $BD = $7F2000 * 2 and runs `A842 CPX $BD / BMI ->A819`, so an object
    // index at or past the count is never visited (no integrate, no A88D, no C98A) and its $0F00 keeps its
    // last value.
    int nobj2 = (cram[0x12000] * 2) & 0xFF;            // A810 LDA $7F2000 / ASL A / STA $BD
    for (int idx = 0; idx < 0x80 && idx < nobj2; idx += 2) if (own[idx]) {  // pass A: the runner (if scheduled), then pass B: integration
      // the scheduler (rebuild C0/59D9) skips an actor while its delay $1001 > 0 (it DECs it each
      // frame, qualifying only as it reaches 0); + the $1000 bit7 / $1100 state gates.
      int sched = ctSchedQualifies(cram, idx);            // C0/59D9's qualify condition, in full
      // PORTRUN_PDISP=<hex obj idx> prints the port's dispatch sequence, to read against the oracle's DISP
      // lines: two visits in one frame and one over-long visit leave the same end-of-frame IP.
      { static int pd = -2;
        if (pd == -2) { const char* e = getenv("PORTRUN_PDISP"); pd = e ? (int)strtol(e, NULL, 16) : -1; }
        g_ctVmTraceIdx = (pd >= 0 && f >= g_prHook.lo && f <= g_prHook.hi) ? pd : -1;
        g_ctVmTraceFrame = f; }
      if (sched) trap[idx] = CtFieldRunner(cram, rom, len, idx);
      // C0/A81E-A82A: `st < 3` -> AAFD, `st == 8` skipped, `st == 7` -> C0/A947 (no position change),
      // everything else -> AA07, including st >= 9 and the bit-7 states.
      int st = cram[0x1100 + idx];
      if (st == 8 || st == 7) {                             // A822 / A826
      } else if (st >= 3) {
        CtActorIntegrate(cram, idx);                        // C0/AA07 (the tile-boundary pause)
      } else if (cram[0x1A01 + idx]) {                      // C0/AAFD simple integrate (state < 3)
        cram[0x1A01 + idx]--;
        int x = (cram[0x1800 + idx] | (cram[0x1801 + idx] << 8)) + (int8_t)cram[0x1900 + idx];
        cram[0x1800 + idx] = (uint8_t)x; cram[0x1801 + idx] = (uint8_t)(x >> 8);
        int y = (cram[0x1880 + idx] | (cram[0x1881 + idx] << 8)) + (int8_t)cram[0x1980 + idx];
        cram[0x1880 + idx] = (uint8_t)y; cram[0x1881 + idx] = (uint8_t)(y >> 8);
      }
      // C0/A82D / C0/A873 `JSR C0/A88D / BCC`: C0/C98A (and A98A, AB45, A9CD) run only on a set carry, and
      // A88D's carry is `$0F00,X & $80` (A8E5's latch read; graded by vm-activation-pass-0F00). Both arms of
      // A810 reach A88D; states 7 and 8 never do (A824 skips 8, A826 sends 7 to C0/A947, whose BRA lands
      // past the four calls). The gate is computed this frame, not read from the previous frame's latch.
      // C0/A832 only enqueues: the frame lookup and the commit belong to the drain below.
      if (st != 7 && st != 8 && CtObjActiveGate(cram, idx))
        CtAnimTimerTick(cram, rom, len, idx);           // C0/C98A: the anim timer/phase advance
    }
    // ---- C0/00D6 JSR C0/CA76: the drain, once per frame, after the movement loop ----
    // $0F01 is committed only on a FIFO pop: the oracle visits C0/CB3A and writes $0F03 only on a frame
    // where C0/C98A enqueues (timer at 0 -> tick, drain, visit, lookup, `W $0F03 @ C0/CC14` in one chain),
    // so the commit belongs here, not in a per-object lookup. cram is reseeded from the oracle every frame,
    // so the four-slot arena pool (released by C0/B701) starts each frame at the oracle's state.
    // The scanline is the one thing a clockless port cannot supply: CA94's `CMP #00F0 / BPL` treats >= 240
    // as vblank (no deadline), so 0xF0 drains the queue fully, the approximation CtAnimDrainPass documents.
    { uint8_t pre0F[0x80];
      for (int idx = 0; idx < 0x80; idx += 2) pre0F[idx] = cram[0x0F01 + idx];
      int dq = cram[0x0176], da = cram[0x09A0];
      int dv = CtAnimDrainPass(cram, rom, len, 0xF0);
      if (g_prHook.addr >= 0 && f >= g_prHook.lo && f <= g_prHook.hi)
        printf("  PDRAIN f%-3d       C  [09A0=%02X hd%02X tl%02X] -> visits=%d  0F%02X->%02X\n",
               f, da, dq, cram[0x0177], dv, pre0F[g_prHook.idx], cram[0x0F01 + g_prHook.idx]);
      // CC17's decode, on the objects whose $0F01 the drain changed.
      for (int idx = 0; idx < 0x80; idx += 2) if (own[idx] && cram[0x0F01 + idx] != pre0F[idx]) {
        CtObjTile a4[4];
        CtDecodeSpriteAssembly(cram, rom, len, idx, a4);
        for (int t = 0; t < 4; t++)
          cTplAttr[idx][t] = (uint8_t)((cram[0x0F81 + idx] | cram[0x0D01 + idx]) | (((uint8_t)a4[t].yoff < 0xE8) ? cram[0x0C00 + idx] : cram[0x0C01 + idx]));
      }
    }
    s->input1->currentState = dirs[(f / 12) % 4];
    // Run the oracle frame while counting visits to the field body's stage heads (00C1 sched / 00C4 VM /
    // 00D3 movement / 00D6 drain / 00DB draw). On some frames the ROM never enters the body: the CPU can
    // spend consecutive frames inside the bank-$C7 sound driver without visiting C0/0097, and then no field
    // state advances. The loop is snes_runFrame's own (snes/snes.c) with the PC check inside; stopping on
    // the frame counter would cut the frame at a different point.
    // The gate is on 00D3, not 00C1: the straight-line body C0/00BF can block inside its two bank-$FD sync
    // calls and straddle the harness's frame boundary (front half 00C1/00C4 on one frame, back half
    // 00D3/00D6 frames later). Every byte --portrun grades ($1800/$1880, $1601, $1681, $0F01, $1900/$1980)
    // is written by the back half, so gating on 00D3 aligns the port's frame with the body that produced
    // the state. On frames that do not straddle, the two gates agree.
    int fieldRan = 0, schedRan = 0;
    { long guard = 8000000;
      g_prHook.on = g_prHook.addr >= 0 && f >= g_prHook.lo && f <= g_prHook.hi;
      if (g_prHook.on) g_prHook.prev = s->ram[g_prHook.addr];
      while (s->inVblank && --guard > 0) {
        if (s->cpu->k == 0xC0 && s->cpu->pc == 0x00D3) fieldRan++;
        if (s->cpu->k == 0xC0 && s->cpu->pc == 0x00C1) schedRan++;
        int hb = s->cpu->k, hp = s->cpu->pc;                 // the opcode about to run = the writer
        CtOracleStep(s);
        ctPortrunHookStep(s, cram, f, hb, hp);
        ctOpTraceStep(s, f, hp);
      }
      uint32_t fr0 = s->frames;
      while (!s->inVblank && fr0 == s->frames && --guard > 0) {
        if (s->cpu->k == 0xC0 && s->cpu->pc == 0x00D3) fieldRan++;
        if (s->cpu->k == 0xC0 && s->cpu->pc == 0x00C1) schedRan++;
        int hb = s->cpu->k, hp = s->cpu->pc;
        CtOracleStep(s);
        ctPortrunHookStep(s, cram, f, hb, hp);
        ctOpTraceStep(s, f, hp);
      } }
    // The port runs its body once per graded frame, so two movement passes in one harness frame would be
    // graded as one. This driver does not produce that (the body waits on vblank), but it is reported.
    if (fieldRan > 1) { straddleTwo++; if (straddleTwo <= 4) printf("  NOTE f%d: %d movement passes in one harness frame\n", f, fieldRan); }
    if (fieldRan && !schedRan) straddleTail++;               // back half of a body that began earlier
    if (!fieldRan && !getenv("PORTRUN_NOSKIP")) {      // the ROM did nothing: undo our own tick
      for (int idx2 = 0; idx2 < 0x80; idx2 += 2) if (own[idx2])
        for (int k = 0; k < NOFF; k++) cram[OFF[k] + idx2] = sav[idx2][k];
      skipped++;
      continue;
    }
    // PORTRUN_SAVE_AT=N PORTRUN_SAVE=path.state: capture the oracle at the end of frame N. This mode reaches
    // its scene through HarnessDriveScript, not a savestate, so this is how a --writer probe gets a state
    // to load. Mirrors the PEEK_SAVE hook in --peek.
    { static int saveAt = -2; static const char* savePath = NULL;
      if (saveAt == -2) { const char* a2 = getenv("PORTRUN_SAVE_AT");
                          saveAt = a2 ? atoi(a2) : -1; savePath = getenv("PORTRUN_SAVE"); }
      if (savePath && f == saveAt) {
        StateHandler* sh = sh_init(true, NULL, 0);
        snes_handleState(s, sh);
        if (CtLakeStateSavePath(savePath, sh->data, sh->offset) == 0)
          printf("portrun: savestate (CTLS) at f%d -> %s (%d payload B)\n", f, savePath, sh->offset);
        sh_free(sh);
      } }
    const uint8_t* r = s->ram;
    // Per-frame value dump for the hooked object: the writer probe reports only changes, so print the
    // whole A810/A88D input vector every hooked frame.
    if (g_prHook.addr >= 0 && f >= g_prHook.lo && f <= g_prHook.hi) {
      int i = g_prHook.idx;
      printf("  STATE  f%-3d ora[$0F00=%02X $1100=%02X $1A81=%02X $1601=%02X pos=%02X,%02X "
             "cam=%02X,%02X,%02X,%02X nobj=%02X(bd=%02X)]  C[$1100=%02X $1601=%02X]\n",
             f, r[0x0F00 + i], r[0x1100 + i], r[0x1A81 + i], r[0x1601 + i], r[0x1801 + i], r[0x1881 + i],
             r[0x1D0A], r[0x1D0C], r[0x1D0E], r[0x1D10], r[0x12000], (r[0x12000] * 2) & 0xFF,
             cram[0x1100 + i], cram[0x1601 + i]);
    }
    // Bounded by A810's own loop bound (C0/A842 `CPX $BD / BMI ->A819`, $BD = $7F2000 * 2): the ROM never
    // visits an index at or past the object count, whose $1180 is garbage, so nothing is claimed or graded
    // there.
    for (int idx = 0; idx < 0x80 && idx < nobj2; idx += 2) {
      if (own[idx]) {
        if (trap[idx] >= 0) { trapCount[trap[idx]]++; own[idx] = 0; runLen[idx] = 0;    // hit an unported opcode
          if (getenv("PORTRUN_CLAIMS")) printf("  TRAP  idx %02X f%d op %02X\n", idx, f, trap[idx]); }
        else {
          int cx = cram[0x1800 + idx] | (cram[0x1801 + idx] << 8), cy = cram[0x1880 + idx] | (cram[0x1881 + idx] << 8);
          int ox = r[0x1800 + idx] | (r[0x1801 + idx] << 8), oy = r[0x1880 + idx] | (r[0x1881 + idx] << 8);
          int cip = cram[0x1180 + idx] | (cram[0x1181 + idx] << 8), oip = r[0x1180 + idx] | (r[0x1181 + idx] << 8);
          // The compared set and the printed set are one list, so a divergence in any compared field shows
          // in the report; adding a field here adds it to both.
          static const struct { int off, wide; const char* n; } CMPF[] = {
            { 0x1800, 1, "posX" }, { 0x1880, 1, "posY" }, { 0x1180, 1, "ip"   },
            { 0x1900, 0, "velX" }, { 0x1980, 0, "velY" }, { 0x1A01, 0, "tick" },
            { 0x0C00, 0, "prio" }, { 0x0C01, 0, "prio2"}, { 0x1600, 0, "face" },
            { 0x1601, 0, "timer"}, { 0x1681, 0, "phase"}, { 0x0F01, 0, "frame" } };
            // $0C01 is owned (in OFF[]), so it is compared: a byte in OFF[] with no entry here would be an
            // unchecked claim.
          char why[240]; int wl = 0, match = 1;
          for (int k = 0; k < (int)(sizeof CMPF / sizeof CMPF[0]); k++) {
            int o = CMPF[k].off + idx, w = CMPF[k].wide;
            int cv = w ? (cram[o] | (cram[o + 1] << 8)) : cram[o];
            int ov = w ? (r[o]    | (r[o + 1]    << 8)) : r[o];
            if (cv == ov) continue;
            match = 0;
            if (wl < 180) wl += snprintf(why + wl, sizeof why - wl, " %s(%04X) C=%0*X O=%0*X",
                                         CMPF[k].n, CMPF[k].off, w ? 4 : 2, cv, w ? 4 : 2, ov);
          }
          chk++;
          if (match) { ok++; if (++runLen[idx] > maxRun) maxRun = runLen[idx]; }
          else {
            if (shown < 48) { shown++; printf("  idx %02X f%d diverge C(p%04X,%04X ip%04X c%02X t%02X ph%02X 0F%02X) ora(p%04X,%04X c%02X t%02X ph%02X 0F%02X) opC=%02X st%02X 1780=%02X  ->%s\n",
              idx, f, cx, cy, cip, cram[0x1A01 + idx], cram[0x1601 + idx], cram[0x1681 + idx], cram[0x0F01 + idx],
              ox, oy, r[0x1A01 + idx], r[0x1601 + idx], r[0x1681 + idx], r[0x0F01 + idx], cram[0x12001 + cip],
              r[0x1100 + idx], r[0x1780 + idx], why); }
            own[idx] = 0; runLen[idx] = 0;
          }
        }
      }
      if (!own[idx]) {                                      // start owning any move-family actor (seed from oracle)
        int ip = r[0x1180 + idx] | (r[0x1181 + idx] << 8), oa = 0x12001 + ip;
        if (oa + 2 < 0x20000) {
          int op = r[oa];
          // The claim list is derived, not written down. It means "opcodes CtFieldRunner can execute", so
          // probe the runner itself on a scratch copy and claim iff it does not trap. A hand-kept list drifts
          // behind the runner, and actors on the missing opcodes (the player above all) silently drop out.
          static uint8_t probe[0x20000];
          memcpy(probe, cram, 0x20000);
          CtHRet ph; int canRun = (CtFieldRunnerOne(probe, rom, len, idx, ip, &ph) < 0);
          if (canRun) {
            if (getenv("PORTRUN_CLAIMS")) printf("  claim idx %02X f%d op %02X ip %04X\n", idx, f, op, ip);
            own[idx] = 1; moves++; everOwned[idx] = 1;
            for (int k = 0; k < NOFF; k++) cram[OFF[k] + idx] = r[OFF[k] + idx];
            int base = r[0x1700 + idx] | (r[0x1701 + idx] << 8);                    // seed the C template priority
            if ((base & 0x1F) == 0 && 0x14807 + base + 0x1F < 0x20000)
              for (int t = 0; t < 4; t++) cTplAttr[idx][t] = r[0x14807 + base + t * 8];
          }
        }
      }
      // Decode check: on an $0F01 change (the oracle decoded), check the decode's per-tile priority cache
      // formula -- template attr $7F4807+base+t*8 = ($0F81|$0D01) | ($0C00 if the template tile-Y
      // $7F4804+base+t*8 < 0xE8 else $0C01) -- against the oracle's template.
      if (own[idx] && prev0F[idx] != -1 && r[0x0F01 + idx] != prev0F[idx] && r[0x0F01 + idx] != 0xFF) {
        int base = r[0x1700 + idx] | (r[0x1701 + idx] << 8);
        if ((base & 0x1F) == 0 && 0x14807 + base + 0x1F < 0x20000) {
          for (int t = 0; t < 4; t++) {
            int tY = r[0x14804 + base + t * 8];
            int a = (r[0x0F81 + idx] | r[0x0D01 + idx]) | (tY < 0xE8 ? r[0x0C00 + idx] : r[0x0C01 + idx]);
            if (a == r[0x14807 + base + t * 8]) decOk++; else decBad++;
          }
        }
      }
      // Check the port-maintained template priority (cTplAttr, written by the C decode on each $0F01 change
      // with the decode-time $0C00) against the oracle's template every frame; the OAM build reads it.
      if (own[idx] && r[0x0F01 + idx] != 0xFF) {
        int base = r[0x1700 + idx] | (r[0x1701 + idx] << 8);
        if ((base & 0x1F) == 0 && 0x14807 + base + 0x1F < 0x20000)
          for (int t = 0; t < 4; t++) {
            if (cTplAttr[idx][t] == r[0x14807 + base + t * 8]) tplOk++;
            else tplBad++;
          }
      }
      prev0F[idx] = r[0x0F01 + idx];
      prevCnt[idx] = r[0x1A01 + idx];
    }
  }
  if (g_opTrace >= 0) {
    printf("portrun: OPCODE TRACE for object %02X -- every opcode the ORACLE dispatched\n", g_opTrace);
    for (int o = 0; o < 256; o++) if (g_opHist[o])
      printf("    op %02X  x%-6d  f%d..f%d\n", o, g_opHist[o], g_opFirst[o], g_opLast[o]);
  }
  // `moves` counts claim events, not actors: a claim is re-issued after every divergence and every trap,
  // so it moves with the defect count. Both numbers are printed, each under its own name.
  int distinct = 0;
  for (int i = 0; i < 0x80; i += 2) if (everOwned[i]) distinct++;
  printf("portrun: runner + integration -> %d/%d owned-actor-frames match (%d distinct actors, %d claim events, longest run %d, %d sound-stall frames skipped, %d graded on a straddled body's back half). Trap opcodes (port next):\n",
         ok, chk, distinct, moves, maxRun, skipped, straddleTail);
  if (straddleTwo) printf("  WARNING: %d harness frames ran the movement pass more than once\n", straddleTwo);
  printf("  decode priority cache: %d/%d tile-attrs byte-exact on $0F01 change\n", decOk, decOk + decBad);
  printf("  C-maintained template priority (cTplAttr) vs oracle, every frame: %d/%d byte-exact\n", tplOk, tplOk + tplBad);
  // An empty trap list must still print a line: the suite matches stdout signatures, so "no traps" is an
  // explicit sentence (with the opcode count behind it) that a reintroduced trap would break.
  { int trapKinds = 0, trapHits = 0;
    for (int i = 0; i < 256; i++) if (trapCount[i]) { trapKinds++; trapHits += trapCount[i]; printf("  op %02X  x%d\n", i, trapCount[i]); }
    if (!trapKinds) printf("  NO TRAP OPCODES: every opcode this scenario reaches is ported\n");
    else            printf("  %d trap opcode kinds, %d hits\n", trapKinds, trapHits); }
  CtOracleDestroy(s); free(rom);
  return (chk > 0 && ok == chk && decBad == 0 && tplBad == 0) ? 0 : 1;
}

// --checkjoy: the joypad-read handler (CtReadJoypad, C2/8500 + the C2/8545 remap) against the oracle.
// Each frame: snapshot the pre-frame WRAM (the previous $F2 as prev-held + the remap masks $2993-$299A),
// inject a swept held-button word, run the oracle, then run CtReadJoypad on the copy with the same word and
// diff $F0/$F2/$F3/$FE (the core read) and $F6/$F7 (the remap). The sweep cycles the 12 single buttons and
// a few combos.
static int runCheckJoy(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  static const uint16_t held[] = { 0x000, 0x001, 0x002, 0x004, 0x008, 0x010, 0x020, 0x040, 0x080,
                                   0x100, 0x200, 0x400, 0x800, 0x110, 0x011, 0x0C0, 0x030, 0x180, 0x208 };
  int NH = (int)(sizeof(held) / sizeof(held[0]));
  static const int FLD[6] = { 0xF0, 0xF2, 0xF3, 0xFE, 0xF6, 0xF7 };
  static uint8_t copy[0x20000];
  int frames = 240, shown = 0, fok[6] = { 0 }, fbad[6] = { 0 };
  // The SNES input is pipelined one frame: currentState set before a frame is latched at that frame's
  // vblank and read by the next frame's main loop, so the oracle's joypad bytes after frame f reflect the
  // currentState set before frame f-1. Prime with 0, then check against the previous held word.
  uint16_t prevH = 0;
  s->input1->currentState = 0; CtOracleRunFrame(s);
  for (int f = 0; f < frames; f++) {
    uint16_t h = held[f % NH];
    memcpy(copy, s->ram, 0x20000);             // pre-frame: the prev-held $F2 + the live remap masks
    s->input1->currentState = h;
    CtOracleRunFrame(s);                         // the oracle's C2/8500+8545 run inside the frame
    const uint8_t* r = s->ram;
    CtReadJoypad(copy, prevH);                   // the oracle's read this frame reflects the previous held word
    prevH = h;
    for (int i = 0; i < 6; i++) {
      if (copy[FLD[i]] == r[FLD[i]]) fok[i]++;
      else { fbad[i]++; if (shown < 14) { shown++; printf("  f%3d held=%03X $%02X: port=%02X oracle=%02X\n", f, h, FLD[i], copy[FLD[i]], r[FLD[i]]); } }
    }
  }
  int okAll = 0, badAll = 0;
  for (int i = 0; i < 6; i++) { okAll += fok[i]; badAll += fbad[i]; }
  printf("checkjoy: CtReadJoypad vs oracle over %d frames -> %d/%d byte-exact\n", frames, okAll, okAll + badAll);
  printf("  per field:  $F0 %d/%d  $F2 %d/%d  $F3 %d/%d  $FE %d/%d  $F6 %d/%d  $F7 %d/%d\n",
         fok[0], fok[0] + fbad[0], fok[1], fok[1] + fbad[1], fok[2], fok[2] + fbad[2],
         fok[3], fok[3] + fbad[3], fok[4], fok[4] + fbad[4], fok[5], fok[5] + fbad[5]);
  CtOracleDestroy(s); free(rom);
  return badAll ? 1 : 0;
}

// Probe: after ctDriveScript, hold a d-pad direction and report which actors respond, i.e. whether the
// game reached a controllable state and which actor slot is the player. An actor whose world position
// tracks the held direction is the input-driven player; if none moves, the current script state is not
// controllable (a cutscene) and a different input path is needed.
static int runFindPlayer(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  const uint8_t* r = s->ram;
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }      // settle into Crono's room
  // Find the controllable player: the actor whose world pos tracks each held direction. Test all 4.
  static const struct { uint16_t b; const char* n; } D[4] = { {0x10,"Up"}, {0x20,"Down"}, {0x40,"Left"}, {0x80,"Right"} };
  printf("findplayer: in Crono's room.  $99=%02X $97=%02X. idx02's response to each held direction:\n", r[0x0099], r[0x0097]);
  for (int d = 0; d < 4; d++) {
    int px = r[0x1800 + 2] | (r[0x1801 + 2] << 8), py = r[0x1880 + 2] | (r[0x1881 + 2] << 8);
    for (int f = 0; f < 48; f++) { s->input1->currentState = D[d].b; CtOracleRunFrame(s); }
    int nx = r[0x1800 + 2] | (r[0x1801 + 2] << 8), ny = r[0x1880 + 2] | (r[0x1881 + 2] << 8);
    int ip = r[0x1180 + 2] | (r[0x1181 + 2] << 8), op = (0x12001 + ip < 0x20000) ? r[0x12001 + ip] : 0;
    printf("  hold %-5s -> idx02 dpos=(%+5d,%+5d) face$1600=%02X $EE=%02X vel=(%+d,%+d) op=%02X $0F01=%02X\n",
           D[d].n, nx - px, ny - py, r[0x1600 + 2], r[0x00EE], (int8_t)r[0x1900 + 2], (int8_t)r[0x1980 + 2], op, r[0x0F01 + 2]);
    for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }      // release + settle
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// Probe: drive to Crono's room, settle, then cycle the d-pad and watch the player's (idx 02) movement
// state per opcode, printing the writer PC (the opcode about to run) each time a watched byte changes.
// Shows which routine sets the player's velocity/facing/heading/counter from input.
static int runWatchWrite(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle
  static const struct { int a; const char* n; } W[] = {
    { 0x1D2A, "seedX$1D2A" }, { 0x1D2B, "seedY$1D2B" }, { 0x1D2E, "accX$1D2E" }, { 0x1D30, "accY$1D30" },
    { 0x1D32, "velX$1D32" }, { 0x1D33, "velY$1D33" }, { 0x1902, "appX$1902" } };
  int NW = (int)(sizeof(W) / sizeof(W[0]));
  uint8_t prev[16]; for (int i = 0; i < NW; i++) prev[i] = s->ram[W[i].a];
  // cycle Right(0x80) -> Down(0x20) -> Left(0x40) -> Up(0x10), ~40 frames each, watching per opcode
  static const uint16_t dirs[4] = { 0x80, 0x20, 0x40, 0x10 };
  printf("watchwrite: cycling d-pad; WRITER PC each time a player(idx02) movement byte changes:\n");
  int shown = 0;
  for (int d = 0; d < 4 && shown < 160; d++) {
    printf(" -- hold dir bit %02X --\n", dirs[d]);
    s->input1->currentState = dirs[d];
    for (long op = 0; op < 700000L && shown < 160; op++) {  // ~40-50 frames of opcodes per direction
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;      // the opcode about to run = the writer
      CtOracleStep(s);
      for (int i = 0; i < NW; i++) {
        uint8_t v = s->ram[W[i].a];
        if (v != prev[i]) { printf("  %s %02X->%02X  @ %02X/%04X\n", W[i].n, prev[i], v, k, pc); prev[i] = v; if (++shown >= 160) break; }
      }
    }
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --checkcollide: CtCollisionShapeDecode (C0/9AD3) against the oracle. The decoder is a pure leaf ($9AD3..
// $9BF4, ending in RTS). Each time the oracle is about to run it, snapshot the WRAM (its inputs
// $1D58/$5A/$5C + $1D66/$1D68 are set by the preceding prop fetch), run the port over the snapshot,
// single-step the oracle until it returns and diff the outputs ($1D5E/$60/$6A/$6C/$6E/$6F + the conveyor's
// $1D30). The player walks in all four directions to cover many tiles, sub-positions and shapes.
static int runCheckCollide(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle
  static uint8_t work[0x20000];
  static const int OUT[7] = { 0x1D5E, 0x1D60, 0x1D6A, 0x1D6C, 0x1D6E, 0x1D6F, 0x1D30 };
  static const char* OUTN[7] = { "5E", "60", "6A", "6C", "6E", "6F", "30" };
  static const uint16_t dirs[8] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x60, 0xA0, 0x50 };   // incl diagonals
  int calls = 0, ok = 0, bad = 0, shown = 0;
  int shapeHist[64]; for (int i = 0; i < 64; i++) shapeHist[i] = 0;
  long budget = 30000000L;
  for (int phase = 0; phase < 8 && budget > 0; phase++) {
    s->input1->currentState = dirs[phase];
    int held = 0;
    while (held < 600000 && budget-- > 0) {                 // ~hold this direction a while
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
      held++;
      if (k == 0xC0 && pc == 0x9AD3) {                       // about to run the shape decoder
        memcpy(work, s->ram, 0x20000);                       // snapshot the oracle's inputs
        CtCollisionShapeDecode(work);                        // run the C port over them
        long g2 = 1000;                                      // step the oracle through 9AD3 to its RTS
        do { CtOracleStep(s); budget--; } while (--g2 > 0 &&
              s->cpu->k == 0xC0 && s->cpu->pc >= 0x9AD3 && s->cpu->pc <= 0x9BF4);
        calls++;
        shapeHist[(work[0x1D58] & 0xFC) >> 2]++;             // distribution of shapes actually decoded
        int mism = 0;
        for (int i = 0; i < 7; i++) if (work[OUT[i]] != s->ram[OUT[i]]) mism = 1;
        if (!mism) ok++;
        else {
          bad++;
          if (shown < 12) {
            shown++;
            printf("  MISMATCH #%d inputs b0=%02X b1=%02X b2=%02X $66=%02X $68=%02X:",
                   calls, work[0x1D58], work[0x1D5A], work[0x1D5C], work[0x1D66], work[0x1D68]);
            for (int i = 0; i < 7; i++)
              if (work[OUT[i]] != s->ram[OUT[i]]) printf(" $%s C=%02X ora=%02X", OUTN[i], work[OUT[i]], s->ram[OUT[i]]);
            printf("\n");
          }
        }
        continue;
      }
      CtOracleStep(s); budget--;
    }
  }
  printf("checkcollide: CtCollisionShapeDecode (C0/9AD3) vs oracle -> %d/%d byte-exact (%d decodes, %d mismatch)\n",
         ok, calls, calls, bad);
  printf("  shape coverage:");
  for (int i = 0; i < 64; i++) if (shapeHist[i]) printf(" s%d=%d", i, shapeHist[i]);
  printf("\n");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --checkclamp: CtPlayerCollide (the C0/8A6D dispatch + directional handlers) in situ against the
// oracle's 8A6D while walking. Hook 8A6D entry, run the port on the snapshot, step the oracle through 8A6D
// and diff the net velocity clamp $1D2E/$1D2F/$1D30/$1D31, split cardinal (one axis zero) vs diagonal.
// It reaches only what the walk hits; --sweepclamp covers all eight arms.
static int runCheckClamp(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static uint8_t work[0x20000];
  static const uint16_t dirs[8] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x60, 0xA0, 0x50 };
  int cOk = 0, cTot = 0, dOk = 0, dTot = 0, shown = 0, lost = 0;
  long budget = 40000000L;
  for (int phase = 0; phase < 8 && budget > 0; phase++) {
    s->input1->currentState = dirs[phase];
    int held = 0;
    while (held < 500000 && budget > 0) {
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
      held++; budget--;
      if (k == 0xC0 && pc == 0x8A6D) {
        uint8_t* r = s->ram;
        uint16_t sp = c->sp;
        uint16_t ra = (uint16_t)((r[sp + 1] | (r[sp + 2] << 8)) + 1);
        int vx = (int8_t)r[0x1D2E], vy = (int8_t)r[0x1D30];
        int diag = (vx != 0 && vy != 0);
        memcpy(work, r, 0x20000);
        CtPlayerCollide(work);
        long g = 8000;
        while (--g > 0 && !(s->cpu->k == 0xC0 && s->cpu->pc == ra)) { CtOracleStep(s); budget--; }
        if (g <= 0) { lost++; continue; }
        int mism = (work[0x1D2E] != s->ram[0x1D2E] || work[0x1D2F] != s->ram[0x1D2F]
                 || work[0x1D30] != s->ram[0x1D30] || work[0x1D31] != s->ram[0x1D31]);
        if (diag) { dTot++; if (!mism) dOk++; }
        else {
          cTot++;
          if (!mism) cOk++;
          else if (shown < 14) { shown++; printf("  CARDINAL mism vIn=(%d,%d): C $2E=%02X$2F=%02X $30=%02X$31=%02X  ora $2E=%02X$2F=%02X $30=%02X$31=%02X\n",
            vx, vy, work[0x1D2E], work[0x1D2F], work[0x1D30], work[0x1D31], s->ram[0x1D2E], s->ram[0x1D2F], s->ram[0x1D30], s->ram[0x1D31]); }
        }
        continue;
      }
      CtOracleStep(s);
    }
    for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  }
  printf("checkclamp: CtPlayerCollide vs oracle C0/8A6D -> cardinal %d/%d, diagonal %d/%d byte-exact (%d lost)\n",
         cOk, cTot, dOk, dTot, lost);
  CtOracleDestroy(s); free(rom);
  return (cOk != cTot || dOk != dTot) ? 1 : 0;
}

// --checkactor: CtCollisionActorBlock (C0/9923) in situ against the oracle's actor-proximity probe while
// walking. Hook 9923 entry, run the port on the snapshot, step the oracle to its RTS and compare the
// return with the oracle's carry (SEC = blocked).
static int runCheckActor(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static uint8_t work[0x20000];
  static const uint16_t dirs[8] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x60, 0xA0, 0x50 };
  int probes = 0, ok = 0, bad = 0, blk = 0, shown = 0, lost = 0;
  long budget = 40000000L;
  for (int phase = 0; phase < 8 && budget > 0; phase++) {
    s->input1->currentState = dirs[phase];
    int held = 0;
    while (held < 500000 && budget > 0) {
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
      held++; budget--;
      if (k == 0xC0 && pc == 0x9923) {
        uint8_t* r = s->ram;
        uint16_t sp = c->sp;
        uint16_t ra = (uint16_t)((r[sp + 1] | (r[sp + 2] << 8)) + 1);
        memcpy(work, r, 0x20000);
        int my = CtCollisionActorBlock(work);
        long g = 6000;
        while (--g > 0 && !(s->cpu->k == 0xC0 && s->cpu->pc == ra)) { CtOracleStep(s); budget--; }
        if (g <= 0) { lost++; continue; }
        int orc = s->cpu->c ? 1 : 0;
        probes++; if (orc) blk++;
        if (my == orc) ok++;
        else { bad++; if (shown < 12) { shown++; printf("  ACTOR mism: C=%d oracle=%d ($66=%02X%02X $68=%02X%02X $7F2000=%02X $019B=%02X)\n",
          my, orc, work[0x1D67], work[0x1D66], work[0x1D69], work[0x1D68], work[0x12000], work[0x019B]); } }
        continue;
      }
      CtOracleStep(s);
    }
    for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  }
  printf("checkactor: CtCollisionActorBlock vs oracle C0/9923 -> %d/%d byte-exact (%d probes, %d blocked, %d lost)\n",
         ok, probes, probes, blk, lost);
  CtOracleDestroy(s); free(rom);
  return (probes && ok != probes) ? 1 : 0;
}

// --checkcommit: CtCollisionCommit (C0/9C5C) in situ against the oracle's per-axis commit while walking.
// At each 9C5C entry (inputs $1D62/$1D64 base + $1D2E/$1D30 velocity + sign bytes set by the handler),
// snapshot the WRAM, run the port, step the oracle through 9C5C to its RTS, and diff the velocity
// accumulators ($1D2E/$2F/$30/$31), the player plane $0155, the player OBJ priority $0C00/$0C01[$0197],
// the conveyor seed $1D2A/$1D2B and $1D34. The 9CA1 trigger side-state is not compared.
static int runCheckCommit(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle
  static uint8_t work[0x20000];
  static const uint16_t dirs[8] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x60, 0xA0, 0x50 };
  int commits = 0, ok = 0, bad = 0, shown = 0, lost = 0;
  long budget = 40000000L;
  for (int phase = 0; phase < 8 && budget > 0; phase++) {
    s->input1->currentState = dirs[phase];
    int held = 0;
    while (held < 500000 && budget > 0) {
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
      held++; budget--;
      if (k == 0xC0 && pc == 0x9C5C) {
        uint8_t* r = s->ram;
        uint16_t sp = c->sp;
        uint16_t ra = (uint16_t)((r[sp + 1] | (r[sp + 2] << 8)) + 1);
        uint8_t px = r[0x0197];
        memcpy(work, r, 0x20000);
        CtCollisionCommit(work);
        long g = 4000;
        while (--g > 0 && !(s->cpu->k == 0xC0 && s->cpu->pc == ra)) { CtOracleStep(s); budget--; }
        if (g <= 0) { lost++; continue; }
        commits++;
        int cmp[10], A[10], B[10], n = 0;
        int addr[10] = { 0x1D2E, 0x1D2F, 0x1D30, 0x1D31, 0x0155, 0x0C00 + px, 0x0C01 + px, 0x1D2A, 0x1D2B, 0x1D34 };
        const char* nm[10] = { "2E", "2F", "30", "31", "0155", "0C00", "0C01", "2A", "2B", "34" };
        int mism = 0;
        for (int i = 0; i < 10; i++) { A[i] = work[addr[i]]; B[i] = s->ram[addr[i]]; cmp[i] = (A[i] != B[i]); if (cmp[i]) mism = 1; (void)n; }
        if (!mism) ok++;
        else { bad++; if (shown < 14) { shown++; printf("  COMMIT mism ($2E=%02X $30=%02X $62=%02X%02X $64=%02X%02X):",
          work[0x1D2E], work[0x1D30], work[0x1D63], work[0x1D62], work[0x1D65], work[0x1D64]);
          for (int i = 0; i < 10; i++) if (cmp[i]) printf(" $%s C=%02X ora=%02X", nm[i], A[i], B[i]);
          printf("\n"); } }
        continue;
      }
      CtOracleStep(s);
    }
    for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  }
  printf("checkcommit: CtCollisionCommit vs oracle C0/9C5C -> %d/%d byte-exact (%d commits, %d mismatch, %d lost)\n",
         ok, commits, commits, bad, lost);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --checksolidat: CtCollisionSolidAt (the probe core: prop fetch 9AA1 + shape 9AD3 + z-gate 9C37) in situ
// against the oracle's C0/8A9E player tile probe while walking. At each 8A9E entry (inputs $1D66-$1D69
// tentative pos + the live prop planes + $0155, set by the handler), snapshot the WRAM, run the port on it,
// step the oracle through 8A9E to its RTS and compare the solid verdict (port return vs oracle carry), the
// off-map flag (vs the oracle's A = 1/0) and the decoded property bytes ($1D58/$5A/$5C/$6A/$6C/$6E/$6F)
// for in-bounds cells.
static int runCheckSolidAt(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle
  static uint8_t work[0x20000];
  static const int OUT[7] = { 0x1D58, 0x1D5A, 0x1D5C, 0x1D6A, 0x1D6C, 0x1D6E, 0x1D6F };
  static const char* OUTN[7] = { "58", "5A", "5C", "6A", "6C", "6E", "6F" };
  static const uint16_t dirs[8] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x60, 0xA0, 0x50 };
  int probes = 0, okV = 0, badV = 0, okP = 0, badP = 0, off = 0, shown = 0, lost = 0;
  long budget = 40000000L;
  for (int phase = 0; phase < 8 && budget > 0; phase++) {
    s->input1->currentState = dirs[phase];
    int held = 0;
    while (held < 500000 && budget > 0) {
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
      held++; budget--;
      if (k == 0xC0 && pc == 0x8A9E) {
        uint8_t* r = s->ram;
        uint16_t sp = c->sp;
        uint16_t ra = (uint16_t)((r[sp + 1] | (r[sp + 2] << 8)) + 1);  // 8A9E's return addr (bank C0)
        memcpy(work, r, 0x20000);
        int myoff = 0, mysolid = CtCollisionSolidAt(work, &myoff);
        long g = 3000;                                                 // run the oracle out of 8A9E
        while (--g > 0 && !(s->cpu->k == 0xC0 && s->cpu->pc == ra)) { CtOracleStep(s); budget--; }
        if (g <= 0) { lost++; continue; }
        int orsolid = s->cpu->c ? 1 : 0;
        int oroff = ((s->cpu->a & 0xFF) == 1) ? 1 : 0;
        probes++; if (oroff) off++;
        if (mysolid == orsolid && myoff == oroff) okV++;
        else {
          badV++;
          if (shown < 12) { shown++; printf("  VERDICT mism: C solid=%d off=%d  oracle solid=%d off=%d  ($66=%02X%02X $68=%02X%02X)\n",
            mysolid, myoff, orsolid, oroff, work[0x1D67], work[0x1D66], work[0x1D69], work[0x1D68]); }
        }
        if (!oroff) {                                                  // in-bounds: compare decode outputs
          int pm = 0; for (int i = 0; i < 7; i++) if (work[OUT[i]] != s->ram[OUT[i]]) pm = 1;
          if (!pm) okP++;
          else { badP++; if (shown < 12) { shown++; printf("  PROP mism:");
            for (int i = 0; i < 7; i++) if (work[OUT[i]] != s->ram[OUT[i]]) printf(" $%s C=%02X ora=%02X", OUTN[i], work[OUT[i]], s->ram[OUT[i]]);
            printf("\n"); } }
        }
        continue;
      }
      CtOracleStep(s);
    }
    for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  }
  printf("checksolidat: CtCollisionSolidAt vs oracle C0/8A9E -> verdict %d/%d, props %d/%d byte-exact (%d probes, %d off-map, %d lost)\n",
         okV, okV + badV, okP, okP + badP, probes, off, lost);
  CtOracleDestroy(s); free(rom);
  return (badV || badP) ? 1 : 0;
}

// Investigation: per-opcode watch of one NPC's pos-X bytes ($1800+idx / $1801+idx) during the stall frame
// (a tile-boundary crossing), to find which routine skips or reverts the AAFD integrate. Prints the writer
// PC each time the position changes, across the target frame.
static int runWatchNpcPos(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  const int idx = 0x12, lo = 0x1800 + idx, hi = 0x1801 + idx;
  static const uint16_t dirs[4] = { 0x10, 0x80, 0x20, 0x40 };
  for (int f = 0; f < 270; f++) { s->input1->currentState = dirs[(f / 12) % 4]; CtOracleRunFrame(s); }
  printf("watchnpcpos: idx %02X pos pre-f270 = %02X%02X. writers during f270:\n", idx, s->ram[hi], s->ram[lo]);
  s->input1->currentState = dirs[(270 / 12) % 4];
  uint8_t pl = s->ram[lo], ph = s->ram[hi];
  int shown = 0, c4 = 0;
  for (long op = 0; op < 2000000L; op++) {
    const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
    if (k == 0xC0 && pc == 0x00C4) { if (++c4 == 2) { printf("  -- end of frame 270 (2nd C0/00C4) after %ld ops --\n", op); break; } }
    CtOracleStep(s);
    if (s->ram[lo] != pl || s->ram[hi] != ph) {
      if (shown < 40) { shown++; printf("  pos %02X%02X -> %02X%02X  @ %02X/%04X\n", ph, pl, s->ram[hi], s->ram[lo], k, pc); }
      pl = s->ram[lo]; ph = s->ram[hi];
    }
  }
  printf("  pos post-f270 = %02X%02X\n", s->ram[hi], s->ram[lo]);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// Investigation: dump the oracle's per-frame chain for one NPC (idx) around tile crossings, to find why it
// skips a position integrate on the crossing frame (a --portrun residual). Mirrors --portrun's drive
// (ctDriveScript + the 12-frame direction cycle). Prints pos X, deltaX (integrated this frame), velocity,
// counter $1A01, IP $1180 + opcode, state $1100/$1B80 and the move-counter source $1000.
static int runTraceNpc(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  const int idx = 0x12;                                  // hex -- the diverging mover in --portrun
  static const uint16_t dirs[4] = { 0x10, 0x80, 0x20, 0x40 };
  int prevX = s->ram[0x1800 + idx] | (s->ram[0x1801 + idx] << 8);
  int prevC = s->ram[0x1A01 + idx];
  printf("tracenpc: oracle idx%d chain (frames 264-305):\n", idx);
  printf("  f   dir| posX  dX  velX cnt(prev) | IP   op | st 1B80 1000 | tileX\n");
  for (int f = 0; f < 360; f++) {
    s->input1->currentState = dirs[(f / 12) % 4];
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    int X = r[0x1800 + idx] | (r[0x1801 + idx] << 8);
    int cnt = r[0x1A01 + idx];
    int ip = r[0x1180 + idx] | (r[0x1181 + idx] << 8);
    int op = (0x12001 + ip < 0x20000) ? r[0x12001 + ip] : 0;
    if (f >= 264 && f <= 305)
      printf("  %3d %02X | %04X %+3d %+4d  %02X(%02X)   | %04X %02X | %02X %02X   %02X | %02X\n",
             f, dirs[(f / 12) % 4], X, X - prevX, (int8_t)r[0x1900 + idx], cnt, prevC,
             ip, op, r[0x1100 + idx], r[0x1B80 + idx], r[0x1000 + idx], r[0x1801 + idx]);
    if (f == 270) {                                       // find the real movers at this frame
      printf("  -- f270 placed actors (idx pos st cnt vel ip op): --\n");
      for (int j = 0; j < 0x80; j += 2) {
        int jx = r[0x1800 + j] | (r[0x1801 + j] << 8);
        if (r[0x1801 + j] == 0xFF) continue;             // FFxx = unplaced
        int jip = r[0x1180 + j] | (r[0x1181 + j] << 8);
        printf("     %02X (%04X,%04X) st%02X cnt%02X vel%+d ip%04X op%02X\n", j, jx,
               r[0x1880 + j] | (r[0x1881 + j] << 8), r[0x1100 + j], r[0x1A01 + j],
               (int8_t)r[0x1900 + j], jip, (0x12001 + jip < 0x20000) ? r[0x12001 + jip] : 0);
      }
    }
    prevX = X; prevC = cnt;
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --hookpc <HEX> --from STATE [--input S] [--frames N] [--hookwatch HEX] (docs/DEBUG_SURFACE.md): steps the
// oracle one opcode at a time and records each frame's visits to PC <HEX> with $016D (the object index). It
// answers "was this routine reached for object X", which WRAM probing cannot (C0/A88D writes $0F00,X only on
// an edge, so an already-active object leaves no write).
static int runHookPc(const char* romPath, const char* statePath, int hookPc, int watchAddr,
              const char* inputScript, int frames) {
  if (!statePath) { printf("FAIL: --hookpc needs --from <savestate>\n"); return 2; }
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  // A hook above $FFFF carries its bank (`--hookpc 7E5BEA` hooks WRAM, e.g. the $C3 title overlay that runs
  // from $7E:3000, disasm/notes/title_intro.md); a 16-bit one is bank $C0. Each visit also reports A/X/Y.
  int hookBank = (hookPc > 0xFFFF) ? ((hookPc >> 16) & 0xFF) : 0xC0;
  uint16_t hookOff = (uint16_t)(hookPc & 0xFFFF);
  printf("hookpc: %02X/%04X over %d frames from %s\n", hookBank, hookOff, frames, statePath);
  CtBtnScript bs = { inputScript ? inputScript : "" };
  uint16_t btn = 0; int hold = 0;
  // CT_HOOK_CYCLES=1: each frame's master cycles split into buckets (snes.c g_cycTagCycles) and the interrupts
  // taken. An interrupt starts when intWanted is set before an opcode and ends when SP climbs back past its
  // entry (the RTI), so the NMI bucket holds the whole handler wherever it runs (the vector is in WRAM $0500).
  extern int g_cycTag; extern long g_cycTagCycles[8];
  int cycSplit = getenv("CT_HOOK_CYCLES") ? atoi(getenv("CT_HOOK_CYCLES")) : 0; int inInt = 0; uint16_t intSp = 0;
  // CT_HOOK_CYCLES=2 CT_HOOK_CYCFRAME=N: frame N's interrupt PC histogram, the cycle distances between hook
  // visits (the mode is the undisturbed per-visit cost) and the HDMA channel setup.
  int cycFrame = getenv("CT_HOOK_CYCFRAME") ? atoi(getenv("CT_HOOK_CYCFRAME")) : -1;
  int pollHist = getenv("CT_HOOK_POLLHIST") != NULL; static long pHist[65]; long pSince = 0;
  enum { HN = 16384 };
  static uint32_t hKey[HN]; static long hCyc[HN]; static int hCnt[HN];
  static long dKey[512]; static int dCnt[512]; int dN = 0;
  long nmiCyc = 0, irqCyc = 0; int curIsNmi = 0;
  // CT_HOOK_STALL=<F>:<N>: stall the CPU N master cycles (N even) at the start of frame F, as under a DMA.
  int stallF = -1, stallN = 0;
  { const char* e = getenv("CT_HOOK_STALL"); if (e) { stallF = atoi(e); const char* q = strchr(e, ':'); stallN = q ? atoi(q + 1) : 0; } }
  for (int f = 0; f < frames; f++) {
    if (f == stallF && stallN > 0) { snes_runCycles(s, stallN & ~1); printf("hookpc: stalled %d master cycles at frame %d\n", stallN & ~1, f); }
    if (inputScript && *inputScript && hold == 0) { if (!ctBtnNext(&bs, &btn, &hold)) { btn = 0; hold = frames; } }
    s->input1->currentState = btn; if (hold > 0) hold--;
    uint32_t fr = s->frames;
    long cyc0[8]; memcpy(cyc0, g_cycTagCycles, sizeof cyc0); int ints = 0;
    int idxs[64], vps[64], hps[64], n = 0, hit = 0; long guard = 8000000;
    int ra[64], rx[64], ry[64];
    int rw[64];                       // --hookwatch, sampled at the hook (16-bit LE)
    while (s->frames == fr && --guard > 0) {
      if (s->cpu->k == hookBank && s->cpu->pc == hookOff) { hit++;
        // CT_HOOK_DUMPWRAM=<path>: the 128 KB WRAM at the hook's first visit; CT_HOOK_DUMPWRAM_AT=<n> (alias _NTH):
        // at the n-th visit (1-based).
        { static int dumped, visits; const char* dp = getenv("CT_HOOK_DUMPWRAM");
          const char* at = getenv("CT_HOOK_DUMPWRAM_AT"); if (!at) at = getenv("CT_HOOK_DUMPWRAM_NTH");
          int want = (at && atoi(at) > 0) ? atoi(at) : 1;
          if (dp && !dumped && ++visits == want) { FILE* df = fopen(dp, "wb"); if (df) { fwrite(s->ram, 1, 0x20000, df); fclose(df); }
                               dumped = 1; printf("hookpc: WRAM at visit %d (frame %u) -> %s\n", want, fr, dp); } }
        if (n < 64) { idxs[n] = s->ram[0x016D]; vps[n] = s->vPos; hps[n] = s->hPos;
                      ra[n] = s->cpu->a; rx[n] = s->cpu->x; ry[n] = s->cpu->y;
                      rw[n] = (watchAddr >= 0) ? (s->ram[watchAddr & 0x1FFFF] |
                               (s->ram[(watchAddr + 1) & 0x1FFFF] << 8)) : 0; n++; } }
      if (cycSplit) {
        if (!inInt && s->cpu->intWanted && !s->cpu->waiting && !s->cpu->stopped) { inInt = 1; intSp = s->cpu->sp; ints++; curIsNmi = s->cpu->nmiWanted; }
        g_cycTag = inInt ? 1 : (s->cpu->k == 0xC7 && (s->cpu->pc == 0x09E0 || s->cpu->pc == 0x09E3)) ? 5 : 0;
      }
      // CT_HOOK_DUMPCALLS=<prefix> + CT_HOOK_DUMPEXIT=<hexpc>[,...]: each call's WRAM pair, <prefix>_<n>_in.wram at the
      // hook and _out.wram at the first exit PC after it. A call during which the CPU left the hook's bank (an
      // interrupt) writes _int.wram instead. _FROM=<f>: from frame f on; _MAX=<n>: the cap (default 256).
      { static const char* cp; static int init, armed, intr, ncall, from, cap = 256; static uint32_t ex[8]; static int nex;
        if (!init) { init = 1; cp = getenv("CT_HOOK_DUMPCALLS"); const char* e = getenv("CT_HOOK_DUMPEXIT");
                     if (getenv("CT_HOOK_DUMPCALLS_FROM")) from = atoi(getenv("CT_HOOK_DUMPCALLS_FROM"));
                     if (getenv("CT_HOOK_DUMPCALLS_MAX")) cap = atoi(getenv("CT_HOOK_DUMPCALLS_MAX"));
                     while (e && *e && nex < 8) { ex[nex++] = (uint32_t)strtoul(e, (char**)&e, 16); if (*e == ',') e++; } }
        if (cp && ncall < cap && f >= from) {
          uint32_t pcn = ((uint32_t)s->cpu->k << 16) | s->cpu->pc; char fn[1024];
          if (armed) {
            if (s->cpu->k != hookBank) intr = 1;
            for (int q = 0; q < nex; q++) if (pcn == ex[q]) {
              snprintf(fn, sizeof fn, "%s_%d_%s.wram", cp, ncall, intr ? "int" : "out");
              FILE* df = fopen(fn, "wb"); if (df) { fwrite(s->ram, 1, 0x20000, df); fclose(df); }
              printf("hookpc: call %d (frame %u) exit %06X%s\n", ncall, fr, pcn, intr ? " interrupted" : "");
              armed = 0; ncall++; break; }
          }
          if (!armed && s->cpu->k == hookBank && s->cpu->pc == hookOff && !s->cpu->intWanted) {
            snprintf(fn, sizeof fn, "%s_%d_in.wram", cp, ncall);
            FILE* df = fopen(fn, "wb"); if (df) { fwrite(s->ram, 1, 0x20000, df); fclose(df); }
            armed = 1; intr = 0;
          }
        } }
      int detail = (cycSplit >= 2 && f == cycFrame);
      uint32_t pcKey = ((uint32_t)s->cpu->k << 16) | s->cpu->pc; uint64_t cyc0 = s->cycles; int wasInt = inInt;
      if (pollHist && s->cpu->k == 0xC7) { if (s->cpu->pc == 0x09E0) pSince++; else if (s->cpu->pc == 0x09E5) { long k = pSince - 1; if (k < 0) k = 0; pHist[k > 64 ? 64 : k]++; pSince = 0; } }
      CtOracleStep(s);
      if (detail) {
        long dc = (long)(s->cycles - cyc0);
        if (wasInt) { if (curIsNmi) nmiCyc += dc; else irqCyc += dc;
          uint32_t hh = (pcKey * 2654435761u) >> 18; while (hCnt[hh & (HN - 1)] && hKey[hh & (HN - 1)] != pcKey) hh++;
          hh &= (HN - 1); hKey[hh] = pcKey; hCyc[hh] += dc; hCnt[hh]++; }
        if (pcKey == (((uint32_t)hookBank << 16) | hookOff)) {
          static uint64_t lastVisit; if (lastVisit && n > 1) { long dd = (long)(cyc0 - lastVisit); int q;
            for (q = 0; q < dN; q++) if (dKey[q] == dd) break;
            if (q == dN && dN < 512) { dKey[dN] = dd; dCnt[dN] = 0; dN++; } if (q < 512) dCnt[q]++; }
          lastVisit = cyc0; }
      }
      if (cycSplit && inInt && s->cpu->sp >= intSp) inInt = 0;
    }
    if (cycSplit) {
      long d[8]; long tot = 0; for (int k = 0; k < 8; k++) { d[k] = g_cycTagCycles[k] - cyc0[k]; tot += d[k]; }
      printf("  f%-4d cycles=%ld main=%ld poll=%ld nmi=%ld dma=%ld hdma=%ld refresh=%ld ints=%d visits=%d\n",
             f, tot, d[0], d[5], d[1], d[2], d[3], d[4], ints, hit);
      if (cycSplit >= 2 && f == cycFrame) {
        printf("    interrupt CPU cycles: nmi=%ld irq=%ld\n", nmiCyc, irqCyc);
        int full = getenv("CT_HOOK_CYCFULL") != NULL;
        printf("    timers: vTimer=%d hTimer=%d vIrq=%d hIrq=%d nmiEnabled=%d\n", s->vTimer, s->hTimer, s->vIrqEnabled, s->hIrqEnabled, s->nmiEnabled);
        for (int rank = 0; rank < (full ? HN : 48); rank++) { int best = -1;
          for (int k = 0; k < HN; k++) if (hCnt[k] && (best < 0 || (full ? hKey[k] < hKey[best] : hCyc[k] > hCyc[best]))) best = k;
          if (best < 0) break;
          printf("    %02X/%04X %6ld cyc %4d x\n", hKey[best] >> 16, hKey[best] & 0xFFFF, hCyc[best], hCnt[best]);
          hCnt[best] = 0; }
        printf("    visit-to-visit cycle distances:");
        for (int pass = 0; pass < 24; pass++) { int best = -1;
          for (int q = 0; q < dN; q++) if (dCnt[q] && (best < 0 || dCnt[q] > dCnt[best])) best = q;
          if (best < 0) break; printf(" %ldx%d", dKey[best], dCnt[best]); dCnt[best] = 0; }
        printf("\n    hdma channels:");
        for (int c = 0; c < 8; c++) if (s->dma->channel[c].hdmaActive)
          printf(" ch%d{mode %d%s B=$21%02X tab=%02X:%04X}", c, s->dma->channel[c].mode, s->dma->channel[c].indirect ? " ind" : "",
                 s->dma->channel[c].bAdr, s->dma->channel[c].aBank, s->dma->channel[c].aAdr);
        printf("\n");
      }
    }
    // The PC at the frame boundary, so "visits=0" tells a skipped routine from an engine in another loop.
    printf("  f%-4d visits=%-3d end=%02X/%04X", f, hit, s->cpu->k, s->cpu->pc);
    if (watchAddr >= 0) { printf(" [%05X]=", watchAddr);
      // Sampled at the hook: a scratch cell (e.g. the $C3 overlay's $F0-$F7) is overwritten later in the frame.
      for (int k = 0; k < n && k < 8; k++) printf("%s%04X", k ? "," : "", rw[k]); }
    printf("  $6D:");
    for (int k = 0; k < n; k++) printf(" %02X", idxs[k]);
    // The raster position at each visit: vPos is the PPU's scanline, what C0/CA85-CA9B builds from two $213D reads.
    printf("  A/X/Y:");
    for (int k = 0; k < n && k < 8; k++) printf(" %04X/%04X/%04X", ra[k] & 0xFFFF, rx[k] & 0xFFFF, ry[k] & 0xFFFF);
    printf("  vPos:");
    for (int k = 0; k < n; k++) printf(" %d%s", vps[k], (k && vps[k] >= vps[k-1]) ? "" : "*");
    printf("  hPos:");                    // the H counter (dots) at the visit: with vPos, what $213C/$213D read there
    for (int k = 0; k < n; k++) printf(" %d", hps[k]);
    printf("\n");
  }
  if (pollHist) { long tot = 0, n = 0; printf("pollhist (extra $2140 polls per token echo):");
    for (int k = 0; k <= 64; k++) if (pHist[k]) { printf(" %d:%ld", k, pHist[k]); tot += (long)k * pHist[k]; n += pHist[k]; }
    printf("  | mean %.2f over %ld tokens\n", n ? (double)tot / n : 0.0, n); }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --seqppucmp <state> <frames>: the sequence picture through the vendored PPU (src/seq_ppu.c) against the oracle's
// frame. When the oracle leaves vblank (the NMI's register writes done; only HDMA changes them after), its PPU
// and DMA setup are copied into a CtSeqPpu and the frame is drawn with the port's HDMA walk over the oracle's
// WRAM; the oracle then runs to its next vblank and the line buffers are compared (main and sub pixel).
// Note: snes.c toggles evenFrame as it clears inVblank and CtSeqPpuFrame toggles it again, so the copy's flag
// is flipped back first.
#include "seq_ppu.h"
static uint8_t seqPpuCmpRead(void* ctx, uint32_t adr) {
  Snes* s = (Snes*)ctx;
  uint8_t bank = (uint8_t)(adr >> 16);
  if (bank == 0x7E || bank == 0x7F) return s->ram[((bank & 1) << 16) | (adr & 0xFFFF)];
  return snes_read(s, adr);
}
static int runSeqPpuCmp(const char* romPath, const char* statePath, int frames) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  CtSeqPpu* sp = CtSeqPpuCreate();
  if (!sp) { CtOracleDestroy(s); free(rom); return 3; }
  long totalBad = 0; int badFrames = 0, first = -1;
  for (int k = 0; k < frames; k++) {
    while (s->inVblank) cpu_runOpcode(s->cpu);
    Ppu* dst = CtSeqPpuCore(sp); Snes* keep = dst->snes;
    memcpy(dst, s->ppu, sizeof(Ppu)); dst->snes = keep;
    dst->evenFrame = !dst->evenFrame;
    CtSeqPpuHdma ch[8]; uint8_t en = 0;
    for (int i = 0; i < 8; i++) {
      DmaChannel* c = &s->dma->channel[i];
      ch[i].dmap = (uint8_t)((c->indirect ? 0x40 : 0) | (c->mode & 7));
      ch[i].bAdr = c->bAdr; ch[i].aAdr = c->aAdr; ch[i].aBank = c->aBank; ch[i].indBank = c->indBank;
      if (c->hdmaActive) en |= (uint8_t)(1 << i);
    }
    // SEQPPUCMP_LATE=1: draw with the WRAM as the frame ends, the other bound of what HDMA can have read.
    int late = getenv("SEQPPUCMP_LATE") != NULL;
    if (!late) CtSeqPpuFrame(sp, ch, en, seqPpuCmpRead, s, NULL);
    uint32_t fr = s->frames;
    int wlog = k == 0 && getenv("SEQPPUCMP_WRITES");
    if (wlog) { CtOracleInstallWriteHook(s); CtWriteLogStart(); }
    while (!s->inVblank && fr == s->frames) cpu_runOpcode(s->cpu);
    if (wlog) { CtWriteLogStop(); const CtWrite* lg = CtWriteLogData(); int ln = CtWriteLogCount(), m7w = 0;
      for (int i = 0; i < ln; i++) { uint16_t a16 = (uint16_t)lg[i].adr; if ((lg[i].adr >> 16) < 0x40 && a16 >= 0x2100 && a16 < 0x2140) {
        if (m7w++ < 24) printf("seqppucmp: frame 0 CPU write $%04X = %02X by %02X/%04X\n", a16, lg[i].val, lg[i].bank, lg[i].pc); } }
      printf("seqppucmp: frame 0 CPU writes into $2100-$213F during the visible frame: %d\n", m7w);
      int tw = 0; uint16_t lo = 0xFFFF, hi = 0; uint8_t pb = 0; uint16_t ppc = 0;
      for (int i = 0; i < ln; i++) {
        uint32_t ad = lg[i].adr; uint8_t bk = (uint8_t)(ad >> 16);
        if ((bk == 0x7E || (bk < 0x40 && (uint16_t)ad < 0x2000)) && (uint16_t)ad >= 0xF000) {
          tw++; if ((uint16_t)ad < lo) lo = (uint16_t)ad; if ((uint16_t)ad > hi) hi = (uint16_t)ad; pb = lg[i].bank; ppc = lg[i].pc; } }
      printf("seqppucmp: frame 0 CPU writes into $7E:F000-FFFF during the visible frame: %d ($%04X..$%04X, last by %02X/%04X)\n",
             tw, lo, hi, pb, ppc); }
    if (late) CtSeqPpuFrame(sp, ch, en, seqPpuCmpRead, s, NULL);
    int bad = 0;
    for (int y = 0; y < 224; y++) {
      const uint8_t* a = CtSeqPpuLine(sp, y);
      const uint8_t* b = &s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048];
      int lb = 0; for (int x = 0; x < 256; x++) if (memcmp(a + x * 8, b + x * 8, 8)) { bad++; lb++; }
      if (lb && k == 0 && getenv("SEQPPUCMP_LINES")) printf("seqppucmp: frame 0 line %d: %d px differ\n", y + 1, lb);
    }
    if (bad) { badFrames++; totalBad += bad; if (first < 0) first = k; }
    if (getenv("SEQPPUCMP_VERBOSE")) printf("seqppucmp: frame %d -> %d / 57344 pixels differ\n", k, bad);
  }
  printf("seqppucmp: %d frame(s) from %s -> %d differ (%ld pixels)%s\n", frames, statePath, badFrames, totalBad,
         first >= 0 ? "" : " -- the vendored PPU + the port's HDMA walk reproduce the cartridge's picture");
  if (first >= 0) printf("seqppucmp: first differing frame %d\n", first);
  CtSeqPpuFree(sp); CtOracleDestroy(s); free(rom);
  return 0;
}

// --seqpiccmp <state> <frames>: the native sequence picture (src/seq_pic.c) against the oracle's frame. At the
// instant --seqppucmp uses, the oracle's PPU state is turned back into register bytes, VRAM / CGRAM / OAM are
// copied, the frame is drawn natively over the oracle's WRAM, and the pictures are compared pixel for pixel.
#include "seq_pic.h"
#include "scene_art.h"
static void seqPicFromPpu(CtSeqPic* q, const Ppu* u) {
  CtSeqPicReset(q);
  memcpy(q->vram, u->vram, sizeof q->vram); memcpy(q->cgram, u->cgram, sizeof q->cgram);
  memcpy(q->oam, u->oam, sizeof q->oam); memcpy(q->highOam, u->highOam, sizeof q->highOam);
  uint8_t* r = q->r;
  r[0x00] = (uint8_t)((u->forcedBlank ? 0x80 : 0) | (u->brightness & 0x0F));
  r[0x01] = (uint8_t)((u->objSize << 5) | ((u->objTileAdr1 >> 13) & 7) | ((((u->objTileAdr2 - u->objTileAdr1) >> 9) - 8) & 0x18));
  r[0x02] = u->oamAdr; r[0x03] = (uint8_t)(u->objPriority ? 0x80 : 0);
  r[0x05] = (uint8_t)(u->mode | (u->bg3priority ? 8 : 0));
  for (int i = 0; i < 4; i++) {
    if (u->bgLayer[i].bigTiles) r[0x05] |= (uint8_t)(0x10 << i);
    if (u->bgLayer[i].mosaicEnabled) r[0x06] |= (uint8_t)(1 << i);
    r[0x07 + i] = (uint8_t)((u->bgLayer[i].tilemapAdr >> 8) | (u->bgLayer[i].tilemapWider ? 1 : 0) | (u->bgLayer[i].tilemapHigher ? 2 : 0));
    q->hofs[i] = u->bgLayer[i].hScroll; q->vofs[i] = u->bgLayer[i].vScroll;
  }
  r[0x06] |= (uint8_t)((u->mosaicSize - 1) << 4); q->mosaicStart = u->mosaicStartLine;
  r[0x0B] = (uint8_t)((u->bgLayer[0].tileAdr >> 12) | ((u->bgLayer[1].tileAdr >> 12) << 4));
  r[0x0C] = (uint8_t)((u->bgLayer[2].tileAdr >> 12) | ((u->bgLayer[3].tileAdr >> 12) << 4));
  q->scrollPrev = u->scrollPrev; q->scrollPrev2 = u->scrollPrev2;
  for (int i = 0; i < 8; i++) q->m7[i] = u->m7matrix[i];
  q->m7prev = u->m7prev;
  r[0x1A] = (uint8_t)((u->m7largeField ? 0x80 : 0) | (u->m7charFill ? 0x40 : 0) | (u->m7yFlip ? 2 : 0) | (u->m7xFlip ? 1 : 0));
  for (int i = 0; i < 6; i++) {
    const WindowLayer* w = &u->windowLayer[i];
    uint8_t n = (uint8_t)((w->window1inversed ? 1 : 0) | (w->window1enabled ? 2 : 0) | (w->window2inversed ? 4 : 0) | (w->window2enabled ? 8 : 0));
    r[0x23 + i / 2] |= (uint8_t)(n << ((i & 1) * 4));
    if (i < 4) r[0x2A] |= (uint8_t)((w->maskLogic & 3) << (i * 2)); else r[0x2B] |= (uint8_t)((w->maskLogic & 3) << ((i - 4) * 2));
  }
  r[0x26] = u->window1left; r[0x27] = u->window1right; r[0x28] = u->window2left; r[0x29] = u->window2right;
  for (int i = 0; i < 5; i++) {
    if (u->layer[i].mainScreenEnabled) r[0x2C] |= (uint8_t)(1 << i);
    if (u->layer[i].subScreenEnabled) r[0x2D] |= (uint8_t)(1 << i);
    if (u->layer[i].mainScreenWindowed) r[0x2E] |= (uint8_t)(1 << i);
    if (u->layer[i].subScreenWindowed) r[0x2F] |= (uint8_t)(1 << i);
  }
  r[0x30] = (uint8_t)((u->clipMode << 6) | (u->preventMathMode << 4) | (u->addSubscreen ? 2 : 0) | (u->directColor ? 1 : 0));
  r[0x31] = (uint8_t)((u->subtractColor ? 0x80 : 0) | (u->halfColor ? 0x40 : 0));
  for (int i = 0; i < 6; i++) if (u->mathEnabled[i]) r[0x31] |= (uint8_t)(1 << i);
  q->fix[0] = u->fixedColorR; q->fix[1] = u->fixedColorG; q->fix[2] = u->fixedColorB;
  r[0x33] = (uint8_t)((u->m7extBg ? 0x40 : 0) | (u->pseudoHires ? 8 : 0) | (u->overscan ? 4 : 0) | (u->objInterlace ? 2 : 0) | (u->interlace ? 1 : 0));
}
static int runSeqPicCmp(const char* romPath, const char* statePath, int frames) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  static CtSeqPic q;
  static uint8_t rgb[256 * 224 * 3];
  long totalBad = 0; int badFrames = 0, first = -1;
  for (int k = 0; k < frames; k++) {
    while (s->inVblank) cpu_runOpcode(s->cpu);
    seqPicFromPpu(&q, s->ppu);
    CtSeqPicHdma ch[8]; uint8_t en = 0;
    for (int i = 0; i < 8; i++) {
      DmaChannel* c = &s->dma->channel[i];
      ch[i].dmap = (uint8_t)((c->indirect ? 0x40 : 0) | (c->mode & 7));
      ch[i].bAdr = c->bAdr; ch[i].aAdr = c->aAdr; ch[i].aBank = c->aBank; ch[i].indBank = c->indBank;
      if (c->hdmaActive) en |= (uint8_t)(1 << i);
    }
    int late = getenv("SEQPICCMP_LATE") != NULL;                      // (the tables as the frame ends: see --seqppucmp)
    if (!late) CtSeqPicFrame(&q, ch, en, seqPpuCmpRead, s, rgb);
    uint32_t fr = s->frames;
    while (!s->inVblank && fr == s->frames) cpu_runOpcode(s->cpu);
    if (late) CtSeqPicFrame(&q, ch, en, seqPpuCmpRead, s, rgb);
    int bad = 0;
    for (int y = 0; y < 224; y++) {
      const uint8_t* b = &s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048];
      int lb = 0;
      for (int x = 0; x < 256; x++) {
        const uint8_t* o = b + x * 8 + 4; const uint8_t* m = rgb + (y * 256 + x) * 3;   // the main pixel, B G R (+1 format)
        if (o[s->ppu->pixelOutputFormat + 2] != m[0] || o[s->ppu->pixelOutputFormat + 1] != m[1] || o[s->ppu->pixelOutputFormat + 0] != m[2]) { bad++; lb++; }
      }
      if (lb && k == 0 && getenv("SEQPICCMP_LINES")) printf("seqpiccmp: frame 0 line %d: %d px differ\n", y + 1, lb);
    }
    if (bad) { badFrames++; totalBad += bad; if (first < 0) first = k; }
    if (getenv("SEQPICCMP_VERBOSE")) printf("seqpiccmp: frame %d -> %d / 57344 pixels differ\n", k, bad);
  }
  printf("seqpiccmp: %d frame(s) from %s -> %d differ (%ld pixels)%s\n", frames, statePath, badFrames, totalBad,
         first >= 0 ? "" : " -- the native compositor reproduces the cartridge's picture");
  if (first >= 0) printf("seqpiccmp: first differing frame %d\n", first);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --racepiccmp <state> <btnscript> <handoff> <operand> <frames>: a native $C3 stage and its picture (e.g. the race,
// src/seq_racepic.c) in lockstep with the oracle. The oracle runs the drive to the hand-off frame, where its WRAM opens
// the native stage, and on until the stage's setup makes its NMI ($0008 = 1 at a frame's end). From there each native
// NMI is laid against the oracle's next: as the oracle leaves vblank, VRAM / CGRAM / OAM, the display registers and the
// HDMA channels are compared, then both pictures pixel for pixel. The native stage reads the oracle's pad from its $02.
#include "seq_racepic.h"
#include "seq_entry3.h"
#include "seq_entry4.h"
#include "seq_entry7.h"
#include "seq_entry6.h"
#include "seq_entry5.h"
#include "seq_entry5pic.h"
#include "seq_ending.h"
// Entry 5's warp, pass by pass. Its main loop ($7E:3023 `JSR $7441`) never waits, so the cartridge's passes end where its
// CPU's speed puts them and the port's one-pass-a-frame is not the cartridge's pace: the maps are compared pass for pass
// instead. At each pass's first instruction the cartridge's WRAM is copied and the port's renderer run on the copy; at the
// pass's `INC $3B` (7E:74DA) the two maps $1400-$1ABF are compared.
static int g_rpc5On, g_rpc5Armed; static long g_rpc5Pass, g_rpc5Bad; static uint8_t g_rpc5W[0x20000];
// C3/02EB `CMP $2137` reads the open bus, the operand's last byte 21 -- unless an HDMA transfer lands between the operand's
// fetch and the read, which only the oracle's real-time CPU can make happen here (the stage's main loop never waits, so the
// oracle runs it unheld). Such a call is counted, and the frame's RNG ($0386, $4D) is the cartridge's on both sides after it.
static int g_rpc5Bus, g_rpc5BusN; static uint8_t g_rpc5Map[0x800], g_rpc5Cnt[2];
static void rpc5Op(Snes* s) {
  if (s->cpu->k == 0xC3 && s->cpu->pc == 0x02EE && (s->cpu->c ? 1 : 0) != ((s->cpu->a & 0xFF) >= 0x21)) { g_rpc5Bus = 1; g_rpc5BusN++; }
  if (s->cpu->k != 0x7E) return;
  if (s->cpu->pc == 0x783C) { memcpy(g_rpc5Map, s->ram + 0x1400, 0x800); g_rpc5Cnt[0] = s->ram[0x3B]; g_rpc5Cnt[1] = s->ram[0x3C]; }
  if (s->cpu->pc == 0x7441) { memcpy(g_rpc5W, s->ram, sizeof g_rpc5W); CtEntry5PicRender(g_rpc5W); g_rpc5Armed = 1; }
  else if (s->cpu->pc == 0x74DA && g_rpc5Armed) {
    g_rpc5Armed = 0; g_rpc5Pass++;
    int bad = 0, first = -1;
    for (int i = 0x1400; i < 0x1AC0; i++) if (s->ram[i] != g_rpc5W[i]) { bad++; if (first < 0) first = i; }
    if (bad) { if (++g_rpc5Bad <= 4) printf("racepiccmp: entry 5's warp, pass %ld: %d bytes of the map differ, the first at $%04X (cart %02X port %02X)\n",
                                            g_rpc5Pass, bad, first, s->ram[first], g_rpc5W[first]); }
  }
}
static int rpc5InMain(const Snes* s) {   // the main loop's own code: the NMI (C3, the tasks) has returned
  return s->cpu->k == 0x7E && ((s->cpu->pc >= 0x7441 && s->cpu->pc <= 0x74DC) || (s->cpu->pc >= 0x3023 && s->cpu->pc <= 0x302A));
}
// The stage by its operand: entries 3, 4, 7, 6, 5, the ending, or the race (the seq_*.c stages and their *pic.c).
static int rpcOpen(uint8_t* w, uint8_t op, const CtRaceIo* io) {
  return CtEntry3StageHas(op) ? CtEntry3StageOpen(w, op, io) : CtEntry4StageHas(op) ? CtEntry4StageOpen(w, op, io)
       : CtEntry7StageHas(op) ? CtEntry7StageOpen(w, op, io) : CtEntry6StageHas(op) ? CtEntry6StageOpen(w, op, io)
       : CtEntry5StageHas(op) ? CtEntry5StageOpen(w, op, io)
       : CtEndingStageHas(op) ? CtEndingStageOpen(w, op, io) : CtRaceStageOpen(w, op, io); }
static int rpcFrame(uint8_t* w, uint8_t op, uint16_t joy, const CtRaceIo* io) {
  return CtEntry3StageHas(op) ? CtEntry3StageFrame(w, joy, io) : CtEntry4StageHas(op) ? CtEntry4StageFrame(w, joy, io)
       : CtEntry7StageHas(op) ? CtEntry7StageFrame(w, joy, io) : CtEntry6StageHas(op) ? CtEntry6StageFrame(w, joy, io)
       : CtEntry5StageHas(op) ? CtEntry5StageFrame(w, joy, io)
       : CtEndingStageHas(op) ? CtEndingStageFrame(w, joy, io) : CtRaceStageFrame(w, joy, io); }
static void racepicPost(void* c) { ((uint8_t*)c)[0x1E00] = 0; }
// A script's `F5` reads the SPC's output ports: here the oracle's own (the cartridge's marker on its frame).
static Snes* g_rpcSnes;
static uint8_t racepicPort(void* c, int n) { (void)c; return g_rpcSnes ? g_rpcSnes->apu->outPorts[n & 3] : 0; }
// The field bit (`$213F` bit 7, STAT78) as the oracle's NMI k read it. The port's frame k runs after the oracle has left
// that vblank and ppu_handleFrameStart has toggled the field, so it is the other value.
static int racepicField(void* c) { (void)c; return g_rpcSnes && !g_rpcSnes->ppu->evenFrame ? 1 : 0; }
// RACEPICCMP_PCLOG=<hex 24-bit PC>: the oracle's A / X / Y / carry each time it is about to run that instruction.
static void rpcOp(Snes* s, int k) {
  static long pc = -2; if (pc == -2) { const char* e = getenv("RACEPICCMP_PCLOG"); pc = e ? strtol(e, NULL, 16) : -1; }
  if (pc >= 0 && (((long)s->cpu->k << 16) | s->cpu->pc) == pc)
    printf("racepiccmp: f%d pc %06lX A %04X X %04X Y %04X c %d D %04X ram51 %02X%02X%02X%02X F0 %02X%02X%02X%02X%c", k, pc, s->cpu->a, s->cpu->x, s->cpu->y, s->cpu->c ? 1 : 0, s->cpu->dp, s->ram[0x51], s->ram[0x52], s->ram[0x53], s->ram[0x54], s->ram[0xF0], s->ram[0xF1], s->ram[0xF2], s->ram[0xF3], 10);
  if (g_rpc5On) rpc5Op(s);
  cpu_runOpcode(s->cpu);
}
static int runRacePicCmp(const char* romPath, const char* statePath, const char* btns, int handoff, int operand, int frames) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  static uint8_t w[0x20000], rgb[256 * 224 * 3], romImg[0x600000];
  static CtSeqStagePic sp; static CtSeqPic q;
  CtRaceIo io; memset(&io, 0, sizeof io);
  { FILE* rf = fopen(romPath, "rb"); if (rf) { io.romLen = (long)fread(romImg, 1, sizeof romImg, rf); fclose(rf); io.rom = romImg; } }
  io.ctx = w; io.post = racepicPost; io.pic = &sp; io.port = racepicPort; io.field = racepicField; g_rpcSnes = s;
  CtBtnScript bs = { btns }; uint16_t held = 0; int left = 0;
  #define RPC_PAD() do { while (left <= 0) { int n_; if (!ctBtnNext(&bs, &held, &n_)) { held = 0; n_ = 1 << 30; } left = n_; } \
                         s->input1->currentState = held; left--; } while (0)
  for (int f = 0; f < handoff; f++) { RPC_PAD(); CtOracleRunFrame(s); }
  // RACEPICCMP_SPAN=<pcA>,<pcB> (24-bit hex): step the oracle from the hand-off and print the frame and the master cycles
  // at the first visit of each, then end the run.
  if (getenv("RACEPICCMP_SPAN")) {
    char* e; long pa = strtol(getenv("RACEPICCMP_SPAN"), &e, 16), pb = (*e == ',') ? strtol(e + 1, NULL, 16) : -1;
    uint64_t ca = 0; uint32_t fa = 0; int seen = 0; RPC_PAD();
    for (long n = 0; n < 400000000L && seen < 2; n++) {
      long pc = ((long)s->cpu->k << 16) | s->cpu->pc;
      if (!seen && pc == pa) { ca = s->cycles; fa = s->frames; seen = 1; printf("racepiccmp: span %06lX at frame %u v=%d h=%d\n", pa, fa, s->vPos, s->hPos); }
      else if (seen == 1 && pc == pb) { seen = 2; printf("racepiccmp: span %06lX at frame %u v=%d h=%d -- %llu master cycles after %06lX\n",
                                              pb, s->frames, s->vPos, s->hPos, (unsigned long long)(s->cycles - ca), pa); }
      cpu_runOpcode(s->cpu);
    }
    return 0;
  }
  memcpy(w, s->ram, sizeof w);
  // RACEPICCMP_WRAM=<128 KB file>: the native stage opens on that WRAM instead (the port's own hand-off, Belthasar's
  // CT_STAGE_HANDOFF_WRAM).
  { const char* wf = getenv("RACEPICCMP_WRAM"); FILE* f = wf ? fopen(wf, "rb") : NULL;
    if (f) { size_t n = fread(w, 1, sizeof w, f); fclose(f); printf("racepiccmp: the stage opens on %s (%zu bytes)\n", wf, n); } }
  memset(&sp, 0, sizeof sp); CtSeqPicReset(&sp.p);
  // RACEPICCMP_SEEDVRAM=1: the native VRAM starts as the cartridge's at the hand-off (the field's leftovers the race
  // never writes).
  if (getenv("RACEPICCMP_SEEDVRAM")) memcpy(sp.p.vram, s->ppu->vram, sizeof sp.p.vram);
  // RACEPICCMP_SEEDPPU=<24-bit hex PC | 1>: the whole picture state starts as the cartridge's -- for a stage entered with A's
  // bit 7 (entry 5: C3:003B skips the PPU reset, the field's picture stands). With a PC, as it stands when the cartridge's
  // CPU first reaches it after the hand-off (entry 5: 7E7092, its setup -- the field's NMI still sends tiles after the
  // hand-off frame); with 1, at the hand-off.
  if (getenv("RACEPICCMP_SEEDPPU")) {
    long at = strtol(getenv("RACEPICCMP_SEEDPPU"), NULL, 16), n = 0;
    if (at > 1) { for (; n < 200000000L && ((((long)s->cpu->k << 16) | s->cpu->pc) != at); n++) cpu_runOpcode(s->cpu);
                  printf("racepiccmp: the picture seeded at %06lX, %ld instruction(s) after the hand-off\n", at, n); }
    seqPicFromPpu(&sp.p, s->ppu);
  }
  // RACEPICCMP_SEEDZERO=<lo>-<hi>[,...] (hex words): clear those ranges of the seeded VRAM.
  { const char* z = getenv("RACEPICCMP_SEEDZERO"); while (z && *z) { char* e; long lo = strtol(z, &e, 16), hi = lo;
      if (*e == '-') hi = strtol(e + 1, &e, 16); for (long i = lo; i <= hi && i < 0x8000; i++) sp.p.vram[i] = 0;
      z = (*e == ',') ? e + 1 : e; if (e == z && *z) break; } }
  if (rpcOpen(w, (uint8_t)operand, &io) < 0) { printf("racepiccmp: open failed\n"); return 1; }
  // The setup's NMI: once the overlay has the operand in $0384 and the common init has cleared $0008, the first INC $08.
  int waited = 0, armed = 0;
  for (;;) {
    if (s->ram[0x0384] == (uint8_t)operand && s->ram[0x08] == 0 && s->ram[0x09] == 0) armed = 1;
    else if (armed && s->ram[0x08] == 1 && s->ram[0x09] == 0) break;
    if (waited >= 300) break;
    RPC_PAD(); CtOracleRunFrame(s); waited++;
  }
  printf("racepiccmp: the stage's setup made its NMI %d frame(s) after the hand-off\n", waited);
  CtSeqStagePicFrame(&sp, w, NULL);                                   // (the frame the setup's NMI drew: its HDMA's last writes)
  int firstState = -1, firstPic = -1, firstWram = -1, stateFrames = 0, lastState = -1; long picBad = 0;
  int firstRulePic = -1, rulePicFrames = 0, e5MemFrames = 0; long rulePicBad = 0; uint8_t q5en = 0; static uint8_t q5w[0x20000];   // (entry 5's)
  // Entry 5: the port's frame takes the map the cartridge's hook $783C sends -- `$3B` and $1400-$1BFF as they stand when the
  // vblank begins (the warp's pace is the cartridge's CPU's; rpc5Op grades the passes themselves) -- and the cartridge's NMI
  // is followed to its end: its tasks run on past the vblank.
  const int e5 = CtEntry5StageHas((uint8_t)operand);
  uint8_t* e5Map = g_rpc5Map; uint8_t* e5Cnt = g_rpc5Cnt;   // (rpc5Op: taken as the cartridge's hook $783C begins)
  if (e5) { g_ctEntry5NoRender = 1; g_rpc5On = 1; memcpy(e5Map, s->ram + 0x1400, 0x800); e5Cnt[0] = s->ram[0x3B]; e5Cnt[1] = s->ram[0x3C]; }
  for (int k = 1; k <= frames; k++) {
    RPC_PAD();
    while (s->inVblank) rpcOp(s, k);                         // the oracle's NMI k and its hooks done
    // (entry 5: the state once the cartridge's NMI has returned -- its tasks run on past the vblank in the oracle's real time,
    //  the picture's last register writes with them; under the rule they are the vblank's)
    if (e5) { for (long g = 0; !rpc5InMain(s) && s->cpu->k != 0xC7 && !s->inVblank && g < 8000000; g++) rpcOp(s, k);   // (C7: back in a song's upload)
              seqPicFromPpu(&q, s->ppu); q5en = s->ram[0x038C]; memcpy(q5w, s->ram, sizeof q5w);
              memcpy(w + 0x1400, e5Map, 0x800); w[0x3B] = e5Cnt[0]; w[0x3C] = e5Cnt[1]; }
    uint16_t joy = s->portAutoRead[0];                                  // $4218 / $4219 as the NMI read them (C3/0A99)
    int st = rpcFrame(w, (uint8_t)operand, joy, &io);
    if (e5 && g_rpc5Bus) {                                    // (rpc5Op: a draw that read another open bus)
      g_rpc5Bus = 0; w[0x0386] = s->ram[0x0386]; w[0x004D] = s->ram[0x004D];
      if (w[0x004C] == 0xFF) CtEntry5PicMosaic(&sp, (uint8_t)(w[0x004D] | 0x01));
      printf("racepiccmp: f%d an RNG call read an open bus other than 21 at C3/02EB: the RNG taken from the cartridge\n", k);
    }
    // RACEPICCMP_CELL=<hex addr>:<n>: those WRAM bytes on both sides after the frame, whenever either changes (with the
    // oracle's own frame count).
    { static char lastc[64]; const char* ce = getenv("RACEPICCMP_CELL");
      if (ce) { char* e2; long ca = strtol(ce, &e2, 16), cn = (*e2 == ':') ? strtol(e2 + 1, NULL, 16) : 1; char now[64]; int o = 0;
        if (cn > 8) cn = 8;
        for (long i = 0; i < cn; i++) o += sprintf(now + o, "%02X", s->ram[(ca + i) & 0x1FFFF]);
        o += sprintf(now + o, "/");
        for (long i = 0; i < cn; i++) o += sprintf(now + o, "%02X", w[(ca + i) & 0x1FFFF]);
        if (strcmp(now, lastc)) { strcpy(lastc, now); printf("racepiccmp: cell f%d (oracle frame %u) cart/port %s\n", k, s->frames, now); } } }
    if (st) { printf("racepiccmp: native stage ended (%d) at frame %d\n", st, k);
              if (getenv("RACEPICCMP_PEEK")) printf("racepiccmp: f%d the oracle's $0000 = %02X%02X (its NMI %d done)\n", k, s->ram[1], s->ram[0], k);
              break; }
    if (!e5) seqPicFromPpu(&q, s->ppu);
    int vb = 0, cb = 0, ob = 0, rb = 0, rl = 0; char regs[256] = "";
    for (int i = 0; i < 0x8000; i++) vb += q.vram[i] != sp.p.vram[i];
    for (int i = 0; i < 256; i++) cb += q.cgram[i] != sp.p.cgram[i];
    for (int i = 0; i < 256; i++) ob += q.oam[i] != sp.p.oam[i];
    for (int i = 0; i < 32; i++) ob += q.highOam[i] != sp.p.highOam[i];
    static const uint8_t live[] = { 0x00, 0x01, 0x02, 0x03, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x1A, 0x23, 0x24, 0x25, 0x26,
                                    0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x33 };
    for (unsigned i = 0; i < sizeof live; i++)
      { uint8_t pv = live[i] == 0x02 ? sp.p.oamAdr : sp.p.r[live[i]];   // ($2102: the oracle's is its OAM address now, as the port's)
        if (q.r[live[i]] != pv) { rb++; if (rl < 200) rl += sprintf(regs + rl, " %02X:%02X/%02X", live[i], q.r[live[i]], pv); } }
    for (int i = 0; i < 4; i++) {
      if (q.hofs[i] != sp.p.hofs[i]) { rb++; if (rl < 200) rl += sprintf(regs + rl, " hofs%d", i); }
      if (q.vofs[i] != sp.p.vofs[i]) { rb++; if (rl < 200) rl += sprintf(regs + rl, " vofs%d", i); }
    }
    for (int i = 0; i < 8; i++) if (q.m7[i] != sp.p.m7[i]) { rb++; if (rl < 200) rl += sprintf(regs + rl, " m7[%d]", i); }
    for (int i = 0; i < 3; i++) if (q.fix[i] != sp.p.fix[i]) { rb++; if (rl < 200) rl += sprintf(regs + rl, " fix%d", i); }
    uint8_t en = 0; int hb = 0;
    for (int i = 0; i < 8; i++) {
      DmaChannel* c = &s->dma->channel[i];
      if (c->hdmaActive) en |= (uint8_t)(1 << i);
      uint8_t dm = (uint8_t)((c->indirect ? 0x40 : 0) | (c->mode & 7));
      if (((sp.hdmaen >> i) & 1) && (dm != sp.ch[i].dmap || c->bAdr != sp.ch[i].bAdr || c->aAdr != sp.ch[i].aAdr || c->aBank != sp.ch[i].aBank)) hb++;
    }
    if (en != sp.hdmaen) hb++;
    int wb = 0, rwb = 0;
    for (int i = 0; i < 0x20000; i++) if (s->ram[i] != w[i]) { wb++;
      if (!((i >= 0x0100 && i < 0x0700) || (i >= 0x1E00 && i < 0x2000))) rwb++; }   // the race's own (not the field's pages, the stack, the sound queue)
    if (rwb && firstWram < 0) { firstWram = k; printf("racepiccmp: frame %d: the race's WRAM differs in %d bytes%c", k, rwb, 10); }
    if (getenv("RACEPICCMP_PEEK")) {                                    // RACEPICCMP_PEEK=addr:len,... : both sides every frame
      const char* q = getenv("RACEPICCMP_PEEK");
      while (*q) { char* e; long ad = strtol(q, &e, 16); long ln = (*e == ':') ? strtol(e + 1, &e, 16) : 2;
        printf("racepiccmp: f%d $%05lX cart", k, ad); for (long i = 0; i < ln; i++) printf(" %02X", s->ram[(ad + i) & 0x1FFFF]);
        printf(" | port"); for (long i = 0; i < ln; i++) printf(" %02X", w[(ad + i) & 0x1FFFF]); printf("%c", 10);
        q = (*e == ',') ? e + 1 : e; if (e == q && *q && *q != ',') break; }
    }
    if (getenv("RACEPICCMP_WRAMAT") && k == atoi(getenv("RACEPICCMP_WRAMAT"))) {
      int st0 = -1, shown = 0;
      for (int i = getenv("RACEPICCMP_WRAMFROM") ? (int)strtol(getenv("RACEPICCMP_WRAMFROM"), NULL, 16) : 0; i <= 0x20000 && shown < 80; i++) { int d = i < 0x20000 && s->ram[i] != w[i];
        if (d && st0 < 0) st0 = i; if (!d && st0 >= 0) { printf("racepiccmp:   WRAM $%05X-$%05X cart %02X port %02X\n", st0, i - 1, s->ram[st0], w[st0]); st0 = -1; shown++; } }
    }
    int bad = vb || cb || ob || rb || hb;
    if (bad && firstState < 0) firstState = k;
    if (bad) { stateFrames++; lastState = k; }
    if (e5 && (vb || cb || ob)) e5MemFrames++;              // (entry 5: what its NMI sent -- the registers HDMA rewrites aside)
    if ((k == firstState && getenv("RACEPICCMP_VRAM")) || (getenv("RACEPICCMP_DETAIL") && k == atoi(getenv("RACEPICCMP_DETAIL")))) {   // (DETAIL=<frame>: that frame's)
      int st0 = -1;
      for (int i = 0; i <= 0x8000; i++) { int d = i < 0x8000 && q.vram[i] != sp.p.vram[i];
        if (d && st0 < 0) st0 = i; if (!d && st0 >= 0) { printf("racepiccmp:   VRAM $%04X-$%04X (cart %04X port %04X)\n", st0, i - 1, q.vram[st0], sp.p.vram[st0]); st0 = -1; } }
    }
    if ((k == firstState && getenv("RACEPICCMP_OAM")) || (getenv("RACEPICCMP_DETAIL") && k == atoi(getenv("RACEPICCMP_DETAIL")))) {                  // the OAM words that differ (low table), the high table's bytes
      for (int i = 0; i < 256; i++) if (q.oam[i] != sp.p.oam[i]) printf("racepiccmp:   OAM word %3d (sprite %3d) cart %04X port %04X\n", i, i >> 1, q.oam[i], sp.p.oam[i]);
      for (int i = 0; i < 32; i++) if (q.highOam[i] != sp.p.highOam[i]) printf("racepiccmp:   OAM high %2d cart %02X port %02X\n", i, q.highOam[i], sp.p.highOam[i]);
    }
    if (getenv("RACEPICCMP_VERBOSE") || k == firstState)
      printf("racepiccmp: frame %d: VRAM %d CGRAM %d OAM %d words differ; registers %d%s; HDMA %d; WRAM %d bytes\n", k, vb, cb, ob, rb, regs, hb, wb);
    // RACEPICCMP_REGS=<frame>: the cartridge's display registers on that frame ($2100-$2133 as last written, the fixed colour).
    if (getenv("RACEPICCMP_REGS") && k == atoi(getenv("RACEPICCMP_REGS"))) {
      printf("racepiccmp: f%d the cartridge's registers:", k);
      for (int i = 0; i <= 0x33; i++) printf(" %02X=%02X", i, q.r[i]);
      printf(" fix=%02X,%02X,%02X hofs=%04X,%04X,%04X,%04X vofs=%04X,%04X,%04X,%04X\n", q.fix[0], q.fix[1], q.fix[2], q.hofs[0], q.hofs[1], q.hofs[2], q.hofs[3],
             q.vofs[0], q.vofs[1], q.vofs[2], q.vofs[3]);
    }
    // RACEPICCMP_WIDE=<side>: also draw with that many widescreen columns a side (a mod's picture; RACEPICCMP_ART=1 the
    // scene adjustments' art, RACEPICCMP_STEAM=1 the Steam art from ct_wide.dat, scene_art.h); SHOT writes
    // build/racepic_wide.raw.
    static uint8_t wide[(256 + 2 * 256) * 224 * 3]; int wside = getenv("RACEPICCMP_WIDE") ? atoi(getenv("RACEPICCMP_WIDE")) : 0;
    if (wside > 0 && wside <= 256) { g_seqPicWideSide = wside; g_seqPicWideOut = wide;
                                     g_seqPicWideSkip = getenv("RACEPICCMP_SKIP") ? (int)strtol(getenv("RACEPICCMP_SKIP"), NULL, 16) : 0;
                                     g_seqPicWideSubTexture = getenv("RACEPICCMP_SUBTEX") != NULL;
                                     g_seqPicWideSkipModes = getenv("RACEPICCMP_SKIPMODES") ? (int)strtol(getenv("RACEPICCMP_SKIPMODES"), NULL, 16) : 0;
                                     if (getenv("RACEPICCMP_E6")) { CtSceneArtEntry6Set(getenv("RACEPICCMP_STEAM") != NULL); g_seqPicArt = CtSceneArtEntry6; }
                                     else if (getenv("RACEPICCMP_ART") || getenv("RACEPICCMP_STEAM")) {
                                       CtSceneArtEntry3Set(getenv("RACEPICCMP_STEAM") != NULL, getenv("RACEPICCMP_ART") != NULL);
                                       g_seqPicArt = CtSceneArtEntry3; } }
    { static double benchT; static int benchN; clock_t t0 = clock();   // (RACEPICCMP_BENCH: the compositor's time a frame)
      CtSeqStagePicFrame(&sp, w, rgb);
      if (e5) CtEntry5PicIrq(&sp, rgb);                              // (its V-IRQ blanks the bottom lines)
      if (getenv("RACEPICCMP_BENCH")) { benchT += (double)(clock() - t0) / CLOCKS_PER_SEC; benchN++;
        if (benchN % 100 == 0) printf("racepiccmp: bench %d frames, %.2f ms a frame\n", benchN, 1000.0 * benchT / benchN); } }
    g_seqPicWideSide = 0; g_seqPicWideOut = NULL; g_seqPicArt = NULL; g_seqPicWideSkip = 0; g_seqPicWideSkipModes = 0; g_seqPicWideSubTexture = 0;
    uint32_t fr = s->frames;
    while (!s->inVblank && fr == s->frames) rpcOp(s, k);
    // (entry 5: the map the port sends is the one the cartridge's hook sent: rpc5Op copies it at $7E:783C)
    int pb = 0;
    for (int y = 0; y < 224; y++) {
      const uint8_t* b = &s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048];
      for (int x = 0; x < 256; x++) {
        const uint8_t* o = b + x * 8 + 4 + s->ppu->pixelOutputFormat; const uint8_t* m = rgb + (y * 256 + x) * 3;
        if (o[2] != m[0] || o[1] != m[1] || o[0] != m[2]) pb++;
      }
    }
    if (pb) { picBad += pb; if (firstPic < 0) { firstPic = k; printf("racepiccmp: frame %d: %d px differ\n", k, pb); } }
    // Entry 5: the cartridge's state after its NMI, drawn by the compositor as the rule has it (every register write of the
    // NMI at the vblank), against the port's picture -- what the port must match. The oracle's own picture takes the NMI's
    // writes on the line its real-time CPU reached (the main loop never waits, so the oracle runs the stage in real time).
    if (e5) {
      static CtSeqStagePic rp; static uint8_t rgb2[256 * 224 * 3];
      memset(&rp, 0, sizeof rp); rp.p = q; rp.p.mosaicStart = sp.p.mosaicStart;
      for (int i = 0; i < 8; i++) { DmaChannel* c = &s->dma->channel[i];
        rp.ch[i].dmap = (uint8_t)((c->indirect ? 0x40 : 0) | (c->mode & 7)); rp.ch[i].bAdr = c->bAdr; rp.ch[i].aAdr = c->aAdr;
        rp.ch[i].aBank = c->aBank; rp.ch[i].indBank = c->indBank; }
      rp.hdmaen = q5en;
      CtSeqStagePicFrame(&rp, q5w, rgb2); CtEntry5PicIrq(&rp, rgb2);
      int rpx = 0; for (int i = 0; i < 256 * 224 * 3; i += 3) rpx += memcmp(rgb + i, rgb2 + i, 3) != 0;
      if (rpx) { rulePicBad += rpx; rulePicFrames++;
                 if (firstRulePic < 0) { firstRulePic = k; printf("racepiccmp: frame %d: %d px differ from the cartridge's state drawn by the rule\n", k, rpx); } }
    }
    // RACEPICCMP_ROWS=<frame>: that frame's differing pixels row by row (the count, the first and the last column).
    if (pb && getenv("RACEPICCMP_ROWS") && k == atoi(getenv("RACEPICCMP_ROWS")))
      for (int y = 0; y < 224; y++) {
        const uint8_t* rb2 = &s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048]; int n = 0, x0 = -1, x1 = -1;
        for (int x = 0; x < 256; x++) {
          const uint8_t* o = rb2 + x * 8 + 4 + s->ppu->pixelOutputFormat; const uint8_t* m = rgb + (y * 256 + x) * 3;
          if (o[2] != m[0] || o[1] != m[1] || o[0] != m[2]) { n++; if (x0 < 0) x0 = x; x1 = x; }
        }
        if (n) printf("racepiccmp:   f%d row %3d: %3d px, x %d-%d\n", k, y, n, x0, x1);
      }
    if (getenv("RACEPICCMP_SHOT") && k == atoi(getenv("RACEPICCMP_SHOT"))) {
      FILE* o = fopen("build/racepic_native.raw", "wb");
      if (o) { uint32_t hd[2] = { 256, 224 }; fwrite(hd, 4, 2, o); fwrite(rgb, 1, sizeof rgb, o); fclose(o); }
      { const char* op = getenv("RACEPICCMP_SHOT_ORACLE");            // (the cartridge's frame beside it, the same format)
        if (op && (o = fopen(op, "wb")) != NULL) {
          uint32_t hd[2] = { 256, 224 }; fwrite(hd, 4, 2, o);
          for (int y = 0; y < 224; y++) {
            const uint8_t* rb3 = &s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048];
            for (int x = 0; x < 256; x++) { const uint8_t* px = rb3 + x * 8 + 4 + s->ppu->pixelOutputFormat; uint8_t t3[3] = { px[2], px[1], px[0] }; fwrite(t3, 1, 3, o); }
          }
          fclose(o);
        } }
      if (wside > 0 && wside <= 256 && (o = fopen("build/racepic_wide.raw", "wb")) != NULL) {
        uint32_t hd[2] = { (uint32_t)(256 + 2 * wside), 224 }; fwrite(hd, 4, 2, o);
        for (int y = 0; y < 224; y++) { memcpy(wide + ((size_t)y * hd[0] + wside) * 3, rgb + (size_t)y * 256 * 3, 256 * 3);
                                        fwrite(wide + (size_t)y * hd[0] * 3, 1, (size_t)hd[0] * 3, o); }
        fclose(o);
      }
      o = fopen("build/racepic_native.pic", "wb");             // (the compositor's state after the frame: CtSeqPic as is)
      if (o) { fwrite(&sp.p, sizeof sp.p, 1, o); fclose(o); }
    }
    // RACEPICCMP_SHOTEVERY=<n> (with RACEPICCMP_WIDE): every n-th frame's wide picture to build/_racepic_shots/wide_<k>.raw.
    if (wside > 0 && wside <= 256 && getenv("RACEPICCMP_SHOTEVERY") && atoi(getenv("RACEPICCMP_SHOTEVERY")) > 0 &&
        k % atoi(getenv("RACEPICCMP_SHOTEVERY")) == 0) {
      char path[64]; snprintf(path, sizeof path, "build/_racepic_shots/wide_%05d.raw", k);
      FILE* o = fopen(path, "wb");
      if (o) {
        uint32_t hd[2] = { (uint32_t)(256 + 2 * wside), 224 }; fwrite(hd, 4, 2, o);
        for (int y = 0; y < 224; y++) { memcpy(wide + ((size_t)y * hd[0] + wside) * 3, rgb + (size_t)y * 256 * 3, 256 * 3);
                                        fwrite(wide + (size_t)y * hd[0] * 3, 1, (size_t)hd[0] * 3, o); }
        fclose(o);
      }
    }
  }
  #undef RPC_PAD
  if (g_rpc5On) printf("racepiccmp: entry 5's warp: %ld passes, %ld with a map that differs; %d RNG call(s) read another open bus\n",
                       g_rpc5Pass, g_rpc5Bad, g_rpc5BusN);
  if (g_rpc5On) printf("racepiccmp: entry 5's pictures against the cartridge's state drawn by the rule: %d frame(s) differ (%ld px), the first %d\n",
                       rulePicFrames, rulePicBad, firstRulePic);
  if (g_rpc5On) printf("racepiccmp: entry 5's VRAM / CGRAM / OAM differ on %d frame(s)\n", e5MemFrames);
  printf("racepiccmp: %d frames -- first state difference %d, first race-WRAM difference %d, first picture difference %d (%ld px)\n", frames, firstState, firstWram, firstPic, picBad);
  printf("racepiccmp: the state differs on %d frame(s), the last %d\n", stateFrames, lastState);   // (a pin of the first alone hides the rest)
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --gwarpcmp <state> <frames>: the gate warp, native (src/seq_gwarp.c), in lockstep with the oracle. The oracle runs to the
// warp's entry (C0/3FE8.. `JML $FD:FFF1 / FFEB / FFE8 / FFE5`; PEEK_POKE=7F269C=81.. picks the routine on the Telepod's
// state); its WRAM, VRAM and CGRAM there open the native stage. At the start of each vblank WRAM, VRAM / CGRAM / OAM and
// the picture are compared; memory from the poll's frame on (before it the NMI-off setup is still in progress). At the
// `JML $C0:0000` the WRAM handed to the reboot is compared. GWARPCMP_WRAMAT=<k>: the differing WRAM ranges at frame k.
#include "seq_gwarp.h"
static int runGwarpCmp(const char* romPath, const char* statePath, int frames) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  static uint8_t w[0x20000], rgb[256 * 224 * 3], romImg[0x600000];
  static CtSeqStagePic sp; static CtSeqPic q;
  long romLen = 0;
  { FILE* rf = fopen(romPath, "rb"); if (rf) { romLen = (long)fread(romImg, 1, sizeof romImg, rf); fclose(rf); } }
  long g0 = 0;
  for (;; g0++) {
    uint32_t pc = ((uint32_t)s->cpu->k << 16) | s->cpu->pc;
    if (pc == 0xFDFFF1 || pc == 0xFDFFEB || pc == 0xFDFFE8 || pc == 0xFDFFE5) break;
    if (g0 > 400000000L) { printf("gwarpcmp: the warp's entry not reached\n"); return 1; }
    cpu_runOpcode(s->cpu);
  }
  uint8_t op = (uint8_t)s->cpu->a; uint32_t fr0 = s->frames;
  printf("gwarpcmp: oracle at %02X:%04X (op FF %02X) after %ld instructions, frame %u v=%u h=%u\n", s->cpu->k, s->cpu->pc, op, g0,
         s->frames, s->vPos, s->hPos);
  memcpy(w, s->ram, sizeof w);
  memset(&sp, 0, sizeof sp); CtSeqPicReset(&sp.p);
  memcpy(sp.p.vram, s->ppu->vram, sizeof sp.p.vram); memcpy(sp.p.cgram, s->ppu->cgram, sizeof sp.p.cgram);
  memcpy(sp.p.oam, s->ppu->oam, sizeof sp.p.oam); memcpy(sp.p.highOam, s->ppu->highOam, sizeof sp.p.highOam);   // (the field's, until the first NMI's DMA)
  seqPicFromPpu(&q, s->ppu);
  printf("gwarpcmp: the registers the warp never writes, on the cartridge at the hand-off: M7SEL $211A=%02X\n", q.r[0x1A]);
  static CtGwarp gw;
  if (CtGwarpOpen(&gw, w, op, &sp, romImg, romLen) < 0) { printf("gwarpcmp: open failed\n"); return 1; }
  int firstW = -1, firstS = -1, firstP = -1, badW = 0, badS = 0, badP = 0, graded = 0, gradedR = 0, badR = 0, firstR = -1, litFrames = 0, firstLit = -1, exitK = -1, wramAt = getenv("GWARPCMP_WRAMAT") ? atoi(getenv("GWARPCMP_WRAMAT")) : -1;
  for (int k = 1; k <= frames; k++) {
    int st = CtGwarpFrame(&gw, w, &sp, rgb);
    if (st) {                                                           // the JML: the oracle to C0:0000, the WRAM it hands over
      for (long n = 0; n < 50000000L && (((uint32_t)s->cpu->k << 16) | s->cpu->pc) != 0xC00000; n++) cpu_runOpcode(s->cpu);
      exitK = k;
      printf("gwarpcmp: the cartridge at C0:0000: frame +%u v=%u h=%u even=%d\n", s->frames - fr0, s->vPos, s->hPos, s->ppu->evenFrame);
      { int same = 0, black = 0, other = 0;                             // its picture buffer then, a line at a time, against the
        for (int y = 0; y < 224; y++) {                                 // last frame drawn
          const uint8_t* b = &s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048];
          int ls = 1, lb = 1;
          for (int x = 0; x < 256; x++) {
            const uint8_t* o = b + x * 8 + 4 + s->ppu->pixelOutputFormat; const uint8_t* m = rgb + (y * 256 + x) * 3;
            if (o[2] != m[0] || o[1] != m[1] || o[0] != m[2]) ls = 0;
            if (o[0] || o[1] || o[2]) lb = 0;
          }
          same += ls; black += lb && !ls; other += !ls && !lb;
        }
        printf("gwarpcmp: the cartridge's line buffer at the JML: %d lines the last frame's, %d black, %d other\n", same, black, other); }
    } else {
      while (s->inVblank) cpu_runOpcode(s->cpu);
      uint32_t fr = s->frames;
      while (!s->inVblank && fr == s->frames) cpu_runOpcode(s->cpu);
    }
    int gradeMem = k >= 112 || st;                                       // (GW_SETUP_FRAMES: the poll's frame)
    int wb = 0; for (int i = 0; i < 0x20000; i++) wb += s->ram[i] != w[i];
    seqPicFromPpu(&q, s->ppu);
    int vb = 0, cb = 0, ob = 0;
    for (int i = 0; i < 0x8000; i++) vb += q.vram[i] != sp.p.vram[i];
    for (int i = 0; i < 256; i++) { cb += q.cgram[i] != sp.p.cgram[i]; ob += q.oam[i] != sp.p.oam[i]; }
    for (int i = 0; i < 32; i++) ob += q.highOam[i] != sp.p.highOam[i];
    // the display registers as the frame's last HDMA line left them (INIDISP as the PPU keeps it: blank + brightness)
    static const uint8_t live[] = { 0x00, 0x01, 0x05, 0x06, 0x07, 0x0B, 0x0C, 0x1A, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A,
                                    0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x33 };
    int rb = 0; char regs[160] = ""; int rl = 0;
    for (unsigned i = 0; i < sizeof live; i++) {
      uint8_t pv = live[i] == 0x00 ? (uint8_t)(sp.p.r[0] & 0x8F) : sp.p.r[live[i]];
      if (q.r[live[i]] != pv) { rb++; if (rl < 120) rl += sprintf(regs + rl, " %02X:%02X/%02X", live[i], q.r[live[i]], pv); }
    }
    for (int i = 0; i < 8; i++) if (q.m7[i] != sp.p.m7[i]) { rb++; if (rl < 120) rl += sprintf(regs + rl, " m7[%d]:%04X/%04X", i, (uint16_t)q.m7[i], (uint16_t)sp.p.m7[i]); }
    for (int i = 0; i < 3; i++) if (q.fix[i] != sp.p.fix[i]) { rb++; if (rl < 120) rl += sprintf(regs + rl, " fix%d", i); }
    // (graded from the first NMI's frame, 114: before it the warp has written no mode-7 register and the screen is blank, and
    // M7A-D still hold the field's; not at the JML, where the cartridge has run on into the reboot's frame with the NMI off)
    int gradeRegs = k >= 114 && !st;
    if (gradeRegs) gradedR++;
    if (gradeRegs && rb) { badR++; if (firstR < 0 || getenv("GWARPCMP_REGS")) { if (firstR < 0) firstR = k; printf("gwarpcmp: frame %d: registers differ (cart/port):%s\n", k, regs); } }
    if (gradeMem) {
      graded++;
      if (wb) { badW++; if (firstW < 0) { firstW = k; printf("gwarpcmp: frame %d: WRAM differs in %d bytes\n", k, wb); } }
      if (vb || cb || ob) { badS++; if (firstS < 0) { firstS = k; printf("gwarpcmp: frame %d: VRAM %d CGRAM %d OAM %d words differ\n", k, vb, cb, ob); } }
    }
    if (k == wramAt || (wb && k == firstW && gradeMem)) {
      int st0 = -1, shown = 0;
      for (int i = 0; i <= 0x20000 && shown < 40; i++) { int d = i < 0x20000 && s->ram[i] != w[i];
        if (d && st0 < 0) st0 = i;
        if (!d && st0 >= 0) { printf("gwarpcmp:   WRAM $%05X-$%05X cart %02X port %02X\n", st0, i - 1, s->ram[st0], w[st0]); st0 = -1; shown++; } }
    }
    if (!st) {
      int pb = 0;
      for (int y = 0; y < 224; y++) {
        const uint8_t* b = &s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048];
        for (int x = 0; x < 256; x++) {
          const uint8_t* o = b + x * 8 + 4 + s->ppu->pixelOutputFormat; const uint8_t* m = rgb + (y * 256 + x) * 3;
          if (o[2] != m[0] || o[1] != m[1] || o[0] != m[2]) pb++;
        }
      }
      if (pb) { badP++; if (firstP < 0) { firstP = k; printf("gwarpcmp: frame %d: %d px differ\n", k, pb); } }
      int lit = 0; for (int i = 0; i < 256 * 224 * 3; i++) if (rgb[i]) { lit = 1; break; }
      litFrames += lit; if (lit && firstLit < 0) firstLit = k;
    }
    if (getenv("GWARPCMP_VERBOSE")) printf("gwarpcmp: f%d $051B=%04X wram %d vram %d cgram %d oam %d\n", k, w[0x51B] | (w[0x51C] << 8), wb, vb, cb, ob);
    if (st) break;
  }
  printf("gwarpcmp: FF %02X: %s; WRAM / VRAM / CGRAM / OAM graded on %d frames (from the poll's, 112): %d / %d differ (first %d / %d); "
         "registers on %d (from the first NMI's): %d differ (first %d); picture %d frames differ (first %d)%s\n", op,
         exitK > 0 ? "native JML C0:0000" : "no exit", graded, badW, badS, firstW, firstS, gradedR, badR, firstR, badP, firstP,
         (exitK > 0 && !badW && !badS && !badR && !badP) ? " -- IDENTICAL" : "");
  if (exitK > 0) printf("gwarpcmp: FF %02X exits at frame %d; %d frames lit, the first %d\n", op, exitK, litFrames, firstLit);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --cputrace <state> <frames> <out.txt>: every instruction the oracle executes, one line per opcode:
// `KK:PPPP b0 b1 b2 b3 A=.... X=.... Y=.... S=.... D=.... B=.. P=nvmxdizc`, the bytes read at execution time (so
// self-modifying code such as the race's $357B is listed as it ran), plus `-- frame N` at each new frame. Only WRAM,
// its low mirror and ROM are read; anything else prints `??`. tools/cputrace_dis.py turns it into per-routine listings.
static uint8_t cpuTracePeek(Snes* s, const uint8_t* rom, int romLen, uint8_t bank, uint16_t adr, int* ok) {
  *ok = 1;
  if (bank == 0x7E || bank == 0x7F) return s->ram[((bank & 1) << 16) | adr];
  if ((bank & 0x7F) < 0x40 && adr < 0x2000) return s->ram[adr];
  if (adr >= 0x8000 || (bank & 0x7F) >= 0x40) return rom[((((uint32_t)bank & 0x3F) << 16) | adr) & (uint32_t)(romLen - 1)];
  *ok = 0;
  return 0;
}
static int runCpuTrace(const char* romPath, const char* statePath, int frames, const char* outPath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  int romLen = 0; free(CtReadFile(romPath, &romLen));
  FILE* f = fopen(outPath, "w");
  if (!f) { fprintf(stderr, "cputrace: cannot write %s\n", outPath); CtOracleDestroy(s); free(rom); return 2; }
  uint32_t fr0 = s->frames, last = s->frames;
  long n = 0;
  // CPUTRACE_UNIQUE=1: print an instruction only the first time its (bank, pc, bytes, M, X, D) is seen.
  int uniq = getenv("CPUTRACE_UNIQUE") != NULL;
  enum { CT_TRSET = 1 << 20 };
  uint64_t* set = uniq ? (uint64_t*)calloc(CT_TRSET, sizeof(uint64_t)) : NULL;
  // CPUTRACE_FROM=<KPPPP hex> (24-bit, e.g. C08385): print nothing, and mark nothing seen, until that address first
  // executes (the field and a stage share C0/FD library code, which a unique trace would otherwise hide).
  const char* fromEnv = getenv("CPUTRACE_FROM");
  uint32_t fromPc = fromEnv ? (uint32_t)strtoul(fromEnv, NULL, 16) : 0;
  int started = fromEnv == NULL;
  // CPUTRACE_BTN=<hex> or <hex:frames,...>: the controller in LakeSnes serial order (A = 100), held for the whole trace
  // or a --btnscript-style script over its frames.
  const char* btnEnv = getenv("CPUTRACE_BTN");
  uint32_t btnFrame = 0xFFFFFFFFu;
  // CPUTRACE_BEAM=1: each line also carries the beam and the master clock at the instruction's start (` v=VVV h=HHHH c=N`).
  int beam = getenv("CPUTRACE_BEAM") != NULL;
  fprintf(f, "-- frame 0\n");
  while (s->frames - fr0 < (uint32_t)frames) {
    if (btnEnv && s->frames != btnFrame) {         // a new frame: the controller the script holds on it
      btnFrame = s->frames;
      uint16_t held = 0;
      if (!strchr(btnEnv, ':')) held = (uint16_t)strtoul(btnEnv, NULL, 16);
      else { CtBtnScript bs = { btnEnv }; uint16_t b; int nfr; uint32_t at = 0, want = s->frames - fr0;
             while (ctBtnNext(&bs, &b, &nfr)) { if (want < at + (uint32_t)nfr) { held = b; break; } at += (uint32_t)nfr; } }
      s->input1->currentState = held;
    }
    const Cpu* c = s->cpu;
    if (!started) {
      if ((((uint32_t)c->k << 16) | c->pc) != fromPc) {
        cpu_runOpcode(s->cpu); n++;
        if (s->frames != last) { last = s->frames; if (s->frames - fr0 < (uint32_t)frames) fprintf(f, "-- frame %u\n", s->frames - fr0); }
        continue;
      }
      started = 1;
    }
    char bytes[16]; int p = 0; uint32_t bw = 0;
    for (int i = 0; i < 4; i++) {
      int ok; uint8_t b = cpuTracePeek(s, rom, romLen, c->k, (uint16_t)(c->pc + i), &ok);
      p += ok ? sprintf(bytes + p, "%02X", b) : sprintf(bytes + p, "??");
      bw = (bw << 8) | b;
    }
    if (set) {
      uint64_t key = ((uint64_t)c->k << 56) ^ ((uint64_t)c->pc << 40) ^ ((uint64_t)bw << 8) ^ ((uint64_t)c->dp << 20)
                   ^ (c->mf ? 2 : 0) ^ (c->xf ? 1 : 0) ^ 0x8000000000000000ull;
      uint32_t h = (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> 44) & (CT_TRSET - 1);
      int dup = 0;
      while (set[h]) { if (set[h] == key) { dup = 1; break; } h = (h + 1) & (CT_TRSET - 1); }
      if (!dup) set[h] = key;
      if (dup) {
        cpu_runOpcode(s->cpu); n++;
        if (s->frames != last) { last = s->frames; if (s->frames - fr0 < (uint32_t)frames) fprintf(f, "-- frame %u\n", s->frames - fr0); }
        continue;
      }
    }
    fprintf(f, "%02X:%04X %s A=%04X X=%04X Y=%04X S=%04X D=%04X B=%02X P=%c%c%c%c%c%c%c%c", c->k, c->pc, bytes,
            c->a, c->x, c->y, c->sp, c->dp, c->db, c->n ? 'N' : 'n', c->v ? 'V' : 'v', c->mf ? 'M' : 'm',
            c->xf ? 'X' : 'x', c->d ? 'D' : 'd', c->i ? 'I' : 'i', c->z ? 'Z' : 'z', c->c ? 'C' : 'c');
    if (beam) fprintf(f, " v=%u h=%u c=%llu", s->vPos, s->hPos, (unsigned long long)s->cycles);
    fputc('\n', f);
    cpu_runOpcode(s->cpu);
    n++;
    if (s->frames != last) { last = s->frames; if (s->frames - fr0 < (uint32_t)frames) fprintf(f, "-- frame %u\n", s->frames - fr0); }
  }
  fclose(f);
  free(set);
  printf("cputrace: %ld instructions over %d frame(s) from %s -> %s\n", n, frames, statePath, outPath);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --xlatcmp <state> <frames>: a translated program (src/xlat/, kept as a reference) in lockstep with the oracle, one
// instruction at a time, from two copies of the same savestate on the same vendored clock. At every instruction the
// CPUs must agree on every register and flag, the master-cycle count and the beam; at every frame on WRAM, VRAM,
// CGRAM, OAM and the picture. The first disagreement is printed with the translation's address.
#include "seq_xlat.h"
#include "hdma_table.h"   // --hdmabuild / --hdmafuzz: FD/C2C1 native
#include "seq_race.h"   // --racestep: the race task $7E:485D, native
// --racestep's sound: what the task sends the ports, printed as the writes the ROM makes ($2141 = pitch, then $2140 = $89).
static void racestepApu(void* c, uint8_t p) { (void)c; printf("  w 002141 = %02X\n  w 002140 = 89\n", p); }
static void racestepSfx(void* c, uint8_t a, uint8_t b, uint8_t d) { (void)c; printf("  sfx %02X %02X %02X\n", a, b, d); }
static void racestagePost(void* c) { ((uint8_t*)c)[0x1E00] = 0; }   // --racestage: C7/0004 consumes the command byte
#include "seq_ending.h"   // --seqstage: the ending's stage, native
#include "seq_entry3.h"   // --seqstage: entry 3 from the story (FF 23), native
#include "seq_entry4.h"   // --seqstage: entry 4 (FF 24, the Tyranno Lair), native
#include "seq_entry6.h"   // --seqstage: entry 6 (FF 26, the Epoch into Lavos), native
#include "seq_entry7.h"   // --seqstage: entry 7 (FF 07, the Day of Lavos after the lost final battle), native
#include "seq_entry5.h"   // --seqstage: entry 5 (A = 85 from C0/260E, the vortex after Magus), native
// --seqstage's sound: the stage's posts go to the port's SPC (seeded from the state), the script's `F5` reads its port.
static uint8_t* g_seqstageWram;
static void seqstagePost(void* c) { CtAudioService((CtAudio*)c, g_seqstageWram); }
static uint8_t seqstagePort(void* c, int n) { uint8_t in[4], out[4]; CtAudioPorts((CtAudio*)c, in, out); return out[n & 3]; }
// The PPU's field bit as the stage's NMI reads it: the state's own at the hand-off, flipped at every frame's start since.
static int g_seqstageField;
static int seqstageField(void* c) { (void)c; return g_seqstageField; }
static int seqstagePostFrames(void* c) { int fr = 0, el = 0; CtAudioLastPostRaster((CtAudio*)c, &fr, &el, NULL); return fr; }
// ...and a script's post, as C7/0004 leaves it visible: $1E00-$1E03 out to the ports, $1E00 consumed (ctx = the WRAM).
static void racestepPost(void* c) {
  uint8_t* w = (uint8_t*)c;
  printf("  w 002140 = %02X\n  w 002141 = %02X\n  w 002142 = %02X\n  w 002143 = %02X\n", w[0x1E00], w[0x1E01], w[0x1E02], w[0x1E03]);
  w[0x1E00] = 0;
}
static uint32_t xlatCrc(const uint8_t* p, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}
typedef struct {
  Snes* o; uint32_t f0; int frames; long steps; uint32_t lastFrame; int bad; uint32_t hist[16]; int hn; int seeded, seedReported;
} XlatCmp;
static int xlatCmpHook(CtXlat* x) {
  XlatCmp* k = (XlatCmp*)x->user;
  const Cpu* a = x->cpu, *b = k->o->cpu;
  Snes* p = x->snes, *o = k->o;
  uint32_t pc = ((uint32_t)a->k << 16) | a->pc;
  k->hist[k->hn++ & 15] = pc;
  int regs = a->a != b->a || a->x != b->x || a->y != b->y || a->sp != b->sp || a->pc != b->pc || a->dp != b->dp ||
             a->k != b->k || a->db != b->db || a->c != b->c || a->z != b->z || a->v != b->v || a->n != b->n ||
             a->i != b->i || a->d != b->d || a->xf != b->xf || a->mf != b->mf || a->e != b->e ||
             a->intWanted != b->intWanted || a->nmiWanted != b->nmiWanted;
  int clock = p->cycles != o->cycles || p->hPos != o->hPos || p->vPos != o->vPos || p->frames != o->frames;
  if (regs || clock) {
    printf("xlatcmp: DIVERGED after %ld instructions (frame %u) at %06X:\n", k->steps, p->frames - k->f0, pc);
    printf("  port   PC=%02X:%04X A=%04X X=%04X Y=%04X S=%04X D=%04X B=%02X nvmxdizc=%d%d%d%d%d%d%d%d int=%d nmi=%d cyc=%lld h=%u v=%u\n",
           a->k, a->pc, a->a, a->x, a->y, a->sp, a->dp, a->db, a->n, a->v, a->mf, a->xf, a->d, a->i, a->z, a->c,
           a->intWanted, a->nmiWanted, (long long)p->cycles, p->hPos, p->vPos);
    printf("  oracle PC=%02X:%04X A=%04X X=%04X Y=%04X S=%04X D=%04X B=%02X nvmxdizc=%d%d%d%d%d%d%d%d int=%d nmi=%d cyc=%lld h=%u v=%u\n",
           b->k, b->pc, b->a, b->x, b->y, b->sp, b->dp, b->db, b->n, b->v, b->mf, b->xf, b->d, b->i, b->z, b->c,
           b->intWanted, b->nmiWanted, (long long)o->cycles, o->hPos, o->vPos);
    printf("  port's last instructions:");
    for (int i = 0; i < 16; i++) printf(" %06X", k->hist[(k->hn + i) & 15]);
    printf("\n");
    k->bad = 1;
    return 3;
  }
  if (p->frames != k->lastFrame) {
    k->lastFrame = p->frames;
    int dr = memcmp(p->ram, o->ram, sizeof p->ram) != 0;
    int dv = memcmp(p->ppu->vram, o->ppu->vram, sizeof p->ppu->vram) != 0;
    int dc = memcmp(p->ppu->cgram, o->ppu->cgram, sizeof p->ppu->cgram) != 0;
    int dm = memcmp(p->ppu->oam, o->ppu->oam, sizeof p->ppu->oam) != 0 || memcmp(p->ppu->highOam, o->ppu->highOam, sizeof p->ppu->highOam) != 0;
    int dp = memcmp(p->ppu->pixelBuffer, o->ppu->pixelBuffer, sizeof p->ppu->pixelBuffer) != 0;
    // A seeded run (XLATCMP_SEED) starts from a power-on PPU, so VRAM/CGRAM/OAM the stage never writes differ: only the
    // WRAM and the picture are graded, the rest is reported.
    int fatal = k->seeded ? (dr || dp) : (dr || dv || dc || dm || dp);
    // XLATCMP_WRAM hands the stage a different image on purpose: WRAM is not graded there, only the instruction
    // lockstep and the picture.
    if (getenv("XLATCMP_WRAM")) { fatal = dp; if (dr && !dp) dr = 0; }
    if (dr || dv || dc || dm || dp) {
      if (fatal || !k->seedReported) printf("xlatcmp: frame %u memory differs: wram=%d vram=%d cgram=%d oam=%d picture=%d%s\n", p->frames - k->f0, dr, dv, dc, dm, dp, fatal ? "" : " (seeded: not graded)");
      if (!fatal) k->seedReported = 1;
      if (dr) for (int i = 0, n = 0; i < 0x20000 && n < 8; i++) if (p->ram[i] != o->ram[i]) { printf("  wram %s:%04X port %02X oracle %02X\n", i >= 0x10000 ? "7F" : "7E", i & 0xFFFF, p->ram[i], o->ram[i]); n++; }
      if (dp) for (int y = 0, n = 0; y < 478 && n < 4; y++) if (memcmp(&p->ppu->pixelBuffer[y * 2048], &o->ppu->pixelBuffer[y * 2048], 2048)) { printf("  picture buffer row %d differs\n", y); n++; }
    }
    if (fatal) {
      k->bad = 1;
      return 3;
    }
    { static FILE* hf = NULL; const char* hp = getenv("XLATCMP_HASHOUT");   // one line a frame: WRAM and picture
      if (hp && !hf) hf = fopen(hp, "w");
      if (hf) { fprintf(hf, "f%u wram=%08X pic=%08X\n", p->frames - k->f0, xlatCrc(p->ram, sizeof p->ram),
                        xlatCrc(p->ppu->pixelBuffer, sizeof p->ppu->pixelBuffer)); fflush(hf); } }
    if ((int)(p->frames - k->f0) >= k->frames) return 1;
  }
  cpu_runOpcode(o->cpu);
  k->steps++;
  return 0;
}
// --wipedump <state> <k> <in.bin> <out.bin>: the cartridge's inputs and output of one window-wipe call. Runs the oracle to
// the k-th execution of C3:000E (C0/22FA's JSL, once per field frame while a wipe runs), writes the 128 KB WRAM (in.bin)
// and prints the registers and the beam, then runs to C0:22FE (the RTL's landing) and writes out.bin.
// tools/wipe_step_cmp.py feeds in.bin and the beam to `Belthasar --wipecall` and diffs against out.bin
// (disasm/notes/field_window_wipe.md sec. 5).
static int runWipeDump(const char* romPath, const char* statePath, int k, const char* inPath, const char* outPath, const char* maskPath,
                       uint32_t entryPc, uint32_t exitPc, uint32_t maskPc) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  long g = 0; int seen = 0; uint32_t fr0 = s->frames;
  while (g++ < 200000000) {
    if ((((uint32_t)s->cpu->k << 16) | s->cpu->pc) == entryPc) { if (++seen == k) break; }
    cpu_runOpcode(s->cpu);
  }
  if (seen != k) { printf("wipedump: %06X ran %d time(s), not %d\n", entryPc, seen, k); CtOracleDestroy(s); free(rom); return 1; }
  { FILE* f = fopen(inPath, "wb"); if (f) { fwrite(s->ram, 1, sizeof s->ram, f); fclose(f); } }
  const Cpu* c = s->cpu;
  printf("wipedump: call %d at %06X after %ld instructions, frame %u -- A=%04X X=%04X Y=%04X S=%04X D=%04X B=%02X M=%d X=%d I=%d C=%d "
         "v=%u h=%u latched=%d hSecond=%d vSecond=%d bus2=%02X $0350=%02X $0351=%02X $013C=%02X $0386=%02X\n",
         k, entryPc, g, (unsigned)(s->frames - fr0), c->a, c->x, c->y, c->sp, c->dp, c->db, c->mf, c->xf, c->i, c->c, s->vPos, s->hPos,
         s->ppu->countersLatched, s->ppu->hCountSecond, s->ppu->vCountSecond, s->ppu->ppu2openBus,
         s->ram[0x0350], s->ram[0x0351], s->ram[0x013C], s->ram[0x0386]);
  long g2 = 0;
  while ((((uint32_t)s->cpu->k << 16) | s->cpu->pc) != exitPc && g2++ < 20000000) cpu_runOpcode(s->cpu);
  { FILE* f = fopen(outPath, "wb"); if (f) { fwrite(s->ram, 1, sizeof s->ram, f); fclose(f); } }
  printf("wipedump: back at %06X after %ld instructions -- $0351=%02X $0386=%02X v=%u h=%u -> %s, %s\n", exitPc,
         g2, s->ram[0x0351], s->ram[0x0386], s->vPos, s->hPos, inPath, outPath);
  // The window registers the frame draws with, as the last NMI pushed them (a channel the call enables through the
  // HDMAEN shadow starts at the next NMI).
  printf("wipedump: regs now -- W1=%d..%d W2=%d..%d hdma ch2=%d ch7=%d\n", s->ppu->window1left, s->ppu->window1right,
         s->ppu->window2left, s->ppu->window2right, s->dma->channel[2].hdmaActive, s->dma->channel[7].hdmaActive);
  // Then window 2 on each remaining visible line of the frame (sampled at each vPos change, as --hdma does), drawn from
  // the table this call wrote. On the way, at C0:00CB (the return of C0/00C7's `JSL FD/C2C1`, which flips $0153 bit 0)
  // the WRAM once more (<mask.bin>): the state the port's frame renders from.
  { int lastV = -1, dumped = 0, firstV = s->vPos;
    for (int guard = 0; guard < 4000000; guard++) {
      int v = s->vPos;
      if (v >= 225) break;
      if (!dumped && maskPath && (((uint32_t)s->cpu->k << 16) | s->cpu->pc) == maskPc) { dumped = 1;
        FILE* f = fopen(maskPath, "wb"); if (f) { fwrite(s->ram, 1, sizeof s->ram, f); fclose(f); }
        printf("wipedump: %06X at line %d -- $0153=%02X -> %s\n", maskPc, v, s->ram[0x0153], maskPath); }
      cpu_runOpcode(s->cpu);
      if (v == lastV) continue;
      lastV = v;
      if (v >= 1 && v != firstV) printf("wipedump: line %d W1=%d..%d W2=%d..%d\n", v, s->ppu->window1left, s->ppu->window1right, s->ppu->window2left, s->ppu->window2right);   // not the line the RTL lands on: sampled mid-line, before its HDMA transfer
    }
    if (maskPath && !dumped) printf("wipedump: %06X not reached before line 225 -- no %s\n", maskPc, maskPath); }
  CtOracleDestroy(s); free(rom);
  return 0;
}
// --wipeaudit <state|boot> <frames>: the native window wipe against every call the cartridge makes. At each entry into
// C3/01E4 (from C3/000E, i.e. the field's C0/22FA and the world's C6/E27E, or a $C3 stage's JSL) and into the world's
// window object C6/E241 / C6/E27E, the WRAM is copied and the native routine run on the copy (wipe.h: CtWipeRoutine with
// the cartridge's X and data bank; CtOwWindowObject with the target alone). When the cartridge's RTL lands, the two
// WRAMs must agree on every byte but the 32 dead stack bytes below the caller's S. A call interrupted on the cartridge
// (an instruction outside banks C3 / C6 before the RTL) is counted apart. One line per call site, then the verdict.
#include "wipe.h"
static int runWipeAudit(const char* romPath, const char* statePath, int frames) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  int romLen = 0; uint8_t* img = CtReadFile(romPath, &romLen);
  if (!img) { CtOracleDestroy(s); free(rom); return 2; }
  static uint8_t work[0x20000];
  enum { NSITE = 24 };
  struct { uint32_t target, ret; int n, same, fills, ends, mode1, mode2, other; uint16_t x; uint8_t db; int xVaries, dbVaries; } site[NSITE];
  int nSite = 0, total = 0, same = 0, interrupted = 0, firstShown = 0;
  int active = 0; uint32_t target = 0, ret = 0; uint16_t sp0 = 0, x0 = 0; uint8_t db0 = 0; int intr = 0;
  uint32_t f0 = s->frames;
  while ((int)(s->frames - f0) < frames) {
    const Cpu* c = s->cpu;
    uint32_t pc = ((uint32_t)c->k << 16) | c->pc;
    if (!active) {
      if (pc == 0xC301E4 || pc == 0xC6E241 || pc == 0xC6E27E) {
        active = 1; target = pc; sp0 = c->sp; x0 = c->x; db0 = c->db; intr = 0;
        const uint8_t* m = s->ram;                                     // the JSL's return: [S+1] PCL, [S+2] PCH, [S+3] K
        ret = ((uint32_t)m[(uint16_t)(sp0 + 3)] << 16) |
              (uint16_t)(((m[(uint16_t)(sp0 + 2)] << 8) | m[(uint16_t)(sp0 + 1)]) + 1);
        memcpy(work, s->ram, sizeof work);
      }
    } else if (pc == ret && c->sp == (uint16_t)(sp0 + 3)) {
      active = 0;
      int k = 0;
      for (; k < nSite; k++) if (site[k].target == target && site[k].ret == ret) break;
      if (k == nSite && nSite < NSITE) { memset(&site[k], 0, sizeof site[k]); site[k].target = target; site[k].ret = ret;
                                         site[k].x = x0; site[k].db = db0; nSite++; }
      if (intr) { interrupted++; cpu_runOpcode(s->cpu); continue; }
      // The mode and the step as the routine finds them (the window object's install sets them itself).
      uint8_t mode = target == 0xC6E241 ? 0xFF : work[0x0350], step = work[0x0351];
      int r = target == 0xC301E4 ? CtWipeRoutine(img, romLen, work, x0, db0) : CtOwWindowObject(img, romLen, work, target);
      int diff = 0, firstAdr = -1;
      for (int j = 0; j < 0x20000; j++) {
        if (j <= sp0 && j >= sp0 - 31) continue;                       // the dead stack below the caller's S
        if (work[j] != s->ram[j]) { diff++; if (firstAdr < 0) firstAdr = j; }
      }
      total++;
      if (k < nSite) {
        site[k].n++;
        if (site[k].x != x0) site[k].xVaries = 1;
        if (site[k].db != db0) site[k].dbVaries = 1;
        if (target != 0xC6E241) {
          if (mode == 0) {} else if (step == 0) site[k].fills++; else if (step == 0x1F) site[k].ends++;
          if (mode == 1) site[k].mode1++; else if (mode == 2) site[k].mode2++; else if (mode) site[k].other++;
        }
        if (!r && !diff) site[k].same++;
      }
      if (!r && !diff) same++;
      else if (firstShown++ < 4) {
        printf("wipeaudit: DIFFERENT -- %06X from %06X at frame %u, X=%04X DB=%02X $0350=%02X $0351=%02X: r=%d, %d byte(s), first $%s:%04X cartridge %02X native %02X\n",
               target, ret, (unsigned)(s->frames - f0), x0, db0, mode, step, r, diff,
               firstAdr >= 0x10000 ? "7F" : "7E", firstAdr & 0xFFFF, firstAdr >= 0 ? s->ram[firstAdr] : 0, firstAdr >= 0 ? work[firstAdr] : 0);
      }
    } else if (c->k != 0xC3 && !(target != 0xC301E4 && c->k == 0xC6)) intr = 1;
    cpu_runOpcode(s->cpu);
  }
  for (int k = 0; k < nSite; k++)
    printf("wipeaudit: %06X from %06X: %d call(s) (mode 1 %d, mode 2 %d, other %d; fills %d, ends %d) X=%04X%s DB=%02X%s -> %d / %d identical\n",
           site[k].target, site[k].ret, site[k].n, site[k].mode1, site[k].mode2, site[k].other, site[k].fills, site[k].ends,
           site[k].x, site[k].xVaries ? " (varies)" : "", site[k].db, site[k].dbVaries ? " (varies)" : "", site[k].same, site[k].n);
  printf("wipeaudit: %d / %d calls identical to the cartridge on all 128 KB but the dead stack, %d interrupted (not graded), over %d frames from %s\n",
         same, total, interrupted, frames, statePath);
  free(img); CtOracleDestroy(s); free(rom);
  return same == total ? 0 : 1;
}
static int runXlatCmp(const char* romPath, const char* statePath, int frames) {
  uint8_t* romO = NULL, *romP = NULL;
  Snes* o = ctLoadStateOracle(romPath, statePath, &romO);
  Snes* p = o ? ctLoadStateOracle(romPath, statePath, &romP) : NULL;
  if (!o || !p) return 2;
  // XLATCMP_AT=<K:PPPP hex>: run the oracle to the first execution of that address (the stage's handoff, C30000) and
  // compare from there. XLATCMP_SEED=<list>: build the port's hardware as a host would, a fresh machine given the WRAM,
  // the CPU registers and the clock (beam, cycles, frame parity, the $42xx latches) plus whichever of `ppu`, `dma`,
  // `apu` the list names; the rest stays at power-on, so a green run shows the stage never reads it.
  { const char* at = getenv("XLATCMP_AT");
    if (at) {
      uint32_t want = (uint32_t)strtoul(at, NULL, 16); long g = 0;
      while ((((uint32_t)o->cpu->k << 16) | o->cpu->pc) != want && g++ < 50000000) cpu_runOpcode(o->cpu);
      printf("xlatcmp: oracle at %06X after %ld instructions (v=%u h=%u)\n", want, g, o->vPos, o->hPos);
      { const char* dw = getenv("XLATCMP_DUMPWRAM");       // the cartridge's 128 KB at the handoff, for a host to diff
        if (dw) { FILE* df = fopen(dw, "wb"); if (df) { fwrite(o->ram, 1, sizeof o->ram, df); fclose(df); }
                  printf("xlatcmp: oracle WRAM at %06X -> %s\n", want, dw); } }
      const char* seed = getenv("XLATCMP_SEED");
      if (seed && !strcmp(seed, "stage")) {
        // XLATCMP_SEED=stage: CtXlatStageOpen as a host calls it, given the oracle's WRAM and Y, then the oracle's SPC
        // loaded into the stage's. It grades the CT_XLAT_HANDOFF_* clock too, so it passes only from a state whose
        // handoff has that clock (boot f8314).
        CtOracleDestroy(p); p = NULL; free(romP); romP = NULL;
        int len = 0; romP = CtReadFile(romPath, &len);
        static CtXlatStage* st = NULL;
        st = CtXlatStageOpen(romP, len, o->ram, (uint8_t)o->cpu->a, NULL, o->cpu->y);
        if (!st) { printf("xlatcmp: CtXlatStageOpen refused $0384=%02X\n", (uint8_t)o->cpu->a); return 2; }
        p = CtXlatStageHardware(st);
        // XLATCMP_WRAM=<128 KB file>: the stage gets this WRAM instead of the oracle's (a host's handoff image, Belthasar
        // CT_XLAT_HANDOFF_WRAM); the first divergence is the first byte the stage reads that the host has wrong.
        // XLATCMP_PATCH=<adr=val,...> overrides bytes on top.
        { const char* hw = getenv("XLATCMP_WRAM");
          if (hw) { FILE* hf = fopen(hw, "rb"); size_t n = hf ? fread(p->ram, 1, sizeof p->ram, hf) : 0; if (hf) fclose(hf);
                    printf("xlatcmp: stage WRAM <- %s (%zu bytes)\n", hw, n); }
          const char* pa = getenv("XLATCMP_PATCH");
          for (const char* q = pa; q && *q; ) {
            char* e; unsigned long adr = strtoul(q, &e, 16); if (*e != '=') break;
            unsigned long val = strtoul(e + 1, &e, 16);
            if (adr < sizeof p->ram) p->ram[adr] = (uint8_t)val;
            q = (*e == ',') ? e + 1 : e;
          } }
        StateHandler* sv = sh_init(true, NULL, 0); apu_handleState(o->apu, sv);
        StateHandler* ld = sh_init(false, sv->data, sv->offset); apu_handleState(p->apu, ld);
        sh_free(ld); sh_free(sv);
        p->apuCatchupCycles = o->apuCatchupCycles;
        p->cycles = o->cycles;               // the absolute count only differs above the mod-8 the seed pins
        p->frames = o->frames;               // ...and the frame counter is only a counter
        printf("xlatcmp: port hardware = CtXlatStageOpen (v=%u h=%u cyc%%8=%lld even=%d) vs oracle (v=%u h=%u cyc%%8=%lld even=%d)\n",
               p->vPos, p->hPos, (long long)(CT_XLAT_HANDOFF_CYC8), p->ppu->evenFrame, o->vPos, o->hPos,
               (long long)(o->cycles % 8), o->ppu->evenFrame);
      } else if (seed) {
        CtOracleDestroy(p); free(romP); romP = NULL;
        int len = 0; romP = CtReadFile(romPath, &len);
        p = CtOracleCreate(romP, len, NULL);
        memcpy(p->ram, o->ram, sizeof p->ram);
        Cpu* pc_ = p->cpu; const Cpu* oc = o->cpu;
        pc_->a = oc->a; pc_->x = oc->x; pc_->y = oc->y; pc_->sp = oc->sp; pc_->pc = oc->pc; pc_->dp = oc->dp;
        pc_->k = oc->k; pc_->db = oc->db; pc_->c = oc->c; pc_->z = oc->z; pc_->v = oc->v; pc_->n = oc->n;
        pc_->i = oc->i; pc_->d = oc->d; pc_->xf = oc->xf; pc_->mf = oc->mf; pc_->e = oc->e;
        pc_->waiting = oc->waiting; pc_->stopped = oc->stopped; pc_->irqWanted = oc->irqWanted;
        pc_->nmiWanted = oc->nmiWanted; pc_->intWanted = oc->intWanted; pc_->resetWanted = false;
        p->hPos = o->hPos; p->vPos = o->vPos; p->frames = o->frames; p->cycles = o->cycles; p->syncCycle = o->syncCycle;
        p->apuCatchupCycles = o->apuCatchupCycles;
        p->hIrqEnabled = o->hIrqEnabled; p->vIrqEnabled = o->vIrqEnabled; p->nmiEnabled = o->nmiEnabled;
        p->hTimer = o->hTimer; p->vTimer = o->vTimer; p->inNmi = o->inNmi; p->irqCondition = o->irqCondition;
        p->inIrq = o->inIrq; p->inVblank = o->inVblank; p->autoJoyRead = o->autoJoyRead; p->autoJoyTimer = o->autoJoyTimer;
        p->ppuLatch = o->ppuLatch; p->multiplyA = o->multiplyA; p->multiplyResult = o->multiplyResult;
        p->divideA = o->divideA; p->divideResult = o->divideResult; p->fastMem = o->fastMem; p->openBus = o->openBus;
        p->ramAdr = o->ramAdr;
        memcpy(p->portAutoRead, o->portAutoRead, sizeof p->portAutoRead);
        p->ppu->evenFrame = o->ppu->evenFrame;
        // XLATCMP_PERTURB=<list>: scramble the registers the handoff leaves as the host had them (y, d, c, v), on both
        // machines so the lockstep holds; XLATCMP_HASHOUT records the frames to diff against an unscrambled run.
        { const char* pt = getenv("XLATCMP_PERTURB");
          if (pt) { Cpu* cs[2] = { pc_, o->cpu };
                    for (int q = 0; q < 2; q++) {
                      if (strchr(pt, 'y')) cs[q]->y ^= 0x5A5A; if (strchr(pt, 'd')) cs[q]->dp ^= 0x0F00;
                      if (strchr(pt, 'c')) cs[q]->c = !cs[q]->c; if (strchr(pt, 'v')) cs[q]->v = !cs[q]->v; }
                    printf("xlatcmp: perturbed %s\n", pt); } }
        #define XLATCMP_COPY(part, fn) do {                                                        \
          StateHandler* sv = sh_init(true, NULL, 0); fn(o->part, sv);                             \
          StateHandler* ld = sh_init(false, sv->data, sv->offset); fn(p->part, ld);               \
          sh_free(ld); sh_free(sv);                                                              \
        } while (0)
        if (strstr(seed, "ppu")) XLATCMP_COPY(ppu, ppu_handleState);
        if (strstr(seed, "dma")) XLATCMP_COPY(dma, dma_handleState);
        if (strstr(seed, "apu")) XLATCMP_COPY(apu, apu_handleState);
        #undef XLATCMP_COPY
        printf("xlatcmp: port hardware = fresh + WRAM + CPU + clock%s%s%s\n", strstr(seed, "ppu") ? " + ppu" : "",
               strstr(seed, "dma") ? " + dma" : "", strstr(seed, "apu") ? " + apu" : "");
      } else {
        long g2 = 0;
        while ((((uint32_t)p->cpu->k << 16) | p->cpu->pc) != want && g2++ < 50000000) cpu_runOpcode(p->cpu);
      }
    } }
  XlatCmp k; memset(&k, 0, sizeof k);
  k.o = o; k.f0 = p->frames; k.frames = frames; k.lastFrame = p->frames; k.seeded = getenv("XLATCMP_SEED") != NULL;
  CtXlat x; memset(&x, 0, sizeof x);
  x.snes = p; x.cpu = p->cpu; x.hook = xlatCmpHook; x.user = &k;
  // XLATCMP_PROG=wipe: the field's window wipe C3/01E4 (src/xlat/wipe_c3.c) instead of the stage -- from XLATCMP_AT=C3000E
  // its RTL reaches C0:22FE, the translation's exit, after one call.
  const char* prog = getenv("XLATCMP_PROG");
  int r = (prog && !strcmp(prog, "wipe")) ? CtXlat_wipe_c3(&x) : (prog && !strcmp(prog, "owwin")) ? CtXlat_owwin_c6(&x)
        : (prog && !strcmp(prog, "gwarp")) ? CtXlat_gwarp_fd(&x) : CtXlat_seq_c3(&x);   // gwarp: from XLATCMP_AT=FDFFF1
  if (r == CT_XLAT_MISS) printf("xlatcmp: the translation has no instruction at %06X (after %ld instructions)\n", x.failPc, k.steps);
  else if (r == CT_XLAT_BADOP) printf("xlatcmp: opcode at %06X is %02X, translated %02X\n", x.failPc, x.failGot, x.failWant);
  else if (r == CT_XLAT_BADBYTES) printf("xlatcmp: operand at %06X is %02X, translated %02X\n", x.failPc, x.failGot, x.failWant);
  else if (r == CT_XLAT_EXIT) printf("xlatcmp: the program exited at %02X:%04X after %ld instructions, frame %u\n", p->cpu->k, p->cpu->pc, k.steps, p->frames - k.f0);
  int ok = r == 1 || r == CT_XLAT_EXIT;
  printf("xlatcmp: %d frame(s) from %s -> %s (%ld instructions lockstepped)\n", frames, statePath,
         !(ok && !k.bad) ? "DIFFERS"
         : k.seeded ? "IDENTICAL -- registers, flags, clock and beam every instruction; WRAM and the picture every frame"
                    : "IDENTICAL -- registers, flags, clock and beam every instruction; WRAM/VRAM/CGRAM/OAM and the picture every frame",
         k.steps);
  CtOracleDestroy(p); CtOracleDestroy(o); free(romO); free(romP);
  return ok && !k.bad ? 0 : 1;
}

// --xlatphase <state> <handoffPc hex> <extraCycles> <frames>: how much a stage depends on its entry clock phase. Runs the
// oracle to <handoffPc>, idles <extraCycles> master cycles there, then prints one signature line per frame: the race's
// RNG accumulator $0386, the handshake bytes $1402/$1410 and CRCs of VRAM, OAM and the picture. Diff two delays.
static int runXlatPhase(const char* romPath, const char* statePath, uint32_t handoff, int extra, int frames) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  long guard = 0;
  while ((((uint32_t)s->cpu->k << 16) | s->cpu->pc) != handoff && guard++ < 20000000) cpu_runOpcode(s->cpu);
  printf("xlatphase: handoff %06X at v=%u h=%u cyc=%lld, delaying %d cycles\n", handoff, s->vPos, s->hPos,
         (long long)s->cycles, extra);
  if (extra > 0) snes_runCycles(s, extra);
  // XLATPHASE_APU=<n>: advance only the SPC by n of its cycles at the handoff.
  { const char* ap = getenv("XLATPHASE_APU"); if (ap) apu_runCycles(s->apu, atoi(ap)); }
  uint32_t f0 = s->frames;
  for (int k = 0; k < frames; k++) {
    uint32_t fr = s->frames;
    while (s->frames == fr) cpu_runOpcode(s->cpu);
    uint32_t pic = 0;
    for (int y = 0; y < 224; y++) pic ^= xlatCrc(&s->ppu->pixelBuffer[(y + (s->ppu->evenFrame ? 0 : 239)) * 2048], 2048) + (uint32_t)y;
    printf("f%03u rng=%02X hs=%02X/%02X vram=%08X oam=%08X pic=%08X\n", s->frames - f0, s->ram[0x386], s->ram[0x1402],
           s->ram[0x1410], xlatCrc((const uint8_t*)s->ppu->vram, sizeof s->ppu->vram), xlatCrc((const uint8_t*)s->ppu->oam, sizeof s->ppu->oam), pic);
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --xlatentries <state> <frames>: each entry into the $C3 sequence engine (C3:0000) and the gate warp: the frame, the
// beam, the master cycles mod 8 (what snes_syncCycles aligns on), the registers and the bytes a stage inherits ($0384 the
// entry, $0386 the C3/02DD accumulator), to tell whether two visits start from the same clock and history.
static int runXlatEntries(const char* romPath, const char* statePath, int frames) {
  uint8_t* rom = NULL;
  Snes* s = NULL;
  if (!strcmp(statePath, "boot")) {                  // `boot`: from power-on, no savestate (the attract's own history)
    int len = 0; rom = CtReadFile(romPath, &len);
    s = rom ? CtOracleCreate(rom, len, NULL) : NULL;
  } else s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  uint32_t f0 = s->frames;
  int inside = 0;
  while ((int)(s->frames - f0) < frames) {
    const Cpu* c = s->cpu;
    uint32_t pc = ((uint32_t)c->k << 16) | c->pc;
    // The gate warp's four entries (C0/3FE8-3FFC `JML $FD:FFF1/FFEB/FFE8/FFE5`).
    int gwEntry = (pc == 0xFDFFF1 || pc == 0xFDFFEB || pc == 0xFDFFE8 || pc == 0xFDFFE5);
    if ((pc == 0xC30000 || gwEntry) && !inside) {
      inside = !gwEntry;
      printf("xlatentries: f%u %02X:%04X v=%u h=%u cyc%%8=%lld cyc%%1364=%lld A=%04X X=%04X Y=%04X S=%04X D=%04X B=%02X P=%d%d%d%d%d%d%d%d $0386=%02X\n",
             s->frames - f0, (unsigned)(pc >> 16), (unsigned)(pc & 0xFFFF), s->vPos, s->hPos, (long long)(s->cycles % 8), (long long)(s->cycles % 1364), c->a, c->x, c->y,
             c->sp, c->dp, c->db, c->n, c->v, c->mf, c->xf, c->d, c->i, c->z, c->c, s->ram[0x386]);
      printf("xlatentries:   evenFrame=%d inVblank=%d inNmi=%d nmiEn=%d autoJoy=%d/%u fastMem=%d openBus=%02X ramAdr=%05X apuCatch=%.4f\n",
             s->ppu->evenFrame, s->inVblank, s->inNmi, s->nmiEnabled, s->autoJoyRead, s->autoJoyTimer, s->fastMem,
             s->openBus, s->ramAdr, s->apuCatchupCycles);
      // CT_XLATENTRIES_WRAM=<prefix>: the 128 KB WRAM at this entry to <prefix>_f<N>.wram, the cartridge's side of the
      // port's CT_XLAT_HANDOFF_WRAM.
      { const char* wp = getenv("CT_XLATENTRIES_WRAM");
        if (wp && *wp && !gwEntry) { char fn[1024]; snprintf(fn, sizeof fn, "%s_f%u.wram", wp, s->frames - f0);
          FILE* wf = fopen(fn, "wb"); if (wf) { fwrite(s->ram, 1, 0x20000, wf); fclose(wf); } } }
    }
    if (pc == 0x7E3000) {
      printf("xlatentries: f%u 7E:3000 $0384=%02X v=%u h=%u $0386=%02X\n", s->frames - f0, s->ram[0x384], s->vPos, s->hPos, s->ram[0x386]);
      inside = 0;
    }
    cpu_runOpcode(s->cpu);
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

#ifndef CT_ORACLE_ONLY   // modes main() dispatches only outside the oracle build (see main)
// --hdmabuild <in.wram> <out.wram>: run the field's HDMA table builder FD/C2C1 (native, src/hdma_table.c) on a
// 128 KB WRAM image and write the result, graded against the cartridge's WRAM before and after one call
// (tools/hdma_build_cmp.py: --hookpc FDC2C1 / the RTL with CT_HOOK_DUMPWRAM). --hdmabuildxlat runs the reference
// translation (src/xlat/hdma_fd.c on the vendored core) instead.
static int runHdmaBuild(int argc, char** argv) {
  long rl = 0; const uint8_t* rom = CtRomImage(&rl);
  static uint8_t w[0x20000];
  FILE* wf = fopen(argv[2], "rb"); if (!wf || fread(w, 1, sizeof w, wf) != sizeof w) { fprintf(stderr, "hdmabuild: bad WRAM\n"); return 1; }
  fclose(wf);
  int xl = !strcmp(argv[1], "--hdmabuildxlat");
  int r = xl ? CtXlatHdmaBuild(rom, rl, w) : CtHdmaBuildNative(w, rom, rl);
  FILE* of = fopen(argv[3], "wb"); if (of) { fwrite(w, 1, sizeof w, of); fclose(of); }
  printf("hdmabuild: FD/C2C1 (%s) -> %d ($0153 %02X)\n", xl ? "translation" : "native", r, w[0x0153]);
  return r == 0 ? 0 : 1;
}

// --hdmabuildcmp <prefix> <n>: grade the native builder against the cartridge's calls <prefix>_<k>_in.wram ->
// <prefix>_<k>_out.wram, k < n (ct.exe --hookpc FDC2C1 with CT_HOOK_DUMPCALLS; a missing pair, an interrupted call,
// is skipped). Exact: all 128 KB equal outside the stack page $0600-$06FF. Written: the entry's tables and data
// ($7F:0F80-$1E26) and DP $01D9-$01EF are poisoned with $5A and with $A5 and built again; a byte both builds agree
// on is one the builder wrote, and it must match the cartridge's. Prints `hdmabuildcmp: call <k> ...` for a
// failing call and one `hdmabuildcmp: key <k> <set> <mode> <n> <dfd> <df9> <tail> <b7> <odd>` census line a call.
static int runHdmaBuildCmp(int argc, char** argv) {
  long rl = 0; const uint8_t* rom = CtRomImage(&rl);
  int n = atoi(argv[3]); long calls = 0, exact = 0, written = 0, bad = 0;
  static uint8_t ci[0x20000], co[0x20000], nw[0x20000], p0[0x20000], p1[0x20000];
  static const int pr[2][2] = { { 0x10F80, 0x11E27 }, { 0x01D9, 0x01F0 } };   // not $1DFB: the wave's step, read then stepped
  for (int k = 0; k < n; k++) {
    char fi[1024], fo[1024]; snprintf(fi, sizeof fi, "%s_%d_in.wram", argv[2], k); snprintf(fo, sizeof fo, "%s_%d_out.wram", argv[2], k);
    FILE* a = fopen(fi, "rb"); FILE* b = fopen(fo, "rb");
    int ok = a && b && fread(ci, 1, sizeof ci, a) == sizeof ci && fread(co, 1, sizeof co, b) == sizeof co;
    if (a) fclose(a); if (b) fclose(b);
    if (!ok) continue;
    calls++;
    memcpy(nw, ci, sizeof nw); memcpy(p0, ci, sizeof p0); memcpy(p1, ci, sizeof p1);
    for (int q = 0; q < 2; q++) { memset(p0 + pr[q][0], 0x5A, pr[q][1] - pr[q][0]); memset(p1 + pr[q][0], 0xA5, pr[q][1] - pr[q][0]); }
    if (CtHdmaBuildNative(nw, rom, rl) || CtHdmaBuildNative(p0, rom, rl) || CtHdmaBuildNative(p1, rom, rl)) {
      bad++; printf("hdmabuildcmp: call %d: the builder refused ($0126 %02X $0153 %02X)\n", k, ci[0x0126], ci[0x0153]); continue; }
    int d = -1, nd = 0;
    for (int i = 0; i < 0x20000; i++) if ((i < 0x0600 || i >= 0x0700) && nw[i] != co[i]) { if (d < 0) d = i; nd++; }
    int wd = -1, nwd = 0; long wr = 0;
    for (int q = 0; q < 2; q++) for (int i = pr[q][0]; i < pr[q][1]; i++)
      if (p0[i] == p1[i]) { wr++; if (p0[i] != co[i]) { if (wd < 0) wd = i; nwd++; } }
    written += wr;
    if (d < 0 && wd < 0) exact++;
    else { bad++;
      int at = d >= 0 ? d : wd; const uint8_t* got = d >= 0 ? nw : p0;
      printf("hdmabuildcmp: call %d ($0126 %02X $0127 %02X $0153 %02X): %d byte(s) differ, %d written byte(s) wrong; first %s:%04X cartridge %02X native %02X\n",
             k, ci[0x0126], ci[0x0127], ci[0x0153], nd, nwd, at < 0x10000 ? "7E" : "7F", at & 0xFFFF, co[at], got[at]); }
    int setB = !(ci[0x0153] & 1) || ci[0x0126] >= 3, md = ci[0x0126] % 3;
    if (md && !ci[0x0127]) md = 0;
    printf("hdmabuildcmp: key %d %c %d %02X %d %d %d %d %d\n", k, setB ? 'B' : 'A', md, ci[0x0127], ci[0x1DFD] != 0, ci[0x1DF9] != 0,
           (ci[0x1DF9] | ci[0x1DFA] | ci[0x1DFD] | ci[0x1DFE]) != 0, md == 0 && (ci[0x0153] & 0x80), ci[0x10351] & 1);
  }
  printf("hdmabuildcmp: %ld calls, %ld exact, %ld written bytes, %ld wrong\n", calls, exact, written, bad);
  return bad ? 1 : 0;
}

// --hdmafuzz <N> [seed] [base.wram]: N random WRAM images (every mode of both sets, every branch: `$0126` 0..5 under
// bit 0 set / 0..2 clear, `$0127` 0..FF, the wave's `$1DF9` / `$1DFD` / `$1DFB`, `$53` bit 7, `$7F:0351`'s parity,
// the rest random) through the native builder and the translation; prints the first differing byte and a census.
static int runHdmaFuzz(int argc, char** argv) {
  long rl = 0; const uint8_t* rom = CtRomImage(&rl);
  long n = strtol(argv[2], NULL, 0);
  uint32_t rs = argc >= 4 ? (uint32_t)strtoul(argv[3], NULL, 0) : 1u;
  static uint8_t base[0x20000], a[0x20000], b[0x20000];
  int haveBase = 0;
  if (argc == 5) { FILE* bf = fopen(argv[4], "rb"); haveBase = bf && fread(base, 1, sizeof base, bf) == sizeof base; if (bf) fclose(bf);
                   if (!haveBase) { fprintf(stderr, "hdmafuzz: bad WRAM %s\n", argv[4]); return 1; } }
#define HF_RND() (rs ^= rs << 13, rs ^= rs >> 17, rs ^= rs << 5, rs)
  static long cen[2][3][128];   // [set B][the mode run][branch key: n = 0, n > $28, ch2 wave, ch3 wave, tail wave, $53 bit 7, $0351 odd]
  long bad = 0, xfail = 0, nfail = 0;
  for (long k = 0; k < n; k++) {
    if (haveBase && (k & 1)) memcpy(a, base, sizeof a);
    else for (int i = 0; i < 0x20000; i += 4) { uint32_t v = HF_RND(); memcpy(a + i, &v, 4); }
    int setA = HF_RND() & 1;
    a[0x0153] = (uint8_t)((a[0x0153] & 0xFE) | setA);
    if (HF_RND() & 1) a[0x0153] &= 0x7F;
    a[0x0126] = (uint8_t)(HF_RND() % (setA ? 6 : 3));
    unsigned r = HF_RND() & 7;
    a[0x0127] = (uint8_t)(r == 0 ? 0 : r < 5 ? HF_RND() % 0x29 : r == 5 ? 0x28 : HF_RND());
    for (int q = 0; q < 2; q++) { unsigned z = HF_RND() & 3;   // $1DF9 / $1DFD: off, low byte only, high byte only, both
      unsigned ad = q ? 0x1DFD : 0x1DF9; a[ad] = (z & 1) ? (uint8_t)(HF_RND() | 1) : 0; a[ad + 1] = (z & 2) ? (uint8_t)(HF_RND() | 1) : 0; }
    memcpy(b, a, sizeof b);
    int rx = CtXlatHdmaBuild(rom, rl, a);
    int rn = CtHdmaBuildNative(b, rom, rl);
    if (rx) { xfail++; continue; }
    if (rn) { nfail++; continue; }
    int d = -1; for (int i = 0; i < 0x20000; i++) if (a[i] != b[i]) { d = i; break; }
    unsigned md = a[0x0126] % 3, nn = a[0x0127];
    int setB = !setA || a[0x0126] >= 3;
    int key = (nn == 0) | (nn > 0x28) << 1 | (a[0x1DFD] != 0) << 2 | (a[0x1DF9] != 0) << 3 |
              ((a[0x1DF9] | a[0x1DFA] | a[0x1DFD] | a[0x1DFE]) != 0) << 4 | ((a[0x0153] >> 7) & 1) << 5 | (a[0x10351] & 1) << 6;
    cen[setB][md][key]++;
    if (d >= 0) { if (bad++ < 8) printf("hdmafuzz: image %ld ($0126 %02X $0127 %02X $0153 %02X) differs at %c:%04X: translation %02X native %02X\n",
                                       k, a[0x0126], nn, a[0x0153], d < 0x10000 ? 'E' : 'F', d & 0xFFFF, a[d], b[d]); }
  }
#undef HF_RND
  printf("hdmafuzz: %ld images, %ld differ, %ld translation stops, %ld native refusals\n", n, bad, xfail, nfail);
  for (int sb = 0; sb < 2; sb++) for (int md = 0; md < 3; md++) {
    int keys = 0; long imgs = 0;
    for (int q = 0; q < 128; q++) if (cen[sb][md][q]) { keys++; imgs += cen[sb][md][q]; }
    printf("hdmafuzz: set %c mode %d: %ld images, %d of the 128 branch keys\n", sb ? 'B' : 'A', md, imgs, keys);
  }
  return bad || xfail || nfail ? 1 : 0;
}

// --racestep <in.wram>: run the race's per-frame task $7E:485D (src/seq_race.c, CtRaceStep485D) once over a 128 KB
// WRAM image and print every byte it changed, graded against `--callrom 7E485D --writes` from the same frame's
// state (tools/race_step_cmp.py). The sound callbacks print what the ROM would post.
static int runRaceStep(int argc, char** argv) {
  static uint8_t w0[0x20000], w[0x20000];
  FILE* wf = fopen(argv[2], "rb"); if (!wf || fread(w0, 1, sizeof w0, wf) != sizeof w0) { fprintf(stderr, "racestep: bad WRAM\n"); return 1; }
  fclose(wf);
  memcpy(w, w0, sizeof w);
  CtRaceIo io; memset(&io, 0, sizeof io);
  io.apu = racestepApu; io.sfx = racestepSfx; io.post = racestepPost; io.ctx = w;
  static uint8_t rsRom[0x600000];
  { FILE* rf = fopen(DEFAULT_ROM, "rb"); if (rf) { io.romLen = (long)fread(rsRom, 1, sizeof rsRom, rf); fclose(rf); io.rom = rsRom; } }
  unsigned task = argc == 4 ? (unsigned)strtoul(argv[3], NULL, 16) : 0x485D, t = task;
  if (task == 0x485D) t = CtRaceStep485D(w, &io);
  else if (task == 0x4339) CtRaceTask4339(w);
  else if (task == 0x42BD) CtRaceTask42BD(w);
  else if (task == 0x3749 || task == 0x3754) { if (CtRaceScript(w, task == 0x3749 ? 0x0A00 : 0x0B00, &io) < 0) return 1; }
  else { fprintf(stderr, "racestep: task %04X is not ported\n", task); return 1; }
  printf("racestep: task -> %04X\n", t);
  for (int a = 0; a < 0x20000; a++) if (w[a] != w0[a]) printf("  w %06X = %02X\n", a < 0x10000 ? 0x7E0000 + a : 0x7F0000 + (a - 0x10000), w[a]);
  return 0;
}

// --racestage <in.wram> <operand> <frames> <btnscript> <ADDR:LEN,...>: the race's stage natively (src/seq_race.c)
// from a field WRAM at the hand-off: CtRaceStageOpen, then one CtRaceStageFrame a frame with the btnscript's pad
// (`hexbtn:frames`, LakeSnes order, converted to the $4218 word), printing the regions on change in --monitor's
// format (`fN  7EAAAA=HH..`, frame 0 = the state after the setup). tools/race_stage_cmp.py grades it.
static int runRaceStage(int argc, char** argv) {
  static uint8_t w[0x20000], rsRom2[0x600000];
  FILE* wf = fopen(argv[2], "rb"); if (!wf || fread(w, 1, sizeof w, wf) != sizeof w) { fprintf(stderr, "racestage: bad WRAM\n"); return 1; }
  fclose(wf);
  CtRaceIo io; memset(&io, 0, sizeof io);
  { FILE* rf = fopen(DEFAULT_ROM, "rb"); if (rf) { io.romLen = (long)fread(rsRom2, 1, sizeof rsRom2, rf); fclose(rf); io.rom = rsRom2; } }
  io.ctx = w; io.post = racestagePost;
  int frames = atoi(argv[4]);
  uint16_t* pads = (uint16_t*)calloc((size_t)frames + 2, sizeof *pads);
  { int f = 0; const char* p = argv[5];
    while (*p && f <= frames) { const char* p0 = p; unsigned m = (unsigned)strtoul(p, (char**)&p, 16);
      if (p == p0) break;                            // malformed token: stop, never spin (as ctBtnNext)
      if (*p == ':') p++;
      int n = (int)strtol(p, (char**)&p, 10); if (*p == ',') p++;
      static const uint16_t map[12] = { 0x8000, 0x4000, 0x2000, 0x1000, 0x0800, 0x0400, 0x0200, 0x0100, 0x0080, 0x0040, 0x0020, 0x0010 };
      uint16_t j = 0; for (int b = 0; b < 12; b++) if (m & (1u << b)) j |= map[b];
      for (int k = 0; k < n && f <= frames; k++) pads[f++] = j; } }
  unsigned ra[64], rl[64]; int nr = 0;
  { const char* p = argv[6]; while (*p && nr < 64) { const char* p0 = p; ra[nr] = (unsigned)strtoul(p, (char**)&p, 16);
      if (p == p0) break;                            // malformed region: stop, no zero-filled slots
      if (*p == ':') p++;
      rl[nr] = (unsigned)strtoul(p, (char**)&p, 10); nr++; if (*p == ',') p++; } }
  if (CtRaceStageOpen(w, (uint8_t)strtoul(argv[3], NULL, 16), &io) < 0) { printf("racestage: open failed\n"); return 1; }
  static uint8_t last[0x20000]; int first = 1;
  for (int f = 0; f <= frames; f++) {
    int st = f ? CtRaceStageFrame(w, pads[f], &io) : 0;
    int ch = first; for (int k = 0; k < nr && !ch; k++) for (unsigned b = 0; b < rl[k]; b++) { unsigned a = (ra[k] + b) & 0x1FFFF; if (w[a] != last[a]) { ch = 1; break; } }
    if (ch) {
      printf("  f%-6d", f);
      for (int k = 0; k < nr; k++) { printf("  7E%04X=", ra[k] & 0xFFFF); for (unsigned b = 0; b < rl[k]; b++) printf("%02X", w[(ra[k] + b) & 0x1FFFF]); }
      printf("\n");
      for (int k = 0; k < nr; k++) for (unsigned b = 0; b < rl[k]; b++) last[(ra[k] + b) & 0x1FFFF] = w[(ra[k] + b) & 0x1FFFF];
      first = 0;
    }
    if (st == 1) { printf("racestage: END at frame %d\n", f); CtRaceStageClose(w, &io); break; }
    if (st == 2) { printf("racestage: soft reset at frame %d\n", f); break; }
  }
  free(pads);
  return 0;
}

// --seqstage <state> <operand> <frames> <btnscript> <ADDR:LEN,...> [hold]: a $C3 stage natively (the race,
// src/seq_race.c, or the ending, src/seq_ending.c, by the operand) from an oracle state at the hand-off: its WRAM,
// and its sound processor seeded into the port's CtAudio (the stage's posts go to it; a script's `F5` reads its
// port 2). `hold` frames of SPC run before the first NMI (the setup's black frames); then one NMI and one frame of
// SPC a frame, the regions printed on change in --monitor's format. tools/ending_stage_cmp.py grades it.
static int runSeqStage(int argc, char** argv) {
  static uint8_t w[0x20000];
  uint8_t* srom = NULL;
  Snes* ss = ctLoadStateOracle(DEFAULT_ROM, argv[2], &srom);
  if (!ss) { printf("seqstage: cannot load %s\n", argv[2]); return 1; }
  memcpy(w, ss->ram, sizeof w);
  int rlv = 0; uint8_t* rimg = CtReadFile(DEFAULT_ROM, &rlv);
  if (!rimg) { printf("seqstage: no ROM\n"); return 1; }
  CtAudio* sa = CtAudioInit(rimg, rlv);
  if (!sa) { printf("seqstage: CtAudioInit failed\n"); return 1; }
  CtAudioSeedFromApu(sa, ss->apu);
  CtRaceIo io; memset(&io, 0, sizeof io);
  io.ctx = sa; io.rom = rimg; io.romLen = rlv;
  io.post = seqstagePost; io.port = seqstagePort; io.field = seqstageField; io.postFrames = seqstagePostFrames; g_seqstageWram = w;
  int frames = atoi(argv[4]), hold = argc == 8 ? atoi(argv[7]) : 0;
  uint8_t op = (uint8_t)strtoul(argv[3], NULL, 16);
  uint16_t* pads = (uint16_t*)calloc((size_t)frames + 2, sizeof *pads);
  { int f = 0; const char* p = argv[5];
    while (*p && f <= frames) { const char* p0 = p; unsigned m = (unsigned)strtoul(p, (char**)&p, 16);
      if (p == p0) break;                            // malformed token: stop, never spin (as ctBtnNext)
      if (*p == ':') p++;
      int n = (int)strtol(p, (char**)&p, 10); if (*p == ',') p++;
      static const uint16_t map[12] = { 0x8000, 0x4000, 0x2000, 0x1000, 0x0800, 0x0400, 0x0200, 0x0100, 0x0080, 0x0040, 0x0020, 0x0010 };
      uint16_t j = 0; for (int b = 0; b < 12; b++) if (m & (1u << b)) j |= map[b];
      for (int k = 0; k < n && f <= frames; k++) pads[f++] = j; } }
  unsigned ra[64], rl[64]; int nr = 0;
  { const char* p = argv[6]; while (*p && nr < 64) { const char* p0 = p; ra[nr] = (unsigned)strtoul(p, (char**)&p, 16);
      if (p == p0) break;                            // malformed region: stop, no zero-filled slots
      if (*p == ':') p++;
      rl[nr] = (unsigned)strtoul(p, (char**)&p, 10); nr++; if (*p == ',') p++; } }
  int ending = CtEndingStageHas(op), e3 = CtEntry3StageHas(op), e4 = CtEntry4StageHas(op), e7 = CtEntry7StageHas(op), e6 = CtEntry6StageHas(op), e5 = CtEntry5StageHas(op);
  if ((ending ? CtEndingStageOpen(w, op, &io) : e3 ? CtEntry3StageOpen(w, op, &io) : e4 ? CtEntry4StageOpen(w, op, &io)
              : e7 ? CtEntry7StageOpen(w, op, &io) : e6 ? CtEntry6StageOpen(w, op, &io) : e5 ? CtEntry5StageOpen(w, op, &io)
              : CtRaceStageOpen(w, op, &io)) < 0) {
    printf("seqstage: open failed\n"); return 1; }
  for (int k = 0; k < hold; k++) CtAudioFrame(sa);
  g_seqstageField = (ss->ppu->evenFrame ? 1 : 0) ^ ((hold - 1) & 1);   // the frames started from the hand-off to frame 0
  static uint8_t last[0x20000]; int first = 1;
  for (int f = 0; f <= frames; f++) {
    int st = 0;
    if (f) { g_seqstageField ^= 1;
             st = ending ? CtEndingStageFrame(w, pads[f], &io) : e3 ? CtEntry3StageFrame(w, pads[f], &io)
                : e4 ? CtEntry4StageFrame(w, pads[f], &io)
                : e7 ? CtEntry7StageFrame(w, pads[f], &io) : e6 ? CtEntry6StageFrame(w, pads[f], &io)
                : e5 ? CtEntry5StageFrame(w, pads[f], &io) : CtRaceStageFrame(w, pads[f], &io);
             CtAudioFrame(sa); }
    int ch = first; for (int k = 0; k < nr && !ch; k++) for (unsigned b = 0; b < rl[k]; b++) { unsigned a = (ra[k] + b) & 0x1FFFF; if (w[a] != last[a]) { ch = 1; break; } }
    if (ch) {
      printf("  f%-6d", f);
      for (int k = 0; k < nr; k++) { printf("  7E%04X=", ra[k] & 0xFFFF); for (unsigned b = 0; b < rl[k]; b++) printf("%02X", w[(ra[k] + b) & 0x1FFFF]); }
      printf("\n");
      for (int k = 0; k < nr; k++) for (unsigned b = 0; b < rl[k]; b++) last[(ra[k] + b) & 0x1FFFF] = w[(ra[k] + b) & 0x1FFFF];
      first = 0;
    }
    if (st == 1) { printf("seqstage: END at frame %d\n", f);
                   if (ending) CtEndingStageClose(w, &io); else if (e3) CtEntry3StageClose(w, &io);
                   else if (e4) CtEntry4StageClose(w, &io); else if (e6) CtEntry6StageClose(w, &io);
                   else if (e5) CtEntry5StageClose(w, &io); else CtRaceStageClose(w, &io); break; }
    if (st == 2) { printf("seqstage: soft reset at frame %d\n", f); if (e7) CtEntry7StageClose(w, &io); break; }
  }
  free(pads);
  return 0;
}
#endif

// C2/62ED, the overworld's per-cell region nibble (the player's position -> music zone, `$1B9B,X` -> song, C2/2F25),
// micro-executed against CtWorldRegion. The grid is seeded so each byte's two nibbles differ: on world 0's own data
// a swapped even/odd select does not show.
static int runSweepOwRegion(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  uint8_t* r = s->ram;
  // A grid whose high and low nibbles NEVER match, so every cell discriminates the select.
  for (int i = 0; i < 3072; i++) {
    uint8_t hi = (uint8_t)((i * 7 + 1) & 0x0F), lo = (uint8_t)((i * 11 + 6) & 0x0F);
    if (hi == lo) lo = (uint8_t)((lo + 1) & 0x0F);
    r[0x7200 + i] = (uint8_t)((hi << 4) | lo);
  }
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0, nDistinct = 0;
  for (int row = 0; row < 64; row++)
    for (int col = 0; col < 96; col++) {
      r[0x0000] = (uint8_t)col; r[0x0001] = (uint8_t)row;
      uint8_t mine = CtWorldRegion(r, col, row);
      // DB must be $00: `62F5 STA $4202` is ABSOLUTE, so a $7E data bank would write WRAM instead of
      // the multiplier and the row offset would come back as whatever $4216 last held.
      CtCallSetup in = { 0xC262ED, 0, 0, 0, 0x0000, 0x0000, 1, 0, 0, 0, 200000 };
      CtCallResult out;
      if (!CtOracleCallRoutine(s, &in, &out)) { lost++; continue; }
      calls++;
      uint8_t theirs = (uint8_t)(out.regs.a & 0xFF);
      if (mine == theirs) ok++;
      else { bad++; if (shown < 10) { shown++;
        printf("  62ED mism col=%d row=%d byte=%02X: C=%X ROM=%X\n",
               col, row, r[0x7200 + row * 48 + (col >> 1)], mine, theirs); } }
      if ((r[0x7200 + row * 48 + (col >> 1)] >> 4) != (r[0x7200 + row * 48 + (col >> 1)] & 0x0F)) nDistinct++;
    }
  printf("sweepowregion: CtWorldRegion vs micro-executed C2/62ED -> %d/%d byte-exact "
         "(%d mismatch, %d lost); %d/%d cells have DIFFERING nibbles, so the even/odd select is graded\n",
         ok, calls, bad, lost, nDistinct, calls);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// C0/305D, the arrival snap (the path C0/5129 takes on arrival when $1C81,X bit 0 is set), against
// ctArriveSnap305D. The sub-tile seeds straddle the X centre ($80) and the Y bottom ($F0) with a non-zero low
// nibble, since `AND #F0` drops the sub-pixel ($8F and $80 behave alike).
static int runSweepSnap(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  const int idx = 2;
  static const int SUB[] = { 0x00, 0x0F, 0x70, 0x7F, 0x80, 0x8F, 0x90, 0xF0, 0xFF };
  static const int HI[]  = { 0x00, 0x13 };            // the position's high byte must not matter
  int ok = 0, bad = 0, calls = 0, lost = 0, shown = 0;
  for (int xi = 0; xi < 9; xi++)
   for (int yi = 0; yi < 9; yi++)
    for (int hi = 0; hi < 2; hi++) {
      uint8_t* r = s->ram;
      r[0x1800 + idx] = (uint8_t)SUB[xi]; r[0x1801 + idx] = (uint8_t)HI[hi];
      r[0x1880 + idx] = (uint8_t)SUB[yi]; r[0x1881 + idx] = (uint8_t)HI[hi];
      r[0x1900 + idx] = 0x5A; r[0x1980 + idx] = 0x5A; r[0x1A01 + idx] = 0x5A;   // poison
      r[0x016D] = (uint8_t)idx; r[0x016E] = 0;
      memcpy(work, r, 0x20000);
      int my = ctSweepSnapCall(work, idx);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = (uint16_t)idx; s->cpu->y = 0;
      s->cpu->c = false;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC0; s->cpu->pc = 0x305D;
      if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
      calls++;
      int oc = s->cpu->c ? 1 : 0;
      int diff = (my != oc)
              || work[0x1900 + idx] != r[0x1900 + idx]
              || work[0x1980 + idx] != r[0x1980 + idx]
              || work[0x1A01 + idx] != r[0x1A01 + idx]
              || work[0x1800 + idx] != r[0x1800 + idx]
              || work[0x1880 + idx] != r[0x1880 + idx];
      if (!diff) ok++;
      else { bad++;
        if (shown < 10) { shown++;
          printf("  305D mism x%02X y%02X hi%02X: C c=%d vx=%02X vy=%02X t=%02X  RO c=%d vx=%02X vy=%02X t=%02X\n",
                 SUB[xi], SUB[yi], HI[hi], my, work[0x1900+idx], work[0x1980+idx], work[0x1A01+idx],
                 oc, r[0x1900+idx], r[0x1980+idx], r[0x1A01+idx]); } }
    }
  printf("sweepsnap: ctArriveSnap305D vs micro-executed C0/305D -> %d/%d byte-exact (%d mismatch, %d lost)\n",
         ok, calls, bad, lost);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// The Y-sorted sprite list, C0/A98A (unlink) and C0/A9CD (link), which bracket C0/AB45 in the movement pass,
// against CtObjListUnlink / CtObjListLink. The chain order depends on history (--checksort shows a rebuild from
// scratch does not reproduce it), so the list must be maintained incrementally. The seeds include incoherent
// states (a flag that says linked while prev/next disagree, a bucket head that does not point at us): the ROM
// validates none of it and branches on the flag and the signs of prev/head.
static int runSweepList(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  const int idx = 2;
  static const int FLAG[] = { 0x80, 0x00 };            // bit7 = out of the list
  static const int PREV[] = { 0x80, 0x04, 0x10 };      // $80 = we are the head
  // $FF as well as $80: A9AD stores A, and on the head arm with a negative next A still holds that
  // next rather than $80.
  static const int NEXT[] = { 0x80, 0x06, 0x20, 0xFF };// $80/$FF = we are the tail
  static const int SY[]   = { 0x00, 0x33, 0x80, 0xFF };// -> buckets 0, $18, $40, $7E
  static const int HEAD[] = { 0x80, -1, 0x0A };        // empty / points at us / points at another
  int uOk = 0, uBad = 0, uShown = 0, uCalls = 0;
  int lOk = 0, lBad = 0, lShown = 0, lCalls = 0, lost = 0;
  for (int which = 0; which < 2; which++)
   for (int fi = 0; fi < 2; fi++)
    for (int pi = 0; pi < 3; pi++)
     for (int ni = 0; ni < 4; ni++)
      for (int yi = 0; yi < 4; yi++)
       for (int hi = 0; hi < 3; hi++) {
         uint8_t* r = s->ram;
         // A distinguishable pattern across both pages, so any stray write shows. $0F00 is inside the
         // window: A9BC stores through Y with no sign test, so the tail case writes $0E80 + $80 = $0F00,
         // object 0's activation latch, as the ROM does.
         for (int k = 0; k < 0x180; k++) r[0x0E00 + k] = (uint8_t)(0x11 + k * 0x07);
         r[0x0E01 + idx] = (uint8_t)FLAG[fi];
         r[0x0E80 + idx] = (uint8_t)PREV[pi];
         r[0x0E81 + idx] = (uint8_t)NEXT[ni];
         r[0x0A80 + idx] = (uint8_t)SY[yi]; r[0x0A81 + idx] = 0x01;   // bit8 set: must not bucket
         int bucket = (SY[yi] >> 1) & 0xFE;
         r[0x0E00 + bucket] = (uint8_t)(HEAD[hi] < 0 ? idx : HEAD[hi]);
         r[0x016D] = (uint8_t)idx; r[0x016E] = 0;
         memcpy(work, r, 0x20000);
         if (which == 0) CtObjListUnlink(work, idx); else CtObjListLink(work, idx);
         // Both open with SEP #30, so the entry widths are their own business.
         s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
         s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
         s->cpu->x = (uint16_t)idx; s->cpu->c = false;
         s->cpu->waiting = false; s->cpu->stopped = false;
         s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
         s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
         s->cpu->k = 0xC0; s->cpu->pc = (uint16_t)(which == 0 ? 0xA98A : 0xA9CD);
         if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
         int diff = 0;
         for (int k = 0; k < 0x180; k++) if (work[0x0E00 + k] != r[0x0E00 + k]) { diff = 1; break; }
         if (which == 0) {
           uCalls++;
           if (!diff) uOk++;
           else { uBad++;
             if (uShown < 8) { uShown++;
               printf("  A98A mism f%02X p%02X n%02X y%02X h%02X: C %02X/%02X/%02X head=%02X  RO %02X/%02X/%02X head=%02X\n",
                      FLAG[fi], PREV[pi], NEXT[ni], SY[yi], HEAD[hi] < 0 ? idx : HEAD[hi],
                      work[0x0E01+idx], work[0x0E80+idx], work[0x0E81+idx], work[0x0E00+bucket],
                      r[0x0E01+idx], r[0x0E80+idx], r[0x0E81+idx], r[0x0E00+bucket]); } }
         } else {
           lCalls++;
           if (!diff) lOk++;
           else { lBad++;
             if (lShown < 8) { lShown++;
               printf("  A9CD mism f%02X p%02X n%02X y%02X h%02X: C %02X/%02X/%02X head=%02X  RO %02X/%02X/%02X head=%02X\n",
                      FLAG[fi], PREV[pi], NEXT[ni], SY[yi], HEAD[hi] < 0 ? idx : HEAD[hi],
                      work[0x0E01+idx], work[0x0E80+idx], work[0x0E81+idx], work[0x0E00+bucket],
                      r[0x0E01+idx], r[0x0E80+idx], r[0x0E81+idx], r[0x0E00+bucket]); } }
         }
       }
  printf("sweeplist: CtObjListUnlink vs C0/A98A -> %d/%d byte-exact (%d mismatch); "
         "CtObjListLink vs C0/A9CD -> %d/%d (%d mismatch, %d lost)\n",
         uOk, uCalls, uBad, lOk, lCalls, lBad, lost);
  CtOracleDestroy(s); free(rom);
  return (uBad || lBad) ? 1 : 0;
}

// The per-object screen position, C0/AB45 (read by the C0/CAD9 tree), against CtObjScreenPos over its six
// inputs. The X and Y seeds come from different indices into the same arrays, so a port that computed Y from
// the X inputs would differ.
static int runSweepScreen(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  const int idx = 2;
  static const int PH[]  = { 0x0000, 0x0003, 0x0007, 0x0008, 0xFFFF };  // AND #0007: 0,3,7,0,7
  static const int CAM[] = { 0x0000, 0x0020, 0x00FF, 0xAA40 };          // AND #00FF drops the high
  // The world seeds straddle the borrow both ways and give a bit 8 set without a borrow ($1F00 >> 4 = $1F0
  // against a small camera), so `ORA #0100` and `AND #01FF` are told apart.
  static const int W[]   = { 0x0000, 0x0100, 0x0800, 0x1F00, 0x8000, 0xFFF0 };
  static const int OUT[] = { 0x01D9, 0x01DA, 0x01DB, 0x01DC, 0x01DD, 0x01DE, 0x01DF, 0x01E0 };
  int ok = 0, bad = 0, shown = 0, calls = 0, lost = 0;
  for (int pi = 0; pi < 5; pi++)
   for (int ci = 0; ci < 4; ci++)
    for (int xi = 0; xi < 6; xi++)
     for (int yi = 0; yi < 6; yi++) {
       uint8_t* r = s->ram;
       int phX = PH[pi], phY = PH[(pi + 2) % 5];
       int camX = CAM[ci], camY = CAM[(ci + 1) % 4];
       int wx = W[xi], wy = W[yi];
       r[0x1D87] = (uint8_t)phX;  r[0x1D88] = (uint8_t)(phX >> 8);
       r[0x1D89] = (uint8_t)phY;  r[0x1D8A] = (uint8_t)(phY >> 8);
       r[0x1D0A] = (uint8_t)camX; r[0x1D0B] = (uint8_t)(camX >> 8);
       r[0x1D0E] = (uint8_t)camY; r[0x1D0F] = (uint8_t)(camY >> 8);
       r[0x1800 + idx] = (uint8_t)wx; r[0x1801 + idx] = (uint8_t)(wx >> 8);
       r[0x1880 + idx] = (uint8_t)wy; r[0x1881 + idx] = (uint8_t)(wy >> 8);
       r[0x0A00 + idx] = 0x5A; r[0x0A01 + idx] = 0x5A;                  // poison
       r[0x0A80 + idx] = 0x5A; r[0x0A81 + idx] = 0x5A;
       for (int k = 0; k < (int)(sizeof(OUT)/sizeof(OUT[0])); k++) r[OUT[k]] = 0x5A;
       r[0x016D] = (uint8_t)idx; r[0x016E] = 0;
       memcpy(work, r, 0x20000);
       CtObjScreenPos(work, idx);
       // AB45 opens with REP #20, so the entry M width is its own business; X stays 16-bit (the
       // routine never touches #10) and DB = $00 puts $1D0A/$1800 in WRAM.
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
       s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
       s->cpu->x = (uint16_t)idx; s->cpu->c = false;
       s->cpu->waiting = false; s->cpu->stopped = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       s->cpu->k = 0xC0; s->cpu->pc = 0xAB45;
       if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
       calls++;
       int diff = 0;
       if (work[0x0A00 + idx] != r[0x0A00 + idx] || work[0x0A01 + idx] != r[0x0A01 + idx]) diff = 1;
       if (work[0x0A80 + idx] != r[0x0A80 + idx] || work[0x0A81 + idx] != r[0x0A81 + idx]) diff = 1;
       for (int k = 0; k < (int)(sizeof(OUT)/sizeof(OUT[0])); k++)
         if (work[OUT[k]] != r[OUT[k]]) diff = 1;
       if (!diff) ok++;
       else {
         bad++;
         if (shown < 10) { shown++;
           printf("  AB45 mism ph%04X/%04X cam%04X/%04X w%04X/%04X: C %04X/%04X  RO %04X/%04X\n",
                  phX, phY, camX, camY, wx, wy,
                  work[0x0A00+idx] | (work[0x0A01+idx] << 8), work[0x0A80+idx] | (work[0x0A81+idx] << 8),
                  r[0x0A00+idx] | (r[0x0A01+idx] << 8), r[0x0A80+idx] | (r[0x0A81+idx] << 8)); }
       }
     }
  printf("sweepscreen: CtObjScreenPos vs micro-executed C0/AB45 -> %d/%d byte-exact (%d mismatch, %d lost)\n",
         ok, calls, bad, lost);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// The OBJ slot allocator, which fills $1700 and $0D00 for the CAD9 tree: C0/6F9A (the state dispatch and both
// claim paths) against CtObjSlotAlloc, and C0/7056 (the release) against CtObjSlotFree.
// The state is swept: C0/6F9A does `LDA $1100,X / ASL A / TAX / JSR ($6FA7,X)`, and the nine-entry table there
// sends seven states to $6FB9 (a bare RTS), so only states 3 and 4 allocate. States above 8 are not swept: the
// ROM would read $6FB9/$6FBA as a pointer, a case the engine cannot reach.
static int runSweepSlot(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  const int idx = 2;
  int lost = 0;

  // ---- Half A: C0/6F9A, the claim ----
  // The pool patterns make the two scans disagree. Class 0 walks $19 down to $01; every other class walks $0C
  // up to $16 in steps of two for a consecutive pair. Pattern 4 (evens free) separates them: class 0 finds $18,
  // the pair scan finds nothing.
  static const int STATE[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 0x83, 0xFF };
  static const int NPAT = 10;
  int aOk = 0, aBad = 0, aShown = 0, aCalls = 0;
  for (int si = 0; si < 11; si++)
    for (int cls = 0; cls < 4; cls++)
      for (int pi = 0; pi < NPAT; pi++) {
        uint8_t* r = s->ram;
        for (int k = 0; k < 0x20; k++) {
          int free_;
          switch (pi) {
            case 0: free_ = 1; break;                                  // everything free
            case 1: free_ = 0; break;                                  // everything taken
            case 2: free_ = (k == 0x19); break;                        // only the top single slot
            case 3: free_ = (k == 0x01); break;                        // only the bottom one: full scan
            case 4: free_ = ((k & 1) == 0); break;                     // evens free -> no pair exists
            case 5: free_ = (k == 0x0C || k == 0x0D); break;           // only the first pair
            case 6: free_ = (k == 0x16 || k == 0x17); break;           // only the last pair
            case 7: free_ = (k == 0x03 || k == 0x10 || k == 0x11); break;
            // Only slot 0 free: the single scan runs $19 down and ends on `BNE` at X=0, so slot 0 is
            // never handed out.
            case 8: free_ = (k == 0x00); break;
            // A free pair at an odd start: the pair scan steps by two and does not see $0D/$0E.
            default: free_ = (k == 0x0D || k == 0x0E); break;
          }
          r[0x0B88 + k] = (uint8_t)(free_ ? 0x80 : 0x02);
        }
        r[0x1100 + idx] = (uint8_t)STATE[si];
        r[0x1201 + idx] = (uint8_t)cls;
        r[0x0D00 + idx] = 0x5A; r[0x0D01 + idx] = 0x5A;                // poison, so a missing write shows
        r[0x1700 + idx] = 0x5A; r[0x1701 + idx] = 0x5A;
        r[0x016D] = (uint8_t)idx; r[0x016E] = 0;
        memcpy(work, r, 0x20000);
        int my = CtObjSlotAlloc(work, idx);
        // Entry is M8/X8: 6FD1 REP #20 / 6FFF SEP #20 bracket the only 16-bit stretch, and
        // `LDX #19` / `CPX #18` are one-byte operands. DB = $00 so `$1100,X` reaches WRAM.
        s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
        s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
        s->cpu->x = (uint16_t)idx; s->cpu->c = false;
        s->cpu->waiting = false; s->cpu->stopped = false;
        s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
        s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        s->cpu->k = 0xC0; s->cpu->pc = 0x6F9A;
        if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
        aCalls++;
        int oc = s->cpu->c ? 1 : 0;
        int diff = 0;
        for (int k = 0; k < 0x20; k++) if (work[0x0B88 + k] != r[0x0B88 + k]) diff = 1;
        if (work[0x0D00 + idx] != r[0x0D00 + idx] || work[0x0D01 + idx] != r[0x0D01 + idx]) diff = 1;
        if (work[0x1700 + idx] != r[0x1700 + idx] || work[0x1701 + idx] != r[0x1701 + idx]) diff = 1;
        // my < 0 = the RTS arms. The port names no carry there, but a bare RTS reached without touching P
        // keeps the entry carry (seeded 0), and that is graded.
        if (my < 0) { if (oc != 0) diff = 1; }
        else if (my != oc) diff = 1;
        if (!diff) aOk++;
        else {
          aBad++;
          if (aShown < 10) { aShown++;
            printf("  6F9A mism st%02X cls%d pat%d: C c=%d 0D00=%02X%02X 1700=%02X%02X  "
                   "RO c=%d 0D00=%02X%02X 1700=%02X%02X\n", STATE[si], cls, pi,
                   my, work[0x0D01+idx], work[0x0D00+idx], work[0x1701+idx], work[0x1700+idx],
                   oc, r[0x0D01+idx], r[0x0D00+idx], r[0x1701+idx], r[0x1700+idx]); }
        }
      }

  // ---- Half B: C0/7056, the release ----
  // The slot is recovered as $1700,X >> 5, so $1700 is driven directly, including values that are not
  // slot << 5. The release ignores the class and frees the pair iff the neighbour is also ours, so OWN
  // seeds the neighbour independently.
  static const int TMPL[] = { 0x0000, 0x0020, 0x0180, 0x01A0, 0x02C0, 0x0320, 0x0015, 0x03FF };
  static const int OWN[] = { 0, 1, 2, 3 };   // 0 = neither ours, 1 = slot only, 2 = both, 3 = neighbour only
  int fOk = 0, fBad = 0, fShown = 0, fCalls = 0;
  for (int ti = 0; ti < 8; ti++)
    for (int oi = 0; oi < 4; oi++) {
      uint8_t* r = s->ram;
      for (int k = 0; k < 0x20; k++) r[0x0B88 + k] = 0x04;             // owned by someone else
      int slot = (TMPL[ti] >> 5) & 0xFF;
      if (slot < 0x20) {
        if (OWN[oi] == 1 || OWN[oi] == 2) r[0x0B88 + slot] = (uint8_t)idx;
        if (OWN[oi] == 2 || OWN[oi] == 3) r[0x0B89 + slot] = (uint8_t)idx;
      }
      r[0x1700 + idx] = (uint8_t)TMPL[ti]; r[0x1701 + idx] = (uint8_t)(TMPL[ti] >> 8);
      r[0x016D] = (uint8_t)idx; r[0x016E] = 0;
      memcpy(work, r, 0x20000);
      int my = CtObjSlotFree(work, idx);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
      s->cpu->x = (uint16_t)idx; s->cpu->c = false;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC0; s->cpu->pc = 0x7056;
      if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
      fCalls++;
      int oc = s->cpu->c ? 1 : 0;
      int diff = (my != oc);
      for (int k = 0; k < 0x20; k++) if (work[0x0B88 + k] != r[0x0B88 + k]) diff = 1;
      if (!diff) fOk++;
      else {
        fBad++;
        if (fShown < 10) { fShown++;
          printf("  7056 mism tmpl%04X own%d slot%02X: C c=%d pool[%02X]=%02X/%02X  "
                 "RO c=%d pool[%02X]=%02X/%02X\n", TMPL[ti], OWN[oi], slot, my, slot,
                 work[0x0B88 + (slot & 0x1F)], work[0x0B89 + (slot & 0x1F)], oc, slot,
                 r[0x0B88 + (slot & 0x1F)], r[0x0B89 + (slot & 0x1F)]); }
      }
    }

  printf("sweepslot: CtObjSlotAlloc vs C0/6F9A -> %d/%d byte-exact (%d mismatch); "
         "CtObjSlotFree vs C0/7056 -> %d/%d (%d mismatch, %d lost)\n",
         aOk, aCalls, aBad, fOk, fCalls, fBad, lost);
  CtOracleDestroy(s); free(rom);
  return (aBad || fBad) ? 1 : 0;
}

// The two ends of the arena's lifecycle: C0/B701 (the release and the draw pass's per-object gate) against
// CtAnimRelease, and C0/CA76 (the FIFO drain that sets the order) against CtAnimDrainPass. With --sweepc98a (the
// enqueue) and --sweepcad9 (the visit) this covers the loop:
//   C0/00D3 JSR C0/A810  movement -> C0/C98A per object  = enqueue
//   C0/00D6 JSR C0/CA76  the drain -> C0/CAD9 per pop    = the E952 grant
//   C0/00DB BRL C0/B271  the draw  -> C0/B309 -> C0/B701 = the free
// C0/CA76 stops when the V counter (two $213D reads, CA88-CA91) reaches the word $6B/$6C. The start line is
// seeded through `snes->vPos`; see half B for which cases are graded (disasm/notes/anim_drain_cad9.md).
static int runSweepDrain(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  int lost = 0;

  // ---- Half A: C0/B701, the release + draw gate ----
  // The three class arms are one law: T = (class & 3) + 1 = the arena arity, and (n & 0x7F) < T means "not
  // fully staged". Class 3 tail-calls C0/C73A, outside that law (it reads no $1B00,X and frees nothing); C73A
  // ends in bare RTSs, so its carry is what its last ADC left (C97D's `ADC $C5` on path A, C7EF/C814's
  // `ADC #0008` on paths B and C).
  static const int NVAL[] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x7F,
                              0x80, 0x81, 0x82, 0x83, 0x84, 0xFF };   // $1B00,X
  static const int RPOOL[] = { 0x80808080, 0x02020202, 0x02808080, 0x80020280 };
  const int idx = 2;
  int rOk = 0, rBad = 0, rShown = 0, emitSkip = 0;
  for (int cls = 0; cls < 4; cls++)
    for (int ni = 0; ni < 12; ni++)
      for (int pi = 0; pi < 4; pi++) {
        uint8_t* r = s->ram;
        r[0x1201 + idx] = (uint8_t)cls;
        r[0x1B00 + idx] = (uint8_t)NVAL[ni];
        // The emitters' inputs. The three Y clamps are chosen by the object's screen Y (>= $100, $80..$FF,
        // <= $7F): `B796 STA $C5` is a 16-bit store that puts bit 8 into $C6.
        // The screen Y follows `pi` and its bit 8 `ni`, independently, so the reposition emitter reaches
        // path C (n = $80). pi = 1 gives $60, which with the live +4 seed carries while staying below $80:
        // the case that separates `BPL` from `BCC`.
        r[0x0A00 + idx] = (uint8_t)(0x30 + ni * 4); r[0x0A01 + idx] = (uint8_t)(ni & 1);
        static const int SY[4] = { 0x20, 0x60, 0xA0, 0xF0 };   // one per Y-range, plus a high one
        r[0x0A80 + idx] = (uint8_t)SY[pi]; r[0x0A81 + idx] = (uint8_t)(ni & 1);
        r[0x1700 + idx] = (uint8_t)(pi * 0x20); r[0x1701 + idx] = 0x00;
        // Seed both buffers with different junk: the reposition emitter reads the live record, the
        // instantiate one the staged record. Between them they cover the displacement ranges the clamps
        // branch on: bit 7 clear and set, and sums that straddle $E0 with and without a carry.
        for (int k = 0; k < 0x100; k++) { r[0x14802 + k] = (uint8_t)((k * 0x35) & 0xFF);
                                          r[0x14BC0 + k] = (uint8_t)((0xE3 - k * 0x17) & 0xFF); }
        r[0x14F00 + idx] = 0x5A; r[0x14F01 + idx] = 0xA5;
        r[0x14F80 + idx] = 0x3C; r[0x14F81 + idx] = 0xC3;   // class 3's 5th and 6th high bytes (C7AE/C7C2)
        // 0x1A0: class 3 runs 24 records, so with the largest seeded base ($60) its last record's +4 sits
        // at $4CDC.
        for (int k = 0; k < 0x1A0; k++) r[0x14B40 + k] = (uint8_t)((0xE3 - k * 0x17) & 0xFF);
        for (int k = 0; k < 4; k++) r[0x0BC0 + k] = (uint8_t)(RPOOL[pi] >> (24 - k * 8));
        r[0x016D] = (uint8_t)idx; r[0x016E] = 0;
        memcpy(work, r, 0x20000);
        int my = CtAnimRelease(work, idx);
        // Entry state per C0/00D9 REP #10 then B299/B29E (`LDA #00 / STA $6E`): X/Y 16-bit, M 8-bit.
        s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
        s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0;
        s->cpu->x = (uint16_t)idx;
        s->cpu->waiting = false; s->cpu->stopped = false;
        s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
        s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        s->cpu->k = 0xC0; s->cpu->pc = 0xB701;
        if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
        int oc = s->cpu->c ? 1 : 0;
        if (my < 0) { emitSkip++; continue; }   // a class whose gate the port refuses: none is left
        int diff = (my != oc) || work[0x1B00 + idx] != r[0x1B00 + idx];
        for (int k = 0; k < 4; k++) if (work[0x0BC0 + k] != r[0x0BC0 + k]) diff = 1;
        // The seven OAM emitters: class 0's pair (C0/B788 reposition, C0/B8CA instantiate), class 1's
        // (BA65/BCDC), class 2's (BFF2/C2BF) and class 3's C0/C73A. All are compared (`emitSkip` stays 0).
        {
          // From $4B40: class 2's third high-table byte lands at $4B40 (C0BA), below the record window;
          // class 3 puts its fourth at $4B41 and its fifth and sixth at $4F80/$4F81 (C786/C79A/C7AE/C7C2).
          for (int k = 0; k < 0x1A0; k++) if (work[0x14B40 + k] != r[0x14B40 + k]) diff = 1;
          if (work[0x14F00 + idx] != r[0x14F00 + idx]) diff = 1;
          if (work[0x14F01 + idx] != r[0x14F01 + idx]) diff = 1;
          if (work[0x14F80 + idx] != r[0x14F80 + idx]) diff = 1;
          if (work[0x14F81 + idx] != r[0x14F81 + idx]) diff = 1;
        }
        if (!diff) rOk++;
        else {
          rBad++;
          if (rShown < 8) { rShown++;
            printf("  B701 mism cls%d n%02X pool%08X: C c=%d n=%02X pool=%02X%02X%02X%02X  "
                   "RO c=%d n=%02X pool=%02X%02X%02X%02X\n", cls, NVAL[ni], RPOOL[pi],
                   my, work[0x1B00+idx], work[0x0BC0], work[0x0BC1], work[0x0BC2], work[0x0BC3],
                   oc, r[0x1B00+idx], r[0x0BC0], r[0x0BC1], r[0x0BC2], r[0x0BC3]); }
        }
      }

  // ---- Half B: C0/CA76, the FIFO drain ----
  // A synthetic three-object queue linked head -> A -> B -> C = tail. Graded: the loop (the $09A0 prologue
  // gate, CA80's `STZ $79`, the raster deadline, the visit order and the two pop shapes, mid-list and
  // head == tail). The per-object visit is --sweepcad9's. The oracle is a fresh boot with zero sprite pointer
  // tables ($1200-$1380), where a class-0 visit sends C0/CBDC's blit through a null pointer, so the queue holds
  // objects that reach a CLC without a handler: class 3 (passes the four gate tests, returns at CAFF) and
  // gate-rejected ones. CA76 cannot tell why CAD9 returned CLC.
  // The V counter advances during the micro-execution (the CPU callbacks drive snes_runCycles) and the port
  // has no clock, so a case is graded only when its outcome does not depend on it: a start already in vblank
  // (>= 0xF0, CA97's signed BPL lifts the limit) or at/past the budget (immediate exit). The rest is counted
  // as clock-dependent.
  static const int SCAN[] = { 0x00, 0x40, 0x77, 0x78, 0x80, 0xC0, 0xEF, 0xF0, 0x100 };
  // 0x0078 is the budget measured on every state tried; 0x0180 is unreachable (NTSC vPos tops out at 0x105),
  // so "always proceeds" is clock-independent and $6C is non-zero (CA99 compares the word).
  static const int BUDG[] = { 0x0000, 0x0010, 0x0078, 0x0180 };
  static const int Q9A0[] = { 0x00, 0x01 };
  static const int DPOOL[] = { 0x80808080, 0x02020202, 0x80808002 };
  static const int LINK[] = { 0, 1, 2 };            // which of the 3 is the head (rotates the order)
  // Per-object make-up. Class 3 passes every gate and returns CLC at CAFF without a handler; the other
  // three each fail one gate test and are popped through the CAE0 exit.
  static const struct { int st; int en; int win; int cls; } MK[4] = {
    { 0x04, 0x01, 0x80, 0x03 },   // passes all gates, class 3 -> CLC at CAFF, no handler
    { 0x84, 0x01, 0x80, 0x03 },   // CADE: $1100 bit7 set
    { 0x04, 0x00, 0x80, 0x03 },   // CAE5: $1A81 == 0
    { 0x04, 0x01, 0x00, 0x03 },   // CAEC: outside the camera window
  };
  // No class-0/1/2 object: a class-1 object (the drain's SEC branch) crashes the oracle here, even with a ROM
  // bank seeded in the pointer tables. Not graded: the drain's SEC branch (see src/move.c); --sweepcad9 covers
  // the class-1 visit itself.
  const int OB[3] = { 2, 4, 6 };
  int dOk = 0, dBad = 0, dShown = 0, dSkipped = 0, dClock = 0;
  for (int si = 0; si < 9; si++)
   for (int bg = 0; bg < 4; bg++)
    for (int qi = 0; qi < 2; qi++)
      for (int pi = 0; pi < 3; pi++)
        for (int li = 0; li < 3; li++)
          for (int cur = 0; cur < 4; cur++) {       // cur 0 = all pass; 1..3 = one object fails
                                                    // one of the three gates
            uint8_t* r = s->ram;
            int a = OB[LINK[li]], b = OB[(LINK[li] + 1) % 3], c = OB[(LINK[li] + 2) % 3];
            for (int k = 0; k < 3; k++) {
              int o = OB[k];
              int m = (k == cur % 3) ? cur : 0;     // one distinguished object, the rest MK[0]
              r[0x1100 + o] = (uint8_t)MK[m].st; r[0x1A81 + o] = (uint8_t)MK[m].en;
              r[0x0F00 + o] = (uint8_t)MK[m].win;  r[0x1201 + o] = (uint8_t)MK[m].cls;
              r[0x1B00 + o] = 0x00;                 // class 1 starts at pass 1 (CF17 AND #7F)
              r[0x1780 + o] = 0x00;                 // not mode 3 -> the two-pass path
              // The sprite pointer tables hold a ROM bank: with zero, C0/E687's bank dispatch falls
              // through to the C0/E6B6 copier, whose `STA $000n,Y` writes bank 0 (the DMA registers).
              // Bank $D2 selects the C0/E7BC copier and keeps every fetch inside ROM.
              r[0x1200 + o] = 0xD2; r[0x1280 + o] = 0x00; r[0x1281 + o] = 0x00;
              r[0x1300 + o] = 0xD2; r[0x1380 + o] = 0x00; r[0x1381 + o] = 0x00;
              r[0x0D00 + o] = 0x00; r[0x0D01 + o] = 0x00;
              r[0x0F01 + o] = 0x14;
              r[0x1081 + o] = 0x80;
            }
            r[0x1081 + a] = (uint8_t)b; r[0x1081 + b] = (uint8_t)c;
            r[0x0176] = (uint8_t)a; r[0x0177] = (uint8_t)c;
            for (int k = 0; k < 4; k++) r[0x0BC0 + k] = (uint8_t)(DPOOL[pi] >> (24 - k * 8));
            r[0x09A0] = (uint8_t)Q9A0[qi]; r[0x09A1] = 0x46;   // 0x46 = the stale high byte, measured
            r[0x0179] = 0xEE;                                  // poison, so CA80's STZ is graded
            r[0x016B] = (uint8_t)BUDG[bg];                     // CA99 CMP $6B is a 16-bit compare
            r[0x016C] = (uint8_t)(BUDG[bg] >> 8);
            r[0x016D] = 0; r[0x016E] = 0;
            memcpy(work, r, 0x20000);
            // Graded only where the clock cannot change the answer, with margin: a start of 0xEF reaches
            // 0xF0 during the prologue and CA97's BPL lifts the limit, so the exit case stops at 0xC0.
            int graded = (SCAN[si] >= 0xF0) || (SCAN[si] >= BUDG[bg] && SCAN[si] <= 0xC0)
                      || BUDG[bg] > 0x105;
            int mv = CtAnimDrainPass(work, rom, len, SCAN[si]);
            s->vPos = (uint16_t)SCAN[si];                      // the start line, an input
            s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
            s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->y = 0; s->cpu->x = 0;
            s->cpu->waiting = false; s->cpu->stopped = false;
            s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
            s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
            s->cpu->k = 0xC0; s->cpu->pc = 0xCA76;
            if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 200000) < 0) { lost++; continue; }
            if (mv < 0) { dSkipped++; continue; }
            if (!graded) { dClock++; continue; }
            int diff = work[0x0176] != r[0x0176] || work[0x0177] != r[0x0177]
                    || work[0x016D] != r[0x016D];      // CAA6 STA $6D, the per-visit latch
            int committed = 0;
            for (int k = 0; k < 3; k++) {
              int o = OB[k];
              if (work[0x1081 + o] != r[0x1081 + o] || work[0x0F01 + o] != r[0x0F01 + o]
               || work[0x1B00 + o] != r[0x1B00 + o] || work[0x0D80 + o] != r[0x0D80 + o]
               || work[0x0D81 + o] != r[0x0D81 + o]) diff = 1;
              if (r[0x0F01 + o] != 0x14) committed = 1;   // nothing should commit here
            }
            for (int k = 0; k < 4; k++) if (work[0x0BC0 + k] != r[0x0BC0 + k]) diff = 1;
            // $79 is compared only when nothing committed (a class-0 commit does `$79 += 2` in CC7C-CCB4, the
            // upload-queue append, outside this port); that grades CA80's `STZ $79`.
            if (!committed && work[0x0179] != r[0x0179]) diff = 1;
            if (!diff) dOk++;
            else {
              dBad++;
              if (dShown < 8) { dShown++;
                printf("  CA76 mism scan%03X q9A0=%d pool%08X head%d cur%d visits=%d:\n"
                       "        C  76=%02X 77=%02X lnk=%02X/%02X/%02X 0F01=%02X/%02X/%02X pool=%02X%02X%02X%02X 79=%02X\n"
                       "        RO 76=%02X 77=%02X lnk=%02X/%02X/%02X 0F01=%02X/%02X/%02X pool=%02X%02X%02X%02X 79=%02X\n",
                       SCAN[si], Q9A0[qi], DPOOL[pi], LINK[li], cur, mv,
                       work[0x0176], work[0x0177], work[0x1081+OB[0]], work[0x1081+OB[1]], work[0x1081+OB[2]],
                       work[0x0F01+OB[0]], work[0x0F01+OB[1]], work[0x0F01+OB[2]],
                       work[0x0BC0], work[0x0BC1], work[0x0BC2], work[0x0BC3], work[0x0179],
                       r[0x0176], r[0x0177], r[0x1081+OB[0]], r[0x1081+OB[1]], r[0x1081+OB[2]],
                       r[0x0F01+OB[0]], r[0x0F01+OB[1]], r[0x0F01+OB[2]],
                       r[0x0BC0], r[0x0BC1], r[0x0BC2], r[0x0BC3], r[0x0179]); }
            }
          }
  printf("sweepdrain: B701 release %d/%d byte-exact (%d mismatch, %d emitters-left-unported); "
         "CA76 FIFO drain %d/%d byte-exact (%d mismatch, %d clock-dependent, %d unported-class, "
         "%d lost)\n",
         rOk, rOk + rBad, rBad, emitSkip, dOk, dOk + dBad, dBad, dClock, dSkipped, lost);
  CtOracleDestroy(s); free(rom);
  return (rBad || dBad) ? 1 : 0;
}

// ---- Battle sweeps (banks $C1, $CD) ----

// --sweepfxline: the battle effect's window rasterizer, program op D9 n k (CD/19B1: the clamp CD/2433, the angle
// CE/E7CF, the corners CD/2466, the scan conversion D1/F9AF through the $2180 WRAM port), micro-executed against
// battle.c's battleFxLine over seeded inputs.
// Entry state (the program runner's, CD/16AF `JSR ($16B5,X)`): M 8-bit, X/Y 16-bit, DB = $7E, DP = 0, the operands
// behind the long pointer $40-$42. The inputs span the byte range: both clamps, every octant, degenerate quads
// (flat tops, zero-height edges -> the divider's x/0 = FFFF), corners that wrap past 00/FF, both $7C parities.
// Compared, poisoned first: $5DA0..$5DAB, $CD08, $CC64, $CD0D..$CD1D and both window buffers $C161..$C860. Not
// compared: the DP scratch $00-$4C (the battle NMI saves and restores $00-$2A, D1/E7A9 MVN; $45-$4C are the
// handlers' locals) and APU port 3 (the low byte of each 16-bit `STA $217F`).
static int runSweepFxLine(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  uint32_t rng = 0x13579BDF;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, shown = 0, cases = 0;
  int modeSeen[3] = { 0, 0, 0 };
  for (int c = 0; c < 6000; c++) {
    uint8_t* r = s->ram;
    int n = c & 1, k = (c >> 1) % 3, par = (c >> 3) & 1;
    int x1 = NEXT(), y1 = NEXT(), x2 = NEXT(), y2 = NEXT(), w = NEXT();
    if (c % 7 == 1) { x2 = x1; }                                    // vertical segments
    if (c % 7 == 2) { y2 = y1; }                                    // horizontal ones (flat tops)
    if (c % 7 == 3) { x1 = 0x78; y1 = 0xB1; x2 = 0x78; y2 = 0x40 + (c & 0x7F); w = 6; }   // the X-Strike's own shape
    if (c % 11 == 4) w = 0;
    for (int i = 0; i < 12; i++) r[0x5DA0 + i] = (uint8_t)(0xA5 ^ (i * 0x1D));
    r[0x5DA0 + k * 4] = (uint8_t)x1; r[0x5DA1 + k * 4] = (uint8_t)y1;
    r[0x5DA2 + k * 4] = (uint8_t)x2; r[0x5DA3 + k * 4] = (uint8_t)y2;
    r[0x5D8E] = (uint8_t)w;
    r[0x007C] = (uint8_t)(0x40 + par); r[0x007D] = 0;
    for (int i = 0; i < 0x1100; i++) r[0xC100 + i] = (uint8_t)(0x96 ^ (i * 7));   // $C100..$D1FF: any reach of the port
    r[0xCD08] = 0x5A; r[0xCC64] = 0x5A;
    for (int i = 0; i < 0x11; i++) r[0xCD0D + i] = (uint8_t)(0x3C ^ i);
    r[0x0300] = (uint8_t)n; r[0x0301] = (uint8_t)k;
    r[0x0040] = 0x00; r[0x0041] = 0x03; r[0x0042] = 0x7E;
    memcpy(work, r, 0x20000);
    CtBattleFxLineMem(work, n, k);
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xCD; s->cpu->pc = 0x19B1;
    cases++;
    if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 400000) < 0) { lost++; continue; }
    int diff = 0, firstDiff = -1;
    static const int RANGES[][2] = { { 0x5DA0, 12 }, { 0xCD08, 1 }, { 0xCC64, 1 }, { 0xCD0D, 0x11 }, { 0xC100, 0x1100 } };
    for (int g = 0; g < 5 && !diff; g++)
      for (int i = 0; i < RANGES[g][1]; i++)
        if (work[RANGES[g][0] + i] != r[RANGES[g][0] + i]) { diff = 1; firstDiff = RANGES[g][0] + i; break; }
    { int lines = 0;                                                // liveness: lines the ROM drew
      for (int i = 0; i < 0x700; i += 4) if (r[0xC161 + i] != (uint8_t)(0x96 ^ ((i + 0x61) * 7))) lines++;
      if (lines) modeSeen[0]++;
      if (lines > 20) modeSeen[1]++;
      if (r[0x5DA0 + k * 4] != x1 || r[0x5DA1 + k * 4] != y1 || r[0x5DA2 + k * 4] != x2 || r[0x5DA3 + k * 4] != y2) modeSeen[2]++; }
    if (!diff) ok++;
    else {
      bad++;
      if (shown < 10) { shown++;
        printf("  D9 n=%d k=%d $7C=%d seg (%02X,%02X)->(%02X,%02X) w=%02X: first diff $%04X rom=%02X port=%02X  "
               "rom CD08=%02X corners", n, k, par, x1, y1, x2, y2, w, firstDiff, r[firstDiff], work[firstDiff], r[0xCD08]);
        for (int i = 0; i < 16; i += 2) printf(" %02X", r[0xCD0D + n + i]);
        printf("  port CD08=%02X corners", work[0xCD08]);
        for (int i = 0; i < 16; i += 2) printf(" %02X", work[0xCD0D + n + i]);
        printf("\n");
      }
    }
  }
  #undef NEXT
  printf("sweepfxline: CD/19B1 (D9 n k) vs battleFxLine -> %d/%d byte-exact (%d mismatched, %d lost); liveness: %d cases drew "
         "window lines (%d drew more than 20), %d were clamped\n", ok, cases, bad, lost, modeSeen[0], modeSeen[1], modeSeen[2]);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || ok == 0) ? 1 : 0;
}
// --sweepfxshape: the battle effect's shape window, program ops 8A (CD/2FED set), 89 (CD/2FBC step), AB (CD/24F3 centre on
// a bound point) and 8B (CD/2FB7: the half-chord circle CD/31AA, then one of six shapes CD:319E -- the table builders
// 31FE / 3273 / 3337 through the $2180 port, the placers 35A5 / 352D / 347D / 33D9 and the unrolled copy CE/E1C7-E7C7),
// micro-executed against battle.c's battleFxShape*. Seeded (single techs reach only shapes 0-2) over the whole range:
// radii 00..FF (the placers take r whole, the table r & 7F; r & 7F = 0 draws nothing), centres anywhere (the clips at
// lines 0 and DE, x 00 and FF), cy = 0 on shape 2 (the placers' 16-bit index runs round), both $7C parities, records 0..3.
// Entry state (the runner's, CD/16AF): M 8-bit, X/Y 16-bit, A = 0 (B = 0 for the `ASL / TAX` dispatch), DB = $7E, DP = 0,
// the operands at $7E:0300 behind the long pointer $40-$42.
// Compared, poisoned first: all of WRAM from $0200 up, and $40/$41 (8A / 89 advance it by 3); not the DP locals or the
// stack. Refused (counted): the port returns 1 where the ROM would enter the copy outside CE/E1C7..E7C7 (d > 512 bytes,
// or a top below line DE so `cy - r > DE` and E7C7 - 3d lands after the RTS).
static int runSweepFxShape(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  uint32_t rng = 0x2468ACE1;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, refused = 0, shown = 0, cases = 0;
  int drew[6] = { 0 }, runaway = 0, nodraw = 0, opsOk[4] = { 0 };
  static const int OPS[4] = { 0x8A, 0x89, 0xAB, 0x8B };
  static const uint16_t ENTRY[4] = { 0x2FED, 0x2FBC, 0x24F3, 0x2FB7 };
  for (int c = 0; c < 8000; c++) {
    uint8_t* r = s->ram;
    int oi = (c % 10 < 7) ? 3 : (c % 10 - 7);                      // 70 % op 8B, 10 % each of 8A / 89 / AB
    int op = OPS[oi], par = (c >> 1) & 1;
    uint8_t b[4] = { (uint8_t)NEXT(), (uint8_t)NEXT(), (uint8_t)NEXT(), (uint8_t)NEXT() };
    for (int i = 0; i < 0x400; i++) r[0xB800 + i] = (uint8_t)(0x5C ^ (i * 13) ^ c);   // the tables and the $2180 stream
    for (int i = 0; i < 0x1100; i++) r[0xC100 + i] = (uint8_t)(0x96 ^ (i * 7) ^ (c >> 3));   // both window buffers and around
    for (int i = 0; i < 8; i++) r[0xCAA4 + i] = (uint8_t)NEXT();   // $CAA4..$CAAB: both records, $CAAA
    r[0xCAD1] = (uint8_t)NEXT(); r[0xCAD2] = (uint8_t)NEXT(); r[0xCAD3] = (uint8_t)NEXT(); r[0xCAD4] = (uint8_t)NEXT();
    for (int i = 0; i < 4; i++) r[0x5DA0 + i] = (uint8_t)NEXT();
    if (op == 0x8B) {
      int k = (c % 23 == 5) ? (NEXT() & 3) : (NEXT() & 1);         // the records programs name (0/1), a few beyond
      b[0] = (uint8_t)k;
      int shape = NEXT() % 6, rr = NEXT(), sel = NEXT() % 10;
      if (sel < 6) rr = 1 + (rr % 0x7F);                           // the programs' range: 1..7F
      else if (sel == 6) rr = (rr & 1) ? 0x00 : 0x80;               // r & 7F = 0: nothing is drawn
      r[0xCAD1 + k] = (uint8_t)shape;
      r[0xCAA4 + k] = (uint8_t)rr;
      int cy = NEXT(); if (c % 3 == 0) cy = 8 + (cy % 0xCC);       // mostly on screen (AB clamps y to 08..D4)
      if (c % 97 == 7) { cy = 0; r[0xCAD1 + k] = 2; }              // shape 2 with cy = 0: the column's X runs round
      r[0xCAA8 + k] = (uint8_t)cy;
    }
    r[0x0300] = b[0]; r[0x0301] = b[1]; r[0x0302] = b[2]; r[0x0303] = b[3];
    r[0x007C] = (uint8_t)(0x40 + par); r[0x007D] = 0;
    r[0x0040] = 0x00; r[0x0041] = 0x03; r[0x0042] = 0x7E;
    memcpy(work, r, 0x20000);
    int adv = 0;
    int ref = CtBattleFxShapeOpMem(work, op, b, &adv);
    cases++;
    if (ref) { refused++; continue; }
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xCD; s->cpu->pc = ENTRY[oi];
    if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 3000000) < 0) { lost++; continue; }
    int diff = 0, firstDiff = -1;
    int p40 = r[0x0040] | (r[0x0041] << 8);
    if (p40 != 0x0300 + adv) { diff = 1; firstDiff = 0x40; }
    for (int i = 0x0200; i < 0x20000 && !diff; i++) if (work[i] != r[i]) { diff = 1; firstDiff = i; }
    if (op == 0x8B && !diff) {
      int k = b[0], changed = 0;
      for (int i = 0; i < 0x700; i++) if (r[0xC161 + i] != (uint8_t)(0x96 ^ ((i + 0x61) * 7) ^ (c >> 3))) { changed = 1; break; }
      if ((r[0xCAA4 + k] & 0x7F) == 0) nodraw++;
      else if (changed && r[0xCAD1 + k] < 6) drew[r[0xCAD1 + k]]++;
      if (r[0xCAD1 + k] == 2 && r[0xCAA8 + k] == 0 && (r[0xCAA4 + k] & 0x7F)) runaway++;   // the column's X ran round
    }
    if (!diff) { ok++; opsOk[oi]++; }
    else {
      bad++;
      if (shown < 10) { shown++;
        printf("  %02X %02X %02X %02X %02X $7C=%d: first diff $%05X rom=%02X port=%02X  (shape rec: CAA4=%02X%02X CAA6=%02X%02X "
               "CAA8=%02X%02X CAD1=%02X%02X)\n", op, b[0], b[1], b[2], b[3], par, firstDiff,
               firstDiff >= 0 ? r[firstDiff] : 0, firstDiff >= 0 ? work[firstDiff] : 0, r[0xCAA4], r[0xCAA5], r[0xCAA6],
               r[0xCAA7], r[0xCAA8], r[0xCAA9], r[0xCAD1], r[0xCAD2]);
      }
    }
  }
  #undef NEXT
  printf("sweepfxshape: 8A/89/AB/8B (CD/2FED 2FBC 24F3 2FB7) vs battleFxShape* -> %d/%d byte-exact (%d mismatched, %d lost, %d "
         "refused); 8A %d 89 %d AB %d 8B %d; 8B drew shapes 0-5: %d %d %d %d %d %d, %d drew nothing (r&7F=0), %d ran the "
         "column round (cy=0)\n", ok, cases - refused, bad, lost, refused, opsOk[0], opsOk[1], opsOk[2], opsOk[3],
         drew[0], drew[1], drew[2], drew[3], drew[4], drew[5], nodraw, runaway);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || ok == 0) ? 1 : 0;
}
// --sweepfxquad: battle effect-program ops 85 86 A1 A3 A4 AC BD C3 D2 DA E0 (battle.c battleFxOpsQuadTri) against the ROM's
// handlers on seeded inputs, entered as CD/16A6 enters them: M 8-bit, X/Y 16-bit, DB = $7E, DP = 0, $43 = the slot (0 /
// $10), A = X = op << 1 (B = 0), Y = $40 = the operand address ($7E:0300), the handler taken from the ROM's table CD:16B5.
// Compared, WRAM poisoned first: all of it except the direct page $00-$4F (the battle NMI saves and restores $00-$2A,
// D1/E7A9 / D1/E885 MVN; $2B-$4F are the handlers' locals and the runner's pointer) and the stack page, plus the $40 the
// handler leaves (the op's length). Not compared: APU port 3 (the low byte of the rasterizers' 16-bit `STA $217F`).
static int runSweepFxQuad(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static const uint8_t OPS[] = { 0x85, 0x86, 0xA1, 0xA3, 0xA4, 0xAC, 0xBD, 0xC3, 0xD2, 0xDA, 0xE0 };
  const int NOPS = (int)sizeof OPS;
  static uint8_t work[0x20000];
  uint32_t rng = 0x2468ACE1;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok[16] = { 0 }, bad[16] = { 0 }, lost[16] = { 0 }, live[16] = { 0 }, cases[16] = { 0 }, shown = 0, lenBad = 0;
  for (int c = 0; c < NOPS * 3000; c++) {
    int oi = c % NOPS, op = OPS[oi], q = c / NOPS;
    uint8_t* r = s->ram;
    for (int i = 0; i < 0x20000; i += 2) { r[i] = (uint8_t)(0x96 ^ (i * 7)); r[i + 1] = (uint8_t)(0x3C ^ (i >> 3)); }   // poison
    for (int i = 0; i < 12; i++) r[0x5DA0 + i] = (uint8_t)NEXT();  // the bound points (the clamp and the segments)
    if (q % 5 == 1) { r[0x5DA6] = r[0x5DA4]; }                     // a vertical pair 1 (the angle's own octants)
    if (q % 5 == 2) { r[0x5DA7] = r[0x5DA5]; }
    r[0x5D8A] = (uint8_t)((q % 9 == 3) ? 0xFF : NEXT());           // D2's palette id (FF = none)
    r[0x5D8E] = (uint8_t)((q % 11 == 4) ? 0 : NEXT());             // the half-width
    r[0x5D8F] = (uint8_t)NEXT();
    for (int i = 0; i < 0x6E; i++) r[0xCA32 + i] = (uint8_t)NEXT();   // the slot records, $CA95/96 and the 3-D objects
    for (int i = 0; i < 0x25; i++) r[0xCAD1 + i] = (uint8_t)NEXT();   //   ($CAD1..$CAF5)
    if (q % 6 == 1) { r[0xCAF0] = r[0xCAEC]; r[0xCAF1] = r[0xCAED]; }   // flat tops / bottoms / points on one line
    if (q % 6 == 2) { r[0xCAF4] = r[0xCAF0]; r[0xCAF5] = r[0xCAF1]; }
    if (q % 6 == 3) { r[0xCAF4] = r[0xCAEC]; r[0xCAEE] = r[0xCAEA]; }
    for (int i = 0; i < 0x11; i++) r[0xCD0D + i] = (uint8_t)NEXT();
    r[0xCD08] = (uint8_t)NEXT(); r[0xCC64] = (uint8_t)NEXT(); r[0xCD2D] = (uint8_t)NEXT();
    int X = (q & 1) ? 0x10 : 0x00;
    if (op == 0x86 && (q % 4 == 0)) r[0xCA74 + X] = 1;             // the loop's last pass (the exit arm)
    r[0x007C] = (uint8_t)NEXT(); r[0x007D] = (uint8_t)NEXT();      // which buffer is drawn ($7C & 1)
    uint8_t b[8];
    for (int i = 0; i < 8; i++) b[i] = (uint8_t)NEXT();
    if (op == 0xAC || op == 0xDA) { b[0] = (uint8_t)(b[0] & 3); b[1] = (uint8_t)(b[1] % 3); }   // quad n, pair k (programs: 00 00)
    if (op == 0xA1 || op == 0xA3 || op == 0xA4) b[0] = (uint8_t)(b[0] & 1);   // the object (programs: 0 / 1)
    for (int i = 0; i < 8; i++) r[0x0300 + i] = b[i];
    r[0x0040] = 0x00; r[0x0041] = 0x03; r[0x0042] = 0x7E; r[0x0043] = (uint8_t)X; r[0x0044] = 0;
    memcpy(work, r, 0x20000);
    int pp = CtBattleFxOpMem(work, X, op, b);
    int ix = (op << 1) & 0xFF;
    int handler = rom[0x0D16B5 + ix] | (rom[0x0D16B5 + ix + 1] << 8);   // CD/16AF JSR ($16B5,X)
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = (uint16_t)ix; s->cpu->x = (uint16_t)ix; s->cpu->y = 0x0300;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xCD; s->cpu->pc = (uint16_t)handler;
    cases[oi]++;
    if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 400000) < 0) { lost[oi]++; continue; }
    int diff = -1;
    if (pp < 0) diff = 0x10000;
    for (int i = 0x50; i < 0x20000 && diff < 0; i++) {
      if (i == 0x100) i = 0x200;
      if (work[i] != r[i]) diff = i;
    }
    int rp = r[0x40] | (r[0x41] << 8);
    if (diff < 0 && rp != pp) { diff = 0x40; lenBad++; }
    { int changed = 0;                                             // liveness: for the rasterizers, window lines the ROM
      if (op == 0xA1 || op == 0xAC || op == 0xDA) {                //   drew (a buffer byte off its poison); for D2, a
        for (int i = 0xC161; i < 0xC861 && !changed; i++)          //   palette word written; else always counted
          if (r[i] != (uint8_t)((i & 1) ? (0x3C ^ ((i - 1) >> 3)) : (0x96 ^ (i * 7)))) changed = 1;
      } else if (op == 0xD2) changed = r[0x5D8A] != 0xFF;
      else changed = 1;
      if (changed) live[oi]++; }
    if (diff < 0) ok[oi]++;
    else {
      bad[oi]++;
      if (shown < 12) { shown++;
        printf("  op %02X X=%02X b=%02X %02X %02X %02X %02X %02X %02X: first diff $%04X rom=%02X port=%02X ($40 rom %04X port %04X)\n",
               op, X, b[0], b[1], b[2], b[3], b[4], b[5], b[6], diff, diff < 0x20000 ? r[diff] : 0, diff < 0x20000 ? work[diff] : 0, rp, pp);
      }
    }
  }
  #undef NEXT
  int tOk = 0, tBad = 0, tLost = 0, tCases = 0;
  for (int i = 0; i < NOPS; i++) {
    printf("  op %02X: %d/%d byte-exact (%d mismatched, %d lost), %d drew/wrote\n", OPS[i], ok[i], cases[i], bad[i], lost[i], live[i]);
    tOk += ok[i]; tBad += bad[i]; tLost += lost[i]; tCases += cases[i];
  }
  printf("sweepfxquad: 85 86 A1 A3 A4 AC BD C3 D2 DA E0 vs battleFxOpsQuadTri -> %d/%d byte-exact (%d mismatched, %d lost, "
         "%d $40 lengths off)\n", tOk, tCases, tBad, tLost, lenBad);
  CtOracleDestroy(s); free(rom);
  return (tBad || tLost || tOk == 0) ? 1 : 0;
}
// --sweepfxops: battle effect-program ops 88.01 88.02 80.00 80.13 C4 C5 A2 A5 A6 A7 B1 B9 D7 EA 82 against battle.c's
// battleFleeProgOp at their sites: one D1 address per distinct (op, operands) the 148 programs hold (the listing of
// disasm/notes/battle_fx_program_census.md), so every operand the ROM feeds these handlers is graded.
// Entry state: the runner's dispatch CD/16A6 (`STX $43 / ASL A / TAX / LDY $40 / INY / STY $40 / JSR ($16B5,X) / LDX $43
// / RTS`), A = the opcode (B = 0), X = the slot (0 / $10), $40-$42 = the op's D1 address, M 8-bit, X/Y 16-bit, DB = $7E,
// DP = 0, so the ASL's carry (D7's random path reads it) and the pre-INY are the ROM's. All of WRAM is seeded noise.
// Compared: all 128 KB but $0040-$0044 (the dispatch's pointer and slot) and the stack, and $40 against the port's `p`.
// CtOracleRunToPC steps opcodes only, so no NMI/IRQ interleaves; the multiplier (C4/C5's CD/3BFD) is the oracle's.
static int runSweepFxOps(const char* romPath) {
  static const uint16_t SITES[] = {   // D1 addresses (fxprog_listing.txt: the first site of each distinct op + operands)
    0x7AFF, 0x7B5C, 0x9CAD, 0x9D85, 0x7205, 0x72AC, 0x72B1, 0x85DA, 0x85E4, 0x9214,
    0x94BF, 0x99ED, 0x9CA4, 0x9EFA, 0xA039, 0xA03E, 0xA055, 0xA05A, 0x7F71, 0x80F5,
    0x8104, 0x8113, 0xA053, 0xA06F, 0xA08B, 0x802E, 0x8145, 0x815C, 0x8173, 0xA094,
    0xA0AF, 0xA0CA, 0x7F51, 0x7F5D, 0x80C0, 0x80CF, 0x80DE, 0x80ED, 0x80FC, 0x810B,
    0x935B, 0x936D, 0x9EFF, 0x9F04, 0x7F6E, 0x80C5, 0x80F2, 0x813E, 0x8147, 0x852E,
    0x855C, 0x861C, 0x861F, 0x9451, 0x97C9, 0x7256, 0x7351, 0x7496, 0x74BD, 0x7548,
    0x7DE7, 0x7DEA, 0x8097, 0x80A7, 0x95B0, 0x95D8, 0x9AA7, 0x79FA, 0x8742, 0x9E9E,
    0x828A, 0x828E, 0x8291, 0x8293, 0x8296, 0x8298, 0x829B, 0x73AC, 0x740E,
    // op 82, every operand byte the programs hold (40): its `STX $45` (CD/2DDC, 16-bit) is the in-frame writer of the
    // $46 op D7 reads (program 4F: `82 BF / 82 BF` .. `D7 80 / 85 09 / D7 00` in one frame)
    0x8AF9, 0x7CA6, 0x9ACD, 0x9AC5, 0x89FB, 0x8A30, 0x6D23, 0x6C8D, 0x6C76, 0x6A71, 0x790B, 0x9A01, 0x7CBC, 0x8CB8,
    0x846E, 0x9249, 0x7323, 0x9E9A, 0x91DF, 0x75ED, 0x9E96, 0x8407, 0x8486, 0x8A7F, 0x8CBA, 0x75E1, 0x6A53, 0x6F5B,
    0x9E1B, 0x9E19, 0x9586, 0x9A12, 0x9B0B, 0x963F, 0x91FE, 0xA1AD, 0x9A79, 0x9E93, 0x814E, 0x7C9E,
  };
  int NS = (int)(sizeof SITES / sizeof SITES[0]);
  // CT_SWEEPFXOPS_SEED=<128 KB WRAM>: grade one cartridge visit (ct --hookpc <handler> with CT_HOOK_DUMPWRAM) instead of
  // the noise: the site is the dump's $40 - 1, the slot its $43.
  uint8_t* seed = NULL; int seedSite = -1, seedX = 0;
  { const char* sp = getenv("CT_SWEEPFXOPS_SEED");
    if (sp && *sp) {
      int sl = 0; seed = CtReadFile(sp, &sl);
      if (!seed || sl < 0x20000) { printf("FAIL: cannot read a 128 KB WRAM seed '%s'\n", sp); free(seed); return 2; }
      seedSite = ((seed[0x40] | (seed[0x41] << 8)) - 1) & 0xFFFF; seedX = seed[0x43];
      NS = 1;
    } }
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  uint32_t rng = 0x2468ACE1;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, stop = 0, shown = 0, cases = 0, perOp[256] = { 0 }, perOpBad[256] = { 0 };
  int reps = 64;
  { const char* e = getenv("CT_SWEEPFXOPS_REPS"); if (e && atoi(e) > 0) reps = atoi(e); }
  if (seed) reps = 1;
  for (int si = 0; si < NS; si++) {
    int at = seed ? seedSite : SITES[si], op = rom[0x110000 + at], sub = rom[0x110000 + at + 1];
    for (int c = 0; c < reps; c++) {
      uint8_t* r = s->ram;
      int X = (c & 1) ? 0x10 : 0x00;
      if (seed) { memcpy(r, seed, 0x20000); X = seedX; }
      else {
        for (int i = 0; i < 0x20000; i++) r[i] = (uint8_t)NEXT();
        if (c & 2) { r[0x46] = 0; }                                 // half the D7 cases on a zero high byte
        r[0x007C] = (uint8_t)NEXT(); r[0x007D] = (uint8_t)NEXT();
      }
      r[0x0040] = (uint8_t)at; r[0x0041] = (uint8_t)(at >> 8); r[0x0042] = 0xD1;
      memcpy(work, r, 0x20000);
      int pp = CtBattleFxProgOpMem(work, X, at);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = (uint16_t)op; s->cpu->x = (uint16_t)X; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xCD; s->cpu->pc = 0x16A6;
      cases++; perOp[op]++;
      if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 400000) < 0) { lost++; perOpBad[op]++; continue; }
      if (pp < 0) { stop++; perOpBad[op]++; continue; }
      int romP = r[0x40] | (r[0x41] << 8);
      int firstDiff = -1;
      for (int i = 0; i < 0x20000 && firstDiff < 0; i++) {
        if ((i >= 0x40 && i <= 0x44) || (i >= 0x100 && i < 0x200)) continue;
        if (work[i] != r[i]) firstDiff = i;
      }
      if (firstDiff < 0 && romP == pp) { ok++; continue; }
      bad++; perOpBad[op]++;
      if (shown < 16) { shown++;
        printf("  D1/%04X op %02X %02X slot %02X $7C=%02X $46=%02X: ", at, op, sub, X, r[0x7C], work[0x46]);
        if (romP != pp) printf("$40 rom %04X port %04X  ", romP, pp);
        if (firstDiff >= 0) printf("first diff $%05X rom=%02X port=%02X", firstDiff, r[firstDiff], work[firstDiff]);
        printf("\n");
      }
    }
  }
  #undef NEXT
  printf("sweepfxops: %d sites x %d cases -> %d/%d byte-exact (%d mismatched, %d port STOPs, %d lost); per op:", NS, reps, ok,
         cases, bad, stop, lost);
  for (int o = 0; o < 256; o++) if (perOp[o]) printf(" %02X %d/%d", o, perOp[o] - perOpBad[o], perOp[o]);
  if (seed) printf("  (replay of D1/%04X slot %02X from the seed)", seedSite, seedX);
  printf("\n");
  // Op 88's four sub-ops through their table, D1/FBCE entered as CD/29DA enters it (`LDA [$40] / ASL / TAX / JSL D1FBCE`:
  // A 8-bit, X = sub * 2 16-bit, DB = $7E, DP = 0); 88 03 (D1/FBDA) has no site in any program. Seeded whole-WRAM noise,
  // its own seed; compared: all 128 KB but the stack.
  if (!seed) {
    int ok88[4] = { 0 }, bad88[4] = { 0 }, lost88 = 0;
    uint32_t rng2 = 0x88038803;
    #define NEXT2() (rng2 = rng2 * 1103515245u + 12345u, (int)((rng2 >> 16) & 0xFF))
    for (int c = 0; c < 256; c++) {
      int sub = c & 3;
      uint8_t* r = s->ram;
      for (int i = 0; i < 0x20000; i++) r[i] = (uint8_t)NEXT2();
      memcpy(work, r, 0x20000);
      CtBattleFxOp88Mem(work, sub);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = (uint16_t)(sub * 2); s->cpu->x = (uint16_t)(sub * 2); s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01F0; r[0x01F1] = 0xFD; r[0x01F2] = 0xFF; r[0x01F3] = 0xD1;   // RTL -> D1:FFFE
      s->cpu->k = 0xD1; s->cpu->pc = 0xFBCE;
      if (CtOracleRunToPC(s, 0xD1, 0xFFFE, 400000) < 0) { lost88++; continue; }
      int firstDiff = -1;
      for (int i = 0; i < 0x20000 && firstDiff < 0; i++) {
        if (i >= 0x100 && i < 0x200) continue;
        if (work[i] != r[i]) firstDiff = i;
      }
      if (firstDiff < 0) ok88[sub]++;
      else { bad88[sub]++; if (shown < 20) { shown++; printf("  88 %02X $7C=%02X: first diff $%05X rom=%02X port=%02X\n", sub,
                                                             r[0x7C], firstDiff, r[firstDiff], work[firstDiff]); } }
    }
    #undef NEXT2
    printf("sweepfxops-88: D1/FBCE sub-ops 00 01 02 03 (D1/FCF4 FC38 FC96 FBDA) -> %d/64 %d/64 %d/64 %d/64 byte-exact "
           "(%d mismatched, %d lost)\n", ok88[0], ok88[1], ok88[2], ok88[3], bad88[0] + bad88[1] + bad88[2] + bad88[3], lost88);
    if (bad88[0] || bad88[1] || bad88[2] || bad88[3] || lost88) bad++;
  }
  CtOracleDestroy(s); free(rom); free(seed);
  return (bad || lost || stop || ok == 0) ? 1 : 0;
}
// --sweepfx80: effect-program ops 80.04 80.05 80.12 AF B3 B8 E3, and A1 (which shares B8's triangle raster,
// battleFxTriRasterV), against battleFleeProgOp at the first D1 site of each distinct (op, operand), entered as
// --sweepfxops enters them. DA shares the raster too, but its head (CD/1937's arms, CE/E7CF) leaves $49-$4D the port does
// not write, so --sweepfxquad grades it from $50 up. WRAM is seeded noise; for the triangle ops a quarter of the cases
// each put points 0-1 on one line, point 0 or 1 on line 0, or points 0-1 on one column.
// Compared: all 128 KB but $0000-$002A (the DP the battle NMI saves at D1/E7A9 and restores at D1/E885), $0040-$0044 and
// the stack, and $40 against the port's (every op here is two bytes). CT_SWEEPFX80_SEED=<128 KB WRAM>: replay one
// cartridge visit, as --sweepfxops.
static int runSweepFx80(const char* romPath) {
  static const uint16_t SITES[] = { 0x9AB7 /* 80 04 */, 0x6DBD /* 80 05 */, 0x90F7 /* 80 12 */, 0x8522 /* AF 00 */,
                                    0x9AC7 /* B3 64 */, 0x8A9E /* B8 00 */, 0x6DB2 /* E3 00 */,
                                    0x6B1A /* A1 00 */, 0x72E9 /* A1 01 */ };
  int NS = (int)(sizeof SITES / sizeof SITES[0]);
  uint8_t* seed = NULL; int seedSite = -1, seedX = 0;
  { const char* sp = getenv("CT_SWEEPFX80_SEED");
    if (sp && *sp) {
      int sl = 0; seed = CtReadFile(sp, &sl);
      if (!seed || sl < 0x20000) { printf("FAIL: cannot read a 128 KB WRAM seed '%s'\n", sp); free(seed); return 2; }
      seedSite = ((seed[0x40] | (seed[0x41] << 8)) - 1) & 0xFFFF; seedX = seed[0x43];
      NS = 1;
    } }
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  uint32_t rng = 0x5EED0080;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, stop = 0, shown = 0, cases = 0, perOp[256] = { 0 }, perOpBad[256] = { 0 };
  int reps = 256;
  { const char* e = getenv("CT_SWEEPFX80_REPS"); if (e && atoi(e) > 0) reps = atoi(e); }
  if (seed) reps = 1;
  for (int si = 0; si < NS; si++) {
    int at = seed ? seedSite : SITES[si], op = rom[0x110000 + at], o = rom[0x110000 + at + 1];
    for (int c = 0; c < reps; c++) {
      uint8_t* r = s->ram;
      int X = (c & 1) ? 0x10 : 0x00;
      if (seed) { memcpy(r, seed, 0x20000); X = seedX; }
      else {
        for (int i = 0; i < 0x20000; i++) r[i] = (uint8_t)NEXT();
        int q = (c >> 1) & 3;
        if (op == 0xB8 || op == 0xA1) {
          int k = o & 0xFF;
          if (q == 1) r[0xCAF0 + k] = r[0xCAEC + k];               // y0 = y1
          if (q == 2) r[((c >> 3) & 1) ? 0xCAF0 + k : 0xCAEC + k] = 0;   // an apex on line 0
          if (q == 3) r[0xCAEE + k] = r[0xCAEA + k];               // x0 = x1
        }
      }
      r[0x0040] = (uint8_t)at; r[0x0041] = (uint8_t)(at >> 8); r[0x0042] = 0xD1;
      memcpy(work, r, 0x20000);
      int pp = CtBattleFxProgOpMem(work, X, at);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = (uint16_t)op; s->cpu->x = (uint16_t)X; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xCD; s->cpu->pc = 0x16A6;
      cases++; perOp[op]++;
      if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 2000000) < 0) { lost++; perOpBad[op]++; continue; }
      if (pp < 0) { stop++; perOpBad[op]++; continue; }
      int romP = r[0x40] | (r[0x41] << 8);
      int firstDiff = -1;
      for (int i = 0x2B; i < 0x20000 && firstDiff < 0; i++) {
        if ((i >= 0x40 && i <= 0x44) || (i >= 0x100 && i < 0x200)) continue;
        if (work[i] != r[i]) firstDiff = i;
      }
      if (firstDiff < 0 && romP == pp) { ok++; continue; }
      bad++; perOpBad[op]++;
      if (shown < 16) { shown++;
        printf("  D1/%04X op %02X %02X slot %02X $7C=%02X: ", at, op, o, X, r[0x7C]);
        if (romP != pp) printf("$40 rom %04X port %04X  ", romP, pp);
        if (firstDiff >= 0) {
          int n = 0;
          printf("differs at");
          for (int i = firstDiff; i < 0x20000 && n < 8; i++) {
            if ((i >= 0x40 && i <= 0x44) || (i >= 0x100 && i < 0x200)) continue;
            if (work[i] != r[i]) { printf(" $%05X rom=%02X port=%02X", i, r[i], work[i]); n++; }
          }
        }
        printf("\n");
      }
    }
  }
  #undef NEXT
  printf("sweepfx80: %d sites x %d cases -> %d/%d byte-exact (%d mismatched, %d port STOPs, %d lost); per op:", NS, reps, ok,
         cases, bad, stop, lost);
  for (int o = 0; o < 256; o++) if (perOp[o]) printf(" %02X %d/%d", o, perOp[o] - perOpBad[o], perOp[o]);
  if (seed) printf("  (replay of D1/%04X slot %02X from the seed)", seedSite, seedX);
  printf("\n");
  CtOracleDestroy(s); free(rom); free(seed);
  return (bad || lost || stop || ok == 0) ? 1 : 0;
}
// --sweepfxmisc: battle effect-program ops D0 D1 D3 D4 D5 D6 DF E7 E8 E9 EE F0 F4 (battle.c battleFxOpsMisc) against the
// ROM's handlers at one D1 site per distinct (op, operands) the programs hold (programs 00 4E 6B 75 7E 83 89, see
// disasm/notes/battle_fx_program_census.md), entered through CD/16A6 as --sweepfxops (so the carry DF's first `ADC $7C`
// meets is the ASL's). WRAM is seeded noise; a quarter of the cases steer to where the branches split: D5's $CAA4,X = 0,
// D6's $CAA4,X = $5D8E, E8's $CD38 and EE's $5DA1/$CD3A/$CD3B in the programs' range.
// Compared: all 128 KB but $0040-$0044 and the stack (the DP locals $45-$4A included), for F4 also not $00-$2A (D1/F9AF's
// scratch, restored by the battle NMI), and $40 against the port's `p` (length or jump target).
// CT_SWEEPFXMISC_SEED=<128 KB WRAM>: replay one cartridge visit, as --sweepfxops.
static int runSweepFxMisc(const char* romPath) {
  static const uint16_t SITES[] = {
    0x6B96, 0x6D89, 0x6E3A, 0x6E46, 0x70F1, 0x7101, 0x710A, 0x746D, 0x746F, 0x7478, 0x747A, 0x748A,
    0x7770, 0x777B, 0x7782, 0x82CE, 0x8347, 0x8378, 0x839A, 0x839F, 0x83AE, 0x83CB, 0x83D2,
  };
  int NS = (int)(sizeof SITES / sizeof SITES[0]);
  uint8_t* seed = NULL; int seedSite = -1, seedX = 0;
  { const char* sp = getenv("CT_SWEEPFXMISC_SEED");
    if (sp && *sp) {
      int sl = 0; seed = CtReadFile(sp, &sl);
      if (!seed || sl < 0x20000) { printf("FAIL: cannot read a 128 KB WRAM seed '%s'\n", sp); free(seed); return 2; }
      seedSite = ((seed[0x40] | (seed[0x41] << 8)) - 1) & 0xFFFF; seedX = seed[0x43];
      NS = 1;
    } }
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); free(seed); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); free(seed); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); free(seed); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  uint32_t rng = 0x13579BDF;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, stop = 0, shown = 0, cases = 0, perOp[256] = { 0 }, perOpBad[256] = { 0 };
  int moved[256] = { 0 }, fell[256] = { 0 };                       // $40 left at or before the op (a branch back) vs. after
  int reps = 256;
  { const char* e = getenv("CT_SWEEPFXMISC_REPS"); if (e && atoi(e) > 0) reps = atoi(e); }
  if (seed) reps = 1;
  for (int si = 0; si < NS; si++) {
    int at = seed ? seedSite : SITES[si], op = rom[0x110000 + at];
    int b0 = rom[0x110000 + ((at + 1) & 0xFFFF)], b1 = rom[0x110000 + ((at + 2) & 0xFFFF)];
    for (int c = 0; c < reps; c++) {
      uint8_t* r = s->ram;
      int X = (c & 1) ? 0x10 : 0x00;
      if (seed) { memcpy(r, seed, 0x20000); X = seedX; }
      else {
        for (int i = 0; i < 0x20000; i++) r[i] = (uint8_t)NEXT();
        r[0x007C] = (uint8_t)NEXT(); r[0x007D] = (uint8_t)NEXT();
        if ((c & 3) == 2) {                                        // the split points
          if (op == 0xD5) r[0xCAA4 + b0] = 0;
          if (op == 0xD6) r[0xCAA4 + b0] = r[0x5D8E];
          if (op == 0xE8) r[0xCD38] = (uint8_t)(NEXT() % 0x60);
          if (op == 0xEE) { r[0x5DA1] = (uint8_t)(8 + NEXT() % 0xCD); r[0xCD3A] = (uint8_t)(NEXT() % 9); r[0xCD3B] = (uint8_t)(NEXT() % 10); }
          if (op == 0xD3) r[0x5D8E] = (uint8_t)(NEXT() & 0x3F);
          if (op == 0xD4) r[0x5D89] = (uint8_t)(NEXT() & 0x0F);
        }
      }
      r[0x0040] = (uint8_t)at; r[0x0041] = (uint8_t)(at >> 8); r[0x0042] = 0xD1;
      memcpy(work, r, 0x20000);
      int pp = CtBattleFxProgOpMem(work, X, at);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = (uint16_t)op; s->cpu->x = (uint16_t)X; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xCD; s->cpu->pc = 0x16A6;
      cases++; perOp[op]++;
      if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 4000000) < 0) { lost++; perOpBad[op]++; continue; }
      if (pp < 0) { stop++; perOpBad[op]++; continue; }
      int romP = r[0x40] | (r[0x41] << 8);
      if (romP <= at) moved[op]++; else fell[op]++;
      int firstDiff = -1;
      for (int i = 0; i < 0x20000 && firstDiff < 0; i++) {
        if ((i >= 0x40 && i <= 0x44) || (i >= 0x100 && i < 0x200)) continue;
        if (op == 0xF4 && i <= 0x2A) continue;
        if (work[i] != r[i]) firstDiff = i;
      }
      if (firstDiff < 0 && romP == pp) { ok++; continue; }
      bad++; perOpBad[op]++;
      if (shown < 16) { shown++;
        printf("  D1/%04X op %02X %02X %02X slot %02X $7C=%02X: ", at, op, b0, b1, X, r[0x7C]);
        if (romP != pp) printf("$40 rom %04X port %04X  ", romP, pp);
        if (firstDiff >= 0) printf("first diff $%05X rom=%02X port=%02X", firstDiff, r[firstDiff], work[firstDiff]);
        printf("\n");
      }
    }
  }
  #undef NEXT
  printf("sweepfxmisc: %d sites x %d cases -> %d/%d byte-exact (%d mismatched, %d port STOPs, %d lost); per op (exact/cases, "
         "$40 back|on):", NS, reps, ok, cases, bad, stop, lost);
  for (int o = 0; o < 256; o++) if (perOp[o]) printf(" %02X %d/%d %d|%d", o, perOp[o] - perOpBad[o], perOp[o], moved[o], fell[o]);
  if (seed) printf("  (replay of D1/%04X slot %02X from the seed)", seedSite, seedX);
  printf("\n");
  CtOracleDestroy(s); free(rom); free(seed);
  return (bad || lost || stop || ok == 0) ? 1 : 0;
}
// --sweepfx3d: battle effect-program ops A8 BA BC BE (the rotated 3-D objects, battle.c battleFxOpA8 / BA / BC / BE)
// against the ROM's handlers at every site the programs hold them (A8 x28, BC x22, BE x6, BA x12), entered through CD/16A6
// as --sweepfxops, over whole-WRAM noise. Compared: all 128 KB but $0000-$002A (the battle NMI's scratch, saved to $CC65
// at D1/E7A9 and restored at D1/E885), $0040-$0044 and the stack, so $45-$51 (the rotation's angles, CD/211B's scale
// locals, CD/38B6's line base) are graded; and $40 (the length law: A8 10, BC 6, BA/BE 2). The multiplier and WMDATA
// (CD/3685's 16-bit `STA $217F`) are the oracle's.
static int runSweepFx3d(const char* romPath) {
  static const uint16_t SITES[] = {
    0x6AF3, 0x6B10, 0x6B39, 0x6B62, 0x925F, 0x927A, 0x9892, 0x989E, 0x98AA, 0x98CF, 0x98F2, 0x9915, 0x993B, 0x995E,   // A8
    0x9981, 0x9F19, 0x9F23, 0x9F3C, 0x9F48, 0x9F5A, 0x9F66, 0x9FA4, 0x9FB2, 0x9FBE, 0x9FD0, 0x9FDC, 0x9FEE, 0x9FFA,
    0x7F3A, 0x8024, 0x8030, 0x803F, 0x804B, 0x805A, 0x8066, 0x934E, 0x9360, 0x9372, 0x93AF, 0x93BE, 0x93CD, 0x93DF,   // BC
    0x93EE, 0x93FD, 0x944B, 0x945F, 0x9471, 0x948B, 0x949C, 0x94AB,
    0x802A, 0x8036, 0x8045, 0x8051, 0x8060, 0x806C,                                                                   // BE
    0x8141, 0x814A, 0x8158, 0x8161, 0x816F, 0x8178, 0x81AC, 0x81B2, 0x81BD, 0x81C3, 0x81CE, 0x81D4,                 // BA
  };
  int NS = (int)(sizeof SITES / sizeof SITES[0]);
  // CT_SWEEPFX3D_SEED=<128 KB WRAM>: replay one cartridge visit, as --sweepfxops.
  uint8_t* seed = NULL; int seedSite = -1, seedX = 0;
  { const char* sp = getenv("CT_SWEEPFX3D_SEED");
    if (sp && *sp) {
      int sl = 0; seed = CtReadFile(sp, &sl);
      if (!seed || sl < 0x20000) { printf("FAIL: cannot read a 128 KB WRAM seed '%s'\n", sp); free(seed); return 2; }
      seedSite = ((seed[0x40] | (seed[0x41] << 8)) - 1) & 0xFFFF; seedX = seed[0x43];
      NS = 1;
    } }
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); free(seed); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); free(seed); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); free(seed); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], pre[0x700];
  uint32_t rng = 0x5EED3D01;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, stop = 0, shown = 0, cases = 0, drew = 0, perOp[256] = { 0 }, perOpBad[256] = { 0 };
  int reps = 64;
  { const char* e = getenv("CT_SWEEPFX3D_REPS"); if (e && atoi(e) > 0) reps = atoi(e); }
  if (seed) reps = 1;
  for (int si = 0; si < NS; si++) {
    int at = seed ? seedSite : SITES[si], op = rom[0x110000 + at];
    for (int c = 0; c < reps; c++) {
      uint8_t* r = s->ram;
      int X = (c & 1) ? 0x10 : 0x00;
      if (seed) { memcpy(r, seed, 0x20000); X = seedX; }
      else {
        for (int i = 0; i < 0x20000; i++) r[i] = (uint8_t)NEXT();
        if (c & 2) { r[0xCAFC] = 0xFF; r[0xCAFD] = 0xFF; }        // half the cases at A7's full scale
      }
      r[0x0040] = (uint8_t)at; r[0x0041] = (uint8_t)(at >> 8); r[0x0042] = 0xD1;
      memcpy(work, r, 0x20000);
      memcpy(pre, r + 0xC161, sizeof pre);
      int pp = CtBattleFxProgOpMem(work, X, at);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = (uint16_t)op; s->cpu->x = (uint16_t)X; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xCD; s->cpu->pc = 0x16A6;
      cases++; perOp[op]++;
      if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 400000) < 0) { lost++; perOpBad[op]++; continue; }
      if (pp < 0) { stop++; perOpBad[op]++; continue; }
      if (op == 0xBA || op == 0xBE) {                               // liveness: a window line the ROM filled
        for (int i = 0xC161; i < 0xC861; i++) if (r[i] != pre[i - 0xC161]) { drew++; break; }
      }
      int romP = r[0x40] | (r[0x41] << 8);
      int firstDiff = -1;
      for (int i = 0; i < 0x20000 && firstDiff < 0; i++) {
        if (i <= 0x2A || (i >= 0x40 && i <= 0x44) || (i >= 0x100 && i < 0x200)) continue;
        if (work[i] != r[i]) firstDiff = i;
      }
      if (firstDiff < 0 && romP == pp) { ok++; continue; }
      bad++; perOpBad[op]++;
      if (shown < 16) { shown++;
        printf("  D1/%04X op %02X slot %02X $7C=%02X: ", at, op, X, r[0x7C]);
        if (romP != pp) printf("$40 rom %04X port %04X  ", romP, pp);
        if (firstDiff >= 0) printf("first diff $%05X rom=%02X port=%02X", firstDiff, r[firstDiff], work[firstDiff]);
        printf("\n");
      }
    }
  }
  #undef NEXT
  printf("sweepfx3d: %d sites x %d cases -> %d/%d byte-exact (%d mismatched, %d port STOPs, %d lost); per op:", NS, reps, ok,
         cases, bad, stop, lost);
  for (int o = 0; o < 256; o++) if (perOp[o]) printf(" %02X %d/%d", o, perOp[o] - perOpBad[o], perOp[o]);
  printf("; BA/BE filled a window line in %d cases", drew);
  if (seed) printf("  (replay of D1/%04X slot %02X from the seed)", seedSite, seedX);
  printf("\n");
  CtOracleDestroy(s); free(rom); free(seed);
  return (bad || lost || stop || ok == 0) ? 1 : 0;
}
// --sweepbganim: the field's BG animation machines (disasm/notes/field_bg_anim.md) micro-executed against the port:
//   (1) FD/DE98 (tileanim.c CtTileAnimLoad) and FD/E292 (objslot.c CtObjSlotLoad) for every location, over junk-filled
//       records: compared $05B0..$05EB, $7F:0400..$7F:05FF and $0520..$05AF;
//   (2) FD/E022 (CtTileAnimRun) on seeded states -- half on a real location's loaded tables, half on random ones:
//       compared $051D, $05B0..$05EB and the whole of VRAM (the port's DMAs applied to the same starting VRAM);
//   (3) FD/E39C (CtObjSlotService with colourModes) on seeded records of modes 0/1/2/3/4/5/8+ (4/5 on sub-mode 0, the
//       ported one, on a range that ends inside the page; 6/7 are not ported and not seeded): compared $0520..$05AF
//       and $7E:2000..$25FF.
// Not compared: the DP scratch the three keep at $0500..$051A. Entry states are the callers' (C0/0112, C0/0116, C0/ED08,
// C0/00CD): M 8-bit, X/Y 16-bit; D = $0100 for FD/E39C (its DB is D's low byte); FD/E022 under the IRQ's forced blank.
// The return address sits at $1FF1 (FD/DE98 reads $01FE, the location record's offset).
#include "tileanim.h"
#include "objslot.h"
typedef struct { uint8_t* w; uint16_t* vram; int n; } SweepBgDma;
static void sweepBgDmaCb(void* ctx, int vramWord, int bank, int src, int bytes) {
  SweepBgDma* c = (SweepBgDma*)ctx;
  long base = (bank == 0x7F) ? 0x10000 : (bank == 0x7E) ? 0 : -1;
  if (base < 0) return;
  for (int i = 0; i < bytes / 2; i++) {
    int a = (src + 2 * i) & 0xFFFF, b = (src + 2 * i + 1) & 0xFFFF;
    c->vram[(vramWord + i) & 0x7FFF] = (uint16_t)(c->w[base + a] | (c->w[base + b] << 8));
  }
  c->n++;
}
static int sweepBgCall(Snes* s, uint8_t bank, uint16_t pc, int dp) {
  uint8_t* r = s->ram;
  s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
  s->cpu->dp = (uint16_t)dp; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
  s->cpu->waiting = false; s->cpu->stopped = false;
  s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
  s->cpu->sp = 0x1FF0; r[0x1FF1] = 0xFD; r[0x1FF2] = 0xFF; r[0x1FF3] = 0xFD;       // RTL -> FD:FFFE
  s->cpu->k = bank; s->cpu->pc = pc;
  return CtOracleRunToPC(s, 0xFD, 0xFFFE, 2000000) < 0 ? 0 : 1;
}
static int runSweepBgAnim(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  static uint16_t pv[0x8000];
  uint8_t* r = s->ram;
  uint32_t rng = 0x13579BDF;
  // Preserve MSVC's pinned paired draws without unsequenced writes to rng.
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok[3] = { 0 }, bad[3] = { 0 }, lost[3] = { 0 }, shown = 0;
  int locAnims = 0, fcSeen[3] = { 0 }, palSeen[4] = { 0 }, dmas = 0, carries = 0, applies[9] = { 0 }, subSeen[8] = { 0 };
  // (1) the two loaders, every location
  for (int loc = 0; loc < 512; loc++) {
    for (int i = 0x0500; i < 0x05F0; i++) r[i] = (uint8_t)NEXT();
    for (int i = 0x10400; i < 0x10600; i++) r[i] = (uint8_t)NEXT();
    r[0x01FE] = (uint8_t)(loc * 14); r[0x01FF] = (uint8_t)((loc * 14) >> 8);
    memcpy(work, r, 0x20000);
    CtTileAnimLoad(work, rom, len, loc);
    CtObjSlotLoad(work, rom, len, loc);
    if (!sweepBgCall(s, 0xFD, 0xDE98, 0x0100) || !sweepBgCall(s, 0xFD, 0xE292, 0x0100)) { lost[0]++; continue; }
    static const int RG[][2] = { { 0x05B0, 60 }, { 0x10400, 0x200 }, { 0x0520, 0x90 } };
    int diff = -1;
    for (int g = 0; g < 3 && diff < 0; g++)
      for (int i = 0; i < RG[g][1]; i++) if (work[RG[g][0] + i] != r[RG[g][0] + i]) { diff = RG[g][0] + i; break; }
    if (diff < 0) ok[0]++;
    else { bad[0]++; if (shown++ < 10) printf("  loader loc %03X: first diff $%05X rom=%02X port=%02X\n", loc, diff, r[diff], work[diff]); }
    int any = 0;
    for (int k = 0; k < 12; k++) {
      const uint8_t* q = r + 0x05B0 + k * 5;
      if (q[3] & 0x80) continue;
      any = 1;
    }
    locAnims += any;
    for (int k = 0; k < 6; k++) { int m = r[0x0520 + k * 12] & 0xF0; palSeen[m == 0x10 ? 0 : m == 0x20 ? 1 : m == 0x30 ? 2 : m == 0x80 ? 3 : 0] += (m != 0); }
  }
  for (int ts = 0; ts < 64; ts++) {                                                // which frame counts the table holds
    long X = rom[0x3DF290 + ts * 2] | (rom[0x3DF291 + ts * 2] << 8);
    int fc = rom[0x3DF310 + X];
    if (fc != 0x80) fcSeen[fc == 2 ? 0 : fc == 4 ? 1 : 2]++;
  }
  // (2) the runner
  for (int c = 0; c < 3000; c++) {
    NEXT(); int byte = NEXT();
    int loc = byte | ((byte & 1) << 8);
    for (int i = 0x10000; i < 0x20000; i++) r[i] = (uint8_t)NEXT();
    if (c & 1) { CtTileAnimLoad(r, rom, len, loc); }                               // a real location's tables
    else for (int k = 0; k < 12; k++) {                                            // or random ones (steps up to $3FC)
      uint8_t* q = r + 0x05B0 + k * 5;
      q[2] = (uint8_t)NEXT(); q[3] = (uint8_t)((NEXT() % 5 == 0) ? 0x80 | NEXT() : NEXT() & 0x7F); q[4] = (NEXT() & 1) ? 0x7F : 0x7E;
      for (int j = 0; j < 8; j++) { int st = (NEXT() & 0xFF) << 2; r[0x10400 + k * 0x20 + j * 2] = (uint8_t)st; r[0x10401 + k * 0x20 + j * 2] = (uint8_t)(st >> 8); }
    }
    for (int k = 0; k < 12; k++) { r[0x05B0 + k * 5] = (uint8_t)NEXT(); r[0x05B1 + k * 5] = (uint8_t)NEXT(); }
    r[0x051D] = (uint8_t)NEXT();
    for (int i = 0; i < 0x8000; i++) { NEXT(); int byte = NEXT(); s->ppu->vram[i] = (uint16_t)(byte | (byte << 8)); }
    memcpy(work, r, 0x20000); memcpy(pv, s->ppu->vram, sizeof pv);
    int acc0[12]; for (int k = 0; k < 12; k++) acc0[k] = r[0x05B0 + k * 5] | (r[0x05B1 + k * 5] << 8);
    SweepBgDma dc = { work, pv, 0 };
    CtTileAnimRun(work, sweepBgDmaCb, &dc);
    s->ppu->forcedBlank = true;
    if (!sweepBgCall(s, 0xFD, 0xE022, 0x0000)) { lost[1]++; continue; }
    int diff = -1;
    if (work[0x051D] != r[0x051D]) diff = 0x051D;
    for (int i = 0; i < 60 && diff < 0; i++) if (work[0x05B0 + i] != r[0x05B0 + i]) diff = 0x05B0 + i;
    for (int i = 0; i < 0x8000 && diff < 0; i++) if (pv[i] != s->ppu->vram[i]) diff = 0x100000 + i;
    dmas += dc.n;
    for (int k = 0; k < 12; k++) {
      int a1 = r[0x05B0 + k * 5] | (r[0x05B1 + k * 5] << 8);
      if (a1 != acc0[k] && ((a1 ^ acc0[k]) & 0x0E00) && (a1 & 0x01FF)) carries++;   // a slot change that kept a remainder
    }
    if (diff < 0) ok[1]++;
    else { bad[1]++; if (shown++ < 10) printf("  runner case %d: first diff %s$%04X\n", c, diff >= 0x100000 ? "VRAM " : "", diff & 0xFFFF); }
  }
  // (3) the colour service
  for (int c = 0; c < 6000; c++) {
    NEXT(); int byte = NEXT();
    int loc = byte | ((byte & 1) << 8);
    for (int i = 0x2000; i < 0x2600; i++) r[i] = (uint8_t)NEXT();
    for (int i = 0x0520; i < 0x05B0; i++) r[i] = (uint8_t)NEXT();
    if (c & 1) CtObjSlotLoad(r, rom, len, loc);
    for (int k = 0; k < 12; k++) {
      uint8_t* q = r + 0x0520 + k * 12;
      if ((c & 1) && k < 6 && (q[0] & 0xF0)) { q[5] = (uint8_t)(1 + (NEXT() & 7)); q[4] = (uint8_t)(NEXT() % q[5]); continue; }
      static const uint8_t M[8] = { 0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x80, 0x90 };
      NEXT(); int byte = NEXT();
      int m = M[byte & 7] | (byte & 0x0F);
      q[0] = (uint8_t)m; q[1] = (uint8_t)NEXT(); q[2] = (uint8_t)(1 + (NEXT() % 15));
      q[5] = (uint8_t)(1 + (NEXT() & 7)); q[4] = (uint8_t)(NEXT() % q[5]);
      q[3] = (uint8_t)(NEXT() % ((m & 0x0F) + 1));
      if ((m & 0xF0) == 0x40 || (m & 0xF0) == 0x50) {                             // mode 4: sub-mode 0, the ported arm; mode 5:
        q[6] = ((m & 0xF0) == 0x50) ? (uint8_t)(NEXT() & 7) : 0;                   //   every arm of FD/E5ED (0-6, 7 = E708 too),
        if (q[1] + q[2] > 0x100) q[1] = (uint8_t)(0x100 - q[2]);                   //   on a range inside the page (objslotPalRange
        if ((m & 0xF0) == 0x50 && (m & 0x0F) != 0) subSeen[q[6]]++;                //   stops at colour 256; the ROM runs on)
      }
      else { q[6] = (uint8_t)NEXT(); q[7] = (uint8_t)NEXT(); q[8] = 0xF6; }
      q[9] = (uint8_t)NEXT(); q[10] = (uint8_t)(0xE0 | (NEXT() & 0x1F)); q[11] = 0xFD;
    }
    memcpy(work, r, 0x20000);
    for (int k = 0; k < 12; k++) { const uint8_t* q = r + 0x0520 + k * 12; if ((uint8_t)(q[4] + 1) == q[5]) applies[q[0] >> 4 > 8 ? 8 : q[0] >> 4]++; }
    CtObjSlotIo io = { work, NULL, NULL, NULL, 0, 1, rom, len };
    CtObjSlotService(&io);
    if (!sweepBgCall(s, 0xFD, 0xE39C, 0x0100)) { lost[2]++; continue; }
    int diff = -1;
    for (int i = 0x0520; i < 0x05B0 && diff < 0; i++) if (work[i] != r[i]) diff = i;
    for (int i = 0x2000; i < 0x2600 && diff < 0; i++) if (work[i] != r[i]) diff = i;
    if (diff < 0) ok[2]++;
    else { bad[2]++; if (shown++ < 10) printf("  service case %d: first diff $%04X rom=%02X port=%02X\n", c, diff, r[diff], work[diff]); }
  }
  // (4) FD/E82C's sub-modes (mode 4, toward white: 0 = E8D7, 1 E962, 2 E98F, 3 EA5C, 4 E935, 5 E9CA, 6+ EA11), on its own
  // seed: records of mode 4x with a random sub-mode 0-9, acc, limit, step and period, on a range inside the page; the
  // rest of the table off. Compared as (3).
  int wOk = 0, wBad = 0, wLost = 0, wSub[8] = { 0 }, wApplied = 0;
  { uint32_t rng2 = 0x0BADF00D;
    #define NEXT2() (rng2 = rng2 * 1103515245u + 12345u, (int)((rng2 >> 16) & 0xFF))
    for (int c = 0; c < 4000; c++) {
      for (int i = 0x2000; i < 0x2600; i++) r[i] = (uint8_t)NEXT2();
      for (int i = 0x0520; i < 0x05B0; i++) r[i] = (uint8_t)NEXT2();
      for (int k = 0; k < 12; k++) {
        uint8_t* q = r + 0x0520 + k * 12;
        if (NEXT2() & 1) { q[0] = 0; continue; }
        q[0] = (uint8_t)(0x40 | (NEXT2() & 0x0F)); q[2] = (uint8_t)(1 + (NEXT2() % 0x40)); q[1] = (uint8_t)NEXT2();
        if (q[1] + q[2] > 0x100) q[1] = (uint8_t)(0x100 - q[2]);
        q[5] = (uint8_t)((NEXT2() % 7 == 0) ? (0x80 | NEXT2()) : 1 + (NEXT2() & 3));
        q[4] = (uint8_t)((NEXT2() & 3) ? q[5] - 1 : NEXT2());       // mostly on the tick that applies
        q[6] = (uint8_t)(NEXT2() % 10);
        if ((uint8_t)(q[4] + 1) == q[5]) { wApplied++; wSub[q[6] > 7 ? 7 : q[6]]++; }
      }
      memcpy(work, r, 0x20000);
      CtObjSlotIo io = { work, NULL, NULL, NULL, 0, 1, rom, len };
      CtObjSlotService(&io);
      if (!sweepBgCall(s, 0xFD, 0xE39C, 0x0100)) { wLost++; continue; }
      int diff = -1;
      for (int i = 0x0520; i < 0x05B0 && diff < 0; i++) if (work[i] != r[i]) diff = i;
      for (int i = 0x2000; i < 0x2600 && diff < 0; i++) if (work[i] != r[i]) diff = i;
      if (diff < 0) wOk++;
      else { wBad++; if (shown++ < 10) printf("  white case %d: first diff $%04X rom=%02X port=%02X\n", c, diff, r[diff], work[diff]); }
    }
    #undef NEXT2
  }
  #undef NEXT
  printf("sweepbganim: FD/DE98 + FD/E292 vs CtTileAnimLoad + CtObjSlotLoad -> %d/512 locations byte-exact (%d mismatched, %d lost); "
         "FD/E022 vs CtTileAnimRun -> %d/3000 (%d, %d); FD/E39C vs CtObjSlotService -> %d/6000 (%d, %d); "
         "liveness: %d locations animate tiles, tilesets with 2/4/8 frames %d/%d/%d, colour records 1x/2x/3x/8x %d/%d/%d/%d, "
         "%d DMAs, %d carried steps, applies of modes 1/2/3/8 %d/%d/%d/%d, mode-5 records of sub-modes 0-7 %d/%d/%d/%d/%d/%d/%d/%d\n",
         ok[0], bad[0], lost[0], ok[1], bad[1], lost[1], ok[2], bad[2], lost[2], locAnims, fcSeen[0], fcSeen[1], fcSeen[2],
         palSeen[0], palSeen[1], palSeen[2], palSeen[3], dmas, carries, applies[1], applies[2], applies[3], applies[8],
         subSeen[0], subSeen[1], subSeen[2], subSeen[3], subSeen[4], subSeen[5], subSeen[6], subSeen[7]);
  printf("sweepbganim-white: FD/E39C mode 4 (FD/E82C) vs CtObjSlotService -> %d/4000 byte-exact (%d mismatched, %d lost); "
         "liveness: %d records applied, of sub-modes 0-6/7+ %d/%d/%d/%d/%d/%d/%d/%d\n", wOk, wBad, wLost, wApplied,
         wSub[0], wSub[1], wSub[2], wSub[3], wSub[4], wSub[5], wSub[6], wSub[7]);
  CtOracleDestroy(s); free(rom);
  return (bad[0] || bad[1] || bad[2] || lost[0] || lost[1] || lost[2] || wBad || wLost) ? 1 : 0;
}
// --sweepshake: the battle NMI's CD/0929-092C pair, CD/06B4 (the three BG layers' per-line scroll records, four variants by
// $CA92) and CD/0B51 (the screen shake's two axes, $CCC0's hand-out, CD/0C48's record commit), against battle.c's
// battleScrollFill + battleFxPalCommit on seeded states. Entry state: the NMI's at CD/0929 (M 8-bit, X/Y 16-bit, B = 0 for
// the 16-bit TAX/TAY, DB = $7E, DP = 0); CD/0B51 runs with the widths CD/06B4 returns (`TDC / SEP #20 / REP #10`). The
// inputs reach every re-roll and amplitude branch, every $CCC0 mask, all four fill variants with the wave flags on and off,
// and $CCE5's two copies (the bit-7 one is 12 bytes: `LDA #000B`).
// Compared: $CCA4..$CCF0, the records $BC80..$BE8F, $0580..$05B7, $7C/$7D. Not compared: the DP locals ($1A-$1F, $45-$50).
static int runSweepShake(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); free(rom); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  uint32_t rng = 0x2468ACE1;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, shown = 0, cases = 0;
  int live[8] = { 0 };   // re-roll X, step down X, axis X off, step up X, re-roll Y, variant 2/3 wave, $CCE5 bit 7, bit 0
  for (int c = 0; c < 6000; c++) {
    uint8_t* r = s->ram;
    for (int i = 0; i < 0x210; i++) r[0xBC80 + i] = (uint8_t)(0x96 ^ (i * 7));
    for (int i = 0; i < 0x4D; i++) r[0xCCA4 + i] = (uint8_t)NEXT();
    for (int i = 0; i < 0x38; i++) r[0x0580 + i] = (uint8_t)(0x3C ^ i);
    for (int i = 0; i < 12; i++) r[0x2C70 + i] = (uint8_t)NEXT();
    for (int i = 0; i < 4; i++) r[0xBB01 + i] = (c % 3) ? 0 : (uint8_t)NEXT();
    for (int i = 0; i < 8; i++) r[0xCA5A + i] = (uint8_t)NEXT();
    for (int i = 0; i < 6; i++) r[0xCC91 + i] = ((c >> (i / 2)) & 1) ? (uint8_t)NEXT() : 0;
    for (int i = 0; i < 0x100; i++) r[0x0A00 + i] = (uint8_t)NEXT();
    r[0xCA92] = (uint8_t)(c % 4);
    for (int ax = 0; ax < 2; ax++) {                                // the two axes' counters, aimed at their branches
      int o = ax ? 0xCCB8 : 0xCCB0, k = (c >> (2 + ax * 3)) & 7;
      r[o] = (uint8_t)((k == 7) ? NEXT() : (k % 4));
      r[o + 3] = (uint8_t)(1 + (NEXT() & 3)); r[o + 2] = (uint8_t)((k & 1) ? r[o + 3] - 1 : NEXT() & 1);
      r[o + 5] = (uint8_t)(NEXT() & 3);       r[o + 4] = (uint8_t)((k & 2) ? r[o + 5] : 0);
      int rel = NEXT() % 4;
      r[o + 7] = (uint8_t)(NEXT() & 0x0F);
      r[o + 6] = (uint8_t)(rel == 0 ? r[o + 7] : rel == 1 ? (r[o + 7] + 1 + (NEXT() & 3)) & 0x1F : rel == 2 ? 1 : NEXT() & 0x0F);
      if (rel == 2) r[o + 7] = 0;
    }
    r[0xCCC0] = (uint8_t)NEXT();
    { static const uint8_t E[5] = { 0x00, 0x01, 0x80, 0x81, 0x40 }; r[0xCCE5] = E[c % 5]; }
    r[0x007C] = (uint8_t)NEXT(); r[0x007D] = (uint8_t)NEXT();
    memcpy(work, r, 0x20000);
    CtBattleShakeNmiMem(work);
    cases++;
    int in0 = r[0xCCB0], in6 = r[0xCCB6], in8 = r[0xCCB8], inE = r[0xCCBE];
    int fail = 0;
    for (int pass = 0; pass < 2 && !fail; pass++) {
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xCD; s->cpu->pc = pass ? 0x0B51 : 0x06B4;
      if (CtOracleRunToPC(s, 0xCD, 0xFFFE, 400000) < 0) fail = 1;
    }
    if (fail) { lost++; continue; }
    static const int RANGES[][2] = { { 0xCCA4, 0x4D }, { 0xBC80, 0x210 }, { 0x0580, 0x38 }, { 0x007C, 2 } };
    int diff = 0, firstDiff = -1;
    for (int g = 0; g < 4 && !diff; g++)
      for (int i = 0; i < RANGES[g][1]; i++)
        if (work[RANGES[g][0] + i] != r[RANGES[g][0] + i]) { diff = 1; firstDiff = RANGES[g][0] + i; break; }
    if (r[0xCCB2] == 0 && in0) live[0]++;
    if (in0 && r[0xCCB6] < in6) live[1]++;
    if ((in0 && !r[0xCCB0]) || (in8 && !r[0xCCB8])) live[2]++;
    if ((in0 && r[0xCCB6] > in6) || (in8 && r[0xCCBE] > inE)) live[3]++;
    if (r[0xCCBA] == 0 && in8) live[4]++;
    if ((c % 4) >= 2 && (r[0xCC91] | r[0xCC92] | r[0xCC95] | r[0xCC96])) live[5]++;
    if ((c % 5) == 2 || (c % 5) == 3) live[(c % 5) == 2 ? 6 : 7]++;
    if (!diff) ok++;
    else {
      bad++;
      if (shown < 10) { shown++;
        printf("  case %d var=%d: first diff $%04X rom=%02X port=%02X  rom CCA4..AF", c, c % 4, firstDiff, r[firstDiff], work[firstDiff]);
        for (int i = 0; i < 12; i++) printf(" %02X", r[0xCCA4 + i]);
        printf("  port"); for (int i = 0; i < 12; i++) printf(" %02X", work[0xCCA4 + i]);
        printf("\n");
      }
    }
  }
  #undef NEXT
  printf("sweepshake: CD/06B4 + CD/0B51 vs battleScrollFill + battleFxPalCommit -> %d/%d byte-exact (%d mismatched, %d lost); "
         "liveness: %d re-rolls X, %d steps down, %d steps up, %d axes turned off, %d re-rolls Y, %d waved fills, %d bit-7 / %d bit-0 commits\n",
         ok, cases, bad, lost, live[0], live[1], live[3], live[2], live[4], live[5], live[6], live[7]);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || ok == 0) ? 1 : 0;
}
// --sweeparenascroll <state> <f0> <f1> -- the battle arena's BG1/BG2 scroll per scanline (battle.c CtBattleArenaScrollDelta:
// HDMA channels 1/2 over the records CD/06B4 fills, minus the staged $2C70..$2C76) against the oracle's PPU. For each frame F:
// the frame is stepped instruction by instruction and, on each new vPos v, the PPU's BG1/BG2 hScroll/vScroll are sampled (the
// values line v renders with: the transfers of lines 0..v-1); then the frame is run again from its saved start and the
// end-of-frame WRAM (the records this frame displayed: only the NMI writes them) goes through the port's function. Row v-1 of
// the port is line v. Prints how many rows agree per register and how many of them carried a shift at all (liveness).
static int runSweepArenaScroll(const char* romPath, const char* statePath, int f0, int f1) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  static uint8_t w[0x20000];
  int16_t d[224 * 4];
  int reg[225][4];
  long rows = 0, same[4] = { 0, 0, 0, 0 }, shifted = 0; int shown = 0;
  for (int f = 0; f < f0; f++) CtOracleRunFrame(s);
  for (int F = f0; F <= f1; F++) {
    StateHandler* sv = sh_init(true, NULL, 0); snes_handleState(s, sv);
    for (int v = 0; v < 225; v++) reg[v][0] = reg[v][1] = reg[v][2] = reg[v][3] = -1;
    { int prevV = s->vPos;                                          // to the top of the frame (as --hdma does)
      for (int guard = 0; guard < 4000000; guard++) { CtOracleStep(s); if (s->vPos < prevV) break; prevV = s->vPos; } }
    { int lastV = -1;
      for (int guard = 0; guard < 4000000; guard++) {
        int v = s->vPos;
        if (v >= 225) break;
        CtOracleStep(s);
        if (v == lastV) continue;
        lastV = v;
        reg[v][0] = s->ppu->bgLayer[0].hScroll & 0x3FF; reg[v][1] = s->ppu->bgLayer[0].vScroll & 0x3FF;
        reg[v][2] = s->ppu->bgLayer[1].hScroll & 0x3FF; reg[v][3] = s->ppu->bgLayer[1].vScroll & 0x3FF;
      } }
    { StateHandler* ld = sh_init(false, sv->data, sv->offset); snes_handleState(s, ld); sh_free(ld); }
    sh_free(sv);
    CtOracleRunFrame(s);
    memcpy(w, s->ram, 0x20000);
    CtBattleArenaScrollDelta(w, 224, d, NULL);
    int base[4] = { (w[0x2C70] | (w[0x2C71] << 8)) & 0x3FF, (w[0x2C72] | (w[0x2C73] << 8)) & 0x3FF,
                    (w[0x2C74] | (w[0x2C75] << 8)) & 0x3FF, (w[0x2C76] | (w[0x2C77] << 8)) & 0x3FF };
    for (int y = 0; y < 224; y++) {
      int v = y + 1;
      if (reg[v][0] < 0) continue;
      rows++;
      int any = 0, bad = 0;
      for (int k = 0; k < 4; k++) {
        int port = (base[k] + d[y * 4 + k]) & 0x3FF;
        if (port == reg[v][k]) same[k]++; else bad = 1;
        if (d[y * 4 + k]) any = 1;
      }
      if (any) shifted++;
      if (bad && shown < 12) { shown++;
        printf("  f%d row %d: oracle bg1=(%d,%d) bg2=(%d,%d)  port bg1=(%d,%d) bg2=(%d,%d)\n", F, y,
               reg[v][0], reg[v][1], reg[v][2], reg[v][3], (base[0] + d[y * 4]) & 0x3FF, (base[1] + d[y * 4 + 1]) & 0x3FF,
               (base[2] + d[y * 4 + 2]) & 0x3FF, (base[3] + d[y * 4 + 3]) & 0x3FF); }
    }
  }
  printf("sweeparenascroll: f%d..f%d, %ld rows -> bg1 H %ld, V %ld, bg2 H %ld, V %ld identical; liveness: %ld rows shifted\n",
         f0, f1, rows, same[0], same[1], same[2], same[3], shifted);
  free(rom);
  return (same[0] == rows && same[1] == rows && same[2] == rows && same[3] == rows && rows) ? 0 : 1;
}
// --sweepfxcompose <state> <f0> <f1>: the battle effect layer's compositor (battle.c CtBattleFxLayerCompose) against the
// oracle's frames. For each frame F: render it with g_ppuFxBase (main screen without BG3 and OBJ, no clip, no math: the
// arena composite), then for real, then with only OBJ (g_ppuIsoBg = 4) to find the sprite pixels. The compositor runs on
// the base with the oracle's inputs (WRAM's HDMA tables, VRAM's $7C00 map / $5000 sheets, the window-select registers)
// and every non-sprite pixel is compared. `$7C` after F's NMI is one past the parity CD/0AEE used.
static int runSweepFxCompose(const char* romPath, const char* statePath, int f0, int f1) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); return 2; }
  extern int g_ppuFxBase; extern int g_ppuIsoBg;
  extern int g_ppuMainPixOn; extern uint16_t g_ppuMainPix[240 * 256];
  static uint8_t fbBase[512 * 480 * 4], fbTrue[512 * 480 * 4], fbObj[512 * 480 * 4];
  static uint8_t rgb[256 * 224 * 3];
  static CtBattleHost hh;
  long totalBad = 0, totalPx = 0, fxPx = 0; int badFrames = 0;
  // The sprites' share (CtBattleFxObjMath), reported on its own line: the real frame's layer and CGRAM index per pixel
  // (g_ppuMainPix) give the OBJ pixels and their palettes; that OBJ colour is pasted raw on the compositor's output in place
  // of the sprite pass, CtBattleFxFrontApply and CtBattleFxObjMath run as in field.c, and every OBJ pixel of a modelled row
  // must match. That line also grades the non-sprite pixels without the V-IRQ's forced-blank rows (field.c blanks them).
  long oBad = 0, oPx = 0, oMath = 0, oPal4 = 0, oNsBad = 0, oNsPx = 0; int oBadFrames = 0, oNsBadFrames = 0;
  long oRegRows = 0, oRegBad = 0;                                  // drawn rows, and those whose registers the PPU met otherwise
  for (int f = 0; f < f0; f++) CtOracleRunFrame(s);
  for (int F = f0; F <= f1; F++) {
    StateHandler* sv = sh_init(true, NULL, 0); snes_handleState(s, sv);
    extern uint8_t g_ppuFxCov[240 * 256]; static uint8_t covWin[256 * 224];
    g_ppuFxBase = 1; CtOracleRunFrame(s); g_ppuFxBase = 0; snes_setPixels(s, fbBase); memcpy(covWin, g_ppuFxCov, sizeof covWin);
    { StateHandler* ld = sh_init(false, sv->data, sv->offset); snes_handleState(s, ld); sh_free(ld); }
    g_ppuIsoBg = 4; CtOracleRunFrame(s); g_ppuIsoBg = -1; snes_setPixels(s, fbObj);
    { StateHandler* ld = sh_init(false, sv->data, sv->offset); snes_handleState(s, ld); sh_free(ld); }
    memset(g_ppuMainPix, 0xFF, 240 * 256 * sizeof(uint16_t));
    extern uint8_t g_ctLineCutRam[4][0x10000]; extern int g_ctLineCutAt[4], g_ctLineCutN; extern long g_ctLineCutSeq;
    long lcs = g_ctLineCutSeq;
    { extern int gBattleFxFixCarry;                           // COLDATA as the frame begins (the carry, battle.c)
      gBattleFxFixCarry = s->ppu->fixedColorR | (s->ppu->fixedColorG << 5) | (s->ppu->fixedColorB << 10); }
    g_ppuMainPixOn = 1; CtOracleRunFrame(s); g_ppuMainPixOn = 0; snes_setPixels(s, fbTrue);
    { extern const uint8_t* gBattleFxCutSnap[4]; extern int gBattleFxCutLine[4], gBattleFxCutN;   // the line cuts: the
      gBattleFxCutN = g_ctLineCutSeq != lcs ? g_ctLineCutN : 0;                                    //   frame's NMI held
      for (int k = 0; k < gBattleFxCutN; k++) { gBattleFxCutSnap[k] = g_ctLineCutRam[k]; gBattleFxCutLine[k] = g_ctLineCutAt[k]; }
      if (getenv("CT_BATTLE_LINECUT")) for (int k = 0; k < gBattleFxCutN; k++) fprintf(stderr, "linecut f%d line %d (oracle)\n", F, gBattleFxCutLine[k]); }
    sh_free(sv);
    // A line drawn in forced blank records no main pixel (ppu_handlePixel skips ppu_getPixel): the battle's V-IRQ D1/FE97
    // (VTIME $D3, D1/F29A) sets INIDISP = 80 at line 211's hblank for its uploads, so lines 212.. are black; field.c blacks
    // those rows after the compose.
    static uint8_t rowBlank[224];
    for (int y = 0; y < 224; y++) { rowBlank[y] = 1; for (int x = 0; x < 256; x++) if (g_ppuMainPix[y * 256 + x] != 0xFFFF) { rowBlank[y] = 0; break; } }
    memset(&hh, 0, sizeof hh);
    hh.mem = s->ram; hh.mvInited = 1; hh.frames = F;
    for (int i = 0; i < 0x400; i++) { uint16_t w = s->ppu->vram[0x7C00 + i]; hh.fxBg3Map[i * 2] = (uint8_t)w; hh.fxBg3Map[i * 2 + 1] = (uint8_t)(w >> 8); }
    for (int i = 0; i < 0x800; i++) { uint16_t w = s->ppu->vram[0x5000 + i]; hh.fxBg3Chr[i * 2] = (uint8_t)w; hh.fxBg3Chr[i * 2 + 1] = (uint8_t)(w >> 8); }
    for (int k = 0; k < 3; k++) {                                  // $2123 $2124 $2125 back from the PPU's flags
      int v = 0;
      for (int j = 0; j < 2; j++) {
        const WindowLayer* wl = &s->ppu->windowLayer[k * 2 + j];
        v |= ((wl->window1inversed ? 1 : 0) | (wl->window1enabled ? 2 : 0) | (wl->window2inversed ? 4 : 0) | (wl->window2enabled ? 8 : 0)) << (4 * j);
      }
      hh.fxWinSel[k] = (uint8_t)v;
    }
    hh.fxWinSel[3] = (uint8_t)(s->ppu->windowLayer[0].maskLogic | (s->ppu->windowLayer[1].maskLogic << 2) |
                               (s->ppu->windowLayer[2].maskLogic << 4) | (s->ppu->windowLayer[3].maskLogic << 6));
    hh.fxWinSel[4] = (uint8_t)(s->ppu->windowLayer[4].maskLogic | (s->ppu->windowLayer[5].maskLogic << 2));
    hh.fxWinTbl = ((s->ram[0x7C] - 1) & 1) ? 0xC9CF : 0xC9A2;
    for (int i = 0; i < 0x100; i++) { hh.fxCgram[i * 2] = (uint8_t)s->ppu->cgram[i]; hh.fxCgram[i * 2 + 1] = (uint8_t)(s->ppu->cgram[i] >> 8); }
    #define PXR(buf, x, y, c) (buf)[(((y) + 8) * 2 * 512 + (x) * 2) * 4 + 3 - (c)]
    for (int y = 0; y < 224; y++)
      for (int x = 0; x < 256; x++)
        for (int c = 0; c < 3; c++) rgb[(y * 256 + x) * 3 + c] = PXR(fbBase, x, y, c);
    { extern uint8_t gBattleFxRowModelled[256]; memset(gBattleFxRowModelled, 0, 256); }
    CtBattleFxLayerCompose(rgb, 256, 224, covWin, s->ram, &hh);
    { extern int gBattleFxCutN; gBattleFxCutN = 0; }
    static uint8_t atc[256 * 224 * 3], rgbO[256 * 224 * 3], objPal[256 * 224];
    memcpy(atc, rgb, sizeof atc);
    { memcpy(rgbO, atc, sizeof rgbO); memset(objPal, 0xFF, sizeof objPal);   // the sprite pass: the OBJ layer, raw
      for (int i = 0; i < 256 * 224; i++) {
        int lay = g_ppuMainPix[i] >> 8, ci = g_ppuMainPix[i] & 0xFF;
        if (lay != 4 && lay != 6) continue;
        uint16_t w = s->ppu->cgram[ci];
        int r5 = w & 31, g5 = (w >> 5) & 31, b5 = (w >> 10) & 31;
        rgbO[i * 3] = (uint8_t)((r5 << 3) | (r5 >> 2)); rgbO[i * 3 + 1] = (uint8_t)((g5 << 3) | (g5 >> 2));
        rgbO[i * 3 + 2] = (uint8_t)((b5 << 3) | (b5 >> 2));
        objPal[i] = (uint8_t)((ci >> 4) & 7);
      }
      CtBattleFxFrontApply(rgbO, 256, 224, atc, covWin, objPal);
      CtBattleFxObjMath(rgbO, 256, 224, objPal, &hh); }
    CtBattleFxFrontApply(rgb, 256, 224, atc, covWin, NULL);            // no sprites here: a front pixel's sub screen is
                                                                       //   the arena base (sprite pixels are not graded)
    extern uint8_t gBattleFxRowModelled[256];
    { extern uint8_t g_ppuLineCgwsel[240], g_ppuLineCgadsub[240]; extern uint16_t g_ppuLineFix[240];
      for (int y = 0; y < 224; y++) {                                  // the colour registers each drawn row met, the
        uint8_t cw = 0, ca = 0; uint16_t fx = 0;                       //   PPU's against the compositor's HDMA evaluation
        if (rowBlank[y] || !CtBattleFxRowRegs(y, &cw, &ca, &fx)) continue;
        oRegRows++;
        if (cw == g_ppuLineCgwsel[y] && ca == g_ppuLineCgadsub[y] && fx == g_ppuLineFix[y]) continue;
        oRegBad++;
        if (getenv("FXCOMPOSE_LINES"))
          printf("  f%d row %d: port CGWSEL %02X CGADSUB %02X fix %04X | ppu %02X %02X %04X\n", F, y, cw, ca, fx,
                 g_ppuLineCgwsel[y], g_ppuLineCgadsub[y], g_ppuLineFix[y]);
      } }
    { long ob = 0; int ofy = -1, ofx = -1;                             // the sprite pixels of the modelled rows
      for (int y = 0; y < 224; y++) {
        if (!gBattleFxRowModelled[y] || rowBlank[y]) continue;     // rowBlank: no pixel of the row was drawn
        for (int x = 0; x < 256; x++) {
          int i = y * 256 + x, lay = g_ppuMainPix[i] >> 8;
          if (lay != 4 && lay != 6) continue;
          oPx++; if (lay == 4) oPal4++;
          int d = 0, m = 0;
          for (int c = 0; c < 3; c++) {
            if (rgbO[i * 3 + c] != PXR(fbTrue, x, y, c)) d = 1;
            uint16_t w = s->ppu->cgram[g_ppuMainPix[i] & 0xFF];
            int c5 = c == 0 ? (w & 31) : c == 1 ? ((w >> 5) & 31) : ((w >> 10) & 31);
            if (((c5 << 3) | (c5 >> 2)) != PXR(fbTrue, x, y, c)) m = 1;
          }
          oMath += m;
          if (d) { ob++; if (ofy < 0) { ofy = y; ofx = x; } }
        }
      }
      oBad += ob; if (ob) oBadFrames++;
      if (ob) { int i = ofy * 256 + ofx;
        printf("  f%d: %ld sprite px differ, first (%d,%d) layer %d cgram %02X port=%02X%02X%02X oracle=%02X%02X%02X\n", F, ob,
               ofx, ofy, g_ppuMainPix[i] >> 8, g_ppuMainPix[i] & 0xFF, rgbO[i * 3], rgbO[i * 3 + 1], rgbO[i * 3 + 2],
               PXR(fbTrue, ofx, ofy, 0), PXR(fbTrue, ofx, ofy, 1), PXR(fbTrue, ofx, ofy, 2)); } }
    long bad = 0, px = 0, fx = 0, bad2 = 0; int fy = -1, fxx = -1;
    for (int y = 0; y < 224; y++)
      for (int x = 0; x < 256; x++) {
        if (!gBattleFxRowModelled[y]) continue;                    // a line whose math this compositor does not model
        if (PXR(fbObj, x, y, 0) | PXR(fbObj, x, y, 1) | PXR(fbObj, x, y, 2)) continue;   // a sprite pixel
        px++; if (!rowBlank[y]) oNsPx++;
        int d = 0, e = 0;
        for (int c = 0; c < 3; c++) {
          if (rgb[(y * 256 + x) * 3 + c] != PXR(fbTrue, x, y, c)) d = 1;
          if (PXR(fbBase, x, y, c) != PXR(fbTrue, x, y, c)) e = 1;
        }
        fx += e; if (d) { bad++; if (!rowBlank[y]) bad2++; if (fy < 0) { fy = y; fxx = x; } }
      }
    oNsBad += bad2; if (bad2) oNsBadFrames++;
    { const char* bx = getenv("FXCOMPOSE_BOX");                    // "x0,y0,x1,y1": base / port / oracle pixels in a box
      int x0, y0, x1, y1;
      if (bx && sscanf(bx, "%d,%d,%d,%d", &x0, &y0, &x1, &y1) == 4)
        for (int y = y0; y <= y1 && y < 224; y++) {
          printf("  f%d row %3d%s:", F, y, gBattleFxRowModelled[y] ? "" : " (unmodelled)");
          for (int x = x0; x <= x1 && x < 256; x++)
            printf(" %02X%02X%02X/%02X%02X%02X/%02X%02X%02X[%d:%02X]", PXR(fbBase, x, y, 0), PXR(fbBase, x, y, 1), PXR(fbBase, x, y, 2),
                   rgb[(y * 256 + x) * 3], rgb[(y * 256 + x) * 3 + 1], rgb[(y * 256 + x) * 3 + 2],
                   PXR(fbTrue, x, y, 0), PXR(fbTrue, x, y, 1), PXR(fbTrue, x, y, 2),
                   g_ppuMainPix[y * 256 + x] >> 8, g_ppuMainPix[y * 256 + x] & 0xFF);   // the real frame's layer:index
          printf("\n");
        } }
    totalBad += bad; totalPx += px; fxPx += fx;
    if (bad) badFrames++;
    if (bad2 || getenv("FXCOMPOSE_ALL"))                           // (a difference only in the V-IRQ's blank rows is not listed)
      printf("  f%d: %ld/%ld non-sprite px differ (the effect changes %ld)%s", F, bad, px, fx, bad ? "" : "\n");
    if (bad && (bad2 || getenv("FXCOMPOSE_ALL"))) printf(" first (%d,%d) base=%02X%02X%02X port=%02X%02X%02X oracle=%02X%02X%02X\n", fxx, fy,
                    PXR(fbBase, fxx, fy, 0), PXR(fbBase, fxx, fy, 1), PXR(fbBase, fxx, fy, 2),
                    rgb[(fy * 256 + fxx) * 3], rgb[(fy * 256 + fxx) * 3 + 1], rgb[(fy * 256 + fxx) * 3 + 2],
                    PXR(fbTrue, fxx, fy, 0), PXR(fbTrue, fxx, fy, 1), PXR(fbTrue, fxx, fy, 2));
    #undef PXR
  }
  printf("sweepfxcompose: f%d..f%d -> %d frame(s) differ, %ld/%ld non-sprite px differ; the effect itself changed %ld px\n",
         f0, f1, badFrames, totalBad, totalPx, fxPx);
  printf("sweepfxcompose-obj: f%d..f%d -> %d frame(s) differ, %ld/%ld sprite px differ (%ld of palettes 4-7); the clip and "
         "the math changed %ld of them; outside the V-IRQ blank %d frame(s), %ld/%ld non-sprite px differ; %ld/%ld drawn "
         "rows' CGWSEL/CGADSUB/COLDATA differ\n", f0, f1, oBadFrames, oBad, oPx, oPal4, oMath, oNsBadFrames, oNsBad, oNsPx,
         oRegBad, oRegRows);
  CtOracleDestroy(s); free(rom);
  return (badFrames || oBadFrames || fxPx == 0) ? 1 : 0;
}
// --sweepaitarget: C1/B8BB's targeting resolvers, micro-executed in bank $C1 over seeded inputs (mid-battle
// captures do not seed the port). disasm/notes/battle_enemy_move_target.md sec. H.
// Entry state: DB = $7E (every operand is a $7E address; C1/AE70's `LDA $0000,X` has X above $2000), DP = 0,
// M 8-bit, X/Y 16-bit (`CPY #0003`, `LDX #0002`). The PC comes from the ROM's table at C1/B8BB[value*2].
// Compared, poisoned first: $AECB (the count), $AECC[0..$10] (the list), $AEC9/$AECA (C1/AD68's `STY $AEC9`),
// $AF1E-$AF21 (the seat cursor, the mask, the two flag counters) and the DP scratch $0A-$0D.
// Counted apart in the report:
//   * `a4e0`: C1/ADA1's tail `JSR C1/A4E0` when $AF20 != 0 and the winner has bit $40. Not ported: A4E0 runs
//     C1/0003 -> C1/2986, which branches on $96F5,X / $9FF7,X, bytes the port does not maintain (sec. F.4).
//     The count and winner are excused; every other byte is compared.
//   * `romhang`: variant A's `BPL ->ADB3` (ADD1) jumps back to the compare with both cursors unchanged, so a
//     ring match on an entry with bit 7 clear loops for ever and the oracle run is lost.
static int runSweepAiTarget(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];

  // The twelve values whose handlers are ported. 05 and 06 are deliberately absent: 05 draws the battle
  // RNG and 06 descends into C1/2986's $96F5/$9FF7 gates, and both already have their own wrapper and
  // their own grading. 07-09 and 11-17 are underived.
  static const int VAL[] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10 };
  // $AEFF[0..$0A]: the party seats then the enemy seats, $FF = absent. Patterns chosen so the PC loop
  // (values 01/0A-10) and the enemy tail (value 02) each see present, absent and all-absent.
  static const uint8_t SEAT[5][11] = {
    { 0x00,0x01,0x02, 0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17 },   // everything present
    { 0x00,0xFF,0x02, 0x10,0xFF,0x12,0xFF,0x14,0xFF,0x16,0xFF },   // holes on both sides
    { 0xFF,0x01,0xFF, 0xFF,0xFF,0x12,0x13,0xFF,0xFF,0xFF,0x20 },   // only seat 1 of the party
    { 0xFF,0xFF,0xFF, 0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17 },   // no party at all -> count 0
    // Bit 7 set but not $FF: C1/A3FD and C1/AE7A are `CMP #FF`, an exact compare, and $80/$FE/$81/$F0/$8F
    // tell it from a bit 7 test.
    { 0x80,0x01,0xFE, 0x10,0x81,0x12,0xFF,0x14,0xF0,0x16,0x8F },
  };
  // Per-seat block bytes: +$1D (bit7 = dead), +$1E..+$21 (the stat bytes $0A selects) and +$20 (whose
  // bits $20/$10 are the two flags). The rows straddle every mask the family uses -- $FF, $02, $80, $04
  // -- both with and without a match, and both flag bits both ways.
  static const uint8_t BLK[6][3][5] = {   // [pattern][seat][ +1D, +1E, +1F, +20, +21 ]
    { {0x00,0xFF,0xFF,0xFF,0xFF}, {0x00,0xFF,0xFF,0xFF,0xFF}, {0x00,0xFF,0xFF,0xFF,0xFF} },
    { {0x00,0x02,0x01,0x00,0x00}, {0x00,0x04,0x02,0x30,0x01}, {0x00,0x80,0x04,0x10,0x02} },
    { {0x80,0x02,0x01,0x20,0x00}, {0x00,0x06,0x02,0x10,0x01}, {0x80,0x84,0x04,0x30,0x02} },
    { {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x00,0x00,0x00} },
    { {0x00,0x86,0x03,0x30,0x21}, {0x00,0x86,0x03,0x30,0x21}, {0x00,0x86,0x03,0x30,0x21} },
    { {0x00,0x02,0xFF,0x10,0xFF}, {0x80,0x04,0xFF,0x20,0xFF}, {0x00,0x04,0xFF,0x00,0xFF} },
  };
  // $B23A[0..7], the last-target ring C1/ADA1 reduces against: one that matches the first candidate,
  // one that matches the last, and one that matches nothing (the ring-exhausted arm).
  static const uint8_t RING[3][8] = {
    { 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
    { 0x02,0x01,0x00,0x07,0x07,0x07,0x07,0x07 },
    { 0x09,0x0A,0x0B,0x0C,0x0D,0x0E,0x09,0x0A },
  };
  // Every byte either routine writes. Poisoned before each case, compared after it.
  static const int OUT[] = { 0x000A, 0x000B, 0x000C, 0x000D, 0xAEC9, 0xAECA, 0xAECB,
                             0xAF1E, 0xAF1F, 0xAF20, 0xAF21 };
  int ok = 0, bad = 0, shown = 0, lost = 0, skipA4E0 = 0, romHang = 0;
  int seenCount[17]; for (int k = 0; k < 17; k++) seenCount[k] = 0;
  gBtAiReduceNonTerm = 0;

  for (int vi = 0; vi < (int)(sizeof VAL / sizeof VAL[0]); vi++)
   for (int si = 0; si < 5; si++)
    for (int bi = 0; bi < 6; bi++)
     for (int ri = 0; ri < 3; ri++) {
      uint8_t* r = s->ram;
      int value = VAL[vi];
      for (int k = 0; k < 11; k++) r[0xAEFF + k] = SEAT[si][k];
      for (int seat = 0; seat < 3; seat++) {
        int base = 0x5E2D + seat * 0x80;                    // = FD/A80B's own words, checked below
        r[base + 0x1D] = BLK[bi][seat][0];
        r[base + 0x1E] = BLK[bi][seat][1]; r[base + 0x1F] = BLK[bi][seat][2];
        r[base + 0x20] = BLK[bi][seat][3]; r[base + 0x21] = BLK[bi][seat][4];
      }
      for (int k = 0; k < 8; k++) r[0xB23A + k] = RING[ri][k];
      r[0xB252] = (uint8_t)(si * 2 + 1);                    // the acting enemy's own slot (values 03/04)
      for (int k = 0; k < 0x20; k++) r[0xB19E + k] = (uint8_t)(0x51 + k * 0x13);   // value 04's table
      for (int k = 0; k < (int)(sizeof OUT / sizeof OUT[0]); k++) r[OUT[k]] = 0x5A;
      for (int k = 0; k <= 0x10; k++) r[0xAECC + k] = (uint8_t)(0x5A ^ (k * 0x11));
      memcpy(work, r, 0x20000);

      int my = CtBattleAiResolveList(work, rom, value);
      // The port's skip verdicts are checked, not trusted; both classes still micro-execute:
      //   my == -2  the ROM must not return; if it does, the non-termination reading is wrong -> fail.
      //   my == -1  the ROM runs on into C1/A4E0, which writes only $AECB / $AECC[0] / $AD8D / $986E-$9873,
      //             so every other output is final at the tail call and compared; the count and the
      //             winning entry are excused.
      int handler = rom[0x01B8BB + value * 2] | (rom[0x01B8BB + value * 2 + 1] << 8);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;   // DB: C1/AE70 blocks
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC1; s->cpu->pc = (uint16_t)handler;
      int returned = (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) >= 0);
      if (my == -2) {                                       // the port claims the ROM never returns
        if (returned) { bad++;                              //   and it did: the reading is wrong
          if (shown < 8) { shown++;
            printf("  B8BB val%02X seat%d blk%d ring%d: port said NON-TERMINATING, the ROM RETURNED\n",
                   value, si, bi, ri); }
        } else romHang++;
        continue;
      }
      if (!returned) { lost++; continue; }

      // On `my == -1` only $AECB and $AECC[0] are excused (C1/A4E0's writes after C1/AE08's tail call).
      int diff = 0, excused = (my == -1);
      for (int k = 0; k < (int)(sizeof OUT / sizeof OUT[0]); k++) {
        if (excused && OUT[k] == 0xAECB) continue;
        if (work[OUT[k]] != r[OUT[k]]) diff = 1;
      }
      for (int k = excused ? 1 : 0; k <= 0x10; k++)
        if (work[0xAECC + k] != r[0xAECC + k]) diff = 1;
      if (!diff) { ok++; if (excused) skipA4E0++; seenCount[r[0xAECB] > 16 ? 16 : r[0xAECB]]++; }
      else {
        bad++;
        if (shown < 8) { shown++;
          printf("  B8BB mism val%02X seat%d blk%d ring%d:\n"
                 "        C  AECB=%02X list=%02X %02X %02X %02X  AF1E=%02X AF1F=%02X AF20=%02X AF21=%02X "
                 "AEC9=%02X%02X 0A=%02X 0B=%02X 0C=%02X 0D=%02X\n"
                 "        RO AECB=%02X list=%02X %02X %02X %02X  AF1E=%02X AF1F=%02X AF20=%02X AF21=%02X "
                 "AEC9=%02X%02X 0A=%02X 0B=%02X 0C=%02X 0D=%02X\n",
                 value, si, bi, ri,
                 work[0xAECB], work[0xAECC], work[0xAECD], work[0xAECE], work[0xAECF],
                 work[0xAF1E], work[0xAF1F], work[0xAF20], work[0xAF21], work[0xAECA], work[0xAEC9],
                 work[0x0A], work[0x0B], work[0x0C], work[0x0D],
                 r[0xAECB], r[0xAECC], r[0xAECD], r[0xAECE], r[0xAECF],
                 r[0xAF1E], r[0xAF1F], r[0xAF20], r[0xAF21], r[0xAECA], r[0xAEC9],
                 r[0x0A], r[0x0B], r[0x0C], r[0x0D]); }
      }
     }
  // ---- Phase 2: C1/AC14, the targeting request ----
  // It turns the resolvers' list into what a caller reads. Micro-executed whole, so the resolver runs inside
  // the oracle's own `JSR ($B8BB,X)`. The value is not seeded: C1/AC1E reads it from the bank-$CC script at the
  // cursor $B1D2, so the cursor is pointed at a ROM byte holding the wanted value, and its advance is compared.
  // The literals ($80/$C3/$FF): C1/AC2A's `BRA ->AC3F` skips the copy loop, so $AD8E stays all $FF from C1/AC46's
  // clear while $AECC[0] carries $AED8; both lists are poisoned and compared in full.
  static const int TVAL[] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10,
                              0x80, 0xC3, 0xFF };                 // the twelve ported + three literals
  int tcur[sizeof TVAL / sizeof TVAL[0]];
  for (int k = 0; k < (int)(sizeof TVAL / sizeof TVAL[0]); k++) {
    tcur[k] = -1;
    for (int i = 1; i < 0x10000; i++)                             // bank $CC = ROM offset $0C0000
      if (rom[0x0C0000 + i] == TVAL[k]) { tcur[k] = i - 1; break; }   // the cursor is incremented first
    if (tcur[k] < 0) { printf("sweepaitarget: FAIL -- no byte %02X anywhere in bank $CC\n", TVAL[k]);
                       CtOracleDestroy(s); free(rom); return 1; }
  }
  // $AECC[0..$10] and $AD8E[0..$10] both, plus the single-target shadow and the cursor itself.
  static const int TOUT[] = { 0xB2AE, 0xB1D2, 0xB1D3, 0xAECB, 0xAF1E, 0xAF1F, 0xAF20, 0xAF21,
                              0x000A, 0x000B, 0x000C, 0x000D };
  int tok = 0, tbad = 0, tlost = 0, tshown = 0, thang = 0, tunported = 0, tliteral = 0, tempty = 0;
  for (int vi = 0; vi < (int)(sizeof TVAL / sizeof TVAL[0]); vi++)
   for (int si = 0; si < 5; si++)
    for (int bi = 0; bi < 6; bi++)
     for (int ri = 0; ri < 3; ri++) {
      uint8_t* r = s->ram;
      for (int k = 0; k < 11; k++) r[0xAEFF + k] = SEAT[si][k];
      for (int seat = 0; seat < 3; seat++) {
        int base = 0x5E2D + seat * 0x80;
        r[base + 0x1D] = BLK[bi][seat][0];
        r[base + 0x1E] = BLK[bi][seat][1]; r[base + 0x1F] = BLK[bi][seat][2];
        r[base + 0x20] = BLK[bi][seat][3]; r[base + 0x21] = BLK[bi][seat][4];
      }
      for (int k = 0; k < 8; k++) r[0xB23A + k] = RING[ri][k];
      r[0xB252] = (uint8_t)(si * 2 + 1);
      for (int k = 0; k < 0x20; k++) r[0xB19E + k] = (uint8_t)(0x51 + k * 0x13);
      r[0xAED8] = (uint8_t)(0x30 + si * 3 + bi);                  // varies, so a port that took the
      r[0xB1D2] = (uint8_t)tcur[vi];                              //   literal from a constant fails
      r[0xB1D3] = (uint8_t)(tcur[vi] >> 8);
      for (int k = 0; k < (int)(sizeof TOUT / sizeof TOUT[0]); k++) r[TOUT[k]] = 0x5A;
      r[0xB1D2] = (uint8_t)tcur[vi]; r[0xB1D3] = (uint8_t)(tcur[vi] >> 8);   // (re-seed: TOUT poisons it)
      for (int k = 0; k <= 0x10; k++) r[0xAECC + k] = (uint8_t)(0x5A ^ (k * 0x11));
      for (int k = 0; k <= 0x10; k++) r[0xAD8E + k] = (uint8_t)(0xA5 ^ (k * 0x11));
      memcpy(work, r, 0x20000);

      int my = CtBattleAiTargetRequest(work, rom);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;   // DB: C1/AC14, as phase 1
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC1; s->cpu->pc = 0xAC14;
      int returned = (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) >= 0);
      if (my == -2) {                                             // same contract as phase 1
        if (returned) { tbad++;
          if (tshown < 6) { tshown++;
            printf("  AC14 val%02X seat%d blk%d ring%d: port said NON-TERMINATING, the ROM RETURNED\n",
                   TVAL[vi], si, bi, ri); }
        } else thang++;
        continue;
      }
      if (!returned) { tlost++; continue; }
      int excused = (my == -1);                                   // C1/A4E0's tail call, as in phase 1:
      if (excused) tunported++;                                   //   only the count and the winner
      int diff = 0;                                               //   (and its $AD8E mirror) are excused
      for (int k = 0; k < (int)(sizeof TOUT / sizeof TOUT[0]); k++) {
        if (excused && (TOUT[k] == 0xAECB || TOUT[k] == 0xB2AE)) continue;
        if (work[TOUT[k]] != r[TOUT[k]]) diff = 1;
      }
      for (int k = excused ? 1 : 0; k <= 0x10; k++) {
        if (work[0xAECC + k] != r[0xAECC + k]) diff = 1;
        if (work[0xAD8E + k] != r[0xAD8E + k]) diff = 1;
      }
      if (!diff) { tok++;
        if (TVAL[vi] & 0x80) tliteral++;                          // the BRA-past-the-copy arm
        if (r[0xB2AE] == 0xFF) tempty++;                          // the "no target is $FF" arm
      } else {
        tbad++;
        if (tshown < 6) { tshown++;
          printf("  AC14 mism val%02X seat%d blk%d ring%d:\n"
                 "        C  B2AE=%02X cur=%02X%02X AECB=%02X AECC=%02X %02X %02X AD8E=%02X %02X %02X\n"
                 "        RO B2AE=%02X cur=%02X%02X AECB=%02X AECC=%02X %02X %02X AD8E=%02X %02X %02X\n",
                 TVAL[vi], si, bi, ri,
                 work[0xB2AE], work[0xB1D3], work[0xB1D2], work[0xAECB],
                 work[0xAECC], work[0xAECD], work[0xAECE], work[0xAD8E], work[0xAD8F], work[0xAD90],
                 r[0xB2AE], r[0xB1D3], r[0xB1D2], r[0xAECB],
                 r[0xAECC], r[0xAECD], r[0xAECE], r[0xAD8E], r[0xAD8F], r[0xAD90]); }
      }
     }

  // The list-length tally: how many cases produced a count of 0, 1 and 2+. `multi` at zero would mean the
  // sweep no longer reaches multi-target lists.
  int c0 = seenCount[0], c1 = seenCount[1], multi = 0;
  for (int k = 2; k < 17; k++) multi += seenCount[k];
  printf("sweepaitarget: C1/B8BB resolvers vs micro-executed bank-$C1 handlers -> %d/%d byte-exact "
         "(%d mismatch, %d lost); counts seen: %d empty / %d single / %d MULTI; "
         "%d of them a4e0-tailed (count+winner excused, every other byte compared), "
         "%d rom-nonterminating (measured: the oracle did not return)\n",
         ok, ok + bad, bad, lost, c0, c1, multi, skipA4E0, romHang);
  printf("sweepaitarget: C1/AC14 targeting request vs micro-executed C1/AC14 -> %d/%d byte-exact "
         "(%d mismatch, %d lost) over $AECC[0..10], $AD8E[0..10], $B2AE and the $B1D2 cursor; "
         "%d took the LITERAL arm ($AD8E left all $FF by AC2A's BRA), %d resolved to NO TARGET "
         "($B2AE = $FF, not the lead PC), %d a4e0-tailed, %d rom-nonterminating\n",
         tok, tok + tbad, tbad, tlost, tliteral, tempty, tunported, thang);
  // Coverage assertions: a zero means an AC14 arm went unreached.
  if (!tliteral || !tempty)
    printf("sweepaitarget: FAIL -- an AC14 arm was never reached (literal %d, no-target %d)\n",
           tliteral, tempty);
  CtOracleDestroy(s); free(rom);
  return (bad || tbad || !tliteral || !tempty) ? 1 : 0;
}

// --sweepaieval: the enemy AI's condition walk (C1/AFD2), its condition handlers (C1/B80D), its commit (C1/8C3E), C1/AC14
// with every resolver and the turn handlers (C1/B88D), against the ROM run on the same WRAM, all of it compared but the
// stack page (disasm/notes/battle_ai_interp.md sec. 19.4, 23.5). Five battle states give the WRAM; aiEvalFuzz randomises
// the bytes the handlers read. Entry state: C1/8C09's (DB = $7E, D = 0, M 8-bit, X 16-bit).
//   phase 1  C1/AFD2 for every enemy id from each state, to the first commit (C1/8C53) or the walk's return;
//   phase 2  each condition handler alone, the cursor on real bank-$CC bytes, $B1CF 0 / 1 / $80;
//   phase 3  C1/8C3E with the entry's eval handler (C1/B85F) on real script sections.
// Excused (counted): a condition whose C1/0003 the port lacks (0F's sub-mode 08, 0E's 08 and up) or a resolver it lacks
// (05/06 need the live host; 07-09 / 11-17 underived); the ROM run is skipped. A ported case that reaches an unported
// C1/0003 fails. C1/0003 entry 5 with a ported C1/2986 sub-mode (04-07, 09-0C, 0E) runs through.
static void aiEvalFuzz(uint8_t* r, uint32_t* rng) {
  #define NEXT() (*rng = *rng * 1103515245u + 12345u, (int)((*rng >> 16) & 0xFF))
  #define FUZZ(a) do { if (NEXT() & 1) r[(a)] = (uint8_t)NEXT(); } while (0)
  for (int i = 0; i < 11; i++) { FUZZ(0xAEFF + i); if ((NEXT() & 7) == 0) r[0xAEFF + i] = 0xFF; }
  for (int i = 0; i < 8; i++) { FUZZ(0xAF02 + i); FUZZ(0xAF0D + i); FUZZ(0xAF15 + i); FUZZ(0xAEB3 + i); FUZZ(0xB23A + i);
                                FUZZ(0xB320 + i); }
  for (int i = 0; i < 3; i++) FUZZ(0xAF0A + i);
  for (int i = 0; i < 11; i++) { FUZZ(0xB158 + i); FUZZ(0xB163 + i); }
  for (int i = 0; i < 0x20; i++) FUZZ(0xB19E + i);
  FUZZ(0xAEC6); if ((NEXT() & 3) == 0) r[0xAEC6] = (uint8_t)(NEXT() & 7);
  FUZZ(0x96F1); FUZZ(0x96F2); FUZZ(0x96F3); FUZZ(0xAED8); FUZZ(0x0026); FUZZ(0x000B);
  if (NEXT() & 1) r[0x2989] ^= 0x20;
  { uint32_t pr = *rng ^ 0x9E3779B9u;                              // the feet, on their own stream (*rng untouched,
                                                                   //   so the other bytes' draws do not move)
    for (int i = 0; i < 11; i++) {
      pr = pr * 1103515245u + 12345u; if ((pr >> 16) & 1) r[0x1D0C + i] = (uint8_t)(pr >> 20);
      pr = pr * 1103515245u + 12345u; if ((pr >> 16) & 1) r[0x1D23 + i] = (uint8_t)(pr >> 20);
      pr = pr * 1103515245u + 12345u; if (((pr >> 16) & 3) == 0) r[0xA039 + i] = (uint8_t)(pr >> 20);
      pr = pr * 1103515245u + 12345u; if (((pr >> 16) & 3) == 0) r[0xA050 + i] = (uint8_t)(pr >> 20);
    } }
  for (int seat = 0; seat < 11; seat++)
    for (int o = 0; o < 0x80; o++)
      if ((NEXT() & 7) == 0) r[0x5E2D + seat * 0x80 + o] = (uint8_t)NEXT();
  #undef FUZZ
  #undef NEXT
}
// C1/0003 with A = 5 (C1/2986) and a sub-mode $986E the port has (battle.c aiPos2986): the ROM runs it.
static int aiEval2986Ported(const Snes* s) {
  int sub = s->ram[0x986E];
  return (s->cpu->a & 0xFF) == 5 && ((sub >= 0x04 && sub <= 0x07) || (sub >= 0x09 && sub <= 0x0C) || sub == 0x0E);
}
// Run the oracle from C1:pc until C1/8C53 (when stopAtCommit), the RTS to $FFFE, or an unported C1/0003.
// Returns 1 / 0 / 2, -1 when lost. condSeen counts the walker's JSR ($B80D,X).
static int aiEvalRunRom(Snes* s, uint16_t pc, int stopAtCommit, int* condSeen) {
  uint8_t* r = s->ram;
  s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
  s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->x = 0; s->cpu->y = 0;
  s->cpu->waiting = false; s->cpu->stopped = false;
  s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
  s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
  s->cpu->k = 0xC1; s->cpu->pc = pc;
  s->nmiEnabled = false; s->hIrqEnabled = false; s->vIrqEnabled = false;   // the CPU's accesses run the beam: no NMI
  for (int ops = 0; ops < 3000000; ops++) {                                //   may land inside a case
    if (s->cpu->k == 0xC1) {
      if (stopAtCommit && s->cpu->pc == 0x8C53) return 1;
      if (s->cpu->pc == 0xFFFE) return 0;
      if (s->cpu->pc == 0x0003 && !aiEval2986Ported(s)) return 2;
      if (condSeen && (s->cpu->pc == 0xB006 || s->cpu->pc == 0xB021)) {
        int op = (s->cpu->x >> 1) & 0xFF; if (op < 0x30) condSeen[op]++;
      }
    }
    CtOracleStep(s);
  }
  return -1;
}
// The turn handlers' run (phase 5): from C1:pc to the RTS to $FFFE -- 0, or 1 when it passed a JSR C1/C1DD, which is not
// run (the victims are not this sweep's: the RTS is taken at once, its $AF23 / $AD8D / $AD8E stand as seeded, and the
// tail after it is graded) -- or C1/0003 (2). A JSL CD/0033 (the message box CD/0295, whose waits need the NMI) is not run
// either: its A is recorded in *msg and the RTL taken at once -- the port's handler hands the same A to its caller.
static int aiTurnRunRom(Snes* s, uint16_t pc, const uint8_t* c1ddOut, int* msg) {
  uint8_t* r = s->ram;
  s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
  s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->y = 0;
  s->cpu->waiting = false; s->cpu->stopped = false;
  s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
  s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
  s->cpu->k = 0xC1; s->cpu->pc = pc;
  s->nmiEnabled = false; s->hIrqEnabled = false; s->vIrqEnabled = false;
  *msg = 0;
  int c1dd = 0;
  for (int ops = 0; ops < 3000000; ops++) {
    if (s->cpu->k == 0xC1) {
      if (s->cpu->pc == 0xFFFE) return c1dd;
      if (s->cpu->pc == 0x0003) return 2;
      if (s->cpu->pc == 0xC1DD) {                              // JSR C1/C1DD: its outputs written, RTS at once
        r[0xAF23] = c1ddOut[0]; r[0xAD8D] = c1ddOut[1];
        for (int k = 0; k < 0x0B; k++) r[0xAD8E + k] = c1ddOut[2 + k];
        uint16_t sp = s->cpu->sp;
        int lo = r[(sp + 1) & 0xFFFF], hi = r[(sp + 2) & 0xFFFF];
        s->cpu->sp = (uint16_t)(sp + 2);
        s->cpu->pc = (uint16_t)(((hi << 8) | lo) + 1);
        c1dd = 1;
        continue;
      }
    }
    if (s->cpu->k == 0xCD && s->cpu->pc == 0x0033) {           // JSL CD/0033: record, then RTL
      *msg = s->cpu->a & 0xFF;
      uint16_t sp = s->cpu->sp;
      int lo = r[(sp + 1) & 0xFFFF], hi = r[(sp + 2) & 0xFFFF], bank = r[(sp + 3) & 0xFFFF];
      s->cpu->sp = (uint16_t)(sp + 3);
      s->cpu->pc = (uint16_t)(((hi << 8) | lo) + 1); s->cpu->k = (uint8_t)bank;
      continue;
    }
    CtOracleStep(s);
  }
  return -1;
}
// Grade one case: `my` is the port's verdict (1 commit / 0 return / -1 unported), `stop` the ROM's.
typedef struct { int ok, bad, excused, lost, commits, returns, rogue, shown; } AiEvalTally;
static void aiEvalGrade(AiEvalTally* t, const char* tag, const uint8_t* work, const uint8_t* r, int my, int stop) {
  if (my < 0) { t->excused++; return; }
  if (stop == 2) { t->rogue++; t->bad++;
    if (t->shown < 12) { t->shown++; printf("  %s: the ROM ran C1/0003 and the port did not flag it\n", tag); }
    return; }
  if (stop < 0) { t->lost++; return; }
  if (stop == 1) t->commits++; else t->returns++;
  if ((my == 1) != (stop == 1)) { t->bad++;
    if (t->shown < 12) { t->shown++; printf("  %s: port %s, ROM %s\n", tag, my == 1 ? "committed" : "returned",
                                            stop == 1 ? "committed" : "returned"); }
    return; }
  int nd = 0, first = -1;
  for (int a = 0; a < 0x20000; a++) {
    if (a >= 0x0100 && a < 0x0200) continue;
    if (work[a] != r[a]) { if (first < 0) first = a; nd++; }
  }
  if (!nd) { t->ok++; return; }
  t->bad++;
  if (t->shown < 12) { t->shown++;
    printf("  %s (%s): %d byte(s) differ:", tag, stop ? "commit" : "return", nd);
    int n = 0;
    for (int a = first; a < 0x20000 && n < 12; a++) {
      if (a >= 0x0100 && a < 0x0200) continue;
      if (work[a] != r[a]) { printf(" $%04X C=%02X RO=%02X", a, work[a], r[a]); n++; }
    }
    printf("\n"); }
}
static int runSweepAiEval(const char* romPath) {
  static const char* STATES[] = {
    "saves/attract_demo_battle_f1850.state", "saves/attract_07d_battle_f4540.state",
    "saves/battle_re/bat3_lake.state", "saves/battle_re/gato_cyclone.state",
    "saves/battle_re/forest_battle_3hetake.state",
  };
  enum { NST = sizeof STATES / sizeof STATES[0] };
  static uint8_t base[NST][0x20000];
  static uint8_t work[0x20000];
  int nb = 0; uint8_t* rom = NULL; Snes* s = NULL;
  for (int i = 0; i < NST; i++) {
    uint8_t* r = NULL;
    Snes* t = ctLoadStateOracle(romPath, STATES[i], &r);
    if (!t) { printf("sweepaieval: FAIL -- cannot load %s\n", STATES[i]); continue; }
    memcpy(base[nb++], t->ram, 0x20000);
    if (!s) { s = t; rom = r; } else { CtOracleDestroy(t); free(r); }
  }
  if (!s || nb != NST) { if (s) { CtOracleDestroy(s); free(rom); } return 2; }
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: battle ROM load\n"); CtOracleDestroy(s); free(rom); return 2; }
  uint32_t rng = 0x2468ACE1;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  char tag[96];
  // ---- phase 1: the walk ----
  AiEvalTally t1; memset(&t1, 0, sizeof t1);
  int condSeen[0x30]; memset(condSeen, 0, sizeof condSeen);
  for (int c = 0; c < 256 * NST * 6; c++) {
    int id = c & 0xFF, bi = (c >> 8) % nb, k = NEXT() & 7;
    uint8_t* r = s->ram;
    memcpy(r, base[bi], 0x20000);
    r[0xB252] = (uint8_t)k;
    aiEvalFuzz(r, &rng);
    s->cpu->a = (uint16_t)id;                                       // A = the id, B = 0 (C1/8C0C's TDC)
    r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    memcpy(work, r, 0x20000);
    int unp = 0, my = CtBattleAiWalkSweep(work, rom, id, &unp);
    int stop = (my < 0) ? -1 : aiEvalRunRom(s, 0xAFD2, 1, condSeen);   // excused: the ROM run is skipped
    snprintf(tag, sizeof tag, "walk id%02X slot%d st%d", id, k, bi);
    aiEvalGrade(&t1, tag, work, r, my, stop);
  }
  // ---- phase 2: each condition handler alone, on the ROM's own bytes ----
  AiEvalTally t2; memset(&t2, 0, sizeof t2);
  int handSeen[0x29]; memset(handSeen, 0, sizeof handSeen);
  for (int op = 0; op <= 0x28; op++) {
    if (op == 0x0F) continue;                                       // C1/2C02's path test: unported
    int pos[4096], np = 0;
    for (int p = 1; p < 0xFFF0 && np < 4096; p++) if (rom[0x0C0000 + p] == op) pos[np++] = p;
    int step = np > 40 ? np / 40 : 1;
    uint16_t hand = (uint16_t)(rom[0x01B80D + op * 2] | (rom[0x01B80D + op * 2 + 1] << 8));
    for (int i = 0; i < np; i += step)
      for (int bi = 0; bi < nb; bi++) {
        uint8_t* r = s->ram;
        memcpy(r, base[bi], 0x20000);
        int k = NEXT() & 7;
        r[0xB252] = (uint8_t)k;
        aiEvalFuzz(r, &rng);
        r[0xB1D2] = (uint8_t)pos[i]; r[0xB1D3] = (uint8_t)(pos[i] >> 8);
        { static const uint8_t CF[3] = { 0x00, 0x01, 0x80 }; r[0xB1CF] = CF[NEXT() % 3]; }
        r[0xAF24] = 0; r[0xB239] = (uint8_t)op;                        // the walker's AFE6 / B001
        s->cpu->a = (uint16_t)(op << 1);                               // `ASL A / TAX / JSR ($B80D,X)`
        r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        memcpy(work, r, 0x20000);
        int unp = 0, my = CtBattleAiCondSweep(work, rom, op, &unp);
        int stop = (my < 0) ? -1 : aiEvalRunRom(s, hand, 1, NULL);
        if (stop >= 0 && stop != 2) handSeen[op]++;
        snprintf(tag, sizeof tag, "cond%02X at CC:%04X slot%d st%d B1CF=%02X", op, pos[i], k, bi, work[0xB1CF]);
        aiEvalGrade(&t2, tag, work, r, my, stop);
      }
  }
  // ---- phase 3: C1/8C3E, the commit, with its eval handler ----
  AiEvalTally t3; memset(&t3, 0, sizeof t3);
  int opSeen[0x20]; memset(opSeen, 0, sizeof opSeen);
  for (int c = 0; c < 256 * NST * 4; c++) {
    int id = c & 0xFF, bi = (c >> 8) % nb, k = NEXT() & 7;
    int sp = rom[0x0C8B08 + id * 2] | (rom[0x0C8B08 + id * 2 + 1] << 8);
    int secs[16], ns = 0, q = sp;                                   // block 1's sections, by the ROM's own FE scans
    for (int g = 0; g < 16 && rom[0x0C0000 + q] != 0xFF; g++) {
      secs[ns++] = q;
      do q = (q + 1) & 0xFFFF; while (rom[0x0C0000 + q] != 0xFE);   // the condition area's end
      do q = (q + 1) & 0xFFFF; while (rom[0x0C0000 + q] != 0xFE);   // the entries' end
      q = (q + 1) & 0xFFFF;
    }
    if (!ns) continue;
    int sec = secs[NEXT() % ns];
    int cur = (sec + ((rom[0x0C0000 + sec + 4] != 0xFE && (NEXT() & 1)) ? 4 : 0) + (NEXT() & 3)) & 0xFFFF;
    int e0 = sec; do e0 = (e0 + 1) & 0xFFFF; while (rom[0x0C0000 + e0] != 0xFE);
    e0 = (e0 + 1) & 0xFFFF;                                         // the section's first entry
    int ents[16], ne = 0, e = e0;                                   // its entries by FD/BA4A, then its $FE
    for (int g = 0; g < 15 && rom[0x0C0000 + e] != 0xFE && rom[0x3DBA4A + rom[0x0C0000 + e]]; g++) {
      ents[ne++] = e; e = (e + rom[0x3DBA4A + rom[0x0C0000 + e]]) & 0xFFFF;
    }
    { int f = e0; while (rom[0x0C0000 + f] != 0xFE) f = (f + 1) & 0xFFFF; ents[ne++] = f; }
    uint8_t* r = s->ram;
    memcpy(r, base[bi], 0x20000);
    r[0xB252] = (uint8_t)k;
    aiEvalFuzz(r, &rng);
    r[0xB1D2] = (uint8_t)cur; r[0xB1D3] = (uint8_t)(cur >> 8);
    r[0xB1CF] = (NEXT() & 7) == 0 ? 0x80 : ((NEXT() & 3) == 0 ? 0x01 : 0x00);
    r[0xB2C0] = (NEXT() & 7) == 0 ? 1 : 0;
    r[0xB263 + k] = (uint8_t)(NEXT() & 3);
    r[0xB26B + k] = (NEXT() & 1) ? r[0xB263 + k] : (uint8_t)NEXT();
    { int pe = ents[NEXT() % ne]; r[0xB1D4 + k * 2] = (uint8_t)pe; r[0xB1D5 + k * 2] = (uint8_t)(pe >> 8); }
    r[0xB239] = (uint8_t)NEXT();
    s->cpu->a = 0;
    r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    memcpy(work, r, 0x20000);
    int unp = 0, my = CtBattleAiCommitSweep(work, rom, &unp);
    int stop = (my < 0) ? -1 : aiEvalRunRom(s, 0x8C3E, 0, NULL);
    if (my >= 0 && stop == 0 && !(r[0xAEE3] & 0x80) && r[0xAEE3] < 0x20) opSeen[r[0xAEE3]]++;
    snprintf(tag, sizeof tag, "commit id%02X sec CC:%04X cur %04X slot%d st%d", id, sec, cur, k, bi);
    aiEvalGrade(&t3, tag, work, r, my, stop);
  }
  // ---- phase 4: C1/AC14 with every C1/B8BB value 00-38 (disasm/notes/battle_ai_interp.md sec. 23) ----
  // The cursor $B1D2 one byte before a bank-$CC byte holding the value (C1/AC17 INX first), 24 occurrences per value
  // spread over the bank, each from every state, the inputs fuzzed and $B18B (the actor resolvers 1A-26 leave out) drawn.
  AiEvalTally t4; memset(&t4, 0, sizeof t4);
  int valSeen[0x39]; memset(valSeen, 0, sizeof valSeen);
  for (int v = 0; v <= 0x38; v++) {
    int pos[4096], np = 0;
    for (int p = 1; p < 0xFFE0 && np < 4096; p++) if (rom[0x0C0000 + p] == v) pos[np++] = p - 1;
    int step = np > 24 ? np / 24 : 1;
    for (int i = 0; i < np; i += step)
      for (int bi = 0; bi < nb; bi++) {
        uint8_t* r = s->ram;
        memcpy(r, base[bi], 0x20000);
        int k = NEXT() & 7;
        r[0xB252] = (uint8_t)k;
        aiEvalFuzz(r, &rng);
        if (NEXT() & 1) r[0xB18B] = (uint8_t)(3 + (NEXT() & 7));
        r[0xB1D2] = (uint8_t)pos[i]; r[0xB1D3] = (uint8_t)(pos[i] >> 8);
        s->cpu->a = 0;
        r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        memcpy(work, r, 0x20000);
        int unp = 0, my = CtBattleAiAC14Sweep(work, rom, &unp);
        int stop = (my < 0) ? -1 : aiEvalRunRom(s, 0xAC14, 0, NULL);
        if (my >= 0 && stop == 0) valSeen[v]++;
        snprintf(tag, sizeof tag, "AC14 val%02X at CC:%04X slot%d B18B=%02X st%d", v, pos[i] + 1, k, work[0xB18B], bi);
        aiEvalGrade(&t4, tag, work, r, my, stop);
      }
  }
  // ---- phase 5: each C1/B88D turn handler, ops 00-16, from C1/8D88's JSR ----
  // The cursor on every entry of that op in the ROM's scripts (both blocks of every id and the two status scripts,
  // walked by FD/BA4A), topped up to 24 positions with other bank-$CC occurrences of the byte (operands whatever follows);
  // the slot drawn ($AEC8 = $B252, $B18B = +3), $AEE3 = the op, $B3B8 / $B16E / $5E15 from the fuzzed seed; A = X = op*2.
  // C1/C1DD (02 / 12 / 15) is stubbed on both sides, its outputs seeded, so the tech's tail after it -- C1/AD09, C1/AD35,
  // FD/AAD2's multiply, C1/AC89, C1/ACCE, the name -- is graded too.
  AiEvalTally t5; memset(&t5, 0, sizeof t5);
  int turnSeen[0x17]; memset(turnSeen, 0, sizeof turnSeen);
  int msgBad = 0, msgSeen = 0, arrivals = 0, revives = 0;
  for (int op = 0; op <= 0x16; op++) {
    static int ent[4096]; int ne = 0;
    for (int id = 0; id < 0x102 && ne < 4096; id++) {             // 100 / 101: CC/8D08 and CC/8D1E (C1/B4AA)
      int q = id < 0x100 ? (rom[0x0C8B08 + id * 2] | (rom[0x0C8B08 + id * 2 + 1] << 8)) : (id == 0x100 ? 0x8D08 : 0x8D1E);
      for (int blk = 0; blk < 2; blk++) {
        for (int g = 0; g < 40 && rom[0x0C0000 + q] != 0xFF; g++) {
          while (rom[0x0C0000 + q] != 0xFE) q = (q + 1) & 0xFFFF;   // the condition area, to its FE (C1/8C53's scan)
          q = (q + 1) & 0xFFFF;
          for (int m = 0; m < 40 && rom[0x0C0000 + q] != 0xFE; m++) {
            int o = rom[0x0C0000 + q], len = (o <= 0x16) ? rom[0x3DBA4A + o] : 0;
            if (o == 0x04) { q = (q + 1) & 0xFFFF; continue; }   // the random branch's own byte
            if (o > 0x16 || len == 0 || len >= 0x80) break;
            if (o == op && ne < 4096) ent[ne++] = q;
            q = (q + len) & 0xFFFF;
          }
          while (rom[0x0C0000 + q] != 0xFE) q = (q + 1) & 0xFFFF;
          q = (q + 1) & 0xFFFF;
        }
        q = (q + 1) & 0xFFFF;
      }
    }
    int real = ne, nraw = 0;
    for (int p = 1; p < 0xFFE0; p++) if (rom[0x0C0000 + p] == op) nraw++;   // 24 raw ones, evenly over the bank
    for (int p = 1, seen = 0, want = 0; p < 0xFFE0 && ne < 4096 && want < 24; p++)
      if (rom[0x0C0000 + p] == op && seen++ == (want * nraw) / 24) { ent[ne++] = p; want++; }
    int step = ne > 48 ? ne / 48 : 1;
    uint16_t hand = (uint16_t)(rom[0x01B88D + op * 2] | (rom[0x01B88D + op * 2 + 1] << 8));
    for (int i = 0; i < ne; i += step)
      for (int bi = 0; bi < nb; bi++) {
        uint8_t* r = s->ram;
        memcpy(r, base[bi], 0x20000);
        int k = NEXT() & 7;
        aiEvalFuzz(r, &rng);
        r[0xAEC8] = r[0xB252] = (uint8_t)k; r[0xB18B] = (uint8_t)(k + 3);
        r[0xB1D2] = (uint8_t)ent[i]; r[0xB1D3] = (uint8_t)(ent[i] >> 8);
        r[0xAEE3] = (uint8_t)op; r[0xAF24] = 0;
        if (NEXT() & 1) r[0xB3B8] = (uint8_t)NEXT();
        if (NEXT() & 1) r[0xB16E + k] = (uint8_t)(NEXT() % 12);
        if (NEXT() & 1) r[0x5E15 + k] = (uint8_t)(NEXT() % 12);
        uint8_t c1ddOut[13];                                       // what the stubbed C1/C1DD leaves: $AF23 (1 in 1 of 4:
        c1ddOut[0] = (NEXT() & 3) == 0 ? 1 : 0;                    //   C1/9B3B), the victim count and list, written at its
        c1ddOut[1] = (uint8_t)(1 + NEXT() % 4);                    //   JSR on both sides
        for (int q = 0; q < 0x0B; q++) c1ddOut[2 + q] = (NEXT() & 7) == 0 ? 0xFF : (uint8_t)(NEXT() % 11);
        if (op == 0x0C && (NEXT() & 1)) {                          // half of 0C's: its block byte high, so a subtract can
          int x = ((r[0xB18B] << 7) + rom[0x0C0000 + ((ent[i] + 1) & 0xFFFF)]) & 0xFFFF;   //   leave bit 7 set
          r[(0x5E2D + x) & 0x1FFFF] = (uint8_t)(NEXT() | 0x80);
        }
        if (op == 0x07 && (NEXT() & 1)) {                          // half of 07's cases: a hidden seat of the formation
          int x = 3 + (NEXT() & 7), id = rom[0x0C0000 + ((ent[i] + 1) & 0xFFFF)];   //   with the id it becomes, so the
          r[0xAF0A + x] = (uint8_t)id; r[0xAF12 + x] |= 0x80;      //   arrival (C1/9BE3 on) is graded, not only the miss
          if (NEXT() & 1) r[0xAE6D + x] = (uint8_t)x;
          if (r[0xAEFF + x] == id) r[0xAEFF + x] = 0xFF;
        }
        s->cpu->a = (uint16_t)(op << 1); s->cpu->x = (uint16_t)(op << 1);   // C1/8D86 ASL A / TAX (B = 0, C1/8D74 TDC)
        r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        memcpy(work, r, 0x20000);
        int unp = 0, myMsg = 0, romMsg = 0, my = CtBattleAiTurnSweep(work, rom, op, c1ddOut, &unp, &myMsg);
        int stop = (my < 0) ? -1 : aiTurnRunRom(s, hand, c1ddOut, &romMsg);
        if (my >= 0 && stop >= 0 && stop != 2) {
          turnSeen[op]++;
          if (romMsg) msgSeen++;
          if (op == 0x07 && !r[0xAF24]) arrivals++;                // 07 found its seat (C1/9BE3 on), FD/B438 or the HP copy
          if ((op == 0x10 || op == 0x16) && r[0x000C]) revives++;  // the revive loop brought a slot back (FD/B438 each)
          if (myMsg != romMsg) { msgBad++;
            if (msgBad <= 6) printf("  turn%02X at CC:%04X slot%d st%d: CD/0033 A = %02X on the ROM, %02X in the port\n",
                                    op, ent[i], k, bi, romMsg, myMsg); }
        }
        snprintf(tag, sizeof tag, "turn%02X at CC:%04X%s slot%d st%d", op, ent[i], i < real ? "" : " (raw)", k, bi);
        aiEvalGrade(&t5, tag, work, r, my, stop);
      }
  }
  #undef NEXT
  printf("sweepaieval: C1/AFD2 walk vs micro-executed C1/AFD2 -> %d/%d byte-exact over all of WRAM (%d mismatch, "
         "%d lost); %d stopped at the commit (C1/8C53), %d returned; %d excused (an unported condition or resolver); "
         "%d reached C1/0003 unflagged\n",
         t1.ok, t1.ok + t1.bad, t1.bad, t1.lost, t1.commits, t1.returns, t1.excused, t1.rogue);
  printf("sweepaieval: conditions the walk ran:");
  for (int i = 0; i < 0x30; i++) if (condSeen[i]) printf(" %02X:%d", i, condSeen[i]);
  printf("\n");
  printf("sweepaieval: C1/B80D handlers alone vs micro-executed -> %d/%d byte-exact (%d mismatch, %d lost); %d committed, "
         "%d returned; %d excused; %d reached C1/0003 unflagged\n",
         t2.ok, t2.ok + t2.bad, t2.bad, t2.lost, t2.commits, t2.returns, t2.excused, t2.rogue);
  int handMissing = 0;
  printf("sweepaieval: handlers graded:");
  for (int i = 0; i <= 0x28; i++) {
    if (i == 0x0F) continue;                                  // C1/2C02's path test: unported
    printf(" %02X:%d", i, handSeen[i]);
    if (!handSeen[i]) handMissing++;
  }
  printf("\n");
  printf("sweepaieval: C1/8C3E commit vs micro-executed -> %d/%d byte-exact (%d mismatch, %d lost); %d excused\n",
         t3.ok, t3.ok + t3.bad, t3.bad, t3.lost, t3.excused);
  printf("sweepaieval: eval ops the commit ran:");
  for (int i = 0; i < 0x20; i++) if (opSeen[i]) printf(" %02X:%d", i, opSeen[i]);
  printf("\n");
  if (handMissing) printf("sweepaieval: FAIL -- %d handler(s) never graded\n", handMissing);
  printf("sweepaieval: C1/AC14 + C1/B8BB resolvers 00-38 vs micro-executed -> %d/%d byte-exact (%d mismatch, %d lost); "
         "%d excused (C1/2986's 06 07 17 18, a revive inside 05); 0 reached C1/0003 unflagged: %s\n",
         t4.ok, t4.ok + t4.bad, t4.bad, t4.lost, t4.excused, t4.rogue ? "NO" : "yes");
  int valMissing = 0;
  printf("sweepaieval: resolvers graded:");
  for (int v = 0; v <= 0x38; v++) {
    printf(" %02X:%d", v, valSeen[v]);
    if (!valSeen[v] && !(v == 0x06 || v == 0x07 || v == 0x17 || v == 0x18)) valMissing++;
  }
  printf("\n");
  printf("sweepaieval: C1/B88D turn handlers vs micro-executed -> %d/%d byte-exact (%d mismatch, %d lost); %d past a "
         "stubbed C1/C1DD, %d returned without; %d excused; %d reached C1/0003 unflagged; CD/0033 posted %d, its A %d wrong\n",
         t5.ok, t5.ok + t5.bad, t5.bad, t5.lost, t5.commits, t5.returns, t5.excused, t5.rogue, msgSeen, msgBad);
  int turnMissing = 0;
  printf("sweepaieval: turn handlers graded:");
  for (int op = 0; op <= 0x16; op++) {
    printf(" %02X:%d", op, turnSeen[op]);
    if (!turnSeen[op] && op != 0x05) turnMissing++;
  }
  printf("; 07 arrivals %d, 10/16 revives %d\n", arrivals, revives);
  if (!arrivals || !revives) turnMissing++;
  if (valMissing || turnMissing)
    printf("sweepaieval: FAIL -- %d resolver(s) / %d turn handler(s) never graded\n", valMissing, turnMissing);
  CtOracleDestroy(s); free(rom);
  return (t1.bad || t1.lost || !t1.commits || t2.bad || t2.lost || !t2.commits || !t2.returns || t3.bad || t3.lost ||
          !t3.ok || handMissing || t4.bad || t4.lost || t5.bad || t5.lost || msgBad || valMissing || turnMissing) ? 1 : 0;
}

// --sweepband25a3: C1/25A3, C1/1FDD's routine 0, the band (battle.c battleAreaBand25A3), against the ROM on the same WRAM,
// all of it compared but $0000-$01FF (the routine's scratch $80-$92 / $AE and C1/0222's $D3-$E2 are port locals). Battle
// states give the WRAM; fuzzed: the side $9604, the attacker $9605 and target $9606 (0..A), the half-width $9607 (1..4),
// $9608 (C1/C78D / C1/C813 stage the area entry's bit 7 there: the enemies' area 08 has 0, Flame Toss's area 05 has 1),
// the candidate gates $96F5 / $9FF7 bit 7 / $A0A8 / $A09B, and the feet $1D0C / $1D23 (half the cases strung along the
// attacker-target line, so the band takes several victims). Entry: C1/1FDD's `JSR ($1FEA,X)` (DB = $7E, D = 0, M 8-bit,
// X 16-bit), NMI and IRQs off. The tally counts cases with two victims or more, by side and $9608.
static int runSweepBand25A3(const char* romPath) {
  static const char* STATES[] = {
    "saves/battle_re/bat3_lake.state", "saves/battle_re/bat9_lake.state", "saves/battle_re/gato_cyclone.state",
    "saves/battle_re/forest_battle_3hetake.state",
  };
  enum { NST = sizeof STATES / sizeof STATES[0] };
  static uint8_t base[NST][0x20000];
  static uint8_t work[0x20000];
  int nb = 0; uint8_t* rom = NULL; Snes* s = NULL;
  for (int i = 0; i < NST; i++) {
    uint8_t* r = NULL;
    Snes* t = ctLoadStateOracle(romPath, STATES[i], &r);
    if (!t) { printf("sweepband25a3: FAIL -- cannot load %s\n", STATES[i]); continue; }
    memcpy(base[nb++], t->ram, 0x20000);
    if (!s) { s = t; rom = r; } else { CtOracleDestroy(t); free(r); }
  }
  if (!s || nb != NST) { if (s) { CtOracleDestroy(s); free(rom); } return 2; }
  uint32_t rng = 0x2468ACE1;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, shown = 0, multi[2][2] = { { 0, 0 }, { 0, 0 } }, cases = 8000;
  for (int c = 0; c < cases; c++) {
    uint8_t* r = s->ram;
    memcpy(r, base[c % nb], 0x20000);
    int side = (NEXT() & 3) == 0 ? (NEXT() | 1) : (NEXT() & 1);
    int far = (NEXT() & 3) == 0 ? (NEXT() | 1) : (NEXT() & 1);
    int a = NEXT() % 11, t = NEXT() % 11;
    r[0x9604] = (uint8_t)side; r[0x9605] = (uint8_t)a; r[0x9606] = (uint8_t)t;
    r[0x9607] = (uint8_t)(1 + NEXT() % 4); r[0x9608] = (uint8_t)far;
    for (int k = 0; k < 11; k++) {
      r[0x96F5 + k] = (NEXT() & 7) ? 1 : 0;
      r[0x9FF7 + k] = (uint8_t)((NEXT() & 7) ? (NEXT() & 0x7F) : (NEXT() | 0x80));
      r[0xA0A8 + k] = (NEXT() & 7) ? 0 : (uint8_t)(NEXT() | 1);
      r[0xA09B + k] = (NEXT() & 7) ? 0 : (uint8_t)(NEXT() | 1);
      r[0x1D0C + k] = (uint8_t)NEXT(); r[0x1D23 + k] = (uint8_t)NEXT();
    }
    if (c & 1) {                                        // strung along the attacker-target line, past the target too
      int ax = 0x20 + NEXT() % 0xC0, ay = 0x30 + NEXT() % 0x90, tx = 0x20 + NEXT() % 0xC0, ty = 0x30 + NEXT() % 0x90;
      r[0x1D0C + a] = (uint8_t)ax; r[0x1D23 + a] = (uint8_t)ay;
      if (t != a) { r[0x1D0C + t] = (uint8_t)tx; r[0x1D23 + t] = (uint8_t)ty; }
      for (int k = 0; k < 11; k++) {
        if (k == a || k == t) continue;
        int f = NEXT() % 0x180;                         // 0..1.5 of the way, in 1/256ths
        int jx = (NEXT() % 0x31) - 0x18, jy = (NEXT() % 0x31) - 0x18;
        r[0x1D0C + k] = (uint8_t)(ax + (tx - ax) * f / 256 + jx);
        r[0x1D23 + k] = (uint8_t)(ay + (ty - ay) * f / 256 + jy);
      }
    }
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xC1; s->cpu->pc = 0x25A3;
    s->nmiEnabled = false; s->hIrqEnabled = false; s->vIrqEnabled = false;
    memcpy(work, r, 0x20000);
    CtBattleAreaBandMem(work);
    if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 2000000) < 0) { lost++; continue; }
    int nd = 0, first = -1;
    for (int k = 0x0200; k < 0x20000; k++)
      if (work[k] != r[k]) { if (first < 0) first = k; nd++; }
    if (!nd) {
      ok++;
      if (r[0x99C0] != 0xFF && r[0x99C1] != 0xFF) multi[side != 0][far != 0]++;
      continue;
    }
    bad++;
    if (shown < 10) { shown++;
      printf("  case %d st%d side %02X a %d t %d w %d far %02X: %d byte(s) differ:", c, c % nb, side, a, t, r[0x9607], far, nd);
      int n = 0;
      for (int k = first; k < 0x20000 && n < 12; k++)
        if (work[k] != r[k]) { printf(" $%04X C=%02X RO=%02X", k, work[k], r[k]); n++; }
      printf("\n"); }
  }
  #undef NEXT
  printf("sweepband25a3: C1/25A3 band vs micro-executed C1/25A3 -> %d/%d byte-exact over all of WRAM but $0000-$01FF "
         "(%d mismatch, %d lost); two victims or more: enemies' side $9608 0 %d, non-zero %d; the party's side $9608 0 %d, "
         "non-zero %d\n", ok, ok + bad, bad, lost, multi[0][0], multi[0][1], multi[1][0], multi[1][1]);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || !multi[0][0] || !multi[0][1] || !multi[1][0] || !multi[1][1]) ? 1 : 0;
}

// --sweeptechpass: C1/F205, the victory's tech pass (single techs, then dual and triple), battle.c's battleTechPass,
// against the ROM on the same WRAM, all of it compared but the stack page. Five battle states give the WRAM; fuzzed: the
// rosters $AEFF[0..2], each seat's block (+$00 the id, +$02 bit 4, the countdown +$2D, the lifetime TP +$16..18 up to the
// 98967F cap), the tech levels $2830.. and bits $2837.., the dual/triple flags $283E.., the TP pool $B2DB-$B2DD,
// $B2AF / $B2B3.. / $B3CC / $B1F4 and $7F:01E0 (the magic gate). Entry: C1/F9E3's JSR (DB = $7E, D = 0, M 8-bit, X 16-bit),
// NMI and IRQs off (the CPU's accesses advance the beam). The tally counts cases where each kind of tech was learned.
static int runSweepTechPass(const char* romPath) {
  static const char* STATES[] = {
    "saves/attract_demo_battle_f1850.state", "saves/attract_07d_battle_f4540.state",
    "saves/battle_re/bat3_lake.state", "saves/battle_re/gato_cyclone.state",
    "saves/battle_re/forest_battle_3hetake.state",
  };
  enum { NST = sizeof STATES / sizeof STATES[0] };
  static uint8_t base[NST][0x20000];
  static uint8_t work[0x20000];
  int nb = 0; uint8_t* rom = NULL; Snes* s = NULL;
  for (int i = 0; i < NST; i++) {
    uint8_t* r = NULL;
    Snes* t = ctLoadStateOracle(romPath, STATES[i], &r);
    if (!t) { printf("sweeptechpass: FAIL -- cannot load %s\n", STATES[i]); continue; }
    memcpy(base[nb++], t->ram, 0x20000);
    if (!s) { s = t; rom = r; } else { CtOracleDestroy(t); free(r); }
  }
  if (!s || nb != NST) { if (s) { CtOracleDestroy(s); free(rom); } return 2; }
  uint32_t rng = 0x13572468;
  #define NEXT() (rng = rng * 1103515245u + 12345u, (int)((rng >> 16) & 0xFF))
  int ok = 0, bad = 0, lost = 0, shown = 0, singles = 0, duals = 0, triples = 0;
  for (int c = 0; c < 6000; c++) {
    uint8_t* r = s->ram;
    memcpy(r, base[c % nb], 0x20000);
    for (int k = 0; k < 3; k++) {
      r[0xAEFF + k] = (NEXT() & 7) == 0 ? 0xFF : (uint8_t)(NEXT() % 7);
      int b = 0x5E2D + k * 0x80;
      r[b + 0x00] = (NEXT() & 7) == 0 ? (uint8_t)(NEXT() % 7) : r[0xAEFF + k];
      r[b + 0x02] = (uint8_t)((r[b + 0x02] & ~0x10) | ((NEXT() & 3) == 0 ? 0x10 : 0));
      int cd = NEXT() | ((NEXT() & 3) << 8); r[b + 0x2D] = (uint8_t)cd; r[b + 0x2E] = (uint8_t)(cd >> 8);
      if ((NEXT() & 7) == 0) { r[b + 0x16] = (uint8_t)(0x70 + (NEXT() & 0x1F)); r[b + 0x17] = 0x96; r[b + 0x18] = 0x98; }
      else { r[b + 0x16] = (uint8_t)NEXT(); r[b + 0x17] = (uint8_t)NEXT(); r[b + 0x18] = (uint8_t)(NEXT() & 3); }
    }
    for (int i = 0; i < 7; i++) { r[0x2830 + i] = (uint8_t)(NEXT() % 9); r[0x2837 + i] = (uint8_t)NEXT(); }
    for (int i = 0; i < 0x30; i++) r[0x283E + i] = (NEXT() & 1) ? 0 : (uint8_t)NEXT();
    int pool = NEXT() | ((NEXT() & 7) << 8);
    r[0xB2DB] = (uint8_t)pool; r[0xB2DC] = (uint8_t)(pool >> 8); r[0xB2DD] = (uint8_t)(NEXT() & 1);
    r[0xB2AF] = (uint8_t)NEXT(); r[0xB2B3] = (uint8_t)NEXT(); r[0xB2B4] = (uint8_t)NEXT(); r[0xB2B5] = (uint8_t)NEXT();
    uint8_t m7f = (uint8_t)NEXT(); r[0x101E0] = m7f;
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
    s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
    s->cpu->k = 0xC1; s->cpu->pc = 0xF205;
    s->nmiEnabled = false; s->hIrqEnabled = false; s->vIrqEnabled = false;
    memcpy(work, r, 0x20000);
    CtBattleTechPass(work, rom, m7f);
    if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 5000000) < 0) { lost++; continue; }
    int nd = 0, first = -1;
    for (int a = 0; a < 0x20000; a++) {
      if (a >= 0x0100 && a < 0x0200) continue;
      if (work[a] != r[a]) { if (first < 0) first = a; nd++; }
    }
    if (!nd) {
      ok++;
      if (r[0xB2B3] & 0x08 || r[0xB2B4] & 0x08 || r[0xB2B5] & 0x08) singles++;
      if (r[0xB30F]) duals++;
      if (r[0xB310] != 0xFF) triples++;
      continue;
    }
    bad++;
    if (shown < 10) { shown++;
      printf("  case %d st%d: %d byte(s) differ:", c, c % nb, nd);
      int n = 0;
      for (int a = first; a < 0x20000 && n < 12; a++) {
        if (a >= 0x0100 && a < 0x0200) continue;
        if (work[a] != r[a]) { printf(" $%04X C=%02X RO=%02X", a, work[a], r[a]); n++; }
      }
      printf("\n"); }
  }
  #undef NEXT
  printf("sweeptechpass: C1/F205 tech pass vs micro-executed C1/F205 -> %d/%d byte-exact over all of WRAM (%d mismatch, "
         "%d lost); cases with a single tech learned %d, a dual %d, a triple %d\n",
         ok, ok + bad, bad, lost, singles, duals, triples);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || !singles || !duals || !triples) ? 1 : 0;
}

// --sweepmoveclass: C1/3760's enemy move classes 2, 3, 7 and 8 (no capture witnessed their modes), micro-executed in
// bank $C1. Entry state: M 8-bit, X/Y 16-bit, DB = $7E. X is 16-bit: C1/01F9 returns with B cleared (`AND #00FF` at
// C1/0205), and `CPY #000B` (C1/2914) and `CPX #0200` (C1/0208) are three-byte immediates. `LDX $9C` reads the word
// $9C/$9D, so $9D is seeded to 0.
// The class comes from the ROM: the seeded $A2B5 goes through CC/FBAB, and the handler is C1/3760[cls*2].
// Compared, poisoned first: $9786 (bearing), $96DE (facing), $98AF/$98B7 (the segment base), $98A7 (armed), $9829 (the
// arrival counter), $5E1D (the split commit), $9831/$9839 (the victim's recorded foot), $A039/$A050 (the C1/283D
// mirror), $A5FD and $9875 (classes 7 and 8 do not clear $A5FD; class 8 leaves $9875). Not compared: the DP scratch
// $80/$8C/$8E/$AE/$DB/$D3-$D6 (C locals in the port).
// Note: C1/28B0's presence gate is seeded to agree, not graded. The ROM reads `$96F5,Y`; the port reads $2980 / the
// staged record's +6 bit 7, a stand-in for $96F5,Y, which the port does not maintain (battle_enemy_move_target.md
// sec. F.4).

// C1/285A's four box rows for one combatant, as the ROM writes them. C1/28B0 reads the pre-built rows
// $975A/$9770/$9765/$977B for every other body (in the live engine C1/283D refreshes them), so the sweep seeds them.
// Note: the clamps branch on the sign of the position, not of the result: `BMI ->12868` subtracts with no floor
// when the foot is >= $80, and the max side clamps to $FF only when a foot >= $80 wraps under it. Seeding from the
// ROM's formula lets the sweep grade battleBoxAt.
static void mvSeedBoxRows(uint8_t* r, int c) {
  int px = r[0xA039 + c], py = r[0xA050 + c], ex = r[0x971E + c], ey = r[0x9729 + c], v;
  v = (px - ex) & 0xFF;  if (!(px & 0x80) && (v & 0x80)) v = 0;              // 1285B-12869 -> $975A
  r[0x975A + c] = (uint8_t)v;
  v = (px + ex) & 0xFF;  if ((px & 0x80) && !(v & 0x80)) v = 0xFF;           // 1286F-1287D -> $9770
  r[0x9770 + c] = (uint8_t)v;
  v = (py - ey) & 0xFF;  if (!(py & 0x80) && (v & 0x80)) v = 0;              // 12884-12892 -> $9765
  r[0x9765 + c] = (uint8_t)v;
  r[0x977B + c] = (uint8_t)((r[0x2989] & 0x04) ? py : ((py + 8) & 0xFF));    // 12897-128AC -> $977B
}
static int runSweepMoveClass(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  // battle.c caches the ROM separately (CC/FBAB and $C0F700 are read through it); without it the probe's
  // class lookup returns -1 for every case.
  if (!CtBattleLoadRom(romPath)) { printf("FAIL: CtBattleLoadRom cache\n");
                                   CtOracleDestroy(s); free(rom); return 4; }
  static uint8_t work[0x20000];
  const int SLOT = 1, CMB = SLOT + 3;

  // Every mode CC/FBAB maps to one of the four: class 2 = 07/1B/1E/1F, class 3 = 08/09,
  // class 7 = 11..18 (the handler's `else` arm is 0x18, not dead code), class 8 = 19 alone.
  static const int MODE[] = { 0x07, 0x1B, 0x1E, 0x1F, 0x08, 0x09,
                              0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19 };
  // self (x,y) and target (x,y). Rows 0-3 put the target on each side; row 4 shares the actor's
  // 32-pixel cell on both axes and row 5 on neither, which separates class 3's C1/0119 arrival test
  // (`LSR A` x5) from a plain coordinate compare.
  static const int POS[6][4] = {
    { 0x60, 0x60, 0xA0, 0x60 }, { 0xA0, 0x60, 0x60, 0x60 },
    { 0x60, 0x60, 0x60, 0xA0 }, { 0x60, 0xA0, 0x60, 0x60 },
    { 0x64, 0x66, 0x7B, 0x79 }, { 0x64, 0x66, 0x84, 0x86 },
  };
  static const int NBODY[3] = { -1, 0, 5 };   // no other body / a PC on top of the actor / an enemy far off
  int ok = 0, bad = 0, shown = 0, lost = 0, skipped = 0;
  int clsSeen = 0, blockedSeen = 0, clearSeen = 0;

  for (int mi = 0; mi < (int)(sizeof MODE / sizeof MODE[0]); mi++)
   for (int pi = 0; pi < 6; pi++)
    for (int gi = 0; gi < 3; gi++)
     for (int bi = 0; bi < 3; bi++) {
      uint8_t* r = s->ram;
      int mode = MODE[mi];
      // ---- the inputs ----
      r[0x9C] = (uint8_t)SLOT; r[0x9D] = 0;                 // `LDX $9C` reads the word (X is 16-bit)
      r[0xA2B5] = (uint8_t)mode;                            // C1/373B's store: the mode being dispatched
      for (int c = 0; c < 11; c++) {
        r[0x1D0C + c] = 0x10; r[0x1D23 + c] = 0x10;         // parked well away from the actor
        r[0xA039 + c] = 0x10; r[0xA050 + c] = 0x10;
        r[0x971E + c] = 8;    r[0x9729 + c] = 8;            // the C1/285A half-extents
        r[0x96F5 + c] = 0;                                  // absent (the ROM's gate)
        if (c < 3) r[0x2980 + c] = 0x80;                    // absent (the port's PC stand-in)
        r[0x9FF7 + c] = 0; r[0xA5CD + c] = 0;
      }
      for (int k = 0; k < 8; k++) r[0x29BF + k * 12 + 6] = 0x80;   // absent (the port's enemy stand-in)
      r[0x1D0C + CMB] = (uint8_t)POS[pi][0]; r[0x1D23 + CMB] = (uint8_t)POS[pi][1];
      r[0xA039 + CMB] = (uint8_t)POS[pi][0]; r[0xA050 + CMB] = (uint8_t)POS[pi][1];
      r[0x1D0C + 0]   = (uint8_t)POS[pi][2]; r[0x1D23 + 0]   = (uint8_t)POS[pi][3];
      r[0xA039 + 0]   = (uint8_t)POS[pi][2]; r[0xA050 + 0]   = (uint8_t)POS[pi][3];
      r[0x9752 + SLOT] = 0;                                 // the move-target is PC seat 0
      r[0x2989] = (uint8_t)((pi & 1) ? 0x04 : 0x00);        // C1/2897's box-bottom rule, both ways
      // the actor is present on both sides' readings
      r[0x96F5 + CMB] = 1; r[0x29BF + SLOT * 12 + 6] = 0x00;
      if (NBODY[bi] >= 0) {                                 // one more body, present on both readings
        int c = NBODY[bi];
        r[0x96F5 + c] = 1;
        if (c < 3) r[0x2980 + c] = 0x00; else r[0x29BF + (c - 3) * 12 + 6] = 0x00;
        int bx = (bi == 1) ? POS[pi][0] : 0x20, by = (bi == 1) ? POS[pi][1] : 0x20;
        r[0x1D0C + c] = (uint8_t)bx; r[0x1D23 + c] = (uint8_t)by;
        r[0xA039 + c] = (uint8_t)bx; r[0xA050 + c] = (uint8_t)by;
      }
      for (int c = 0; c < 11; c++) mvSeedBoxRows(r, c);      // what C1/283D leaves for C1/28B0 to read
      for (int t = 0; t < 256; t++) {                       // the C1/2926 arena grid, staged at $7E7BFD
        int tx = t & 15, ty = t >> 4;
        r[0x7BFD + t] = (gi == 0) ? 0x00
                      : (gi == 1) ? (uint8_t)(((tx + ty) & 1) ? 0x40 : 0x00)
                                  : (uint8_t)((tx >= 8) ? 0x80 : 0x00);
      }
      r[0x5E0D + SLOT] = 0x37;                              // the requested mode class 2/3 commit to $5E1D
      // ---- poison every output ----
      static const int OUT[] = { 0x9786, 0x96DE, 0x98AF, 0x98B7, 0x98A7, 0x9829, 0x5E1D, 0x9831, 0x9839 };
      for (int k = 0; k < (int)(sizeof OUT / sizeof OUT[0]); k++) r[OUT[k] + SLOT] = 0x5A;
      r[0xA5FD + SLOT] = 0x5A; r[0x9875] = 0x5A;
      r[0x9791 + SLOT] = 0;                                 // not a class-1 run: the stored-bearing latch is clear
      memcpy(work, r, 0x20000);

      int cls = CtBattleMoveClassProbe(work, SLOT);
      if (cls < 0) { skipped++; continue; }
      clsSeen |= 1 << cls;

      int handler = rom[0x013760 + cls * 2] | (rom[0x013760 + cls * 2 + 1] << 8);   // C1/3760, the ROM's own
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;   // DB: the $97xx box rows
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC1; s->cpu->pc = (uint16_t)handler;
      if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) < 0) { lost++; continue; }

      if (r[0x98A7 + SLOT]) clearSeen++; else blockedSeen++;
      int diff = 0;
      for (int k = 0; k < (int)(sizeof OUT / sizeof OUT[0]); k++)
        if (work[OUT[k] + SLOT] != r[OUT[k] + SLOT]) diff = 1;
      if (work[0xA5FD + SLOT] != r[0xA5FD + SLOT]) diff = 1;
      if (work[0x9875] != r[0x9875]) diff = 1;
      if (work[0xA039 + CMB] != r[0xA039 + CMB]) diff = 1;
      if (work[0xA050 + CMB] != r[0xA050 + CMB]) diff = 1;
      if (!diff) ok++;
      else {
        bad++;
        if (shown < 8) { shown++;
          printf("  3760 mism cls%d mode%02X pos%d grid%d body%d:\n"
                 "        C  ang=%02X face=%02X base=%02X,%02X act=%02X arr=%02X 5E1D=%02X rec=%02X,%02X "
                 "mir=%02X,%02X A5FD=%02X 9875=%02X\n"
                 "        RO ang=%02X face=%02X base=%02X,%02X act=%02X arr=%02X 5E1D=%02X rec=%02X,%02X "
                 "mir=%02X,%02X A5FD=%02X 9875=%02X\n",
                 cls, mode, pi, gi, bi,
                 work[0x9786+SLOT], work[0x96DE + SLOT], work[0x98AF+SLOT], work[0x98B7+SLOT],
                 work[0x98A7+SLOT], work[0x9829+SLOT], work[0x5E1D+SLOT], work[0x9831+SLOT],
                 work[0x9839+SLOT], work[0xA039+CMB], work[0xA050+CMB], work[0xA5FD+SLOT], work[0x9875],
                 r[0x9786+SLOT], r[0x96DE + SLOT], r[0x98AF+SLOT], r[0x98B7+SLOT],
                 r[0x98A7+SLOT], r[0x9829+SLOT], r[0x5E1D+SLOT], r[0x9831+SLOT],
                 r[0x9839+SLOT], r[0xA039+CMB], r[0xA050+CMB], r[0xA5FD+SLOT], r[0x9875]); }
      }
     }
  // The armed/stopped tally: class 2's blocked step is its arrival, so a grid that never blocks leaves
  // the stop paths unexercised.
  printf("sweepmoveclass: C1/3760 classes 2/3/7/8 vs micro-executed bank-$C1 handlers -> %d/%d "
         "byte-exact (%d mismatch, %d lost, %d not-these-classes); classes reached 0x%X; "
         "%d segments left ARMED / %d STOPPED\n",
         ok, ok + bad, bad, lost, skipped, clsSeen, clearSeen, blockedSeen);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweephitroll: C1/DC64, the physical to-hit roll, against battleHitCore. No scenario reaches C1/DC99's `>=` (no
// fixture's draw equals the percentage) or the $3A/$3B stat-offset fallback ($AEE9/$AEEA are always staged).
// hit and evade straddle the clamp ($63/$64) and the ratios that give a non-trivial percentage, and $26 (the RNG
// cursor) is swept so the roll lands above, below and on the percentage; the report counts the boundary cases.
// The whole 128 KB is compared with $16/$17/$18/$28-$2F/$32/$33/$AE4F poisoned first; the stack is excused (below).
static int runSweepHitRoll(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);
  // hit and evade: zero (evade 0 forces the clamp, since hit >= 0 always), the real stat values the
  // fixtures carry (6, 8, 10, 100), ratios that divide unevenly, and the clamp's own $63/$64.
  static const int HIT[] = { 0x00, 0x01, 0x05, 0x06, 0x08, 0x0A, 0x32, 0x63, 0x64, 0xFF };
  static const int EVA[] = { 0x00, 0x01, 0x03, 0x06, 0x08, 0x0A, 0x40, 0x63, 0x64, 0xFF };
  const int NH = (int)(sizeof HIT / sizeof HIT[0]), NE = (int)(sizeof EVA / sizeof EVA[0]);
  static const int OUT[] = { 0x0016, 0x0017, 0x0018, 0x0028, 0x0029, 0x002A, 0x002B, 0x002C, 0x002D,
                             0x002E, 0x002F, 0x0032, 0x0033, 0xAE4F };
  const int NO = (int)(sizeof OUT / sizeof OUT[0]);
  int ok = 0, bad = 0, shown = 0, lost = 0, stackLow = 0x0200;
  int nClamp = 0, nDivide = 0, nHit = 0, nMiss = 0, nBoundary = 0;
  for (int hi = 0; hi < NH; hi++)
   for (int ei = 0; ei < NE; ei++)
    for (int seed = 0; seed < 24; seed++) {                 // $26: the RNG cursor -> 24 different rolls
      uint8_t* r = s->ram;
      memcpy(r, base, 0x20000);
      r[0x26] = (uint8_t)(seed * 7 + 3);                    // the stream position C1/AF22 walks
      for (int k = 0; k < NO; k++) r[OUT[k]] = 0x5A;        // poison every byte the routine writes
      r[0x16] = (uint8_t)HIT[hi];                           // the two staged stats (C1/D174)
      r[0x18] = (uint8_t)EVA[ei];
      if (HIT[hi] >= EVA[ei]) nClamp++; else nDivide++;
      memcpy(work, r, 0x20000);
      int pct = 0, roll = 0;
      int my = CtBattleHitCoreProbe(work, rom, &pct, &roll);
      if (pct == roll) nBoundary++;   // the one value where C1/DC99's `>=` and `>` disagree
      if (my) nHit++; else nMiss++;
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E;
      s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0; s->cpu->c = false;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC1; s->cpu->pc = 0xDC64;
      if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) < 0) { lost++; continue; }
      // The stack page $0100-$01FF is excused: C1/DC64 nests (C1/C90B; C1/C92A, which brackets itself in
      // PHP/PLP; C1/AF22, which pushes $2C and calls C1/C92A again), and a C call pushes nothing. The report
      // prints the deepest address the oracle touched, so a deeper push shows.
      int diff = 0, at = -1;
      for (int k = 0; k < 0x20000 && !diff; k++) {
        if (k >= 0x0100 && k <= 0x01FF) {
          if (work[k] != r[k] && k < stackLow) stackLow = k;
          continue;
        }
        if (work[k] != r[k]) { diff = 1; at = k; }
      }
      if (!diff) ok++;
      else {
        bad++;
        if (shown < 8) { shown++;
          printf("  DC64 mism hit=%02X ev=%02X seed=%02X: first at $%05X C=%02X RO=%02X"
                 "  [C 16=%02X 17=%02X 18=%02X 2C=%02X%02X | RO 16=%02X 17=%02X 18=%02X 2C=%02X%02X]\n",
                 HIT[hi], EVA[ei], r[0x26], at, work[at], r[at],
                 work[0x16], work[0x17], work[0x18], work[0x2D], work[0x2C],
                 r[0x16], r[0x17], r[0x18], r[0x2D], r[0x2C]);
        }
      }
    }
  memcpy(s->ram, base, 0x20000);
  printf("sweephitroll: battleHitCore vs micro-executed C1/DC64 -> %d/%d byte-exact over the WHOLE "
         "128 KB image (%d mismatch, %d lost); %d cases clamp (hit >= evade), %d divide; "
         "verdicts %d HIT / %d MISS; %d equal-boundary cases (roll == pct, where C1/DC99's `>=` and "
         "`>` disagree); the nested call chain's STACK is excused down to $%04X, measured\n",
         ok, ok + bad, bad, lost, nClamp, nDivide, nHit, nMiss, nBoundary, stackLow);
  int armsOk = nClamp && nDivide && nHit && nMiss && nBoundary;
  if (!armsOk) printf("sweephitroll: FAIL -- an arm was never reached (%d/%d/%d/%d)\n",
                      nClamp, nDivide, nHit, nMiss);
  CtOracleDestroy(s); free(rom);
  return (bad || !armsOk) ? 1 : 0;
}
// --sweepstatfetch: C1/E9A8, C1/E9C5 and C1/D174, the staged block bases and the stat fetch that reads them, against
// battleStageBase / battleStatFetch.
// Phase 1: the two staging halves, identical eight-instruction routines that differ only in where they store; both
// are fall-through targets (nothing JSRs them).
// Phase 2: C1/D174 adds the caller's stat offset ($AEE9 / $AEEA) to the base and indexes $5E2D; a zero offset reads
// the block's +0 like any other (no fallback).
// Both compare the whole 128 KB with every output poisoned and excuse the stack (the JSR into C1/C90B).
static int runSweepStatFetch(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);
  static const int IDX[] = { 0, 1, 2, 3, 4, 7, 10, 0xFF };      // the eleven combatants, plus $FF
  static const int OFF[] = { 0x00, 0x01, 0x3A, 0x3B, 0x45, 0xFF };   // stat offsets incl. zero
  const int NI = (int)(sizeof IDX / sizeof IDX[0]), NF = (int)(sizeof OFF / sizeof OFF[0]);
  int ok = 0, bad = 0, shown = 0, lost = 0, stackLow = 0x0200;
  int nStage = 0, nFetch = 0, nZeroOff = 0;
  for (int phase = 0; phase < 2; phase++)
   for (int ai = 0; ai < NI; ai++)
    for (int bi = 0; bi < NI; bi++)
     for (int fi = 0; fi < NF; fi++)
      for (int gi = 0; gi < NF; gi++) {
       if (phase == 0 && (fi || gi)) continue;                  // staging ignores the offsets
       uint8_t* r = s->ram;
       memcpy(r, base, 0x20000);
       // distinguishable block bytes, so a base or an offset that lands one slot out cannot match
       for (int k = 0; k < 0x600; k++) r[0x5E2D + k] = (uint8_t)((k * 0x2B + 0x11) & 0xFF);
       r[0xAEE9] = (uint8_t)OFF[fi]; r[0xAEEA] = (uint8_t)OFF[gi];
       r[0x16] = 0x5A; r[0x17] = 0x5A; r[0x18] = 0x5A; r[0x19] = 0x5A;
       r[0x28] = 0x5A; r[0x29] = 0x5A; r[0x2A] = 0x5A; r[0x2B] = 0x5A;
       r[0x2C] = 0x5A; r[0x2D] = 0x5A; r[0x2E] = 0x5A; r[0x2F] = 0x5A;
       if (phase == 0) { r[0xB1F4] = 0x5A; r[0xB1F5] = 0x5A; r[0xB1F6] = 0x5A; r[0xB1F7] = 0x5A; }
       else {                                                   // D174 reads the bases
         r[0xB1F4] = (uint8_t)(IDX[ai] * 0x80); r[0xB1F5] = (uint8_t)((IDX[ai] * 0x80) >> 8);
         r[0xB1F6] = (uint8_t)(IDX[bi] * 0x80); r[0xB1F7] = (uint8_t)((IDX[bi] * 0x80) >> 8);
         if (OFF[fi] == 0 || OFF[gi] == 0) nZeroOff++;
       }
       memcpy(work, r, 0x20000);
       if (phase == 0) { CtBattleStageBaseProbe(work, IDX[ai], 0); nStage++; }
       else            { CtBattleStatFetchProbe(work); nFetch++; }
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
       s->cpu->dp = 0x0000; s->cpu->db = 0x7E;
       s->cpu->a = 0; s->cpu->y = 0; s->cpu->c = false;
       s->cpu->x = (phase == 0) ? (uint16_t)IDX[ai] : 0;        // E9A8 takes the index in X
       s->cpu->waiting = false; s->cpu->stopped = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       s->cpu->k = 0xC1; s->cpu->pc = (phase == 0) ? 0xE9A8 : 0xD174;
       if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) < 0) { lost++; continue; }
       int diff = 0, at = -1;
       for (int k = 0; k < 0x20000 && !diff; k++) {
         if (k >= 0x0100 && k <= 0x01FF) {                      // the JSR into C1/C90B -- see sweepmuldiv
           if (work[k] != r[k] && k < stackLow) stackLow = k;
           continue;
         }
         if (work[k] != r[k]) { diff = 1; at = k; }
       }
       if (!diff) ok++;
       else {
         bad++;
         if (shown < 8) { shown++;
           printf("  %s mism idx=%02X/%02X off=%02X/%02X: first at $%05X C=%02X RO=%02X"
                  "  [C 16=%02X 18=%02X B1F4=%02X%02X B1F6=%02X%02X |"
                  " RO 16=%02X 18=%02X B1F4=%02X%02X B1F6=%02X%02X]\n",
                  phase ? "D174" : "E9A8", IDX[ai], IDX[bi], OFF[fi], OFF[gi], at, work[at], r[at],
                  work[0x16], work[0x18], work[0xB1F5], work[0xB1F4], work[0xB1F7], work[0xB1F6],
                  r[0x16], r[0x18], r[0xB1F5], r[0xB1F4], r[0xB1F7], r[0xB1F6]); }
       }
      }
  memcpy(s->ram, base, 0x20000);
  printf("sweepstatfetch: battleStageBase/battleStatFetch vs micro-executed C1/E9A8 + C1/D174 -> "
         "%d/%d byte-exact over the WHOLE 128 KB image (%d mismatch, %d lost); %d staging cases, "
         "%d fetch, %d of the fetches carry a ZERO stat offset (the case the deleted fallback used to "
         "special-case); the C1/C90B call's stack is excused down to $%04X, measured\n",
         ok, ok + bad, bad, lost, nStage, nFetch, nZeroOff, stackLow);
  int armsOk = nStage && nFetch && nZeroOff;
  if (!armsOk) printf("sweepstatfetch: FAIL -- an arm was never reached (%d/%d/%d)\n",
                      nStage, nFetch, nZeroOff);
  CtOracleDestroy(s); free(rom);
  return (bad || !armsOk) ? 1 : 0;
}
// --sweeprevalidate: C1/D63F-D68E and C1/AD09, the target re-validation and the bitmask it publishes, against
// battleTargetRevalidate / battleTargetMask. The second reader of the $AE6D forwarding table: C1/C8F7 hops once; this
// checks the landing and rerolls if the replacement is gone too. `LDX #0003 / LDA #0B` draws from [3, $0B), the enemy
// seats (battleRng's X is a base).
// Not reachable from a fixture: the $AE6D hop ($AE6D is identity in all battle fixtures, see --sweepredirect), the
// double-absent path, the D656 bail (every enemy seat dead) and the reroll with the divide's carried-in $2E.
// The exit (D691 on normal paths and the mode-2 skip, D742 on the bail) follows from the seed alone; the harness stops
// there and checks the port's return code against it. D685's retry has no bound, but the D646 pre-loop guarantees a
// living seat in 3..$0A; the oracle runs under an op cap, so a run that never arrives counts as lost.
static int runSweepRevalidate(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);
  // Roster patterns over the eleven seats. P1 kills every enemy (the D656 bail); P3 makes the redirect's
  // landing seat absent too (the double-absent path); P4 leaves one alive in the reroll's eight-seat span.
  static const int PRES[5][0x0B] = {
    { 0,0,0, 0,0,0,0,0,0,0,0 },                                   // everyone present
    { 0,0,0, 1,1,1,1,1,1,1,1 },                                   // every enemy absent -> bail
    { 0,0,0, 0,1,0,0,0,0,0,0 },                                   // seat 4 absent
    { 0,0,0, 0,1,0,0,1,0,0,0 },                                   // seats 4 and 7 absent
    { 1,1,1, 1,1,1,1,1,1,0,1 },                                   // only seat 9 alive
  };
  static const uint8_t TAB[2][0x0B] = {
    { 0,1,2,3,4,5,6,7,8,9,10 },                                   // identity -- the fixtures' state
    { 0,1,2,3,6,5,4,9,8,7,10 },                                   // 4->6 and 7->9, the ROM's swap shape
  };
  static const int TGT[]  = { 0xFF, 0x00, 0x04, 0x07, 0x09 };     // $AECC
  static const int MODE[] = { 0x00, 0x02 };                       // $AE92: 2 skips the whole block
  static const int CNT[]  = { 0x00, 0x01 };                       // $AECB: AD09's own early return
  static const int IDX[]  = { 0x00, 0x51 };                       // $26
  static const int E2[]   = { 0x0000, 0x1234 };                   // $2E, carried into the reroll's divide
  int ok = 0, bad = 0, shown = 0, lost = 0, stackLow = 0x0200;
  int nSkip = 0, nBail = 0, nKeep = 0, nHop = 0, nRoll = 0, nMask = 0;
  for (int mi = 0; mi < 2; mi++)
   for (int pi = 0; pi < 5; pi++)
    for (int ti = 0; ti < 2; ti++)
     for (int gi = 0; gi < 5; gi++)
      for (int ci = 0; ci < 2; ci++)
       for (int ii = 0; ii < 2; ii++)
        for (int ei = 0; ei < 2; ei++) {
         uint8_t* r = s->ram;
         memcpy(r, base, 0x20000);
         for (int k = 0; k < 0x0B; k++) {
           r[0xAEFF + k] = (uint8_t)(PRES[pi][k] ? 0xFF : 0x00);
           r[0xAE6D + k] = TAB[ti][k];
         }
         r[0xAE92] = (uint8_t)MODE[mi];
         r[0xAECB] = (uint8_t)CNT[ci];
         r[0xAECC] = (uint8_t)TGT[gi];
         r[0xAD8E] = 0x5A; r[0xAF23] = 0x40;
         r[0xAE95] = 0x5A; r[0xAE96] = 0x5A;                       // poison the mask
         r[0x00] = 0x5A; r[0x01] = 0x5A;                           // and AD09's scratch word
         r[0x26] = (uint8_t)IDX[ii];
         r[0x2E] = (uint8_t)E2[ei]; r[0x2F] = (uint8_t)(E2[ei] >> 8);
         r[0x25] = 0x5A; r[0x28] = 0x5A; r[0x29] = 0x5A; r[0x2A] = 0x5A; r[0x2B] = 0x5A;
         r[0x32] = 0x5A; r[0x33] = 0x5A; r[0xB31E] = 0x5A;
         r[0x2989] = 0x00;                                         // bit 5 clear, as every fixture has it
         // Which exit the ROM must take, derived from the seed alone, not from the port's answer.
         int anyLiving = 0;
         for (int k = 3; k < 0x0B; k++) if (!PRES[pi][k]) { anyLiving = 1; break; }
         int skip = (MODE[mi] == 0x02);
         int bail = (!skip && !anyLiving);
         int stopPc = bail ? 0xD742 : 0xD691;
         // and which arm inside, so the report can prove every one was reached
         if (skip) nSkip++;
         else if (bail) nBail++;
         else {
           int g = TGT[gi];
           if (g != 0xFF && !PRES[pi][g]) nKeep++;
           else if (g != 0xFF && !PRES[pi][TAB[ti][g]]) { nHop++; }
           else nRoll++;
           if (!skip) nMask++;
         }
         memcpy(work, r, 0x20000);
         int cRc = CtBattleRevalidateProbe(work, rom);
         s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
         s->cpu->dp = 0x0000; s->cpu->db = 0x7E;
         s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0; s->cpu->c = false;
         s->cpu->waiting = false; s->cpu->stopped = false;
         s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
         s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
         s->cpu->k = 0xC1; s->cpu->pc = 0xD63F;
         if (CtOracleRunToPC(s, 0xC1, (uint16_t)stopPc, 200000) < 0) { lost++; continue; }
         int wantRc = skip ? 0 : bail ? -1 : 1;
         int diff = 0, at = -1;
         for (int k = 0; k < 0x20000 && !diff; k++) {
           if (k >= 0x0100 && k <= 0x01FF) {
             if (work[k] != r[k] && k < stackLow) stackLow = k;
             continue;
           }
           if (work[k] != r[k]) { diff = 1; at = k; }
         }
         if (cRc != wantRc) { diff = 2; }                          // the exit the block takes
         if (!diff) ok++;
         else {
           bad++;
           if (shown < 10) { shown++;
             printf("  mism mode=%02X pres=%d tab=%d tgt=%02X cnt=%d $26=%02X $2E=%04X: %s\n",
                    MODE[mi], pi, ti, TGT[gi], CNT[ci], IDX[ii], E2[ei],
                    (diff == 2) ? "wrong EXIT" : "bytes differ");
             if (diff == 2) printf("      port rc=%d, seed says %d\n", cRc, wantRc);
             else printf("      first at $%05X C=%02X RO=%02X  [C AECC=%02X AD8E=%02X AE95=%02X%02X"
                         " AF23=%02X | RO AECC=%02X AD8E=%02X AE95=%02X%02X AF23=%02X]\n",
                         at, work[at], r[at],
                         work[0xAECC], work[0xAD8E], work[0xAE96], work[0xAE95], work[0xAF23],
                         r[0xAECC], r[0xAD8E], r[0xAE96], r[0xAE95], r[0xAF23]);
           }
         }
        }
  memcpy(s->ram, base, 0x20000);
  printf("sweeprevalidate: battleTargetRevalidate/battleTargetMask vs micro-executed C1/D63F + C1/AD09 -> "
         "%d/%d match, %d mismatch, %d lost; arms: %d mode-2 skip, %d no-enemy bail, %d target KEPT, "
         "%d followed the $AE6D HOP, %d rerolled through C1/AF22 base 3, %d reached the mask; "
         "stack excused to $%04X, measured\n",
         ok, ok + bad, bad, lost, nSkip, nBail, nKeep, nHop, nRoll, nMask, stackLow);
  int armsOk = nSkip && nBail && nKeep && nHop && nRoll && nMask;
  if (!armsOk) printf("sweeprevalidate: FAIL -- an arm was never reached (%d/%d/%d/%d/%d/%d)\n",
                      nSkip, nBail, nKeep, nHop, nRoll, nMask);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || !armsOk) ? 1 : 0;
}
// --sweeprng: C1/AF22, the battle RNG, micro-executed against battleRngBase.
// Two facts no fixture reaches: X is a base (the draw lands in [X, A); every ported caller passes X = 0, and
// C1/D65C's `LDX #0003 / LDA #0B` is not ported), and three of the five exits do not advance $26.
// C1/C92A divides a 32-bit dividend ($28 low, $2E high) and AF60-AF67 sets only $28, so $2E enters holding what
// the previous divide left; `table[$26] % count` is right only when $2E is zero. $2E is swept here, and the
// report counts the X = 0 draws that formula gets wrong.
static int runSweepRng(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);
  // A at entry: zero (the count-0 exit), one, the 8 and 0x0B two real call sites use, the 100 the hit
  // roll uses, and $FF -- which with base 0 is the (A-X) == $FF span exit.
  static const int CNT[]  = { 0x00, 0x01, 0x02, 0x08, 0x0B, 0x40, 0x63, 0x64, 0xFF };
  // X at entry: zero (every ported caller), the 3 C1/D65C passes, values that meet A, and $FF (exit 1).
  static const int BAS[]  = { 0x00, 0x01, 0x03, 0x0B, 0x64, 0xFE, 0xFF };
  static const int IDX[]  = { 0x00, 0x37, 0xFE };                 // $26, the stream cursor
  static const int E2[]   = { 0x0000, 0x0001, 0xABCD };            // $2E: the divide's high word, carried in
  static const int MODE[] = { 0x00, 0x20 };                        // $2989 bit 5: the no-random mode
  const int NC = (int)(sizeof CNT / sizeof CNT[0]), NB = (int)(sizeof BAS / sizeof BAS[0]);
  const int NI = 3, NE = 3, NM = 2;
  int ok = 0, bad = 0, shown = 0, lost = 0, stackLow = 0x0200;
  int nFF = 0, nMode = 0, nZero = 0, nEq = 0, nSpan = 0, nDiv = 0, nDivE2 = 0, nOldWrong = 0;
  for (int ci = 0; ci < NC; ci++)
   for (int bi = 0; bi < NB; bi++)
    for (int ii = 0; ii < NI; ii++)
     for (int ei = 0; ei < NE; ei++)
      for (int mi = 0; mi < NM; mi++) {
       int count = CNT[ci], bse = BAS[bi];
       uint8_t* r = s->ram;
       memcpy(r, base, 0x20000);
       r[0x26] = (uint8_t)IDX[ii];
       r[0x2989] = (uint8_t)MODE[mi];
       r[0x2E] = (uint8_t)E2[ei]; r[0x2F] = (uint8_t)(E2[ei] >> 8);
       r[0x2C] = 0x34; r[0x2D] = 0x12;                 // a distinctive $2C, so save/restore is visible
       r[0x25] = 0x5A; r[0xB31E] = 0x5A;               // poison the two bytes AF24/AF35 stamp
       r[0x28] = 0x5A; r[0x29] = 0x5A; r[0x2A] = 0x5A; r[0x2B] = 0x5A;
       r[0x32] = 0x5A; r[0x33] = 0x5A;
       memcpy(work, r, 0x20000);
       int cOut = CtBattleRngBaseProbe(work, rom, count - 1, bse);
       // which arm did the port take -- counted from the ROM's own conditions, not from the port
       int span = ((count - bse) & 0xFF);
       if (bse == 0xFF) nFF++;
       else if (MODE[mi] & 0x20) nMode++;
       else if (count == 0) nZero++;
       else if (count == bse) nEq++;
       else if (span == 0xFF) nSpan++;
       else { nDiv++; if (E2[ei]) nDivE2++; }
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
       s->cpu->dp = 0x0000; s->cpu->db = 0x7E;
       s->cpu->a = (uint16_t)count; s->cpu->x = (uint16_t)bse; s->cpu->y = 0; s->cpu->c = false;
       s->cpu->waiting = false; s->cpu->stopped = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       s->cpu->k = 0xC1; s->cpu->pc = 0xAF22;
       if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) < 0) { lost++; continue; }
       int roA = (int)(s->cpu->a & 0xFF);
       // Would `table[$26] % count` have agreed, on the X = 0 draws?
       if (bse == 0 && count > 0 && !(MODE[mi] & 0x20) && span != 0xFF) {
         int oldv = (int)rom[0x3DBA61 + IDX[ii]] % count;
         if (oldv != roA) nOldWrong++;
       }
       int diff = 0, at = -1;
       for (int k = 0; k < 0x20000 && !diff; k++) {
         if (k >= 0x0100 && k <= 0x01FF) {             // the JSR into C1/C92A -- see sweepmuldiv
           if (work[k] != r[k] && k < stackLow) stackLow = k;
           continue;
         }
         if (work[k] != r[k]) { diff = 1; at = k; }
       }
       if (cOut != roA) { diff = 2; }                  // the answer, in A
       if (!diff) ok++;
       else {
         bad++;
         if (shown < 10) { shown++;
           printf("  mism A=%02X X=%02X $26=%02X $2E=%04X $2989=%02X: %s C=%02X RO=%02X"
                  "  [C 25=%02X 26=%02X 2C=%02X%02X 32=%02X | RO 25=%02X 26=%02X 2C=%02X%02X 32=%02X]\n",
                  count, bse, IDX[ii], E2[ei], MODE[mi],
                  (diff == 2) ? "returned A" : "first byte",
                  (diff == 2) ? cOut : work[at < 0 ? 0 : at],
                  (diff == 2) ? roA  : r[at < 0 ? 0 : at],
                  work[0x25], work[0x26], work[0x2D], work[0x2C], work[0x32],
                  r[0x25], r[0x26], r[0x2D], r[0x2C], r[0x32]);
           if (diff == 1) printf("      first differing byte at $%05X\n", at);
         }
       }
      }
  memcpy(s->ram, base, 0x20000);
  printf("sweeprng: battleRngBase vs micro-executed C1/AF22 -> %d/%d match, %d mismatch, %d lost; "
         "exits: %d base-$FF, %d no-random, %d count-0, %d count==base, %d span-$FF; %d divides of which "
         "%d carry a NON-ZERO $2E; the old `table[$26] %% count` model disagrees with the ROM on %d of the "
         "X=0 draws; stack excused to $%04X, measured\n",
         ok, ok + bad, bad, lost, nFF, nMode, nZero, nEq, nSpan, nDiv, nDivE2, nOldWrong, stackLow);
  int armsOk = nFF && nMode && nZero && nEq && nSpan && nDiv && nDivE2;
  if (!armsOk) printf("sweeprng: FAIL -- an arm was never reached (%d/%d/%d/%d/%d/%d/%d)\n",
                      nFF, nMode, nZero, nEq, nSpan, nDiv, nDivE2);
  CtOracleDestroy(s); free(rom);
  return (bad || !armsOk) ? 1 : 0;
}
// --sweepredirect: FD/B223 and C1/C8F7, the $AE6D per-seat forwarding table and the hop that reads it.
// $AE6D is identity in every battle fixture (only the transformation opcode C1/9B8D perturbs it), so the
// "seat absent, follow the pointer" arm is reachable only by seeding the table by hand.
// FD/B223 ends in RTL (a three-byte sentinel at $01FD-$01FF), C1/C8F7 in RTS with its answer in A. The sweep
// compares A and the whole 128 KB (C8F7 must not write); $AE6D is poisoned before the init.
static int runSweepRedirect(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);
  // Tables the fixtures cannot produce. [1] is the ROM's own mutation shape -- C1/9C0A-9C17 swaps two
  // entries and leaves the other nine alone; [3] is degenerate on purpose, to prove neither side filters
  // the value it reads back out.
  static const uint8_t TAB[4][0x0B] = {
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 },                       // identity: the ground state
    { 0, 1, 2, 5, 4, 3, 6, 7, 8, 9, 10 },                       // seats 3 and 5 swapped
    { 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0 },                       // a full reversal
    { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
  };
  // Roster patterns: nobody gone, everybody gone, alternating, and just seat 5 gone.
  static const int PRES[] = { 0, 1, 2, 3 };
  // Seats, including $FF (the pass-through) and values past the eleven -- C8F7 does `TAX / LDA $AEFF,X`
  // with no range test at all, and the port must not add one.
  static const int SEAT[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0x0A, 0x0B, 0x20, 0x7F, 0xFE, 0xFF };
  const int NT = 4, NP = 4, NS = (int)(sizeof SEAT / sizeof SEAT[0]);
  int ok = 0, bad = 0, shown = 0, lost = 0, stackLow = 0x0200;
  int nInit = 0, nHop = 0, nFollowed = 0, nMoved = 0, nPassFF = 0;
  for (int phase = 0; phase < 2; phase++)
   for (int ti = 0; ti < NT; ti++)
    for (int pi = 0; pi < NP; pi++)
     for (int si = 0; si < NS; si++) {
      if (phase == 0 && (pi || si)) continue;                    // the init reads nothing
      uint8_t* r = s->ram;
      memcpy(r, base, 0x20000);
      for (int k = 0; k < 0x0B; k++) {
        r[0xAE6D + k] = (phase == 0) ? 0x5A : TAB[ti][k];        // poison, or the seeded permutation
        r[0xAEFF + k] = (uint8_t)(pi == 0 ? 0x00 : pi == 1 ? 0xFF
                                  : pi == 2 ? ((k & 1) ? 0xFF : 0x00)
                                  : (k == 5 ? 0xFF : 0x00));
      }
      for (int k = 0x0B; k < 0x30; k++) r[0xAE6D + k] = 0x5A;    // past the eleven, so an over-long
      for (int k = 0x0B; k < 0x30; k++) r[0xAEFF + k] = 0xA5;    // loop or index cannot hide
      memcpy(work, r, 0x20000);
      int cOut = -1;
      if (phase == 0) { CtBattleRedirectInitProbe(work); nInit++; }
      else {
        cOut = CtBattleRedirectProbe(work, SEAT[si]);
        nHop++;
        if (SEAT[si] == 0xFF) nPassFF++;
        else if (r[0xAEFF + SEAT[si]] == 0xFF) {
          nFollowed++;
          if (cOut != SEAT[si]) nMoved++;                        // the arm that no fixture reaches
        }
      }
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0000; s->cpu->db = 0x7E;
      s->cpu->x = 0; s->cpu->y = 0; s->cpu->c = false;
      s->cpu->a = (phase == 0) ? 0 : (uint16_t)SEAT[si];         // C8F7 takes the seat in A
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      if (phase == 0) {                                          // FD/B223 is RTL: three bytes
        s->cpu->sp = 0x01FC; r[0x01FD] = 0xFD; r[0x01FE] = 0xFF; r[0x01FF] = 0xC1;
        s->cpu->k = 0xFD; s->cpu->pc = 0xB223;
      } else {
        s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
        s->cpu->k = 0xC1; s->cpu->pc = 0xC8F7;
      }
      if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) < 0) { lost++; continue; }
      int roA = (int)(s->cpu->a & 0xFF);
      int diff = 0, at = -1;
      for (int k = 0; k < 0x20000 && !diff; k++) {
        if (k >= 0x0100 && k <= 0x01FF) {
          if (work[k] != r[k] && k < stackLow) stackLow = k;
          continue;
        }
        if (work[k] != r[k]) { diff = 1; at = k; }
      }
      if (phase == 1 && cOut != roA) { diff = 2; at = -1; }      // the answer, in A
      if (!diff) ok++;
      else {
        bad++;
        if (shown < 8) { shown++;
          printf("  %s mism tab=%d pres=%d seat=%02X: %s C=%02X RO=%02X  [AE6D %02X %02X %02X"
                 " | AEFF %02X %02X %02X]\n",
                 phase ? "C8F7" : "B223", ti, pi, SEAT[si],
                 (diff == 2) ? "returned A" : "first byte",
                 (diff == 2) ? cOut : work[at < 0 ? 0 : at], (diff == 2) ? roA : r[at < 0 ? 0 : at],
                 work[0xAE6D], work[0xAE6E], work[0xAE6F],
                 work[0xAEFF], work[0xAF00], work[0xAF01]);
          if (diff == 1) printf("      first differing byte at $%05X\n", at);
        }
      }
     }
  memcpy(s->ram, base, 0x20000);
  printf("sweepredirect: battleRedirectInit/battleTargetRedirect vs micro-executed FD/B223 + C1/C8F7 -> "
         "%d/%d match, %d mismatch, %d lost; %d init, %d hops of which %d hit the ABSENT arm and %d were "
         "actually FORWARDED to a different seat, %d pass $FF through; stack excused to $%04X, measured\n",
         ok, ok + bad, bad, lost, nInit, nHop, nFollowed, nMoved, nPassFF, stackLow);
  int armsOk = nInit && nHop && nFollowed && nMoved && nPassFF;
  if (!armsOk) printf("sweepredirect: FAIL -- an arm was never reached (%d/%d/%d/%d/%d)\n",
                      nInit, nHop, nFollowed, nMoved, nPassFF);
  CtOracleDestroy(s); free(rom);
  return (bad || !armsOk) ? 1 : 0;
}
// --sweepmuldiv: C1/C90B and C1/C92A, the battle software multiply and divide, micro-executed against
// battleMul16 / battleDiv32. Their state matters: C1/DC64 chains them, the multiply leaving its high word in $2E
// for the divide to take as the middle word of a 48-bit register. The compare covers the whole 128 KB (only the
// RTS sentinel excused) with $28/$2A/$2C/$2E/$32 poisoned. Both carry-in values are swept: the multiply's first
// `ROR $2A` shifts the caller's carry into $2A, and the divide restores the caller's flags with PHP/PLP.
static int runSweepMulDiv(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);
  // Operands that straddle every edge these two have: zero (the divide's two early exits), one, a byte,
  // the 100 C1/DC64 multiplies by, values whose product crosses 16 bits, and $FFFF.
  static const int OPS[] = { 0x0000, 0x0001, 0x0002, 0x0008, 0x0063, 0x0064, 0x00FF, 0x0100,
                             0x1234, 0x8000, 0xFFFF };
  static const int MID[] = { 0x0000, 0x0001, 0xABCD };      // $2E: the divide's middle word, carried in
  const int NO = (int)(sizeof OPS / sizeof OPS[0]), NM = 3;
  int ok = 0, bad = 0, shown = 0, lost = 0, nMul = 0, nDiv = 0;
  int divEarly = 0, mulHigh = 0, carrySeen[2] = { 0, 0 }, phpSkip = 0;
  for (int which = 0; which < 2; which++)
   for (int ai = 0; ai < NO; ai++)
    for (int bi = 0; bi < NO; bi++)
     for (int mi = 0; mi < NM; mi++)
      for (int cy = 0; cy < 2; cy++) {
       uint8_t* r = s->ram;
       memcpy(r, base, 0x20000);
       r[0x28] = (uint8_t)OPS[ai];  r[0x29] = (uint8_t)(OPS[ai] >> 8);
       r[0x2A] = (uint8_t)OPS[bi];  r[0x2B] = (uint8_t)(OPS[bi] >> 8);
       r[0x2E] = (uint8_t)MID[mi];  r[0x2F] = (uint8_t)(MID[mi] >> 8);
       r[0x2C] = 0x5A; r[0x2D] = 0x5A;                      // poison the outputs
       r[0x32] = 0x5A; r[0x33] = 0x5A;
       memcpy(work, r, 0x20000);
       if (which == 0) { CtBattleMul16Probe(work, cy); nMul++; }
       else            { CtBattleDiv32Probe(work, cy); nDiv++; }
       if (which == 1 && (OPS[ai] == 0 || OPS[bi] == 0)) divEarly++;
       if (which == 0 && (work[0x2E] | work[0x2F])) mulHigh++;
       carrySeen[cy]++;
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
       s->cpu->dp = 0x0000; s->cpu->db = 0x7E;   // DB: these are direct-page words, DP 0
       s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0; s->cpu->c = (cy != 0);
       s->cpu->waiting = false; s->cpu->stopped = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       s->cpu->k = 0xC1; s->cpu->pc = (which == 0) ? 0xC90B : 0xC92A;
       if (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) < 0) { lost++; continue; }
       // $01FD is the divide's PHP (the caller's P). The port has no status register to push, so that byte is
       // excused for C1/C92A only.
       int diff = 0, at = -1;
       for (int k = 0; k < 0x20000 && !diff; k++) {
         if (k == 0x01FE || k == 0x01FF) continue;
         if (which == 1 && k == 0x01FD) { phpSkip++; continue; }
         if (work[k] != r[k]) { diff = 1; at = k; }
       }
       if (!diff) ok++;
       else {
         bad++;
         if (shown < 8) { shown++;
           printf("  %s mism $28=%04X $2A=%04X $2E=%04X c=%d: first at $%05X C=%02X RO=%02X"
                  "  [C 28=%02X%02X 2A=%02X%02X 2C=%02X%02X 2E=%02X%02X 32=%02X%02X |"
                  " RO 28=%02X%02X 2A=%02X%02X 2C=%02X%02X 2E=%02X%02X 32=%02X%02X]\n",
                  which ? "C92A" : "C90B", OPS[ai], OPS[bi], MID[mi], cy, at, work[at], r[at],
                  work[0x29], work[0x28], work[0x2B], work[0x2A], work[0x2D], work[0x2C],
                  work[0x2F], work[0x2E], work[0x33], work[0x32],
                  r[0x29], r[0x28], r[0x2B], r[0x2A], r[0x2D], r[0x2C],
                  r[0x2F], r[0x2E], r[0x33], r[0x32]); }
       }
      }
  memcpy(s->ram, base, 0x20000);
  printf("sweepmuldiv: battleMul16/battleDiv32 vs micro-executed C1/C90B + C1/C92A -> %d/%d byte-exact "
         "over the WHOLE 128 KB image (only the RTS sentinel excused; %d mismatch, %d lost); "
         "%d multiply cases, %d divide, %d of the divides take an early exit ($28 or $2A zero), "
         "%d multiplies leave a non-zero HIGH word in $2E; the divide's PHP byte at $01FD is the ONE "
         "address excused, on %d of its cases\n",
         ok, ok + bad, bad, lost, nMul, nDiv, divEarly, mulHigh, phpSkip);
  int armsOk = nMul && nDiv && divEarly && mulHigh && carrySeen[0] && carrySeen[1];
  if (!armsOk) printf("sweepmuldiv: FAIL -- an arm was never reached (%d/%d/%d/%d/%d/%d)\n",
                      nMul, nDiv, divEarly, mulHigh, carrySeen[0], carrySeen[1]);
  CtOracleDestroy(s); free(rom);
  return (bad || !armsOk) ? 1 : 0;
}
// --sweepdeadflag: C1/B279, the per-combatant dead-flag refresh, micro-executed one combatant at a time as
// C1/A452 calls it (X = cmb*$80, Y = cmb) and as the 11-slot sweep C1/B223 calls it; grades
// CtBattleDeadFlagProbe. Besides the flag byte, the living path republishes $AEFF,Y from $AF0A,Y, clears the
// $24 all-dead latch and sets bit 0 of $B03A,Y; each output is poisoned independently of its inputs.
// Every arm is compared over the same bytes, the enemy death mark (C1/B3A0) included; the PC death arm past
// the B2D9 fork is --sweepdeadflagpc's.
static int runSweepDeadFlag(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);                   // every case starts from the same WRAM
  // $AF0A,Y, the presence gate. `CMP #FF` is exact, so $80 (bit 7 set, not $FF) must behave like a present
  // combatant (the distinction --sweepaitarget needed a fifth seat row to reach).
  static const uint8_t ROSTER[4] = { 0xFF, 0x00, 0x5E, 0x80 };
  static const uint16_t HP[3]    = { 0x0000, 0x0001, 0x0190 };   // straddle the `BEQ` on the 16-bit read
  static const uint8_t HID[2]    = { 0x00, 0x80 };               // $AF12,Y bit7 (enemies only, CPY #0003)
  static const uint8_t FLAG[3]   = { 0x00, 0x01, 0xFF };         // $5E4A start (proves AND #7F, not STZ)
                                                                 //   and $B03A start (proves ORA #01)
  int ok = 0, bad = 0, shown = 0, lost = 0;
  int nAbsent = 0, nLiving = 0, nDeadPc = 0, nDeadEnemy = 0, nSkipMark = 0, nMark = 0;
  for (int cmb = 0; cmb < 11; cmb++)
   for (int ri = 0; ri < 4; ri++)
    for (int hp = 0; hp < 3; hp++)
     for (int hi = 0; hi < 2; hi++)
      for (int fi = 0; fi < 3; fi++) {
       uint8_t* r = s->ram;
       memcpy(r, base, 0x20000);
       int blk = 0x5E2D + cmb * 0x80;
       r[0xAF0A + cmb] = ROSTER[ri];
       r[0xAF12 + cmb] = HID[hi];
       r[blk + 0x03] = (uint8_t)HP[hp]; r[blk + 0x04] = (uint8_t)(HP[hp] >> 8);
       r[blk + 0x1D] = FLAG[fi];
       r[0xB03A + cmb] = FLAG[fi];
       r[0x0024] = 0x5A;                                         // poison: the living path zeroes it
       r[0xAEFF + cmb] = 0x5A;                                   // poison: the living path republishes it
       // C1/B3A0's own three bytes. $AE82 rides the FLAG index rather than costing an axis of its own:
       // the $FF row carries "already flagged", which is B3A3's `BNE ->B3B7` skip, and the other two
       // rows carry 0, so both arms of that branch are reached at every enemy seat.
       r[0xAE82 + cmb] = (uint8_t)((fi == 2) ? 0x01 : 0x00);
       r[0xAEB0 + cmb] = 0x5A; r[0xAEB2] = 0x5A;
       r[blk + 0x02] = 0x5A;                                     // B2D1's `AND #FE` target
       for (int k = 0x1E; k <= 0x21; k++) r[blk + k] = 0x5A;     // B2C3's four status bytes
       memcpy(work, r, 0x20000);

       int arm = CtBattleDeadFlagProbe(work, cmb);
       s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
       s->cpu->dp = 0x0000; s->cpu->db = 0x7E;   // DB: $5E4A/$AEFF/$B03A are all $7E
       s->cpu->a = 0; s->cpu->x = (uint16_t)(cmb * 0x80); s->cpu->y = (uint16_t)cmb;
       s->cpu->waiting = false; s->cpu->stopped = false;
       s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
       s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
       s->cpu->k = 0xC1; s->cpu->pc = 0xB279;
       int returned = (CtOracleRunToPC(s, 0xC1, 0xFFFE, 200000) >= 0);

       if (!returned) { lost++; continue; }
       if (arm == 0) nAbsent++; else if (arm == 1) nLiving++;
       else if (arm == 2) nDeadPc++;
       else { nDeadEnemy++; if (work[0xAEB2] == 0x5A) nSkipMark++; else nMark++; }
       // Every arm is compared over the same bytes. The PC tail ($FD:A849) writes $5E4F, $B18B and $AD89/$AD8A,
       // outside this window; $AEB0/$AEB2 staying poisoned shows that a PC never reaches C1/B3A0.
       int OUT[12] = { 0x0024, 0xAEFF + cmb, 0xB03A + cmb, blk + 0x1D, blk + 0x02,
                       blk + 0x1E, blk + 0x1F, blk + 0x20, blk + 0x21,
                       0xAEB0 + cmb, 0xAEB2, 0xAE82 + cmb };
       int diff = 0;
       for (int k = 0; k < 12; k++) if (work[OUT[k]] != r[OUT[k]]) diff = 1;
       if (!diff) ok++;
       else {
         bad++;
         if (shown < 6) { shown++;
           printf("  B279 mism cmb%d ros%02X hp%04X hid%02X flag%02X arm%d:",
                  cmb, ROSTER[ri], HP[hp], HID[hi], FLAG[fi], arm);
           for (int k = 0; k < 12; k++) if (work[OUT[k]] != r[OUT[k]])
             printf(" %04X C=%02X RO=%02X", OUT[k], work[OUT[k]], r[OUT[k]]);
           printf("\n"); }
       }
      }
  memcpy(s->ram, base, 0x20000);
  printf("sweepdeadflag: CtBattleDeadFlagProbe vs micro-executed C1/B279 -> %d/%d byte-exact "
         "(%d mismatch, %d lost) over $24, $AEFF, $B03A, the flag byte, $5E2F, the four status bytes "
         "and C1/B3A0's $AE82/$AEB0/$AEB2; arms: %d absent, %d living, %d dead/hidden PC, %d "
         "dead/hidden ENEMY -- %d of those WROTE the death mark and %d took B3A3's skip\n",
         ok, ok + bad, bad, lost, nAbsent, nLiving, nDeadPc, nDeadEnemy, nMark, nSkipMark);
  printf("sweepdeadflag: the PC death arm past the fork -- B2D9's `CPY #0003 / BCC ->B2E1` sends seats 0-2 "
         "into the $FD:A849 / C1/BC60 dispatch -- is --sweepdeadflagpc's (sweepdeadflagpc-b2e1-pc-arm); this "
         "sweep compares everything BEFORE that fork on those %d cases\n", nDeadPc);
  int armsOk = nAbsent && nLiving && nDeadPc && nDeadEnemy && nSkipMark && nMark;
  if (!armsOk) printf("sweepdeadflag: FAIL -- an arm was never reached (%d/%d/%d/%d/%d/%d)\n",
                      nAbsent, nLiving, nDeadPc, nDeadEnemy, nSkipMark, nMark);
  CtOracleDestroy(s); free(rom);
  return (bad || !armsOk) ? 1 : 0;
}
// --sweepdeadflagpc: C1/B279's PC arm past B2D9, micro-executed over all of WRAM except the stack page:
// B2E1-B30D (the command record's +1 bit 4 -> $B18B, C1/BC60; $06 = the record), B392-B39E (the fallen PC's
// gauge, $9F22 = $99DD = $AFAB = $B158) and the lifeline B30F-B373 (+22 bit 7; $AD89 = +39 * 5 via C1/C90B,
// $B1FD, C1/E89F's record, $B2C7/$B202, C1/EBF8's slot, $AE91-$AE94, $AECC, C1/AD09's mask) up to its
// `JSR C1/AC57`, where the port's host runs action 7A (battleLifelineStage). Axes per PC seat: $AF0A, curHP 0/1,
// +22 00/80, the record's +1 10/EF, +39 00/05/FF, $AD9B 00/01, $AECB 00/01. Outputs are poisoned.
static int runSweepDeadFlagPc(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000], base[0x20000];
  memcpy(base, s->ram, 0x20000);
  static const uint8_t ROSTER[2] = { 0x00, 0x03 };
  static const uint16_t HP[2]    = { 0x0000, 0x0001 };
  static const uint8_t LL[2]     = { 0x00, 0x80 };
  static const uint8_t REC[2]    = { 0x10, 0xEF };
  static const uint8_t MAG[3]    = { 0x00, 0x05, 0xFF };
  int ok = 0, bad = 0, lost = 0, shown = 0, nLiving = 0, nDead = 0, nLife = 0, nRec = 0;
  for (int cmb = 0; cmb < 3; cmb++)
   for (int ri = 0; ri < 2; ri++)
    for (int hp = 0; hp < 2; hp++)
     for (int li = 0; li < 2; li++)
      for (int rc = 0; rc < 2; rc++)
       for (int mg = 0; mg < 3; mg++)
        for (int ab = 0; ab < 2; ab++)
         for (int cb = 0; cb < 2; cb++) {
          uint8_t* r = s->ram;
          memcpy(r, base, 0x20000);
          int blk = 0x5E2D + cmb * 0x80, rec = 0x93EE + 7 * cmb;
          r[0xAF0A + cmb] = ROSTER[ri];
          r[blk + 0x03] = (uint8_t)HP[hp]; r[blk + 0x04] = 0;
          r[blk + 0x1D] = 0x80; r[0xB03A + cmb] = 0x81;
          r[blk + 0x22] = LL[li];
          r[rec + 1] = REC[rc];
          r[blk + 0x39] = MAG[mg];
          r[0xAD9B] = (uint8_t)ab; r[0xAECB] = (uint8_t)cb;
          r[0xB158 + cmb] = 0x48; r[0x9F22 + cmb] = r[0x99DD + cmb] = r[0xAFAB + cmb] = 0x5A;   // poisoned outputs
          r[0xB18B] = 0x5A; r[0x0006] = r[0x0007] = 0x5A; r[0xB1FD] = 0x5A; r[0xAD89] = r[0xAD8A] = 0x5A;
          r[0xB2C7] = 0x5A; r[0xB202] = r[0xB203] = 0x5A; r[0xAECC] = 0x5A;
          for (int k = 0; k < 7; k++) r[0xAE91 + k] = 0x5A;
          memcpy(work, r, 0x20000);
          int arm = CtBattleDeadFlagProbe(work, cmb);
          s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
          s->cpu->dp = 0x0000; s->cpu->db = 0x7E;
          s->cpu->a = 0; s->cpu->x = (uint16_t)(cmb * 0x80); s->cpu->y = (uint16_t)cmb;
          s->cpu->waiting = false; s->cpu->stopped = false;
          s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
          s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
          s->cpu->k = 0xC1; s->cpu->pc = 0xB279;
          // the lifeline arm stops at its JSR C1/AC57 (the action is the host's); every other arm at the RTS
          int stopPc = (arm == 4) ? 0xAC57 : 0xFFFE;
          if (CtOracleRunToPC(s, 0xC1, (uint16_t)stopPc, 400000) < 0) { lost++; continue; }
          if (arm == 1) nLiving++; else if (arm == 2) nDead++; else if (arm == 4) nLife++;
          if (!(REC[rc] & 0x10) || arm == 1) {} else nRec++;
          int diff = -1;
          for (int a = 0; a < 0x10000; a++) {
            if (a >= 0x0100 && a < 0x0200) continue;               // the stack page (PHX / PHY / the JSRs)
            if (work[a] != r[a]) { diff = a; break; }
          }
          if (diff < 0) ok++;
          else {
            bad++;
            if (shown < 8) { shown++;
              printf("  B2E1 mism cmb%d ros%02X hp%d ll%02X rec%02X mag%02X ad9b%d aecb%d arm%d: first $%04X C=%02X RO=%02X\n",
                     cmb, ROSTER[ri], HP[hp], LL[li], REC[rc], MAG[mg], ab, cb, arm, diff, work[diff], r[diff]); }
          }
         }
  memcpy(s->ram, base, 0x20000);
  printf("sweepdeadflagpc: C1/B279's PC arm vs micro-executed -> %d/%d byte-exact over all of WRAM but the stack page "
         "(%d mismatch, %d lost); arms: %d living, %d fallen (B392), %d lifeline (to C1/AC57); %d with the record's bit 4\n",
         ok, ok + bad, bad, lost, nLiving, nDead, nLife, nRec);
  int armsOk = nLiving && nDead && nLife && nRec;
  if (!armsOk) printf("sweepdeadflagpc: FAIL -- an arm was never reached (%d/%d/%d/%d)\n", nLiving, nDead, nLife, nRec);
  CtOracleDestroy(s); free(rom);
  return (bad || lost || !armsOk) ? 1 : 0;
}


// --sweepdraw: CtAnimDrawPass (C0/B271, the draw pass) micro-executed on a synthetic draw list.
// C0/B309's body is `JSR C0/B701 / BCC / RTS`: the carry is the draw gate. B701 refuses (SEC) only while
// ($1B00,X & 0x7F) < T with bit 7 clear, an object caught mid-staging. In a scenario every object reaches the
// draw pass fully staged ($1B00 = 0x80), so only seeded inputs reach the refusal arm.
// Compared: $016D/$016E, the six per-group OAM cursors ($0181-$018C high, $01DB-$01E0 main), the high-water
// marks $017B-$0180, C0/B788's $01C3-$01C6 and $01D9-$01DA, the arena owners $0BC0-$0BC7, each object's $1B00,
// and the emitter records in $7F:4B40 and $7F:4F00. Not compared: $01C9 and the OAM bytes $7E0700-$7E091F
// (stage 2, see --sweepstage2), except where nothing was drawn and any difference is the B2C4 hide tail's.
static int runSweepDraw(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  // Four objects: two chained in one bucket (so $0E81 is followed and $6D re-read after the JSR, as B2B2
  // does), one in a lower bucket and one in the first bucket visited, so the high-to-low order shows.
  static const int OB[4] = { 0x02, 0x04, 0x06, 0x08 };
  static const int BUCKET[4] = { 0x40, -1, 0x20, 0x7E };   // -1 = chained behind the previous object
  // The n selector: 0 = the refusal arm (not staged, bit 7 clear), 1 = reposition-emit, 2 = instantiate.
  // Interleaved patterns put a refusal between two draws, so a cursor advanced on a refusal shows in the
  // next object's placement.
  static const int NPAT[6][4] = { {0,0,0,0}, {1,1,1,1}, {2,2,2,2}, {0,1,0,2}, {1,0,2,0}, {2,0,1,1} };
  // Class 3 grades the 1/2/3/6 entry count: its draw arm C0/B5CB writes six high bytes and advances the main
  // cursor by $60. Its gate (C0/C73A) ignores $1B00, so the `n` selector is inert for it.
  static const int CLSPAT[5][4] = { {0,0,0,0}, {0,1,0,2}, {1,2,1,0}, {3,0,3,1}, {2,3,0,3} };
  static const int PRIOPAT[3][4] = { {0x00,0x00,0x00,0x00}, {0x00,0x04,0x08,0x0C}, {0x08,0x0C,0x00,0x04} };
  // The previous frame's high-water marks: equal to the init constants (the tail writes nothing), above
  // them (the tail blanks a range), and mixed.
  static const int MARKS[3][3] = { {0x0770,0x08A0,0x0710}, {0x0800,0x08F0,0x0760}, {0x0780,0x08A0,0x0730} };
  int ok = 0, bad = 0, shown = 0, lost = 0;
  int armSec = 0, armRep = 0, armInst = 0, oamCmp = 0;
  for (int np = 0; np < 6; np++)
   for (int cp = 0; cp < 5; cp++)
    for (int pp = 0; pp < 3; pp++)
     for (int mk = 0; mk < 3; mk++) {
      uint8_t* r = s->ram;
      for (int k = 0; k < 0x100; k++) r[0x0E00 + k] = 0x80;      // C0/B204's fill: every head/flag/link
      for (int i = 0; i < 4; i++) {
        int o = OB[i], cls = CLSPAT[cp][i], T = cls + 1;
        int n = NPAT[np][i] == 0 ? (T - 1) : NPAT[np][i] == 1 ? (0x80 | (T - 1)) : T;
        r[0x1201 + o] = (uint8_t)cls;
        r[0x1B00 + o] = (uint8_t)n;
        r[0x0F80 + o] = (uint8_t)PRIOPAT[pp][i];
        r[0x1700 + o] = (uint8_t)(i * 0x20); r[0x1701 + o] = 0x00;
        r[0x0A00 + o] = (uint8_t)(0x30 + i * 0x11); r[0x0A01 + o] = (uint8_t)(i & 1);
        r[0x0A80 + o] = (uint8_t)(0x20 + i * 0x40); r[0x0A81 + o] = (uint8_t)(i & 1);
        if (BUCKET[i] >= 0) r[0x0E00 + BUCKET[i]] = (uint8_t)o;
        else r[0x0E81 + OB[i - 1]] = (uint8_t)o;                 // chain behind the previous one
      }
      // Distinct junk in both emitter buffers (as in --sweepdrain): the reposition emitter reads the live
      // record and the instantiate one the staged record, and a shared value would hide a swap.
      for (int k = 0; k < 0x200; k++) { r[0x14802 + k] = (uint8_t)((k * 0x35) & 0xFF);
                                        r[0x14BC0 + k] = (uint8_t)((0xE3 - k * 0x17) & 0xFF); }
      for (int k = 0; k < 0x180; k++) r[0x14B40 + k] = (uint8_t)((0xE3 - k * 0x17) & 0xFF);
      for (int k = 0; k < 8; k++) r[0x14F00 + k] = (uint8_t)(0x5A ^ (k * 0x11));
      for (int k = 0; k < 16; k++) r[0x14F80 + k] = (uint8_t)(0x3C ^ (k * 0x11));   // class 3's 5th/6th
      for (int k = 0; k < 8; k++) r[0x0BC0 + k] = (uint8_t)((k & 1) ? 0x80 : OB[k >> 1]);
      static const int MADDR[3] = { 0x017B, 0x017D, 0x017F };
      for (int g = 0; g < 3; g++) { r[MADDR[g]] = (uint8_t)MARKS[mk][g];
                                    r[MADDR[g] + 1] = (uint8_t)(MARKS[mk][g] >> 8); }
      for (int k = 0; k < 0x220; k++) r[0x0700 + k] = (uint8_t)(k * 0x2B);   // OAM buffer: junk, so a
      r[0x016D] = 0; r[0x016E] = 0;                                          // hide write is visible
      memcpy(work, r, 0x20000);
      int unres = 0;
      int drawn = CtAnimDrawPass(work, &unres);
      for (int i = 0; i < 4; i++) {   // tally the arms so this sweep cannot go silently blind
        if (NPAT[np][i] == 0) armSec++; else if (NPAT[np][i] == 1) armRep++; else armInst++;
      }
      // Entry per C0/00D9 `REP #10` then the BRL: X/Y 16-bit, M 8-bit, DP = $0100, DB = $00.
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC0; s->cpu->pc = 0xB271;
      if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 400000) < 0) { lost++; continue; }
      int diff = 0;
      static const int CMP[][2] = { {0x016D,2}, {0x0181,12}, {0x017B,6}, {0x01C3,4}, {0x01D9,2},
                                    {0x01DB,6}, {0x0BC0,8} };
      for (int c = 0; c < (int)(sizeof CMP / sizeof CMP[0]); c++)
        for (int k = 0; k < CMP[c][1]; k++)
          if (work[CMP[c][0] + k] != r[CMP[c][0] + k]) diff = 1;
      for (int i = 0; i < 4; i++) if (work[0x1B00 + OB[i]] != r[0x1B00 + OB[i]]) diff = 1;
      // 0x1C0: a class-3 object at record base $60 runs 24 records, so its last one's +1 lands at $4CE1.
      for (int k = 0; k < 0x1C0; k++) if (work[0x14B40 + k] != r[0x14B40 + k]) diff = 1;
      for (int k = 0; k < 8; k++) if (work[0x14F00 + k] != r[0x14F00 + k]) diff = 1;
      for (int k = 0; k < 16; k++) if (work[0x14F80 + k] != r[0x14F80 + k]) diff = 1;
      // The hide tail, graded where nothing was drawn: stage 2 never ran, so the OAM region is the tail's alone.
      if (drawn == 0) { oamCmp++;
        for (int k = 0; k < 0x220; k++) if (work[0x0700 + k] != r[0x0700 + k]) diff = 1; }
      if (!diff) ok++;
      else {
        bad++;
        if (shown < 8) { shown++;
          printf("  B271 mism np%d cp%d pp%d mk%d drawn=%d unres=%d sec=%d:\n"
                 "        C  DB=%02X%02X DD=%02X%02X DF=%02X%02X 81=%02X%02X 85=%02X%02X 89=%02X%02X 7B=%02X%02X\n"
                 "        RO DB=%02X%02X DD=%02X%02X DF=%02X%02X 81=%02X%02X 85=%02X%02X 89=%02X%02X 7B=%02X%02X\n",
                 np, cp, pp, mk, drawn, unres, gCtDrawSkipped,
                 work[0x01DC],work[0x01DB], work[0x01DE],work[0x01DD], work[0x01E0],work[0x01DF],
                 work[0x0182],work[0x0181], work[0x0186],work[0x0185], work[0x018A],work[0x0189],
                 work[0x017C],work[0x017B],
                 r[0x01DC],r[0x01DB], r[0x01DE],r[0x01DD], r[0x01E0],r[0x01DF],
                 r[0x0182],r[0x0181], r[0x0186],r[0x0185], r[0x018A],r[0x0189],
                 r[0x017C],r[0x017B]); }
      }
     }
  printf("sweepdraw: CtAnimDrawPass vs micro-executed C0/B271 -> %d/%d byte-exact (%d mismatch, %d lost);"
         " gate arms seeded: %d refuse / %d reposition / %d instantiate; hide-tail OAM compared on %d case(s)\n",
         ok, ok + bad, bad, lost, armSec, armRep, armInst, oamCmp);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweepstage2: CtBuildFieldOAM (C0/B309's stage 2, the OAM byte emission) micro-executed through the real
// C0/B271 over a synthetic draw list; compares the OAM shadow ($7E0700-$08FF main, $7E0900-$091F high).
// Unlike --checkoam, which copies the oracle's live records (all class 0 in its scenario), this seeds the
// records with per-byte distinct junk and sweeps the class, so it grades the addressing: which piece lands at
// which OAM byte, which high byte at which slot, and how far each group's cursor moves.
// The port runs all the B701s (CtAnimDrawPass) and then all the copies; the ROM interleaves them per object.
// That is inert here: B701 writes only $7F:4BC0 + $1700,X and the high byte at $4F00/$4F01/$4B40 + $6D,
// windows disjoint for distinct $1700.
static int runSweepStage2(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);
  static uint8_t work[0x20000];
  static const int OB[3] = { 0x02, 0x04, 0x06 };
  static const int BUCKET[3] = { 0x40, -1, 0x20 };          // -1 = chained behind the previous object
  // Bases 0xC0 apart, so a class-3 record window (24 pieces * 8 bytes) cannot overlap the next object's, and
  // 0x20-aligned so the builder's live-sprite gate admits them.
  static const int BASE[3] = { 0x000, 0x0C0, 0x180 };
  // Not seeded: class 3, so `GRP[3] = 6` (24 pieces, B5AF `LDA #18`) is ungraded here. Seeding it gives
  // mismatches that come from this harness's release-then-copy order, not from the port:
  // disasm/notes/oam.md "--sweepstage2 and class 3".
  static const int CLSPAT[4][3] = { {0,0,0}, {1,1,1}, {2,2,2}, {0,2,1} };
  // The fourth row sets priority bit 1 in all three objects, so `$0F80 & 0x0C` is told from `& 0x0E`.
  static const int PRIOPAT[4][3] = { {0x00,0x00,0x00}, {0x00,0x04,0x08}, {0x0C,0x00,0x04},
                                     {0x02,0x06,0x0A} };
  // The staging counter picks B701's arm: reposition (bit7 set) leaves the record's +6/+7 as the seeded
  // junk, which is what makes a mis-addressed tile/attr byte visible; instantiate rewrites them from
  // the staged template, so both are swept.
  static const int NSEL[2] = { 1, 2 };
  int ok = 0, bad = 0, shown = 0, lost = 0, cmpBytes = 0, armRep = 0, armInst = 0;
  for (int cp = 0; cp < 4; cp++)
   for (int pp = 0; pp < 4; pp++)
    for (int ns = 0; ns < 2; ns++)
     for (int sh = 0; sh < 2; sh++) {
      uint8_t* r = s->ram;
      for (int k = 0; k < 0x100; k++) r[0x0E00 + k] = 0x80;      // C0/B204's fill
      for (int i = 0; i < 3; i++) {
        // T = the piece-group count, 1/2/3/6 (class 3 is six groups of four).
        static const int TCNT[4] = { 1, 2, 3, 6 };
        int o = OB[i], cls = CLSPAT[cp][i], T = TCNT[cls];
        r[0x1201 + o] = (uint8_t)cls;
        r[0x1B00 + o] = (uint8_t)(NSEL[ns] == 1 ? (0x80 | (T - 1)) : T);
        if (NSEL[ns] == 1) armRep++; else armInst++;
        r[0x0F80 + o] = (uint8_t)PRIOPAT[pp][i];
        r[0x1700 + o] = (uint8_t)BASE[i]; r[0x1701 + o] = (uint8_t)(BASE[i] >> 8);
        r[0x0A00 + o] = (uint8_t)(0x30 + i * 0x11); r[0x0A01 + o] = (uint8_t)(i & 1);
        r[0x0A80 + o] = (uint8_t)(0x20 + i * 0x50 + sh * 0x60); r[0x0A81 + o] = (uint8_t)(i & 1);
        if (BUCKET[i] >= 0) r[0x0E00 + BUCKET[i]] = (uint8_t)o;
        else r[0x0E81 + OB[i - 1]] = (uint8_t)o;
      }
      // Distinct junk in both record buffers: every byte of the window differs from its neighbours, so a copy
      // that reads +2 where it should read +6 cannot match.
      for (int k = 0; k < 0x280; k++) { r[0x14802 + k] = (uint8_t)((k * 0x35) & 0xFF);
                                        r[0x14BC0 + k] = (uint8_t)((0xE3 - k * 0x17) & 0xFF); }
      for (int k = 0; k < 0x180; k++) r[0x14B40 + k] = (uint8_t)((0xE3 - k * 0x17) & 0xFF);
      // $4F00..$4F8F: class 3's high-table destinations reach $4F80/$4F81 (C0/B5CB), not just $4F00.
      for (int k = 0; k < 0x90; k++) r[0x14F00 + k] = (uint8_t)(0x5A ^ (k * 0x11));
      for (int k = 0; k < 8; k++) r[0x0BC0 + k] = (uint8_t)((k & 1) ? 0x80 : OB[(k >> 1) % 3]);
      // High-water marks equal to the init constants, so C0/B2C4's hide tail writes nothing and every OAM
      // difference is stage 2's (--sweepdraw grades the tail).
      r[0x017B] = 0x70; r[0x017C] = 0x07; r[0x017D] = 0xA0; r[0x017E] = 0x08;
      r[0x017F] = 0x10; r[0x0180] = 0x07;
      for (int k = 0; k < 0x220; k++) r[0x0700 + k] = (uint8_t)(k * 0x2B);   // junk, so an unwritten
      r[0x016D] = 0; r[0x016E] = 0;                                          // byte still compares
      memcpy(work, r, 0x20000);
      CtAnimDrawPass(work, NULL);                       // the B701s: they fill the records stage 2 copies
      CtBuildFieldOAM(work, work + 0x0700, work + 0x0900, NULL, NULL);
      s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = false; s->cpu->d = false; s->cpu->i = true;
      s->cpu->dp = 0x0100; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
      s->cpu->waiting = false; s->cpu->stopped = false;
      s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
      s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;
      s->cpu->k = 0xC0; s->cpu->pc = 0xB271;
      if (CtOracleRunToPC(s, 0xC0, 0xFFFE, 400000) < 0) { lost++; continue; }
      int diff = 0, first = -1;
      for (int k = 0; k < 0x220; k++) {
        cmpBytes++;
        if (work[0x0700 + k] != r[0x0700 + k]) { diff = 1; if (first < 0) first = k; }
      }
      if (!diff) ok++;
      else {
        bad++;
        if (shown < 6) { shown++;
          printf("  B271/stage2 mism cp%d pp%d n%d sh%d: first at $%04X C=%02X RO=%02X\n",
                 cp, pp, NSEL[ns], sh, 0x0700 + first, work[0x0700 + first], r[0x0700 + first]); }
      }
     }
  printf("sweepstage2: CtBuildFieldOAM vs micro-executed C0/B309 stage 2 -> %d/%d byte-exact "
         "(%d mismatch, %d lost); %d OAM bytes compared, arms seeded: %d reposition / %d instantiate\n",
         ok, ok + bad, bad, lost, cmpBytes, armRep, armInst);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --sweepcollide: CtCollisionShapeDecode against the ROM's C0/9AD3, micro-executed on synthetic inputs (the
// walk-based --checkcollide reaches only the shapes in Crono's room). For each (shape, byte1, byte2, subX, subY)
// the inputs go into WRAM, the oracle's CPU runs 9AD3 (DP = $1D00, A/X 8-bit) to an RTS sentinel, and the
// outputs ($1D5E/$60/$6A/$6C/$6E/$6F and the conveyor's $1D30) are diffed against the port. All 64 shape ids
// are swept, slopes (2..0x17) and the conveyor (0x1E) included.
static int runSweepCollide(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(s);            // let the system init (ROM/WRAM mapped)
  static uint8_t work[0x20000];
  static const int OUT[7] = { 0x1D5E, 0x1D60, 0x1D6A, 0x1D6C, 0x1D6E, 0x1D6F, 0x1D30 };
  static const char* OUTN[7] = { "5E", "60", "6A", "6C", "6E", "6F", "30" };
  static const uint8_t B1[] = { 0x00, 0xFF, 0x44 };
  static const uint8_t B2[] = { 0x00, 0x3F, 0xFF, 0x1B };
  static const uint8_t SX[] = { 0x00, 0x08, 0x40, 0x7F, 0x80, 0xC0, 0xFF };
  static const uint8_t SY[] = { 0x00, 0x40, 0x80, 0xFF };
  int calls = 0, ok = 0, bad = 0, shown = 0, notret = 0;
  int shapeCalls[64], shapeBad[64];
  for (int i = 0; i < 64; i++) { shapeCalls[i] = 0; shapeBad[i] = 0; }
  for (int sh = 0; sh < 0x40; sh++)
    for (int i1 = 0; i1 < (int)(sizeof B1); i1++)
      for (int i2 = 0; i2 < (int)(sizeof B2); i2++)
        for (int ix = 0; ix < (int)(sizeof SX); ix++)
          for (int iy = 0; iy < (int)(sizeof SY); iy++) {
            uint8_t* r = s->ram;
            // --- inputs (DP $1D00) ---
            r[0x1D58] = (uint8_t)(sh << 2); r[0x1D5A] = B1[i1]; r[0x1D5C] = B2[i2];
            r[0x1D66] = SX[ix]; r[0x1D67] = 0; r[0x1D68] = SY[iy]; r[0x1D69] = 0;
            r[0x1D30] = SX[ix]; r[0x1D31] = 0;                 // $30 (only the conveyor shape touches it)
            // --- set up the 65816 micro-call ---
            s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
            s->cpu->dp = 0x1D00; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
            s->cpu->waiting = false; s->cpu->stopped = false;
            s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
            s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;   // RTS -> $C0:FFFE sentinel
            s->cpu->k = 0xC0; s->cpu->pc = 0x9AD3;
            int ops = CtOracleRunToPC(s, 0xC0, 0xFFFE, 4000);
            if (ops < 0) { notret++; continue; }
            calls++; shapeCalls[sh]++;
            // --- C port on the same inputs (rebuild from the post-call RAM; restore the $30 input) ---
            memcpy(work, s->ram, 0x20000);
            work[0x1D58] = (uint8_t)(sh << 2); work[0x1D5A] = B1[i1]; work[0x1D5C] = B2[i2];
            work[0x1D66] = SX[ix]; work[0x1D68] = SY[iy]; work[0x1D30] = SX[ix];
            CtCollisionShapeDecode(work);
            int mism = 0;
            for (int i = 0; i < 7; i++) if (work[OUT[i]] != s->ram[OUT[i]]) mism = 1;
            if (!mism) ok++;
            else {
              bad++; shapeBad[sh]++;
              if (shown < 16) {
                shown++;
                printf("  MISMATCH shape=%d b1=%02X b2=%02X $66=%02X $68=%02X:",
                       sh, B1[i1], B2[i2], SX[ix], SY[iy]);
                for (int i = 0; i < 7; i++)
                  if (work[OUT[i]] != s->ram[OUT[i]]) printf(" $%s C=%02X ora=%02X", OUTN[i], work[OUT[i]], s->ram[OUT[i]]);
                printf("\n");
              }
            }
          }
  printf("sweepcollide: CtCollisionShapeDecode vs micro-executed C0/9AD3 -> %d/%d byte-exact (%d mismatch, %d no-return)\n",
         ok, calls, bad, notret);
  int badShapes = 0; for (int i = 0; i < 64; i++) if (shapeBad[i]) badShapes++;
  printf("  shapes swept: 0..63 (slopes 2..23, one-way 24..30, conveyor 30); %d shape ids with any mismatch\n", badShapes);
  CtOracleDestroy(s); free(rom);
  return (bad || notret) ? 1 : 0;
}

// --sweepclamp: CtPlayerCollide (the C0/8A6D dispatch and its eight directional handlers) against the ROM,
// micro-executed over a grid of player positions x velocity vectors from a settled field scene (the walk-based
// --checkclamp reaches only what its trajectory hits). Each combo diffs the clamped velocity $1D2E-$1D31, the
// committed position ($1800,X/$1880,X via 9C5C), the plane $0155, the touch latch $01EB (9923) and the feeler
// scratch $1D62/$64/$66/$68. Counts are reported per arm, so an arm never reached is visible.
static int runSweepClamp(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle the scene
  static uint8_t base[0x20000], work[0x20000];
  memcpy(base, s->ram, 0x20000);
  int idx = base[0x0197];                                   // the player's actor slot ($0197)
  int px0 = base[0x1800 + idx] | (base[0x1801 + idx] << 8);
  int py0 = base[0x1880 + idx] | (base[0x1881 + idx] << 8);
  // Velocity values: both signs at three magnitudes + zero -> all 8 dispatch arms (and the 0,0 no-op).
  static const int VV[7] = { -0x7F, -0x10, -0x01, 0x00, 0x01, 0x10, 0x7F };
  static const char* ARMN[9] = { "none", "E", "W", "N", "S", "NE", "NW", "SE", "SW" };
  int armCalls[9], armOk[9];
  for (int i = 0; i < 9; i++) { armCalls[i] = 0; armOk[i] = 0; }
  int calls = 0, ok = 0, bad = 0, shown = 0, notret = 0;
  // 13x13 position grid on an 8 px step (a 96 px box around the spawn): open floor, walls, furniture and the
  // room's edges, so every handler meets walkable, z-solid and off-map probes.
  int carryOk[2] = { 0, 0 }, carryCalls[2] = { 0, 0 };
  for (int cf = 0; cf < 2; cf++)
   for (int gy = -6; gy <= 6; gy++)
    for (int gx = -6; gx <= 6; gx++)
      for (int iy = 0; iy < 7; iy++)
        for (int ix = 0; ix < 7; ix++) {
          int vx = VV[ix], vy = VV[iy];
          int arm = (vy == 0) ? (vx == 0 ? 0 : (vx < 0 ? 2 : 1))
                  : (vy < 0)  ? (vx == 0 ? 3 : (vx < 0 ? 6 : 5))
                              : (vx == 0 ? 4 : (vx < 0 ? 8 : 7));
          uint8_t* r = s->ram;
          memcpy(r, base, 0x20000);                          // pristine scene for every combo
          int px = (px0 + gx * 8) & 0xFFFF, py = (py0 + gy * 8) & 0xFFFF;
          r[0x1800 + idx] = (uint8_t)px; r[0x1801 + idx] = (uint8_t)(px >> 8);
          r[0x1880 + idx] = (uint8_t)py; r[0x1881 + idx] = (uint8_t)(py >> 8);
          r[0x1D2E] = (uint8_t)vx; r[0x1D2F] = (uint8_t)(vx < 0 ? 0xFF : 0x00);
          r[0x1D30] = (uint8_t)vy; r[0x1D31] = (uint8_t)(vy < 0 ? 0xFF : 0x00);
          memcpy(work, r, 0x20000);                          // the C port runs on the same pre-state
          s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;
          s->cpu->dp = 0x1D00; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
          // The arithmetic flags are an input too: pin them (the previous combo's values made the sweep
          // non-deterministic), and sweep the carry explicitly so an entry-carry dependency shows as a split.
          s->cpu->c = (cf != 0); s->cpu->n = false; s->cpu->v = false; s->cpu->z = false;
          s->cpu->waiting = false; s->cpu->stopped = false;
          s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
          s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF;   // RTS -> $C0:FFFE sentinel
          s->cpu->k = 0xC0; s->cpu->pc = 0x8A6D;
          // Run to the sentinel with interrupts suppressed. LakeSnes advances the PPU through the CPU's memory
          // accesses, so an NMI could fire mid-routine (depending on the phase the previous combo left) and run
          // the ROM's frame handler over WRAM ($01EB, for one).
          int ops = -1;
          for (int guard = 40000; guard > 0; guard--) {
            if (s->cpu->k == 0xC0 && s->cpu->pc == 0xFFFE) { ops = 40000 - guard; break; }
            s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = false;
            CtOracleStep(s);
          }
          if (ops < 0) { notret++; continue; }
          CtPlayerCollide(work);
          calls++; armCalls[arm]++;
          int OUT[13] = { 0x1D2E, 0x1D2F, 0x1D30, 0x1D31, 0x0155, 0x01EB,
                          0x1800 + idx, 0x1801 + idx, 0x1880 + idx, 0x1881 + idx,
                          0x1D66, 0x1D67, 0x1D68 };
          static const char* OUTN[13] = { "2E", "2F", "30", "31", "0155", "01EB",
                                          "pxL", "pxH", "pyL", "pyH", "66", "67", "68" };
          carryCalls[cf]++;
          int mism = 0;
          for (int i = 0; i < 13; i++) if (work[OUT[i]] != s->ram[OUT[i]]) mism = 1;
          if (!mism) { ok++; armOk[arm]++; carryOk[cf]++; }
          else {
            bad++;
            if (shown < 16) {
              shown++;
              printf("  MISMATCH arm=%s pos=(%04X,%04X) v=(%+d,%+d):", ARMN[arm], px, py, vx, vy);
              for (int i = 0; i < 13; i++)
                if (work[OUT[i]] != s->ram[OUT[i]])
                  printf(" $%s C=%02X ora=%02X", OUTN[i], work[OUT[i]], s->ram[OUT[i]]);
              printf("\n");
            }
          }
        }
  printf("sweepclamp: CtPlayerCollide vs micro-executed C0/8A6D -> %d/%d byte-exact (%d mismatch, %d no-return)\n",
         ok, calls, bad, notret);
  printf("  per arm:");
  for (int i = 1; i < 9; i++) printf(" %s %d/%d", ARMN[i], armOk[i], armCalls[i]);
  printf(" | entry carry clc %d/%d sec %d/%d", carryOk[0], carryCalls[0], carryOk[1], carryCalls[1]);
  printf(" (velocity+position+plane+touch-latch+feelers compared)\n");
  CtOracleDestroy(s); free(rom);
  return (bad || notret) ? 1 : 0;
}

// --watchcollide: Drive Crono to his room, hold each direction, and (a) tally per opcode which collision
// routines execute, (b) sample the gate $0120 and velocity/plane at each player-controller entry (C0/881E).
// Shows whether free-roam walking runs the 8A6D/9C5C tile-collision path and how the oracle stops at a wall
// (disasm/notes/collision.md).
static int runWatchCollide(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle into the room
  static const struct { int pc; const char* n; } W[] = {                                // collision PCs (bank C0)
    { 0x881E, "ctrl" }, { 0x88EE, "dpad" }, { 0x8A6D, "alt8A6D" }, { 0x8AB5, "E" }, { 0x8BC4, "W" },
    { 0x8BF9, "N" }, { 0x8D11, "S" }, { 0x8E21, "NE" }, { 0x8EF1, "NW" }, { 0x8FC1, "SW" }, { 0x909C, "SE" },
    { 0x9C5C, "commit" }, { 0x9AA1, "prop" }, { 0x9AD3, "shape" }, { 0x9C37, "zgate" }, { 0x99DE, "clamp99DE" },
    { 0x91AC, "accel" },
  };
  int NW = (int)(sizeof(W) / sizeof(W[0]));
  static const struct { uint16_t b; const char* n; } D[4] = { { 0x10, "Up" }, { 0x20, "Down" }, { 0x40, "Left" }, { 0x80, "Right" } };
  const int idx = 2;                                  // Crono (the lead)
  printf("watchcollide: per-direction collision-routine hits + $0120 gate + wall-stop, in Crono's room:\n");
  for (int d = 0; d < 4; d++) {
    int cnt[32]; for (int i = 0; i < NW; i++) cnt[i] = 0;
    s->input1->currentState = D[d].b;
    int sx = s->ram[0x1800 + idx] | (s->ram[0x1801 + idx] << 8);
    int sy = s->ram[0x1880 + idx] | (s->ram[0x1881 + idx] << 8);
    int frames = 0, gate = -1, vx = 0, vy = 0;
    long budget = 4000000L;
    while (frames < 90 && budget-- > 0) {
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
      if (k == 0xC0) for (int i = 0; i < NW; i++) if (pc == W[i].pc) cnt[i]++;
      if (k == 0xC0 && pc == 0x881E) {                // a player-controller frame boundary
        frames++; gate = s->ram[0x0120]; vx = (int8_t)s->ram[0x1D2E]; vy = (int8_t)s->ram[0x1D30];
      }
      CtOracleStep(s);
    }
    int ex = s->ram[0x1800 + idx] | (s->ram[0x1801 + idx] << 8);
    int ey = s->ram[0x1880 + idx] | (s->ram[0x1881 + idx] << 8);
    printf(" -- hold %-5s pos (%d,%d)->(%d,%d) d=(%+d,%+d) %-7s  $0120=%02X $0155=%02X accVel=(%+d,%+d)\n",
           D[d].n, sx, sy, ex, ey, ex - sx, ey - sy, (ex == sx && ey == sy) ? "BLOCKED" : "moved",
           gate & 0xFF, s->ram[0x0155], vx, vy);
    printf("    hits:");
    for (int i = 0; i < NW; i++) if (cnt[i]) printf(" %s=%d", W[i].n, cnt[i]);
    printf("\n");
    for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // release + settle
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --checkctrl: the full player controller CtPlayerControl (C0/881E: seed, d-pad dispatch, 8A6D tile clamp,
// 9175 edge clamp), checked in situ. The control-enable gate $011F can flip mid-frame, which a post-frame
// snapshot (--playerframe) misses, so this hooks the oracle at 881E entry (joypad read, gates and seed at their
// real values), runs CtPlayerControl on that snapshot, steps the oracle to 881E's RTS and diffs $1D32/$1D33.
static int runCheckCtrl(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static uint8_t work[0x20000];
  static const uint16_t dirs[] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x50, 0x60, 0xA0, 0x00, 0x30, 0xC0 };
  int NH = (int)(sizeof(dirs) / sizeof(dirs[0]));
  int hits = 0, ok = 0, bad = 0, shown = 0, lost = 0;
  long budget = 60000000L;
  for (int f = 0; f < 400 && budget > 0; f++) {
    s->input1->currentState = dirs[(f / 18) % NH];
    long g = 200000;                                       // run to the next 881E entry (this frame)
    while (--g > 0 && !(s->cpu->k == 0xC0 && s->cpu->pc == 0x881E)) { CtOracleStep(s); budget--; }
    if (g <= 0) { lost++; continue; }
    uint8_t* r = s->ram;
    uint16_t sp = s->cpu->sp;
    uint16_t ra = (uint16_t)((r[sp + 1] | (r[sp + 2] << 8)) + 1);   // 881E return addr
    memcpy(work, r, 0x20000);
    CtPlayerControl(work);
    long g2 = 200000;                                      // run the oracle through 881E to its RTS
    while (--g2 > 0 && !(s->cpu->k == 0xC0 && s->cpu->pc == ra)) { CtOracleStep(s); budget--; }
    if (g2 <= 0) { lost++; continue; }
    hits++;
    if (work[0x1D32] == r[0x1D32] && work[0x1D33] == r[0x1D33]) ok++;
    else { bad++; if (shown < 14) { shown++; printf("  CTRL mism f%d $F9=%02X: C vel=%02X/%02X oracle=%02X/%02X ($011F=%02X $1D2A=%02X/%02X)\n",
      f, r[0x00F9], work[0x1D32], work[0x1D33], r[0x1D32], r[0x1D33], r[0x011F], r[0x1D2A], r[0x1D2B]); } }
  }
  printf("checkctrl: CtPlayerControl (881E: dispatch+8A6D+9175) vs oracle -> %d/%d velocity byte-exact (%d lost)\n",
         ok, hits, lost);
  CtOracleDestroy(s); free(rom);
  return (hits && ok != hits) ? 1 : 0;
}

// --tracemove: dump the oracle's per-frame player (idx 2) movement chain across the --playerframe d-pad sweep,
// for the velocity-ramp / startup-stall residual on a fresh press: pos $1800/$1880, applied vel $1900/$1980,
// seed $1D2A/$1D2B, accum $1D2E/$1D30, vel $1D32/$1D33 and the gate flags. Window: the Left->Right change (~f72).
static int runTraceMove(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  const int idx = 2;
  static const uint16_t dirs[] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x50, 0x60, 0xA0, 0x00 };
  int NH = (int)(sizeof(dirs) / sizeof(dirs[0]));
  int prevPx = s->ram[0x1800 + idx] | (s->ram[0x1801 + idx] << 8);
  int prevPy = s->ram[0x1880 + idx] | (s->ram[0x1881 + idx] << 8);
  printf("tracemove: oracle idx02 chain across the d-pad sweep (frames 68-100):\n");
  printf("  f   h F9 | pos        dpos | vel32/33 | face1600 int2C/2D 0162 011F 0138\n");
  for (int f = 0; f < 110; f++) {
    uint16_t h = dirs[(f / 24) % NH];
    s->input1->currentState = h;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    int px = r[0x1800 + idx] | (r[0x1801 + idx] << 8), py = r[0x1880 + idx] | (r[0x1881 + idx] << 8);
    if (f >= 68 && f <= 100)
      printf("  %3d %02X %02X | %04X,%04X %+3d,%+3d | %02X/%02X    | %02X       %02X/%02X    %02X   %02X   %02X\n",
             f, h, r[0x00F9], px, py, px - prevPx, py - prevPy, r[0x1D32], r[0x1D33],
             r[0x1600 + idx], r[0x1D2C], r[0x1D2D], r[0x0162], r[0x011F], r[0x0138]);
    prevPx = px; prevPy = py;
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --playerframe: the player mover end to end. The port keeps the lead's (idx 02) position across frames and
// runs the per-frame tick (CtPlayerControl -> 9E29 apply, $1900/$1980 <- $1D32/$1D33 -> AAFD integrate),
// taking the velocity-control inputs ($F9/$F8, the seed $1D2A/$1D2B, the edge bounds) from the oracle, and
// diffs position and applied velocity over a held-d-pad sweep.
static int runPlayerFrame(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle into Crono's room
  static uint8_t cram[0x20000];
  const int idx = 2;                                  // Crono (the lead) in his room
  int px = s->ram[0x1800 + idx] | (s->ram[0x1801 + idx] << 8);   // C-maintained position
  int py = s->ram[0x1880 + idx] | (s->ram[0x1881 + idx] << 8);
  // 881E reads the control gates at frame start; they can flip mid-frame (e.g. $011F 0->1), so a post-frame
  // snapshot is one frame late. Feed CtPlayerControl the previous frame's gates.
  uint8_t pg11F = s->ram[0x011F], pg162 = s->ram[0x0162], pg138 = s->ram[0x0138];
  static const uint16_t dirs[] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x50, 0x60, 0xA0, 0x00 };
  int NH = (int)(sizeof(dirs) / sizeof(dirs[0]));
  // The port owns the velocity and the ticket: copying $1900/$1980 from the oracle every frame would make any
  // frame the port fails to write them compare equal.
  uint8_t ownVX = s->ram[0x1900 + idx], ownVY = s->ram[0x1980 + idx], ownTick = s->ram[0x1A01 + idx];
  int okPos = 0, badPos = 0, okVel = 0, badVel = 0, shown = 0;
  for (int f = 0; f < 270; f++) {
    uint16_t h = dirs[(f / 24) % NH];
    s->input1->currentState = h;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    uint8_t svVX = ownVX, svVY = ownVY, svT = ownTick;
    memcpy(cram, s->ram, 0x20000);                    // copy-stub this-frame inputs ($F9/$F8, seed $1D2A/$1D2B, bounds)
    cram[0x1800 + idx] = (uint8_t)px; cram[0x1801 + idx] = (uint8_t)(px >> 8);   // restore my position
    cram[0x1880 + idx] = (uint8_t)py; cram[0x1881 + idx] = (uint8_t)(py >> 8);
    cram[0x1900 + idx] = svVX; cram[0x1980 + idx] = svVY; cram[0x1A01 + idx] = svT;   // ...and my velocity
    cram[0x011F] = pg11F; cram[0x0162] = pg162; cram[0x0138] = pg138;   // start-of-frame gates (881E timing)
    pg11F = r[0x011F]; pg162 = r[0x0162]; pg138 = r[0x0138];            // this frame becomes "prev" for the next
    CtPlayerControl(cram);                            // C0/881E: -> velocity $1D32/$1D33
    // C0/3002 (ops 0xAF/0xB0) is an event-VM handler: it runs only when C0/59D9 qualifies the object and the
    // script IP sits on that opcode. The op arms $1A01 itself, so the integrate below is ticket-gated like C0/AAFD.
    if (ctSchedQualifies(cram, idx)) CtFieldRunner(cram, rom, len, idx);
    if (cram[0x1A01 + idx]) {
      cram[0x1A01 + idx]--;
      px = (px + (int8_t)cram[0x1900 + idx]) & 0xFFFF;
      py = (py + (int8_t)cram[0x1980 + idx]) & 0xFFFF;
    }
    ownVX = cram[0x1900 + idx]; ownVY = cram[0x1980 + idx]; ownTick = cram[0x1A01 + idx];
    int opx = r[0x1800 + idx] | (r[0x1801 + idx] << 8), opy = r[0x1880 + idx] | (r[0x1881 + idx] << 8);
    if (px == opx && py == opy) okPos++;
    else { badPos++; if (shown < 16) { shown++; printf("  f%3d h=%02X pos port=(%04X,%04X) oracle=(%04X,%04X) vel=(%d,%d) $F9=%02X\n", f, h, px, py, opx, opy, (int8_t)cram[0x1900 + idx], (int8_t)cram[0x1980 + idx], r[0x00F9]); } }
    // Print each velocity mismatch, so the frames behind the score can be named.
    if (cram[0x1900 + idx] == r[0x1900 + idx] && cram[0x1980 + idx] == r[0x1980 + idx]) okVel++;
    else { badVel++; printf("  f%3d h=%02X VEL port=(%02X,%02X) oracle=(%02X,%02X) tick=%02X/%02X ip=%04X op=%02X $F9=%02X $011F=%02X\n",
             f, h, cram[0x1900 + idx], cram[0x1980 + idx], r[0x1900 + idx], r[0x1980 + idx],
             cram[0x1A01 + idx], r[0x1A01 + idx], cram[0x1180 + idx] | (cram[0x1181 + idx] << 8),
             cram[0x12001 + (cram[0x1180 + idx] | (cram[0x1181 + idx] << 8))], r[0x00F9], r[0x011F]); }
  }
  printf("playerframe: idx02 END-TO-END over 270 frames -> position %d/%d, applied-velocity %d/%d byte-exact\n",
         okPos, okPos + badPos, okVel, okVel + badVel);
  CtOracleDestroy(s); free(rom);
  return (badPos || badVel) ? 1 : 0;
}

// --stairtest: inject a captured WRAM (snes9x_extract.py from a scene-13-at-the-stairs state, e.g.
// build/ow_wram.bin), hold a direction, and each frame micro-execute the real C0/881E (d-pad -> 8A6D slope
// collision -> 9175) on the live WRAM; diff the post-collision velocity against CtPlayerControl. The trajectory
// follows the oracle's velocity. Finds where the port blocks on a slope that the game climbs.
static int runStairTest(const char* romPath, const char* wramPath) {
  int len = 0, wlen = 0;
  uint8_t* rom = CtReadFile(romPath, &len); if (!rom) { printf("FAIL: ROM\n"); return 2; }
  uint8_t* wram = CtReadFile(wramPath, &wlen);
  if (!wram || wlen < 0x20000) { printf("FAIL: wram '%s' (need 128KB)\n", wramPath); free(rom); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL); if (!s) { printf("FAIL: oracle\n"); free(rom); free(wram); return 3; }
  memcpy(s->ram, wram, 0x20000);                            // inject the captured WRAM
  uint8_t* r = s->ram;
  int idx = r[0x0197];
  static uint8_t snap[0x20000];
  // CT_STAIRDIR, CT_RUN, CT_STAIRFRAMES: see docs/DEBUG_SURFACE.md (default: hold Right, 50 frames).
  const char* sdEnv = getenv("CT_STAIRDIR");
  int stairNib = sdEnv ? (int)strtol(sdEnv, NULL, 16) : 1;
  int stairRun = getenv("CT_RUN") != NULL;
  int stairFrames = getenv("CT_STAIRFRAMES") ? atoi(getenv("CT_STAIRFRAMES")) : 50;
  printf("stairtest: idx=%d start tile(%d,%d) plane=%d -- hold dpad=%X%s, micro-exec C0/881E vs C port:\n",
         idx, (r[0x1800 + idx] | (r[0x1801 + idx] << 8)) >> 8,
         (r[0x1880 + idx] | (r[0x1881 + idx] << 8)) >> 8, r[0x0155],
         stairNib, stairRun ? " RUN" : "");
  printf("  f | px,py     t(x,y) pl | oracle 8A6D vel | port 8A6D vel | newPlane\n");
  int div = -1;
  for (int f = 0; f < stairFrames; f++) {
    int px = r[0x1800 + idx] | (r[0x1801 + idx] << 8), py = r[0x1880 + idx] | (r[0x1881 + idx] << 8);
    int plane = r[0x0155];
    // Seed the accumulator as C0/88EE does for this direction (momentum $1D2A/$2B = 0, as C0/88E5 copies in):
    // CtPlayerDpadIntent is that dispatch (pinned by playermove-input-velocity). Zero first, then apply the nibble.
    r[0x1D2C] = 0; r[0x1D2D] = 0; r[0x1D2E] = 0; r[0x1D2F] = 0; r[0x1D30] = 0; r[0x1D31] = 0;
    CtPlayerDpadIntent(r, (uint8_t)stairNib, stairRun);
    memcpy(snap, r, 0x20000);                               // C port of 8A6D on the same accumulator
    CtPlayerCollide(snap);
    int pVx = (int8_t)snap[0x1D2E], pVy = (int8_t)snap[0x1D30], pPl = snap[0x0155];
    s->cpu->e = false; s->cpu->mf = true; s->cpu->xf = true; s->cpu->d = false; s->cpu->i = true;  // 8A6D: 8-bit A+index
    s->cpu->dp = 0x1D00; s->cpu->db = 0x00; s->cpu->a = 0; s->cpu->x = 0; s->cpu->y = 0;
    s->cpu->waiting = false; s->cpu->stopped = false;
    s->cpu->nmiWanted = s->cpu->irqWanted = s->cpu->intWanted = s->cpu->resetWanted = false;
    s->cpu->sp = 0x01FD; r[0x01FE] = 0xFD; r[0x01FF] = 0xFF; // RTS -> $C0:FFFE sentinel
    s->cpu->k = 0xC0; s->cpu->pc = 0x8A6D;
    int ops = CtOracleRunToPC(s, 0xC0, 0xFFFE, 40000);
    int oVx = (int8_t)r[0x1D2E], oVy = (int8_t)r[0x1D30], oPl = r[0x0155];
    int diff = (oVx != pVx || oVy != pVy || oPl != pPl);
    if (diff && div < 0) div = f;
    printf("  f%2d %04X,%04X t(%2d,%2d) %d | o(%+d,%+d) pl%d | p(%+d,%+d) pl%d %s%s\n",
           f, px, py, px >> 8, py >> 8, plane, oVx, oVy, oPl, pVx, pVy, pPl,
           diff ? "<-- DIVERGE" : "", ops < 0 ? " [no-ret]" : "");
    px = (px + oVx) & 0xFFFF; py = (py + oVy) & 0xFFFF;     // integrate by the oracle's result
    r[0x1800 + idx] = (uint8_t)px; r[0x1801 + idx] = (uint8_t)(px >> 8);
    r[0x1880 + idx] = (uint8_t)py; r[0x1881 + idx] = (uint8_t)(py >> 8);
  }
  printf("stairtest: first velocity divergence at frame %d\n", div);
  CtOracleDestroy(s); free(rom); free(wram);
  return (div < 0) ? 0 : 1;  /* -1 = clean */
}

// --playermove: the input -> velocity half of CtPlayerControl (C0/881E: d-pad dispatch -> intent $1D2C/$1D2D
// and accumulator $1D2E/$1D30 -> velocity $1D32/$1D33 with the edge clamp). Each frame: snapshot the pre-frame
// WRAM, set a swept d-pad word, run the oracle, then run CtPlayerControl on the snapshot with the oracle's
// dispatch input ($F9/$F8) and gate flags, and diff the intent/accumulator/velocity bytes.
static int runPlayerMove(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  for (int f = 0; f < 180; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // settle into Crono's room
  static uint8_t snap[0x20000];
  static const uint16_t dirs[] = { 0x10, 0x20, 0x40, 0x80, 0x90, 0x50, 0x60, 0xA0, 0x00 };  // U,D,L,R,U+R,U+L,D+L,D+R,none
  int NH = (int)(sizeof(dirs) / sizeof(dirs[0]));
  // The four fields CtPlayerControl owns. $1D2E/$1D30 are not among them: they are the camera request
  // (disasm/notes/movement_pinned_open.md sec. 1), rewritten after C0/9175 by C0/99DE (STZ $2E at 99ED/99FD,
  // STZ $30 at 9A0E/9A1C) and C0/91AC (STA $2E), where the ported controller stops. They are printed below as
  // an informational row.
  static const struct { int a; const char* n; } F[4] = {
    { 0x1D2C, "intX$2C" }, { 0x1D2D, "intY$2D" }, { 0x1D32, "velX$32" }, { 0x1D33, "velY$33" } };
  int ok[4] = { 0 }, bad[4] = { 0 }, shown = 0, camOk[2] = { 0, 0 };
  int pg162 = s->ram[0x0162], pg11F = s->ram[0x011F], pg138 = s->ram[0x0138];   // start-of-frame gates
  for (int f = 0; f < 270; f++) {
    uint16_t h = dirs[(f / 24) % NH];              // hold each direction 24 frames (realistic, vs a per-frame torture test)
    memcpy(snap, s->ram, 0x20000);                 // pre-frame (= the oracle's pre-881E state)
    s->input1->currentState = h;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    snap[0x00F9] = r[0x00F9]; snap[0x00F8] = r[0x00F8];          // feed this-frame's dispatch input
    // ...but the previous frame's gate flags: C0/881E samples $0162/$011F/$0138 at frame start, and a gate
    // can flip mid-frame ($011F 0->1 as control is handed back), as in runPlayerFrame.
    snap[0x0162] = (uint8_t)pg162; snap[0x011F] = (uint8_t)pg11F; snap[0x0138] = (uint8_t)pg138;
    pg162 = r[0x0162]; pg11F = r[0x011F]; pg138 = r[0x0138];     // this frame becomes "prev" for the next
    CtPlayerControl(snap);
    if (snap[0x1D2E] == r[0x1D2E]) camOk[0]++;
    if (snap[0x1D30] == r[0x1D30]) camOk[1]++;
    for (int i = 0; i < 4; i++) {
      if (snap[F[i].a] == r[F[i].a]) ok[i]++;
      else { bad[i]++; if (shown < 16) { shown++; printf("  f%3d h=%02X %s: port=%02X oracle=%02X  ($F9=%02X $F8=%02X)\n", f, h, F[i].n, snap[F[i].a], r[F[i].a], r[0x00F9], r[0x00F8]); } }
    }
  }
  printf("playermove: CtPlayerControl (input->velocity) vs oracle over 270 frames, per field:\n");
  printf("  intX$2C %d/%d  intY$2D %d/%d  velX$32 %d/%d  velY$33 %d/%d\n",
         ok[0], ok[0]+bad[0], ok[1], ok[1]+bad[1], ok[2], ok[2]+bad[2], ok[3], ok[3]+bad[3]);
  printf("  (informational, NOT player state -- $1D2E/$1D30 are the CAMERA REQUEST, written after "
         "C0/9175 by 99DE/91AC: camReqX$2E %d/270  camReqY$30 %d/270)\n", camOk[0], camOk[1]);
  CtOracleDestroy(s); free(rom);
  return (bad[0]+bad[1]+bad[2]+bad[3]) ? 1 : 0;
}

// --checkdir: the direction chain of the scripted "move toward target" command 0xA0. For each actor on opcode
// 0xA0, read its target from the event script, compute the heading $EE = CtMoveDirAngle(target - pos), and
// check the persistent velocity $1900/$1980 == speed * trig($EE).
static int runCheckDir(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 240, found = 0, ok = 0, clipped = 0, badAngle = 0, shown = 0;
  const uint8_t* F8 = rom + 0xF800;
  int pDx[0x80], pDy[0x80], pHave[0x80], pVx[0x80], pVy[0x80];   // previous frame's (dx,dy) + velocity
  int lDx[0x80], lDy[0x80], lV[0x80];                            // (dx,dy) latched at the last step-issue
  for (int i = 0; i < 0x80; i++) { pHave[i] = 0; lV[i] = 0; }
  static const uint16_t dirs[4] = { 0x10, 0x80, 0x20, 0x40 };  // Up, Right, Down, Left
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = dirs[(f / 12) % 4];          // cycle directions -> frequent step re-issues
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    for (int idx = 0; idx < 0x80; idx += 2) {
      int ip = r[0x1180 + idx] | (r[0x1181 + idx] << 8);   // per-actor event-script IP
      int oa = 0x12001 + ip;                               // $7F2001 + IP (opcode address)
      if (oa + 2 >= 0x20000 || r[oa] != 0xA0) { pHave[idx] = 0; continue; }  // only the move-toward-target cmd
      int dx = (int8_t)(r[oa + 1] - r[0x1801 + idx]);      // tgtX - curX (high bytes), this frame
      int dy = (int8_t)(r[oa + 2] - r[0x1881 + idx]);      // tgtY - curY
      int sp = r[0x1A00 + idx];
      int vx = (int8_t)r[0x1900 + idx], vy = (int8_t)r[0x1980 + idx];
      // The velocity is recomputed only on a step issue ($1A01 reaching 0), from the position at frame start
      // (the previous frame's dx,dy); latch that, then every moving frame's velocity must equal $EE(latched).
      if (pHave[idx] && (vx != pVx[idx] || vy != pVy[idx])) { lDx[idx] = pDx[idx]; lDy[idx] = pDy[idx]; lV[idx] = 1; }
      if (lV[idx] && sp != 0 && (vx != 0 || vy != 0)) {
        // C0/ABA2 reads its four inputs from WRAM and subtracts them unsigned; this check latches signed
        // deltas, so both sides are biased by $80 (tgt < cur unsigned iff the delta is negative, for every
        // delta in [-128,127]), in a scratch image so the oracle's RAM is not touched.
        static uint8_t hstage[0x20000];
        hstage[0x01F0] = 0x80; hstage[0x01F1] = 0x80;
        hstage[0x01F2] = (uint8_t)(0x80 + lDx[idx]);
        hstage[0x01F3] = (uint8_t)(0x80 + lDy[idx]);
        int ee = CtMoveDirAngle(hstage, rom);
        int evx = ctSignedMulShift(sp, (int8_t)F8[(ee + 0x40) & 0xFF]);   // expected X vel (cos)
        int evy = ctSignedMulShift(sp, (int8_t)F8[ee]);                   // expected Y vel (sin)
        found++;
        if (evx == vx && evy == vy) ok++;
        else if (evx == vx || evy == vy || vx == 0 || vy == 0) clipped++; // collision clipped a component
        else { badAngle++; if (shown < 6) { shown++; printf("  idx %02X ld(%d,%d) ee=%02X exp(%d,%d) got(%d,%d)\n",
          idx, lDx[idx], lDy[idx], ee, evx, evy, vx, vy); } }
      }
      pDx[idx] = dx; pDy[idx] = dy; pVx[idx] = vx; pVy[idx] = vy; pHave[idx] = 1;
    }
  }
  printf("checkdir: %d 0xA0-move samples -> %d exact (target->angle->velocity), %d collision-clipped, %d angle-mismatch\n",
         found, ok, clipped, badAngle);
  CtOracleDestroy(s); free(rom);
  return badAngle ? 1 : 0;
}

// --checkvel: the velocity handler (C0/AD02..ADF2): $1900 (X) = speed($1A00) * $F800[dir+0x40] >> 8, $1980 (Y)
// = speed * $F800[dir] >> 8 ($F800 = a signed sin/cos table). The per-actor direction is unknown, so each
// moving actor's (velX, velY) must equal the handler's output for some direction 0-255.
static int runCheckVel(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 180, chk = 0, onCircle = 0, off = 0, offZeroed = 0, shown = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 0x10) ? 0x10 : 0x20;  // walk up/down to keep moving
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    const uint8_t* F = rom + 0xF800;                     // the sin/cos table is in ROM at $C0:F800
    for (int idx = 0; idx < 0x80; idx += 2) {
      int speed = r[0x1A00 + idx];
      int vx = (int8_t)r[0x1900 + idx], vy = (int8_t)r[0x1980 + idx];
      if (speed == 0 || (vx == 0 && vy == 0)) continue;  // not moving this frame
      int found = 0;
      for (int d = 0; d < 256; d++) {
        // the HW multiply is unsigned (magnitude then sign), so truncate the magnitude toward 0
        int tx = (int8_t)F[(d + 0x40) & 0xFF], ty = (int8_t)F[d];
        int cvx = (speed * (tx < 0 ? -tx : tx)) >> 8; if (tx < 0) cvx = -cvx;
        int cvy = (speed * (ty < 0 ? -ty : ty)) >> 8; if (ty < 0) cvy = -cvy;
        if ((int8_t)cvx == vx && (int8_t)cvy == vy) { found = 1; break; }
      }
      chk++;
      if (found) onCircle++;
      else { off++; if (vx == 0 || vy == 0) offZeroed++;   // a zeroed component = collision clipped it
             if (shown < 6) { shown++; printf("  idx %02X speed=%d vx=%d vy=%d : no matching dir\n", idx, speed, vx, vy); } }
    }
  }
  printf("checkvel: %d moving-actor samples -> %d on the speed*trig circle, %d off (%d of those have a zeroed component = collision-clipped)\n", chk, onCircle, off, offZeroed);
  CtOracleDestroy(s); free(rom);
  return (off - offZeroed) ? 1 : 0;  /* collision-clipped zeros are expected; unclipped offs fail */
}

// --checkmove: the actor movement integration (C0/AB06..AB44): while $1A01[idx] != 0, each frame adds the
// velocity to the position ($1800 += sext($1900), $1880 += sext($1980)) and decrements $1A01. Checked by
// predicting frame N+1's position from frame N's.
static int runCheckMove(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 240, chk = 0, badX = 0, badY = 0, stepBound = 0, shown = 0, have = 0;
  static int pX[0x80], pY[0x80], pVX[0x80], pVY[0x80], pCnt[0x80];
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = 0x10;                      // hold Up (keeps Crono moving)
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    if (have) {
      for (int idx = 0; idx < 0x80; idx += 2) {
        if (pCnt[idx] == 0) continue;                    // was not moving into this frame
        // a clean counter decrement means the same move step continued (constant velocity); a
        // reload means the input handler issued a new step (its velocity/counter is its own layer)
        if (r[0x1A01 + idx] != ((pCnt[idx] - 1) & 0xFF)) { stepBound++; continue; }
        int curX = r[0x1800 + idx] | (r[0x1801 + idx] << 8);
        int curY = r[0x1880 + idx] | (r[0x1881 + idx] << 8);
        int predX = (pX[idx] + (int8_t)pVX[idx]) & 0xFFFF;
        int predY = (pY[idx] + (int8_t)pVY[idx]) & 0xFFFF;
        chk++;
        if (predX != curX) { badX++; if (shown < 6) { shown++; printf("  idx %02X X: pred=%d cur=%d (prev=%d vel=%d cnt=%d)\n", idx, predX, curX, pX[idx], (int8_t)pVX[idx], pCnt[idx]); } }
        if (predY != curY) badY++;
      }
    }
    for (int idx = 0; idx < 0x80; idx += 2) {
      pX[idx] = r[0x1800 + idx] | (r[0x1801 + idx] << 8);
      pY[idx] = r[0x1880 + idx] | (r[0x1881 + idx] << 8);
      pVX[idx] = r[0x1900 + idx]; pVY[idx] = r[0x1980 + idx]; pCnt[idx] = r[0x1A01 + idx];
    }
    have = 1;
  }
  printf("checkmove: %d same-step frames -> X mismatches=%d Y=%d (%d step-boundary frames skipped = input-handler layer)\n", chk, badX, badY, stepBound);
  CtOracleDestroy(s); free(rom);
  return (badX || badY) ? 1 : 0;
}

// --checkdecode: the OBJ-assembly decoder (C0/CC22..CD2C). The frame's per-tile X/Y offsets ($7F4802 template)
// come from ROM at $D3 = bank $1300[idx] : ($1380[idx] + frame($0F01[idx]) * 40); each 40-byte frame record
// holds the four tiles' offsets at +0x20 (X0,Y0,X1,Y1,...). Compares the decoded $7F4802 with the oracle's.
static int runCheckDecode(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 120, checked = 0, badX = 0, badY = 0, badTile = 0, badAttr = 0, attrChk = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 8) ? 0x20 : 0;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    for (int Y = 0x7E; Y >= 0; Y -= 2) {                 // the live sprites (the $0E00/$0E81 chains)
      int obj = r[0x0E00 + Y];
      if (obj & 0x80) continue;
      for (;; obj = r[0x0E81 + obj]) {
        if (obj & 0x80) break;
        int idx = obj;
        int base = r[0x1700 + idx] | (r[0x1700 + idx + 1] << 8);
        if ((base & 0x1F) || base + 0x20 > 0x540) continue;
        CtObjTile asm4[4];
        CtDecodeSpriteAssembly(r, rom, len, idx, asm4);  // the production port (src/oam.c)
        for (int t = 0; t < 4; t++) {
          int o = 0x14802 + base + t * 8, ot = 0x14806 + base + t * 8;   // $7F4802 / $7F4806 templates
          int yb = (uint8_t)asm4[t].yoff;
          checked++;
          if ((asm4[t].xoff & 0xFFFF) != (r[o] | (r[o + 1] << 8))) badX++;
          if (yb != r[o + 2]) badY++;
          if (asm4[t].tile != r[ot]) badTile++;
          // 0x10 = the position-based OBJ-priority bit (prio 2->3), added later by the C0/9B4D stage
          if (yb < 0xE8) { attrChk++; if ((asm4[t].attr & ~0x10) != (r[ot + 1] & ~0x10)) badAttr++; }
        }
      }
    }
  }
  printf("checkdecode: %d offsets over %d frames -> X mism=%d Y mism=%d | tile mism=%d/%d | attr mism=%d/%d (on-screen)\n",
         checked, frames, badX, badY, badTile, checked, badAttr, attrChk);
  CtOracleDestroy(s); free(rom);
  return (badX || badY || badTile || badAttr) ? 1 : 0;
}

// --movetest: after the input script reaches gameplay, press each direction and report the change in the
// lead's world position ($1800/$1880). All zero means the script left a locked (cutscene/dialogue) state.
static int runMoveTest(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  const uint8_t* r = s->ram;
  // try to clear the intro cutscene/dialogue: mash A, probing for player control each round
  int dirs[4] = { 0x10, 0x20, 0x40, 0x80 }; const char* nm[4] = { "Up", "Down", "Left", "Right" };
  for (int k = 0; k < 200; k++) {
    for (int i = 0; i < 6; i++) { s->input1->currentState = 0x100; CtOracleRunFrame(s); }   // A
    for (int i = 0; i < 14; i++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
    if ((k % 20) == 19) {                              // probe: does Right move Crono?
      int x0 = r[0x1810] | (r[0x1811] << 8), y0 = r[0x1890] | (r[0x1891] << 8);
      for (int i = 0; i < 16; i++) { s->input1->currentState = 0x80; CtOracleRunFrame(s); }
      s->input1->currentState = 0;
      int x1 = r[0x1810] | (r[0x1811] << 8), y1 = r[0x1890] | (r[0x1891] << 8);
      printf("  k=%d: Right16 dX=%d dY=%d world=%d,%d\n", k, x1 - x0, y1 - y0, x1, y1);
      if (x1 != x0) { printf("  -> PLAYER CONTROL reached at k=%d\n", k); break; }
    }
  }
  printf("  (final movement test)\n");
  for (int d = 0; d < 4; d++) {
    int x0 = r[0x1810] | (r[0x1811] << 8), y0 = r[0x1890] | (r[0x1891] << 8);
    for (int i = 0; i < 40; i++) { s->input1->currentState = dirs[d]; CtOracleRunFrame(s); }
    s->input1->currentState = 0; for (int i = 0; i < 4; i++) CtOracleRunFrame(s);
    int x1 = r[0x1810] | (r[0x1811] << 8), y1 = r[0x1890] | (r[0x1891] << 8);
    printf("  hold %-5s 40f -> Crono(0x10) dX=%d dY=%d  (now world %d,%d)\n", nm[d], x1 - x0, y1 - y0, x1, y1);
  }
  // does the OBJ-assembly $7F4Bxx reload while Crono walks? (the template-loader question)
  static uint8_t snap[0x640];
  for (int j = 0; j < 0x640; j++) snap[j] = s->ram[0x14BC0 + j];
  int cx0 = r[0x1810] | (r[0x1811] << 8);
  for (int i = 0; i < 64; i++) { s->input1->currentState = (cx0 > 5600) ? 0x40 : 0x80; CtOracleRunFrame(s); }  // walk
  s->input1->currentState = 0;
  int chg = 0, first = -1;
  for (int j = 0; j < 0x640; j++) if (s->ram[0x14BC0 + j] != snap[j]) { chg++; if (first < 0) first = j; }
  printf("  $7F4Bxx (OBJ assembly) changed over 64 walk frames: %d bytes%s\n",
         chg, first < 0 ? "" : (chg ? "" : ""));
  if (first >= 0) printf("    first change @ $7F%04X\n", 0x4BC0 + first);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --checkxform: the actor -> screen transform (C0/AB45..ABA1): $0A00 (X) / $0A80 (Y) = (world $1800/$1880 >> 4)
// - camera, with cameraX = ($1D0A << 3) + ($1D87 & 7) and cameraY = ($1D0E << 3) + ($1D89 & 7). Stateless.
static int runCheckXform(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 180, checked = 0, badX = 0, badY = 0, shown = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 8) ? 0x20 : 0;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    for (int Y = 0x7E; Y >= 0; Y -= 2) {                 // iterate the live sprites (the $0E00/$0E81 chains)
      int obj = r[0x0E00 + Y];
      if (obj & 0x80) continue;
      for (;; obj = r[0x0E81 + obj]) {
        if (obj & 0x80) break;
        int idx = obj, myX, myY;
        CtActorScreenCoords(r, idx, &myX, &myY);          // the production port (src/oam.c)
        int oraX = (r[0x0A00 + idx] | (r[0x0A01 + idx] << 8)) & 0x1FF;
        int oraY = (r[0x0A80 + idx] | (r[0x0A81 + idx] << 8)) & 0x1FF;
        checked++;
        if (myX != oraX) { badX++; if (shown < 6) { shown++; printf("  idx %02X X: mine=%d ora=%d\n", idx, myX, oraX); } }
        if (myY != oraY) badY++;
      }
    }
  }
  printf("checkxform: %d coords compared over %d frames -> X mismatches=%d Y mismatches=%d\n", checked, frames, badX, badY);
  CtOracleDestroy(s); free(rom);
  return (badX || badY) ? 1 : 0;
}

// --checksort: can the Y-bucket sprite list ($0E00 heads, $0E81 chains) be rebuilt from scratch each frame?
// Rebuilds it from the active sprites ($1B80 != 0), inserting at the bucket head (C0/A9CD), and compares with
// the oracle's $0E00/$0E81. Zero mismatches means a stateless port works; otherwise the order is history-dependent.
static int runCheckSort(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 180, badHead = 0, badNext = 0, frbad = 0, ins = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 8) ? 0x20 : 0;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    uint8_t e00[0x100], e81[0x100], e80[0x100], e01[0x100];
    for (int i = 0; i < 0x100; i++) { e00[i] = 0x80; e81[i] = 0x80; e80[i] = 0x80; e01[i] = 0x80; }
    for (int idx = 0; idx < 0x100; idx += 2) {          // insert active sprites at the bucket head
      if (!(r[0x1B80 + idx])) continue;
      int bucket = (r[0x0A80 + idx] >> 1) & 0xFE;        // sprite Y low byte -> bucket
      int head = e00[bucket];
      if (head & 0x80) { e00[bucket] = (uint8_t)idx; e80[idx] = 0x80; e81[idx] = 0x80; }
      else { e80[head] = (uint8_t)idx; e81[idx] = (uint8_t)head; e00[bucket] = (uint8_t)idx; }
      e01[idx] = 0; ins++;
    }
    int fb = 0;
    for (int b = 0; b < 0x80; b++) if (e00[b] != r[0x0E00 + b]) { badHead++; fb++; }
    for (int idx = 0; idx < 0x100; idx += 2) if (r[0x1B80 + idx] && e81[idx] != r[0x0E81 + idx]) { badNext++; fb++; }
    if (fb) frbad++;
  }
  printf("checksort: %d inserts over %d frames -> head mismatches=%d next mismatches=%d (%d frames differ)\n",
         ins, frames, badHead, badNext, frbad);
  CtOracleDestroy(s); free(rom);
  return (badHead || badNext) ? 1 : 0;
}

// The port's per-frame field render (zelda3 model) for --verifyframe: copy the not-yet-ported upstream WRAM
// from the oracle into g_ram, then run the ported field-sprite path (draw pass, priority, stage-2 copy) over it.
// g_vfEmitted counts the objects C0/B701's emit ran on; --verifyframe asserts it, since the copied WRAM already
// holds the oracle's records and dropping the emit would not change the OAM.
static long g_vfEmitted;
static int  g_vfOurLinked;   // objects our legs linked when VERIFYFRAME_OURLIST is set
// The same for the priority injection: pieces written, and a mask of the sprite classes seen (which shows
// the 8- and 12-piece arms unexercised on this scenario).
static long g_vfPieces; static int g_vfClsMask; static int g_vfDrawnCls;
static void CtPortRunFrame(const Snes* oracle, const uint8_t* rom, int romLen) {
  static uint8_t cTplAttr[0x80][24];           // the port's per-tile OBJ priority, cached at decode time
                                               // (24: class 3 is six groups of four, C0/B5AF)
  static int prev0F[0x80], inited = 0;
  if (!inited) { for (int i = 0; i < 0x80; i++) prev0F[i] = -1; inited = 1; }
  CtPortCopyWramFromOracle(oracle);            // stub: pull the upstream WRAM (movement/anim/sort/...) into g_ram
  // VERIFYFRAME_OURLIST=1: discard the oracle's draw list and rebuild it with the port's own legs in C0/A810's
  // loop order (A82D `JSR C0/A88D / BCC` gate, A838's AB45 screen position, A83B's A9CD link; skipping $1100
  // bit 7 and class 7), so the OAM compare runs over our selection and bucket order. --vmdiff cannot host
  // this: its memory model drops $7F:0400+, where the staged OAM records live.
  // disasm/notes/frame_wiring.md sec. 4.
  if (getenv("VERIFYFRAME_OURLIST")) {
    int nobj = g_ram[0x12000];
    for (int b = 0; b < 0x100; b += 2) g_ram[0x0E00 + b] = 0x80;
    for (int o = 0; o < nobj; o++) g_ram[0x0E01 + o * 2] = 0x80;
    for (int o = 0; o < nobj; o++) {
      uint8_t cls = g_ram[0x1100 + o * 2];
      if ((cls & 0x80) || cls == 7) continue;
      g_ram[0x016D] = (uint8_t)(o * 2);
      if (!CtObjActiveGate(g_ram, o * 2)) continue;
      CtObjScreenPos(g_ram, o * 2);
      CtObjListLink(g_ram, o * 2);
      g_vfOurLinked++;
    }
  }

  // ---- C0/B271's per-object release + emit ----
  // The copied WRAM holds the oracle's records, so a bare stage-2 copy would write back the oracle's own OAM.
  // CtAnimDrawPass runs first: B701's reposition arm recomputes each piece's placed X (`xd + $0A00`) and
  // clamped Y into the record's +0/+1. disasm/notes/frame_wiring.md "The last copy-stub in the OAM path".
  g_vfEmitted += CtAnimDrawPass(g_ram, NULL);
  g_vfDrawnCls |= gCtDrawClsMask;   // the classes the draw list held, the only ones any compare sees
  // The OBJ priority, produced by the port: kept per tile (the decode caches it on each $0F01 change with the
  // then-$0C00, and it persists between changes) and written into the OAM assembly source before the build.
  // It runs after the emit: B701's instantiate arm rewrites the record's +6/+7 from the staged template and
  // would clobber it. (Here every object arrives with $1B00 = 0x80 and takes the reposition arm.)
  // The per-tile Y offset is read where C0/CAD9's ported frame half staged it ($7F:4800 + $1700,X + e*8, +4;
  // --checkdecode compares that byte), so no record geometry is re-derived here: the piece count is
  // $1201,X & 3 (disasm/notes/frame_wiring.md "The last copy-stub in the OAM path").
  static const int GRP[4] = { 1, 2, 3, 6 };     // groups of four per class -- B341/B3FB/B4D4/B5CB
  for (int idx = 0; idx < 0x80; idx += 2) {
    int cls = g_ram[0x1201 + idx] & 3;
    int np = 4 * GRP[cls];                      // 4 / 8 / 12 / 24 pieces; class 3's arm C0/B5AF copies
                                                //   24 records (`LDA #18`)
    int base = g_ram[0x1700 + idx] | (g_ram[0x1701 + idx] << 8);
    if ((base & 0x1F) || base + 0x20 * GRP[cls] > 0x540) continue;    // the record window scales too
    int f01 = g_ram[0x0F01 + idx];
    if (f01 == 0xFF) continue;                 // inactive sprite
    if (prev0F[idx] == -1)                      // bootstrap from the template on first sighting
      for (int t = 0; t < np; t++) cTplAttr[idx][t] = g_ram[0x14BC7 + base + t * 8];
    else if (f01 != prev0F[idx]) {              // $0F01 changed -> re-cache the per-tile priority
      for (int t = 0; t < np; t++) {            // $0C00 if tile Y-offset < 0xE8 (bottom half) else $0C01 (top half)
        int yoff = g_ram[0x14804 + base + t * 8];        // the staged Y offset ($7F:4800 + base + e*8, +4)
        cTplAttr[idx][t] = (uint8_t)((g_ram[0x0F81 + idx] | g_ram[0x0D01 + idx]) | ((yoff < 0xE8) ? g_ram[0x0C00 + idx] : g_ram[0x0C01 + idx]));
      }
    }
    prev0F[idx] = f01;
    g_vfPieces += np; g_vfClsMask |= 1 << cls;
    for (int t = 0; t < np; t++) g_ram[0x14BC7 + base + t * 8] = cTplAttr[idx][t];  // C-produced priority -> OAM source
  }
  CtBuildFieldOAM(g_ram, g_ram + 0x0700, g_ram + 0x0900, NULL, NULL);   // C0/B309 stage 2, the real one
}

// --verifyframe: run the oracle, run CtPortRunFrame into g_ram, and compare the OAM region with the oracle's.
// Attr-only 0x10 differences (the $0C00 position-priority timing) are counted separately.
static int runVerifyFrame(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 180, other = 0, attr10 = 0, badHigh = 0, badframes = 0, shown = 0;
  g_vfEmitted = 0; g_vfPieces = 0; g_vfClsMask = 0; g_vfDrawnCls = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 8) ? 0x20 : 0;
    CtOracleRunFrame(s);                       // world (1): the oracle runs the real ROM
    CtPortRunFrame(s, rom, len);               // world (2): the C port reimplements the frame into g_ram
    int fb = 0;
    for (int b = 0x0700; b < 0x0900; b++) if (g_ram[b] != s->ram[b]) {   // main OAM
      if ((b & 3) == 3 && ((g_ram[b] ^ s->ram[b]) == 0x10)) attr10++;     // the $0C00 priority-timing bit
      else { other++; fb++; if (shown < 6) { shown++; printf("  $%04X (b%%4=%d): port=%02X oracle=%02X\n", b, b & 3, g_ram[b], s->ram[b]); } }
    }
    for (int b = 0x0900; b < 0x0920; b++) if (g_ram[b] != s->ram[b]) { badHigh++; fb++; }   // high OAM
    if (fb) badframes++;
  }
  printf("verifyframe: C-port frame OAM (g_ram) vs oracle over %d frames -> %d NON-attr mismatches, %d high, %d attr-0x10 (priority-timing); %d frames differ; C0/B701 emit ran on %ld objects; priority injected on %ld pieces of classes 0x%X, DRAWN classes 0x%X; ourList linked %d\n",
         frames, other, badHigh, attr10, badframes, g_vfEmitted, g_vfPieces, g_vfClsMask, g_vfDrawnCls, g_vfOurLinked, g_vfOurLinked);
  CtOracleDestroy(s); free(rom);
  return (other || badHigh) ? 1 : 0;  /* attr-0x10 residual is expected timing, not a fail */
}

static int runCheckOAM(const char* romPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }
  int frames = 180, bad = 0, checked = 0, badframes = 0, shown = 0, totMy = 0, totOra = 0;
  for (int f = 0; f < frames; f++) {
    s->input1->currentState = (f & 8) ? 0x20 : 0;
    CtOracleRunFrame(s);
    const uint8_t* r = s->ram;
    uint8_t myMain[512] = { 0 }, myHigh[32] = { 0 }, wMain[512] = { 0 }, wHigh[32] = { 0 };
    CtBuildFieldOAM(r, myMain, myHigh, wMain, wHigh);   // the production port (src/oam.c)
    int fbad = 0;
    for (int b = 0; b < 512; b++) if (wMain[b]) { checked++; totMy++; if (myMain[b] != r[0x0700 + b]) { bad++; fbad++; } }
    for (int b = 0; b < 32; b++) if (wHigh[b]) { checked++; if (myHigh[b] != r[0x0900 + b]) { bad++; fbad++; } }
    for (int sp = 0; sp < 128; sp++) if (r[0x0700 + sp * 4 + 1] < 0xE0) totOra++;  // oracle visible OAM sprites
    if (fbad) badframes++;
    if (fbad && shown < 4) { shown++;
      for (int b = 0; b < 512; b++) if (wMain[b] && myMain[b] != r[0x0700 + b]) {
        printf("  frame %d main[$%03X]: mine=%02X oracle=%02X\n", f, 0x700 + b, myMain[b], r[0x0700 + b]); break; }
    }
  }
  printf("checkoam: %d bytes compared over %d frames -> %d mismatches in %d frames; coverage: built %d main OAM bytes vs %d oracle visible sprites\n",
         checked, frames, bad, badframes, totMy, totOra * 4);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --dumpoam: run N frames (optionally mashing), then dump the oracle's OAM in SNES layout (128 sprites x
// {X,Y,tile,attr} = 512 bytes, then the 32-byte high table) and the full WRAM to <out>.wram.
static int runDumpOam(const char* romPath, int frames, int mash, int script, const char* outPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (script && HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }  // drive to gameplay
  for (int f = 0; f < frames; f++) {
    if (script) s->input1->currentState = (f & 8) ? 0x20 : 0;   // walk (Down) so the OAM rebuilds
    else if (mash) { int ph = (f / 8) % 4; s->input1->currentState = ph == 0 ? 0x08 : ph == 1 ? 0x100 : ph == 2 ? 0x20 : 0; }
    CtOracleRunFrame(s);
  }
  uint8_t oam[544];
  for (int w = 0; w < 256; w++) { oam[w * 2] = s->ppu->oam[w] & 0xff; oam[w * 2 + 1] = (uint8_t)(s->ppu->oam[w] >> 8); }
  memcpy(oam + 512, s->ppu->highOam, 32);
  int vis = 0; for (int i = 0; i < 128; i++) if (oam[i * 4 + 1] < 0xE0) vis++;   // Y on-screen-ish
  if (outPath) {
    FILE* fp = fopen(outPath, "wb"); if (fp) { fwrite(oam, 544, 1, fp); fclose(fp); }
    char wpath[600]; snprintf(wpath, sizeof wpath, "%s.wram", outPath);
    FILE* wf = fopen(wpath, "wb"); if (wf) { fwrite(s->ram, CT_WRAM_SIZE, 1, wf); fclose(wf); }
  }
  printf("dumpoam after %d frames%s: %d sprites with Y<0xE0 -> %s (+ .wram)\n",
         frames, mash ? " mashing" : "", vis, outPath ? outPath : "(none)");
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --findoam: mash to a field, log the CPU writes, and report which PCs write the watch region (default the
// shadow OAM buffer $7E0700-$7E091F), i.e. the OAM-build routines.
static int runFindOam(const char* romPath, int frames, int mash, int script, uint32_t watchAddr, uint32_t watchLen) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (script && HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }  // drive to gameplay
  else for (int f = 0; f < frames; f++) {
    if (mash) { int ph = (f / 8) % 4; s->input1->currentState = ph == 0 ? 0x08 : ph == 1 ? 0x100 : ph == 2 ? 0x20 : 0; }
    CtOracleRunFrame(s);
  }
  CtOracleInstallWriteHook(s);
  CtWriteLogStart();
  for (int f = 0; f < 240; f++) {                   // log ~240 frames, walking all directions + A,
    int ph = (f / 16) % 6;                          // to force sprite motion / a scene transition
    s->input1->currentState = ph == 0 ? 0x20 : ph == 1 ? 0x80 : ph == 2 ? 0x10 : ph == 3 ? 0x40 : ph == 4 ? 0x100 : 0;
    CtOracleRunFrame(s);
  }
  CtWriteLogStop();
  const CtWrite* w = CtWriteLogData(); int n = CtWriteLogCount();
  struct { uint8_t bank; uint16_t pc; int count; } pcs[128]; int npc = 0, total = 0;
  for (int i = 0; i < n; i++) {
    // Map each write to its effective WRAM address: $7E/$7F direct, or the low-WRAM mirror
    // ($0000-$1FFF in banks $00-$3F / $80-$BF maps to $7E0000). Then filter to the watch range.
    uint32_t bk = w[i].adr >> 16, off = w[i].adr & 0xFFFF, wram = 0xFFFFFFFFu;
    if (bk == 0x7E) wram = 0x7E0000 + off;
    else if (bk == 0x7F) wram = 0x7F0000 + off;
    else if ((bk <= 0x3F || (bk >= 0x80 && bk <= 0xBF)) && off < 0x2000) wram = 0x7E0000 + off;
    if (wram < watchAddr || wram >= watchAddr + watchLen) continue;
    total++;
    int j = 0; for (; j < npc; j++) if (pcs[j].bank == w[i].bank && pcs[j].pc == w[i].pc) break;
    if (j < npc) pcs[j].count++;
    else if (npc < 128) { pcs[npc].bank = w[i].bank; pcs[npc].pc = w[i].pc; pcs[npc].count = 1; npc++; }
  }
  printf("findwrites $%06X+$%X (after %d frames%s): %d writes over 240 frames, %d to the region from %d PCs:\n",
         watchAddr, watchLen, frames, mash ? " mashing" : "", n, total, npc);
  for (int j = 0; j < npc; j++) printf("  writer PC %02X/%04X : %d writes\n", pcs[j].bank, pcs[j].pc, pcs[j].count);
  // OAM DMA source: track the DMA channel regs, and on each $420B (MDMAEN) trigger report any
  // enabled channel whose B-bus = $04 (OAMDATA). Catches the NMI's OAM DMA even when static.
  uint8_t bbad[8] = {0}, a1b[8] = {0}; uint16_t a1t[8] = {0};
  int rep = 0;
  for (int i = 0; i < n && rep < 8; i++) {
    uint32_t a = w[i].adr & 0xFFFF;
    if (a >= 0x4300 && a <= 0x437F) {
      int ch = (a >> 4) & 7, reg = a & 0xF;
      if (reg == 1) bbad[ch] = w[i].val;
      else if (reg == 2) a1t[ch] = (a1t[ch] & 0xFF00) | w[i].val;
      else if (reg == 3) a1t[ch] = (uint16_t)((a1t[ch] & 0x00FF) | (w[i].val << 8));
      else if (reg == 4) a1b[ch] = w[i].val;
    } else if (a == 0x420B && w[i].val) {
      for (int ch = 0; ch < 8; ch++)
        if ((w[i].val & (1 << ch)) && bbad[ch] == 0x04) {
          printf("  OAM DMA: ch%d B=$2104 source=$%02X%04X (set up at PC %02X/%04X)\n", ch, a1b[ch], a1t[ch], w[i].bank, w[i].pc);
          rep++;
        }
    }
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --savestate: run N frames (optionally mashing to start and advance a new game), then save the oracle's full
// state (LakeSnes snes_handleState) to a resumable savestate file.
static int runSaveState(const char* romPath, int frames, int mash, const char* outPath) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < frames; f++) {
    if (mash) { int ph = (f / 8) % 4; s->input1->currentState = ph == 0 ? 0x08 : ph == 1 ? 0x100 : ph == 2 ? 0x20 : 0; }  // Start/A/Down (serial-order bits)
    CtOracleRunFrame(s);
  }
  StateHandler* sh = sh_init(true, NULL, 0);
  snes_handleState(s, sh);
  if (CtLakeStateSavePath(outPath, sh->data, sh->offset) != 0) {
    printf("FAIL: cannot write savestate '%s'\n", outPath);
    sh_free(sh); CtOracleDestroy(s); free(rom);
    return 5;
  }
  const uint8_t* g = s->ram + 0x10000; int nset = 0; for (int i = 0; i < 0x200; i++) if (g[i]) nset++;
  printf("saved %d-byte CTLS savestate (payload %d) after %d frames%s (%d flag bytes set) -> %s\n",
         sh->offset + CT_LAKE_HDR_SIZE, sh->offset, frames, mash ? " mashing" : "", nset, outPath);
  sh_free(sh); CtOracleDestroy(s); free(rom);
  return 0;
}

// --loadstate: load a savestate into the oracle and dump its global story flags ($7F0000).
static int runLoadState(const char* romPath, const char* statePath, const char* flagsOut) {
  int len = 0, slen = 0, fmt = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  uint8_t* sdata = NULL;
  if (CtLakeStateLoadPath(statePath, &sdata, &slen, &fmt) != 0) {
    printf("FAIL: cannot load savestate '%s'\n", statePath); free(rom); return 2;
  }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); free(sdata); return 3; }
  StateHandler* sh = sh_init(false, sdata, slen);
  snes_handleState(s, sh);                            // restore the saved state
  sh_free(sh);
  const uint8_t* g = s->ram + 0x10000; int nset = 0; for (int i = 0; i < 0x200; i++) if (g[i]) nset++;
  if (flagsOut) { FILE* fp = fopen(flagsOut, "wb"); if (fp) { fwrite(g, 0x200, 1, fp); fclose(fp); } }
  printf("loaded savestate '%s' (%s, payload %d B): %d flag bytes set%s%s\n",
         statePath, fmt == CT_LAKE_FMT_WRAPPED ? "CTLS" : "legacy", slen, nset,
         flagsOut ? " -> " : "", flagsOut ? flagsOut : "");
  CtOracleDestroy(s); free(rom); free(sdata);
  return 0;
}

// One pass of the lead-slot search: hold bPlus then bMinus and score each actor table offset ($1800/$1880 + off,
// even offsets, 64 objects) whose position on axis `tbl` follows the d-pad.
static int ctLeadPass(Snes* s, int tbl, uint16_t bPlus, uint16_t bMinus) {
  const uint8_t* r = s->ram;
  int v0[64], v1[64];
  for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // release + settle
  for (int i = 0; i < 64; i++) v0[i] = r[tbl + i * 2] | (r[tbl + 1 + i * 2] << 8);
  for (int f = 0; f < 40; f++) { s->input1->currentState = bPlus; CtOracleRunFrame(s); }
  for (int i = 0; i < 64; i++) v1[i] = r[tbl + i * 2] | (r[tbl + 1 + i * 2] << 8);
  for (int f = 0; f < 24; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // release + settle
  for (int f = 0; f < 40; f++) { s->input1->currentState = bMinus; CtOracleRunFrame(s); }
  // A wall can block either direction flush, so accept a slot that responds with the right sign in at least
  // one phase and never moves against the held button; score = total response.
  int best = -1, bestScore = 0;
  for (int i = 0; i < 64; i++) {
    int v2 = r[tbl + i * 2] | (r[tbl + 1 + i * 2] << 8);
    int dA = v1[i] - v0[i], dB = v2 - v1[i];
    int okA = dA > 64, okB = dB < -64;
    int badA = dA < -16, badB = dB > 16;          // moved against the held button: not the player
    if ((okA || okB) && !badA && !badB) {
      int score = (dA > 0 ? dA : -dA) + (dB > 0 ? dB : -dB);
      if (score > bestScore) { bestScore = score; best = i * 2; }
    }
  }
  return best;
}

// Find the input-driven lead actor slot: tries Down/Up on Y, then Right/Left on X (a wall can block one axis).
// Scene loads reassign slots, so this runs at start and after every scene change.
static int ctFindLeadSlot(Snes* s) {
  int best = ctLeadPass(s, 0x1880, 0x20, 0x10);            // Y: Down then Up
  if (best < 0) best = ctLeadPass(s, 0x1800, 0x80, 0x40);  // X: Right then Left
  return best;   // byte offset into the actor tables, or -1
}

// Load a LakeSnes savestate into a fresh oracle. Returns NULL on failure.
// Accepts CTLS-wrapped (CRC-checked) or legacy raw handleState streams.
static void ctPokeWram(Snes* s, const char* spec);   // fwd (PEEK_POKE)
static Snes* ctLoadStateOracle(const char* romPath, const char* statePath, uint8_t** romOut) {
  int len = 0, slen = 0, fmt = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return NULL; }
  // `boot` in place of a state: power-on (as --xlatentries boot), so every mode that loads a state (--peek,
  // --monitor, --hookpc, --cputrace) can follow a byte from the reset vector.
  if (!strcmp(statePath, "boot")) {
    Snes* sb = CtOracleCreate(rom, len, NULL);
    if (!sb) { printf("FAIL: oracle load failed\n"); free(rom); return NULL; }
    ctPokeWram(sb, getenv("PEEK_POKE"));
    *romOut = rom;
    return sb;
  }
  uint8_t* sdata = NULL;
  if (CtLakeStateLoadPath(statePath, &sdata, &slen, &fmt) != 0) {
    printf("FAIL: cannot load savestate '%s'\n", statePath); free(rom); return NULL;
  }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); free(sdata); return NULL; }
  StateHandler* sh = sh_init(false, sdata, slen);
  snes_handleState(s, sh);
  sh_free(sh); free(sdata);
  // PEEK_POKE="ADDR=HH,...": WRAM bytes set on the loaded state before any mode runs it (--pokewram's grammar),
  // e.g. a party on 1 HP for a defeat.
  ctPokeWram(s, getenv("PEEK_POKE"));
  CtOracleFrameCountReset();                                   // PEEK_POKE_AT counts from here
  *romOut = rom;
  return s;
}

// PEEK_APUTRACE=<from>:<to> (--peek): the sound handshake from both processors' sides over that window of peek
// frames: every CPU store to $2140-$2143 with the beam; on the SPC every store to port 0 ($F4, the echo) and the
// first read of each new value on $2140, with the SPC's PC and cycle count; and the APU's cycle count at each
// frame's end (an SPC event's place in the frame is (cycles - previous end) / 17088 * 262).
static Snes* g_patSnes = NULL; static int g_patOn = 0, g_patFrame = 0; static uint8_t g_patLastSeen = 0xFF;
static long g_patReads = 0;
static CpuWriteHandler g_patCpuW = NULL; static SpcReadHandler g_patSpcR = NULL; static SpcWriteHandler g_patSpcW = NULL;
static void patCpuWrite(void* mem, uint32_t adr, uint8_t val) {
  Snes* s = (Snes*)mem; uint16_t a = adr & 0xFFFF; uint8_t b = adr >> 16;
  g_patCpuW(mem, adr, val);
  if (g_patOn && (b < 0x40 || (b >= 0x80 && b < 0xC0)) && a >= 0x2140 && a <= 0x2143)
    printf("  aputrace f%d CPU $%04X = %02X at %02X/%04X v=%d h=%d apuc=%u\n", g_patFrame, a, val, s->cpu->k, s->cpu->pc,
           s->vPos, s->hPos, s->apu->cycles);
}
static uint8_t patSpcRead(void* mem, uint16_t adr) {
  Apu* apu = (Apu*)mem; uint16_t pc = apu->spc->pc;
  uint8_t v = g_patSpcR(mem, adr);
  if (g_patOn && adr == 0xF4) { g_patReads++;
    if (v != g_patLastSeen) { g_patLastSeen = v; printf("  aputrace f%d SPC reads $F4 = %02X at pc %04X apuc=%u\n", g_patFrame, v, pc, apu->cycles); } }
  return v;
}
static void patSpcWrite(void* mem, uint16_t adr, uint8_t val) {
  Apu* apu = (Apu*)mem; uint16_t pc = apu->spc->pc;
  g_patSpcW(mem, adr, val);
  if (g_patOn && (adr == 0xF4 || adr == 0xF5))       // port 0 (the echo) and port 1 (CD/0432's `LDA $002141`)
    printf("  aputrace f%d SPC $%02X := %02X at pc %04X apuc=%u\n", g_patFrame, adr, val, pc, apu->cycles);
}

// --peek: load a savestate, run a button script ("hexbtn:frames,..." or N frames of `btn` + optional N2 of
// `btn2`), dump the framebuffer and key field/overworld vars. PEEK_* options: docs/DEBUG_SURFACE.md.
static int ctWramOff(uint32_t addr);   // fwd (PEEK_WRITEWATCH)
static int runPeek(const char* romPath, const char* statePath, int frames, uint16_t btn,
                   int frames2, uint16_t btn2, const char* script, const char* outPath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  // The button script is streamed token by token (ctBtnNext), with no fixed phase cap.
  int f = 0, lastLoc = -1;
  CtBtnScript bs = { script };
  uint16_t phBtn = 0; int phN = 0, fbPhase = 0;
  const uint16_t fbBtn[2] = { btn, btn2 }; const int fbN[2] = { frames, frames2 };
  for (;;) {
    if (script) { if (!ctBtnNext(&bs, &phBtn, &phN)) break; }
    else        { if (fbPhase >= 2) break; phBtn = fbBtn[fbPhase]; phN = fbN[fbPhase]; fbPhase++; }
    for (int k = 0; k < phN; k++) {
      s->input1->currentState = phBtn;
      // PEEK_WRITEWATCH=<hexaddr>:<len>: every CPU write into that $7E range during the run, with frame and writer.
      static const char* pww = (const char*)1; static unsigned pwwA = 0, pwwN = 0;
      if (pww == (const char*)1) { pww = getenv("PEEK_WRITEWATCH"); if (pww) { char* e; pwwA = (unsigned)strtoul(pww, &e, 16); pwwN = (*e == ':') ? (unsigned)strtoul(e + 1, NULL, 16) : 1; CtOracleInstallWriteHook(s); } }
      if (pww) CtWriteLogStart();
      { static int patFrom = -2, patTo = -1;
        if (patFrom == -2) { const char* e = getenv("PEEK_APUTRACE"); patFrom = -1;
          if (e && sscanf(e, "%d:%d", &patFrom, &patTo) == 2) {
            g_patSnes = s; g_patCpuW = s->cpu->write; s->cpu->write = patCpuWrite;
            g_patSpcR = s->apu->spc->read; s->apu->spc->read = patSpcRead;
            g_patSpcW = s->apu->spc->write; s->apu->spc->write = patSpcWrite; } else patFrom = -1; }
        g_patFrame = f + 1; g_patOn = (patFrom >= 0 && f + 1 >= patFrom && f + 1 <= patTo); g_patReads = 0; }
      CtOracleRunFrame(s);
      if (g_patOn) { static int ab = -2; if (ab == -2) { const char* e = getenv("PEEK_ARAMBYTE"); ab = (e && *e) ? (int)strtol(e, NULL, 16) & 0xFFFF : -1; }
        printf("  aputrace f%d END apuc=%u v=%d h=%d spcF4reads=%ld spcpc=%04X", f + 1, s->apu->cycles, s->vPos, s->hPos,
               g_patReads, s->apu->spc->pc);
        if (ab >= 0) printf(" aram[%04X]=%02X", ab, s->apu->ram[ab]);   // PEEK_ARAMBYTE=<hex>: one ARAM byte at the frame's end
        printf("\n"); }
      // PEEK_PCM=<path>: the S-DSP's output per frame, the 534 stereo samples (32040 Hz, int16 L,R) the LakeSnes
      // reference hands its audio device; Belthasar's CT_AUDIO_PCM is the same stream.
      { static FILE* pcm = (FILE*)1;
        if (pcm == (FILE*)1) { const char* pp = getenv("PEEK_PCM"); pcm = (pp && *pp) ? fopen(pp, "wb") : NULL; }
        if (pcm) { int16_t sb[534 * 2]; dsp_getSamples(s->apu->dsp, sb, 534); fwrite(sb, sizeof sb, 1, pcm); fflush(pcm); } }
      // PEEK_THUMBS=<path> (+ PEEK_THUMBS_EVERY=n, default 2): a 128x112 RGB thumbnail of every n-th frame, appended
      // as [u32 frame][u16 $0100][128*112*3]: the 224 visible scanlines (8 overscan lines skipped), each 4x4 block of
      // the 512x480 buffer averaged. Belthasar's CT_SHOTS_THUMBS writes the same records (tools/attract_survey.py).
      { static FILE* th = (FILE*)1; static int thn = 2; static uint8_t* thfb = NULL;
        if (th == (FILE*)1) { const char* tp = getenv("PEEK_THUMBS"); th = (tp && *tp) ? fopen(tp, "wb") : NULL;
                              if (getenv("PEEK_THUMBS_EVERY")) thn = atoi(getenv("PEEK_THUMBS_EVERY"));
                              if (thn < 1) thn = 1; if (th) thfb = (uint8_t*)malloc(512 * 480 * 4); }
        if (th && thfb && ((f + 1) % thn) == 0) {
          snes_setPixels(s, thfb);
          uint8_t rec[6 + 128 * 112 * 3]; uint32_t fr = (uint32_t)(f + 1); uint16_t lc = (uint16_t)(r[0x0100] | (r[0x0101] << 8));
          memcpy(rec, &fr, 4); memcpy(rec + 4, &lc, 2);
          for (int ty = 0; ty < 112; ty++) for (int tx = 0; tx < 128; tx++) {
            int sum[3] = { 0, 0, 0 };
            for (int dy = 0; dy < 4; dy++) for (int dx = 0; dx < 4; dx++) {
              const uint8_t* px = thfb + ((16 + ty * 4 + dy) * 512 + tx * 4 + dx) * 4;   // [pad,B,G,R]
              sum[0] += px[3]; sum[1] += px[2]; sum[2] += px[1];
            }
            uint8_t* o = rec + 6 + (ty * 128 + tx) * 3;
            o[0] = (uint8_t)(sum[0] / 16); o[1] = (uint8_t)(sum[1] / 16); o[2] = (uint8_t)(sum[2] / 16);
          }
          fwrite(rec, sizeof rec, 1, th);
        } }
      if (pww) { CtWriteLogStop(); const CtWrite* lg = CtWriteLogData(); int ln = CtWriteLogCount();
        for (int i = 0; i < ln; i++) { int wo = ctWramOff(lg[i].adr); if (wo < 0 || (unsigned)wo < pwwA || (unsigned)wo >= pwwA + pwwN) continue;
          printf("  writewatch f%d $%04X = %02X by %02X/%04X\n", f + 1, wo, lg[i].val, lg[i].bank, lg[i].pc); } }
      f++;
      // PEEK_SHOTS=<prefix> + PEEK_SHOTS_AT=<n,n,...>: after the n-th frame, the dump a `--peek` of n frames writes
      // (<prefix>_f<n>.raw, the 512x480 [pad,B,G,R] buffer; with PEEK_SHOTS_SIDECARS=1 also .wram/.vram/.oam), so one
      // run replaces a --peek per frame (tools/ctlib/peekshots.py).
      { static int shN = -1; static int* shAt = NULL; static const char* shPre = NULL; static int shSide = 0;
        if (shN < 0) { shN = 0; shPre = getenv("PEEK_SHOTS"); const char* at = getenv("PEEK_SHOTS_AT");
                       shSide = getenv("PEEK_SHOTS_SIDECARS") && atoi(getenv("PEEK_SHOTS_SIDECARS"));
          if (shPre && *shPre && at) { int cap = 1; for (const char* p = at; *p; p++) cap += (*p == ',');
            shAt = (int*)malloc(sizeof(int) * cap);
            for (const char* p = at; *p; ) { char* e; long v = strtol(p, &e, 10); if (e == p) break; shAt[shN++] = (int)v; p = (*e == ',') ? e + 1 : e; } } }
        for (int i = 0; i < shN; i++) {
          if (shAt[i] != f) continue;
          char sp[600]; uint8_t* sfb = (uint8_t*)malloc(512 * 480 * 4); snes_setPixels(s, sfb);
          snprintf(sp, sizeof sp, "%s_f%d.raw", shPre, f);
          FILE* sf = fopen(sp, "wb"); if (sf) { fwrite(sfb, 512 * 480 * 4, 1, sf); fclose(sf); } free(sfb);
          if (shSide) {
            snprintf(sp, sizeof sp, "%s_f%d.raw.wram", shPre, f);
            sf = fopen(sp, "wb"); if (sf) { fwrite(s->ram, 0x20000, 1, sf); fclose(sf); }
            snprintf(sp, sizeof sp, "%s_f%d.raw.vram", shPre, f);
            sf = fopen(sp, "wb"); if (sf) { fwrite(s->ppu->vram, CT_VRAM_SIZE, 1, sf); fclose(sf); }
            snprintf(sp, sizeof sp, "%s_f%d.raw.oam", shPre, f);
            sf = fopen(sp, "wb");
            if (sf) { fwrite(s->ppu->oam, 2, 512, sf); fwrite(s->ppu->highOam, 1, 32, sf); fwrite(s->ppu->cgram, 2, 256, sf); fclose(sf); }
          }
          break;
        } }
      int loc = r[0x0100] | (r[0x0101] << 8);
      if (f % 30 == 0 || loc != lastLoc)
        printf("  f%-4d loc=%03X owpos=(%d,%d) $0105=%03X $0107=%02X $0108=%02X $0282=%02X $1B32=%04X\n", f,
               loc, r[0x0D84] | (r[0x0D85] << 8), r[0x0D88] | (r[0x0D89] << 8),
               r[0x0105] | (r[0x0106] << 8), r[0x0107], r[0x0108], r[0x0282], r[0x1B32] | (r[0x1B33] << 8));
      if (loc != lastLoc && lastLoc >= 0) printf("  >>> location change %03X -> %03X at frame %d\n", lastLoc, loc, f);
      lastLoc = loc;
    }
  }
  // `f` is the number of frames driven, not the `--frames` argument.
  printf("peek f%d: loc=%03X $0138=%02X $0162=%02X $011F=%02X storyline=%02X\n", f,
         r[0x0100] | (r[0x0101] << 8), r[0x0138], r[0x0162], r[0x011F], r[0x10000]);
  for (int i = 0; i < 16; i++) {
    int x = (r[0x1800 + i * 2] | (r[0x1801 + i * 2] << 8)), y = (r[0x1880 + i * 2] | (r[0x1881 + i * 2] << 8));
    if (x != 0xFF00 && (x || y)) printf("  idx%02X raw=(%04X,%04X) px=(%d,%d)\n", i * 2, x, y, x >> 4, y >> 4);
  }
  const char* saveTo = getenv("PEEK_SAVE");
  if (saveTo) {
    StateHandler* sh = sh_init(true, NULL, 0);
    snes_handleState(s, sh);
    if (CtLakeStateSavePath(saveTo, sh->data, sh->offset) == 0)
      printf("peek: savestate (CTLS) -> %s (%d payload B)\n", saveTo, sh->offset);
    sh_free(sh);
  }
  // PEEK_ISOBG=N: render one more frame with only BG/OBJ layer N composited (its per-scanline gradient and
  // color math intact); e.g. PEEK_ISOBG=1 grabs the menu window background (BG2) with no content layer.
  { const char* iso = getenv("PEEK_ISOBG");
    if (iso) { extern int g_ppuIsoBg; g_ppuIsoBg = atoi(iso); CtOracleRunFrame(s); printf("peek: isolated BG%d\n", g_ppuIsoBg + 1); } }
  size_t fbsize = 512 * 480 * 4;
  uint8_t* fb = (uint8_t*)malloc(fbsize);
  snes_setPixels(s, fb);
  FILE* fp = fopen(outPath, "wb");
  if (fp) { fwrite(fb, fbsize, 1, fp); fclose(fp); printf("peek: fb -> %s\n", outPath); }
  free(fb);
  char path[600];
  snprintf(path, sizeof(path), "%s.wram", outPath);
  fp = fopen(path, "wb"); if (fp) { fwrite(s->ram, 0x20000, 1, fp); fclose(fp); }
  snprintf(path, sizeof(path), "%s.vram", outPath);
  fp = fopen(path, "wb"); if (fp) { fwrite(s->ppu->vram, CT_VRAM_SIZE, 1, fp); fclose(fp); }
  snprintf(path, sizeof(path), "%s.oam", outPath);
  fp = fopen(path, "wb");
  if (fp) { fwrite(s->ppu->oam, 2, 512, fp); fwrite(s->ppu->highOam, 1, 32, fp);
            fwrite(s->ppu->cgram, 2, 256, fp); fclose(fp); }
  { const char* ap = getenv("PEEK_ARAM");                    // PEEK_ARAM=<path>: the SPC's 64 KB RAM too
    if (ap && *ap) { fp = fopen(ap, "wb"); if (fp) { fwrite(s->apu->ram, 1, 0x10000, fp); fclose(fp); } }
    printf("peek: dsp mvol=%d,%d", s->apu->dsp->masterVolumeL, s->apu->dsp->masterVolumeR);
    for (int c = 0; c < 8; c++) printf(" ch%d g=%d v=%d,%d", c, s->apu->dsp->channel[c].gain, s->apu->dsp->channel[c].volumeL, s->apu->dsp->channel[c].volumeR);
    printf("\n"); }
  printf("peek: +.wram +.vram +.oam\n");
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --serve <state>: the oracle kept in one process, driven by lines on stdin -- the authoring tools' session
// (tools/ctlib/oracle_session.py). A state reloaded at a --peek end does not resume like the run that never stopped
// (the rule's statics are not in the savestate: snes.c snes_ruleStateSave), so a pad played in pieces of separate
// --peek runs parts from the one run `playthrough.py play` makes; here nothing is reloaded between pieces, and a
// snapshot keeps the rule's statics with the machine. Each command answers one line, `ok ...` or `err ...`:
//   run <btnscript>     the frames, as --peek plays them (the pad held for each token's frames) -> `ok <frames> <loc>`
//   wram <path>         the 128 KB WRAM (banks 7E-7F) into the file
//   fb <path>           the 512x480 [pad,B,G,R] framebuffer, and <path>.wram (as --peek's out)
//   save <path>         the machine as a CTLS state (as PEEK_SAVE; the rule's statics are not in it)
//   snap <name>         the machine and the rule's statics, kept in memory under that name
//   restore <name>      back to that snapshot      drop <name>    forget it      quit
#define CT_SERVE_SNAPS 64
static int runServe(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) { printf("err cannot load %s\n", statePath); fflush(stdout); return 2; }
  struct { char name[64]; uint8_t* m; int mn; uint8_t* r; } snap[CT_SERVE_SNAPS];
  memset(snap, 0, sizeof snap);
  printf("ok serve %s\n", statePath); fflush(stdout);
  static char line[1 << 20];
  while (fgets(line, sizeof line, stdin)) {
    size_t n = strlen(line);
    while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
    char* arg = strchr(line, ' ');
    if (arg) *arg++ = 0; else arg = line + n;
    const uint8_t* r = s->ram;
    if (!strcmp(line, "run")) {
      CtBtnScript bs = { arg }; uint16_t b; int k, f = 0;
      while (ctBtnNext(&bs, &b, &k))
        for (int i = 0; i < k; i++, f++) { s->input1->currentState = b; CtOracleRunFrame(s); }
      printf("ok %d %03X\n", f, (r[0x0100] | (r[0x0101] << 8)) & 0x1FF);
    } else if (!strcmp(line, "wram") || !strcmp(line, "fb")) {
      char path[1100]; FILE* fp;
      if (!strcmp(line, "fb")) {
        uint8_t* fb = (uint8_t*) malloc(512 * 480 * 4); snes_setPixels(s, fb);
        fp = fopen(arg, "wb"); if (fp) { fwrite(fb, 512 * 480 * 4, 1, fp); fclose(fp); }
        free(fb); snprintf(path, sizeof path, "%s.wram", arg);
      } else snprintf(path, sizeof path, "%s", arg);
      fp = fopen(path, "wb");
      if (fp) { fwrite(s->ram, 0x20000, 1, fp); fclose(fp); printf("ok\n"); } else printf("err cannot write %s\n", path);
    } else if (!strcmp(line, "save")) {
      StateHandler* sh = sh_init(true, NULL, 0);
      snes_handleState(s, sh);
      printf(CtLakeStateSavePath(arg, sh->data, sh->offset) == 0 ? "ok\n" : "err cannot write\n");
      sh_free(sh);
    } else if (!strcmp(line, "snap") || !strcmp(line, "restore") || !strcmp(line, "drop")) {
      int i, fr = -1;
      for (i = 0; i < CT_SERVE_SNAPS; i++) {
        if (snap[i].m && !strcmp(snap[i].name, arg)) break;
        if (!snap[i].m && fr < 0) fr = i;
      }
      if (!strcmp(line, "snap")) {
        if (i == CT_SERVE_SNAPS) i = fr;
        if (i < 0) { printf("err no free snapshot\n"); fflush(stdout); continue; }
        free(snap[i].m); free(snap[i].r);
        snprintf(snap[i].name, sizeof snap[i].name, "%s", arg);
        snap[i].mn = snes_saveState(s, NULL); snap[i].m = (uint8_t*) malloc(snap[i].mn); snes_saveState(s, snap[i].m);
        snap[i].r = (uint8_t*) malloc(snes_ruleStateSize()); snes_ruleStateSave(snap[i].r);
        printf("ok\n");
      } else if (i == CT_SERVE_SNAPS) printf("err no snapshot %s\n", arg);
      else if (!strcmp(line, "restore")) {
        snes_loadState(s, snap[i].m, snap[i].mn);       // the machine, then the rule's statics over lfRestoredMarks'
        snes_ruleStateLoad(snap[i].r);
        printf("ok\n");
      } else { free(snap[i].m); free(snap[i].r); snap[i].m = snap[i].r = NULL; printf("ok\n"); }
    } else if (!strcmp(line, "quit")) { printf("ok\n"); fflush(stdout); break; }
    else printf("err unknown command %s\n", line);
    fflush(stdout);
  }
  for (int i = 0; i < CT_SERVE_SNAPS; i++) { free(snap[i].m); free(snap[i].r); }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --owwatch: load the overworld savestate, cycle the d-pad, and per CPU step report the writer PC of every
// change to the BG scroll shadows $0020-$002B (BG1/2/3 H/V, copied to $210D-$2112 by the NMI at C2:01D8-0211).
static int runOwWatch(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  printf("owwatch: loc=%03X scroll BG1=(%02X%02X,%02X%02X) BG2=(%02X%02X,%02X%02X) BG3=(%02X%02X,%02X%02X)\n",
         r[0x0100] | (r[0x0101] << 8),
         r[0x21], r[0x20], r[0x27], r[0x26], r[0x23], r[0x22], r[0x29], r[0x28], r[0x25], r[0x24], r[0x2B], r[0x2A]);
  static const struct { int a; const char* n; } W[] = {
    { 0x1B32, "rec.l" }, { 0x1B33, "rec.h" }, { 0x0283, "px.l" }, { 0x0284, "px.h" },
    { 0x1B38, "cnt38" }, { 0x0000, "w00" }, { 0x0001, "w01" } };
  int NW = (int)(sizeof(W) / sizeof(W[0]));
  uint8_t prev[16]; for (int i = 0; i < NW; i++) prev[i] = r[W[i].a];
  static const struct { uint16_t b; const char* n; } dirs[4] = { {0x80,"Right"}, {0x20,"Down"}, {0x40,"Left"}, {0x10,"Up"} };
  int shown = 0;
  for (int d = 0; d < 4 && shown < 120; d++) {
    printf(" -- hold %s --\n", dirs[d].n);
    s->input1->currentState = dirs[d].b;
    for (long op = 0; op < 2000000L && shown < 120; op++) {   // ~60-90 frames of opcodes
      const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
      CtOracleStep(s);
      for (int i = 0; i < NW; i++) {
        uint8_t v = r[W[i].a];
        if (v != prev[i]) {
          printf("  %s %02X->%02X  @ %02X/%04X\n", W[i].n, prev[i], v, k, pc);
          prev[i] = v;
          if (++shown >= 120) break;
        }
      }
    }
    s->input1->currentState = 0;
    for (int f = 0; f < 16; f++) CtOracleRunFrame(s);
    for (int i = 0; i < NW; i++) prev[i] = r[W[i].a];
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --textwatch: per-opcode watch of the dialogue-text vars (DP = $0200) across the Mom-textbox btnscript:
// $020C (string id), $020D-$020F (string-table long ptr), $0231-$0233 (text read ptr), $0234 (VWF pen x).
// Prints every change with the writer PC. Input advances per frame via s->frames.
static int runTextWatch(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  static const struct { int a; const char* n; } W[] = {
    { 0x020C, "strid" }, { 0x020D, "tbl.l" }, { 0x020E, "tbl.m" }, { 0x020F, "tbl.b" },
    { 0x0231, "txt.l" }, { 0x0232, "txt.m" }, { 0x0233, "txt.b" }, { 0x0234, "penX " } };
  int NW = (int)(sizeof(W) / sizeof(W[0]));
  uint8_t prev[16]; for (int i = 0; i < NW; i++) prev[i] = r[W[i].a];
  printf("textwatch: start tbl=%02X%02X%02X txt=%02X%02X%02X strid=%02X\n",
         r[0x020F], r[0x020E], r[0x020D], r[0x0233], r[0x0232], r[0x0231], r[0x020C]);
  static const uint16_t SCR[][2] = { { 0, 30 }, { 0x20, 40 }, { 0x100, 2 }, { 0, 150 } };
  int ph = 0, fInPh = 0, shown = 0;
  uint32_t lastFrames = s->frames;
  s->input1->currentState = SCR[0][0];
  while (ph < 4 && shown < 400) {
    const Cpu* c = s->cpu; int k = c->k, pc = c->pc;
    CtOracleStep(s);
    for (int i = 0; i < NW; i++) {
      uint8_t v = r[W[i].a];
      if (v != prev[i]) {
        printf("  f%-3d %s %02X->%02X @ %02X/%04X\n", fInPh, W[i].n, prev[i], v, k, pc);
        prev[i] = v; shown++;
      }
    }
    if (s->frames != lastFrames) {
      lastFrames = s->frames;
      if (++fInPh >= SCR[ph][1]) { fInPh = 0; ph++; if (ph < 4) s->input1->currentState = SCR[ph][0]; }
    }
  }
  printf("textwatch: done (%d events) tbl=%02X%02X%02X txt=%02X%02X%02X strid=%02X\n", shown,
         r[0x020F], r[0x020E], r[0x020D], r[0x0233], r[0x0232], r[0x0231], r[0x020C]);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --checkowcam: the overworld camera (src/world.c) against the oracle over a d-pad sweep. Per frame: run the
// oracle, take the player's (dx,dy) from $0D84/$0D88 (torus-aware), feed CtWorldCamFrame and compare the six
// scroll shadows ($20-$2B). The player deltas come from the oracle; the camera math is under test.
static int runCheckOwCam(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  CtWorldCam cam;
  CtWorldCamSeed(&cam, r);
  int px = r[0x0D84] | (r[0x0D85] << 8), py = r[0x0D88] | (r[0x0D89] << 8);
  static const struct { uint16_t b; const char* n; } PH[10] = {
    {0x80,"Right"}, {0x20,"Down"}, {0x40,"Left"}, {0x10,"Up"},
    {0xA0,"DR"}, {0x60,"DL"}, {0x50,"UL"}, {0x90,"UR"}, {0x00,"idle"}, {0x80,"Right2"} };
  long checked = 0, bad = 0;
  int frames = 0;
  for (int p = 0; p < 10; p++) {
    for (int f = 0; f < 75; f++) {
      s->input1->currentState = PH[p].b;
      CtOracleRunFrame(s);
      frames++;
      int nx = r[0x0D84] | (r[0x0D85] << 8), ny = r[0x0D88] | (r[0x0D89] << 8);
      int dx = nx - px, dy = ny - py;
      if (dx > 768) dx -= 1536; else if (dx < -768) dx += 1536;     // torus wrap
      if (dy > 512) dy -= 1024; else if (dy < -512) dy += 1024;
      CtWorldCamFrame(&cam, r, dx, dy);
      px = nx; py = ny;
      uint16_t want[6] = { cam.bg1h, cam.bg2h, cam.bg1v, cam.bg2v, cam.bg3h, cam.bg3v };
      static const int ad[6] = { 0x20, 0x22, 0x26, 0x28, 0x24, 0x2A };
      static const char* an[6] = { "BG1H", "BG2H", "BG1V", "BG2V", "BG3H", "BG3V" };
      for (int i = 0; i < 6; i++) {
        uint16_t got = (uint16_t)(r[ad[i]] | (r[ad[i] + 1] << 8));
        checked++;
        if (got != want[i]) {
          if (bad < 20)
            printf("  MISMATCH f%d %s(%s): oracle=%04X c=%04X (d=%d,%d)\n", frames, an[i], PH[p].n, got, want[i], dx, dy);
          bad++;
        }
      }
    }
  }
  printf("checkowcam: %ld shadow words checked over %d frames (10 phases), %ld mismatches%s\n",
         checked, frames, bad, bad ? "" : " -- BYTE-EXACT");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --checkowmove: the overworld mover and camera end to end. Per frame: press a scripted d-pad state, run the
// oracle, run the port's mover over its own state (seeded once) with the same bits, feed its (dx,dy) to the
// camera, and compare player pos/vel/probe/phase and the six scroll shadows. The oracle provides only the
// initial state and the input bits.
static int runCheckOwMove(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  CtWorldCam cam; CtWorldCamSeed(&cam, r);
  CtWorldMover mv; CtWorldMoverSeed(&mv, r);
  // phases: blocked dirs (Right/Up at spawn), free walk (Left/Down), reversals, diagonals
  // (cardinal-priority), idle gaps, then walk again. 75 frames each.
  static const struct { uint16_t b; const char* n; } PH[12] = {
    {0x80,"Right"}, {0x00,"idle"}, {0x40,"Left"}, {0x20,"Down"}, {0x10,"Up"}, {0xA0,"DR"},
    {0x60,"DL"}, {0x00,"idle2"}, {0x50,"UL"}, {0x40,"Left2"}, {0x90,"UR"}, {0x80,"Right2"} };
  long checked = 0, bad = 0;
  int frames = 0;
  uint16_t prevB = 0;                              // the auto-joypad is one frame behind: the $F8
  for (int p = 0; p < 12; p++) {                   // word the mover reads in frame N was latched in
    for (int f = 0; f < 75; f++) {                 // the previous vblank (see CtReadJoypad)
      uint16_t b = PH[p].b;
      s->input1->currentState = b;
      CtOracleRunFrame(s);
      frames++;
      int dx = 0, dy = 0;
      CtWorldMoverFrame(&mv, r, (prevB & 0x10) != 0, (prevB & 0x20) != 0, (prevB & 0x40) != 0, (prevB & 0x80) != 0, &dx, &dy);
      prevB = b;
      CtWorldCamFrame(&cam, r, dx, dy);
      struct { int got, want; const char* n; } C[13] = {
        { r[0x0D84] | (r[0x0D85] << 8), mv.posX, "posX" }, { r[0x0D88] | (r[0x0D89] << 8), mv.posY, "posY" },
        { (int16_t)(r[0x0D8C] | (r[0x0D8D] << 8)), mv.velX, "velX" }, { (int16_t)(r[0x0D90] | (r[0x0D91] << 8)), mv.velY, "velY" },
        { r[0x0D9A] | (r[0x0D9B] << 8), mv.probeX, "probeX" }, { r[0x0D9C] | (r[0x0D9D] << 8), mv.probeY, "probeY" },
        { r[0x0D72], mv.phase, "phase" },
        { r[0x20] | (r[0x21] << 8), cam.bg1h, "BG1H" }, { r[0x22] | (r[0x23] << 8), cam.bg2h, "BG2H" },
        { r[0x26] | (r[0x27] << 8), cam.bg1v, "BG1V" }, { r[0x28] | (r[0x29] << 8), cam.bg2v, "BG2V" },
        { r[0x24] | (r[0x25] << 8), cam.bg3h, "BG3H" }, { r[0x2A] | (r[0x2B] << 8), cam.bg3v, "BG3V" } };
      for (int i = 0; i < 13; i++) {
        checked++;
        if (C[i].got != C[i].want) {
          if (bad < 25)
            printf("  MISMATCH f%d(%s) %s: oracle=%04X c=%04X\n", frames, PH[p].n, C[i].n,
                   (uint16_t)C[i].got, (uint16_t)C[i].want);
          bad++;
        }
      }
    }
  }
  printf("checkowmove: %ld values checked over %d frames (12 phases), %ld mismatches%s\n",
         checked, frames, bad, bad ? "" : " -- BYTE-EXACT");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --checkowstream: the overworld tilemap streamer against the oracle's VRAM. Per frame: scripted d-pad, run the
// oracle, take the player's (dx,dy), run CtWorldStreamFrame (scroll + streaming over the port's tilemaps), then
// compare both 64x32 tilemaps (VRAM $6000/$6800, 2048 words each) and the scroll shadows.
static int runCheckOwStream(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  CtWorldCam cam; CtWorldCamSeed(&cam, r);
  static CtWorldStream stm;
  CtWorldStreamSeed(&stm, r, s->ppu->vram);
  int px = r[0x0D84] | (r[0x0D85] << 8), py = r[0x0D88] | (r[0x0D89] << 8);
  static const struct { uint16_t b; const char* n; } PH[8] = {
    {0x40,"Left"}, {0x20,"Down"}, {0x10,"Up"}, {0x80,"Right"},
    {0x40,"Left2"}, {0x10,"Up2"}, {0x20,"Down2"}, {0x00,"idle"} };
  long checked = 0, bad = 0;
  int frames = 0;
  for (int p = 0; p < 8; p++) {
    for (int f = 0; f < 100; f++) {
      s->input1->currentState = PH[p].b;
      CtOracleRunFrame(s);
      frames++;
      int nx = r[0x0D84] | (r[0x0D85] << 8), ny = r[0x0D88] | (r[0x0D89] << 8);
      int dx = nx - px, dy = ny - py;
      if (dx > 768) dx -= 1536; else if (dx < -768) dx += 1536;
      if (dy > 512) dy -= 1024; else if (dy < -512) dy += 1024;
      // The streamer writes the RAM the ROM's does (its direct page, the staging at $E0, the NMI queue), so it
      // runs on a copy of the oracle's image each frame.
      { static uint8_t pr[0x20000]; memcpy(pr, s->ram, sizeof pr); CtWorldStreamFrame(&stm, &cam, pr, dx, dy); }
      px = nx; py = ny;
      for (int bg = 0; bg < 2; bg++) {
        const uint16_t* want = s->ppu->vram + (bg == 0 ? 0x6000 : 0x6800);
        for (int i = 0; i < 0x800; i++) {
          checked++;
          if (stm.tilemap[bg][i] != want[i]) {
            if (bad < 16)
              printf("  MISMATCH f%d(%s) BG%d tilemap[%03X]: oracle=%04X c=%04X (cam %d,%d d=%d,%d)\n",
                     frames, PH[p].n, bg + 1, i, want[i], stm.tilemap[bg][i], cam.bg1h, cam.bg1v, dx, dy);
            bad++;
          }
        }
      }
      uint16_t scr[4] = { cam.bg1h, cam.bg2h, cam.bg1v, cam.bg2v };
      static const int ad[4] = { 0x20, 0x22, 0x26, 0x28 };
      for (int i = 0; i < 4; i++) {
        checked++;
        if (scr[i] != (uint16_t)(r[ad[i]] | (r[ad[i] + 1] << 8))) { if (bad < 16) printf("  MISMATCH f%d scroll[%d]\n", frames, i); bad++; }
      }
    }
  }
  printf("checkowstream: %ld words checked over %d frames (8 phases), %ld mismatches%s\n",
         checked, frames, bad, bad ? "" : " -- BYTE-EXACT");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --checkowentry: location entry. Walks a path across several entry cells comparing the record scan
// (CtWorldEntryScan vs the oracle's $1B32) every frame, then stops on the Truce-market entry cell, presses A and
// checks the transition: $0100 (dest), $0102/$0103 (dest tile), $0104 (flags), $0105 (return loc),
// $0107/$0108 (return cursors).
static int runCheckOwEntry(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  // the walk: spawn -> over the door cells (22,18)/(22,19) -> wander -> back -> stop on (360,288)
  static const struct { uint16_t b; int n; } PH[] = {
    {0x40,72},{0x20,8},{0x40,8},{0x20,16},{0x40,16},{0x20,40},{0x10,40},{0x80,8},{0x40,8},{0x00,30} };
  long checked = 0, bad = 0;
  int frames = 0;
  uint16_t latched = 0xFFFF;
  int bit1 = (r[0x0282] & 2) != 0;
  for (int p = 0; p < (int)(sizeof(PH)/sizeof(PH[0])); p++) {
    for (int f = 0; f < PH[p].n; f++) {
      s->input1->currentState = PH[p].b;
      CtOracleRunFrame(s);
      frames++;
      int px = r[0x0283] | (r[0x0284] << 8), py = r[0x0285] | (r[0x0286] << 8);
      uint16_t want = (uint16_t)(r[0x1B32] | (r[0x1B33] << 8));
      // The record latch updates only on phase-1 (8 px boundary) frames: the mover re-reads the prop corners at
      // POS (C2/3550); if both carry entry bit 4 (C2/39AE) it sets $0282 bit 1 and the scanner latches the
      // matching record; otherwise bit 1 clears and the scanner forces $1B32 = FFFF. Between boundaries it holds.
      if (r[0x0D72] == 1) {
        int cx = px >> 3, cy = py >> 3;
        int entryProp = (CtWorldProp(r, cx - 1, cy - 1) & CtWorldProp(r, cx, cy - 1) & 4) != 0;
        bit1 = entryProp;
        if (entryProp) latched = CtWorldEntryScan(r, px, py);
      }
      uint16_t got = bit1 ? latched : 0xFFFF;
      checked++;
      if (got != want) {
        if (bad < 12) printf("  MISMATCH f%d $1B32: oracle=%04X c=%04X pos=(%d,%d) $0282=%02X\n", frames, want, got, px, py, r[0x0282]);
        bad++;
      }
    }
  }
  // now standing on (360,288): predict the entry from the C record, press A, compare the load vars
  int px = r[0x0D84] | (r[0x0D85] << 8), py = r[0x0D88] | (r[0x0D89] << 8);
  uint16_t off = CtWorldEntryScan(r, px, py);
  CtWorldEntry e;
  if (!CtWorldEntryDecode(r, off, &e)) { printf("checkowentry: not on an entry cell at (%d,%d)?!\n", px, py); CtOracleDestroy(s); free(rom); return 1; }
  uint16_t retLoc = (uint16_t)(r[0x0100] | (r[0x0101] << 8));
  uint8_t retCol = (uint8_t)(((r[0xE5] | (r[0xE6] << 8)) + 0x10) % 0xC0);
  uint8_t retRow = (uint8_t)(((r[0xE9] | (r[0xEA] << 8)) + 0x10) & 0x7F);
  printf("checkowentry: on record +%04X (name %02X) -> predict loc=%03X tile=(%d,%d) flags=%X ret=%03X/(%02X,%02X); pressing A\n",
         off, e.nameId, e.destLoc, e.destX, e.destY, e.flags, retLoc, retCol, retRow);
  for (int f = 0; f < 4; f++) { s->input1->currentState = 0x100; CtOracleRunFrame(s); }
  int entered = 0;
  for (int f = 0; f < 300 && !entered; f++) {
    s->input1->currentState = 0;
    CtOracleRunFrame(s);
    if ((r[0x0100] | (r[0x0101] << 8)) < 0x1F0) entered = 1;
  }
  struct { int got, want; const char* n; } C[7] = {
    { r[0x0100] | (r[0x0101] << 8), e.destLoc, "destLoc$0100" }, { r[0x0102], e.destX, "destX$0102" },
    { r[0x0103], e.destY, "destY$0103" }, { r[0x0104], e.flags, "flags$0104" },
    { r[0x0105] | (r[0x0106] << 8), retLoc, "retLoc$0105" }, { r[0x0107], retCol, "retCol$0107" },
    { r[0x0108], retRow, "retRow$0108" } };
  for (int i = 0; i < 7; i++) {
    checked++;
    if (C[i].got != C[i].want) { printf("  MISMATCH %s: oracle=%04X c=%04X\n", C[i].n, C[i].got, C[i].want); bad++; }
  }
  printf("checkowentry: entered=%d; %ld values checked over %d walk frames + the transition, %ld mismatches%s\n",
         entered, checked, frames, bad, bad ? "" : " -- BYTE-EXACT");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --checkowreturn: field -> overworld. From a savestate inside Truce market (loc 0x011), walk out the south
// exit, capture $0102/$0103/$0104 at the JML, predict the landing with CtWorldEnter (pos = cell*8, camera =
// pos - (128,112), cursors = cam/8) and compare pos/camera/cursors/scrolls after the load settles; then a
// 200-frame d-pad sweep with the port's camera and mover seeded from CtWorldEnter.
static int runCheckOwReturn(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  int cellX = -1, cellY = -1, facing = -1, world = -1;
  for (int f = 0; f < 600; f++) {                 // walk down/out; capture the cell at the loc change
    s->input1->currentState = 0x20;
    CtOracleRunFrame(s);
    int loc = r[0x0100] | (r[0x0101] << 8);
    if (loc >= 0x1F0) {
      world = loc - 0x1F0; cellX = r[0x0102]; cellY = r[0x0103]; facing = r[0x0104];
      printf("checkowreturn: field exit fired at f%d -> world %d, cell (%d,%d), facing %d\n", f, world, cellX, cellY, facing);
      break;
    }
  }
  if (cellX < 0) { printf("checkowreturn: never exited the field\n"); CtOracleDestroy(s); free(rom); return 1; }
  for (int f = 0; f < 150; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }   // load + fade settle
  CtWorldCam cam; CtWorldMover mv;
  CtWorldEnter(&cam, &mv, cellX, cellY);
  long checked = 0, bad = 0;
  struct { int got, want; const char* n; } C[12] = {
    { r[0x0D84] | (r[0x0D85] << 8), mv.posX, "posX" }, { r[0x0D88] | (r[0x0D89] << 8), mv.posY, "posY" },
    { r[0x20] | (r[0x21] << 8), cam.bg1h, "BG1H" }, { r[0x22] | (r[0x23] << 8), cam.bg2h, "BG2H" },
    { r[0x26] | (r[0x27] << 8), cam.bg1v, "BG1V" }, { r[0x28] | (r[0x29] << 8), cam.bg2v, "BG2V" },
    { r[0xE3] | (r[0xE4] << 8), cam.bg1h / 8, "E3" }, { r[0xE5] | (r[0xE6] << 8), cam.bg2h / 8, "E5" },
    { r[0xE7] | (r[0xE8] << 8), cam.bg1v / 8, "E7" }, { r[0xE9] | (r[0xEA] << 8), cam.bg2v / 8, "E9" },
    { r[0x0D72], mv.phase, "phase" }, { (int16_t)(r[0x0D8C] | (r[0x0D8D] << 8)), mv.velX, "velX" } };
  for (int i = 0; i < 12; i++) {
    checked++;
    if (C[i].got != C[i].want) { printf("  MISMATCH landing %s: oracle=%04X c=%04X\n", C[i].n, C[i].got, C[i].want); bad++; }
  }
  // From here the port's mover and camera, seeded only from the field exit cell, must track the oracle.
  CtWorldCamSeed(&cam, r);                        // re-sync BG3 (free-running drift) + counters
  CtWorldEnter(&cam, &mv, cellX, cellY);          // (CtWorldEnter leaves bg3*/ctr from the seed)
  static const uint16_t SW[4] = { 0x40, 0x20, 0x80, 0x10 };
  uint16_t prevB = 0;
  for (int p = 0; p < 4; p++) {
    for (int f = 0; f < 50; f++) {
      uint16_t b = SW[p];
      s->input1->currentState = b;
      CtOracleRunFrame(s);
      int dx = 0, dy = 0;
      CtWorldMoverFrame(&mv, r, (prevB & 0x10) != 0, (prevB & 0x20) != 0, (prevB & 0x40) != 0, (prevB & 0x80) != 0, &dx, &dy);
      CtWorldCamFrame(&cam, r, dx, dy);
      prevB = b;
      struct { int got, want; } D[6] = {
        { r[0x0D84] | (r[0x0D85] << 8), mv.posX }, { r[0x0D88] | (r[0x0D89] << 8), mv.posY },
        { r[0x20] | (r[0x21] << 8), cam.bg1h }, { r[0x26] | (r[0x27] << 8), cam.bg1v },
        { r[0x24] | (r[0x25] << 8), cam.bg3h }, { r[0x2A] | (r[0x2B] << 8), cam.bg3v } };
      for (int i = 0; i < 6; i++) {
        checked++;
        if (D[i].got != D[i].want) { if (bad < 16) printf("  MISMATCH sweep p%d f%d [%d]: oracle=%04X c=%04X\n", p, f, i, D[i].got, D[i].want); bad++; }
      }
    }
  }
  printf("checkowreturn: %ld values (landing + 200-frame sweep), %ld mismatches%s\n",
         checked, bad, bad ? "" : " -- BYTE-EXACT");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --owforce: force-load another overworld. Loads the world-0 savestate, writes $0100 = 0x1F0+world (and an
// arrival cell in $0102/$0103), and jumps the CPU to C2/0000 (the field dispatch's JML target; it disables NMI
// and re-inits from $0100). After the load settles: dump fb+wram+vram (pack inputs) and a savestate.
static int runOwForce(const char* romPath, const char* statePath, int world, const char* outPath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  uint8_t* r = s->ram;
  for (int f = 0; f < 10; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  int loc = 0x1F0 + world;
  r[0x0100] = (uint8_t)loc; r[0x0101] = (uint8_t)(loc >> 8);
  r[0x0102] = 96; r[0x0103] = 64;                 // arrival cell (8px units): mid-map; adjusted after
  r[0x0104] = 0;
  s->cpu->k = 0xC2; s->cpu->pc = 0x0000;          // the engine entry the field's JML takes
  // CT_OWWRITEWATCH=<hexaddr>: report every CPU write to that WRAM address during the world load, with the
  // writer PC. A world load is the only event that repopulates the $7E1B00 page.
  const char* wwEnv = getenv("CT_OWWRITEWATCH");
  unsigned wwAdr = wwEnv ? (unsigned)strtoul(wwEnv, NULL, 16) : 0;
  if (wwEnv) { CtOracleInstallWriteHook(s); CtWriteLogStart(); }
  for (int f = 0; f < 240; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  if (wwEnv) {
    CtWriteLogStop();
    const CtWrite* log = CtWriteLogData();
    int n = CtWriteLogCount(), hits = 0;
    printf("owforce: write-watch $%04X over %d logged writes:\n", wwAdr, n);
    for (int i = 0; i < n && hits < 24; i++) {
      int wo = ctWramOff(log[i].adr);
      if (wo < 0 || (unsigned)wo != wwAdr) continue;
      printf("owforce:   [%d] $%04X = %02X   by %02X/%04X\n", hits, wwAdr, log[i].val, log[i].bank, log[i].pc);
      hits++;
    }
    if (!hits) printf("owforce:   NO CPU write to $%04X was logged -- it is not written by an instruction\n", wwAdr);
  }
  int nloc = r[0x0100] | (r[0x0101] << 8);
  printf("owforce: world %d -> loc=%03X player=(%d,%d) cam=(%d,%d)\n", world, nloc,
         r[0x0D84] | (r[0x0D85] << 8), r[0x0D88] | (r[0x0D89] << 8),
         r[0x20] | (r[0x21] << 8), r[0x26] | (r[0x27] << 8));
  char path[600];
  size_t fbsize = 512 * 480 * 4;
  uint8_t* fb = (uint8_t*)malloc(fbsize);
  snes_setPixels(s, fb);
  snprintf(path, sizeof(path), "%s.fb.raw", outPath);
  FILE* fp = fopen(path, "wb"); if (fp) { fwrite(fb, fbsize, 1, fp); fclose(fp); }
  free(fb);
  snprintf(path, sizeof(path), "%s.wram", outPath);
  fp = fopen(path, "wb"); if (fp) { fwrite(s->ram, 0x20000, 1, fp); fclose(fp); }
  snprintf(path, sizeof(path), "%s.vram", outPath);
  fp = fopen(path, "wb"); if (fp) { fwrite(s->ppu->vram, CT_VRAM_SIZE, 1, fp); fclose(fp); }
  StateHandler* sh = sh_init(true, NULL, 0);
  snes_handleState(s, sh);
  if (CtLakeStateSavePath(outPath, sh->data, sh->offset) != 0)
    printf("owforce: FAIL writing savestate '%s'\n", outPath);
  sh_free(sh);
  printf("owforce: state+dumps -> %s (+.wram +.vram +.fb.raw)\n", outPath);
  CtOracleDestroy(s); free(rom);
  return (nloc == loc) ? 0 : 1;
}

// --owsprite: the overworld player atlas, keyed by OBJ tile name. The player's pose is the lead block's anim
// descriptor (world.c CtWorldLeadAnimFrame: C2/3404 -> C2/1CDA -> C2/0E1D), one 16x16 OBJ piece naming a tile in
// the high name table (OBSEL $60: names $100.. at VRAM byte $2000), drawn with the palette in the lead's attr
// +0F ($A8 -> OBJ palette 4). The atlas is every 16x16 tile the lead's scripts can name, walked from the ROM's
// tables (C2:39AA stand ids, C2:397F walk ids, +$0C for Magus, $A2 the fidget) through their op-4 descriptors and
// decoded from the state's VRAM and CGRAM. Output <out>.spr: [n u8] then per frame {fac=$FE, par=name lo,
// mov=name hi, w=16, h=16, ox=0, oy=0, 16*16*4 RGBA}; field.c picks the frame by name and applies dX/dY and flips.
static int runOwSprite(const char* romPath, const char* statePath, const char* outPath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  int lead = 0;
  for (int b = 0x0B30; b < 0x1B30; b += 0x40)
    if ((r[b] | (r[b + 1] << 8)) == 0x3404) { lead = b; break; }
  if (!lead) { printf("owsprite: no lead block (handler $3404) in this state\n"); CtOracleDestroy(s); free(rom); return 1; }
  int attr = r[lead + 0x0F], pal = 128 + ((attr >> 1) & 7) * 16;
  // the ids the interactive lead path installs (C2/3987 stand, C2/3953 walk, C2/35CB fidget; +$0C = Magus)
  static const uint8_t IDS[] = { 0x03, 0x00, 0x06, 0x09, 0x04, 0x05, 0x01, 0x02, 0x07, 0x08, 0x0A, 0x0B,
                                 0x0F, 0x0C, 0x12, 0x15, 0x10, 0x11, 0x0D, 0x0E, 0x13, 0x14, 0x16, 0x17, 0xA2 };
  int names[64], nn = 0;
  for (size_t i = 0; i < sizeof IDS; i++) {
    int pc = rom[0x03E000 + IDS[i] * 2] | (rom[0x03E000 + IDS[i] * 2 + 1] << 8);   // C2/1CDA: LDA $C3E000,X (file 0x03E000)
    for (int guard = 0; guard < 32; guard++) {                                     // walk the script's op list
      const uint8_t* op = rom + 0x030000 + (pc & 0xFFFF);
      if (op[0] == 0x04) {                                                         // SHOW descriptor
        const uint8_t* dsc = rom + 0x030000 + (op[1] | (op[2] << 8));
        for (int k = 0; k < dsc[0]; k++) {
          int nm = (dsc[1 + k * 4 + 2] | (dsc[1 + k * 4 + 3] << 8)) & 0x1FF, seen = 0;
          for (int j = 0; j < nn; j++) if (names[j] == nm) seen = 1;
          if (!seen && nn < 64) names[nn++] = nm;
        }
        pc += 4;
      } else if (op[0] == 0x05 || op[0] <= 0x02) pc += 2;
      else break;                                                                  // op 3 = the loop, or unknown
    }
  }
  typedef struct { uint8_t fac, par, mov, w, h; int8_t ox, oy; uint8_t px[16 * 16 * 4]; } Frame;
  static Frame fr[64]; int nfr = 0;
  const uint8_t* vb = (const uint8_t*)s->ppu->vram;
  for (int i = 0; i < nn; i++) {
    Frame* cur = &fr[nfr]; memset(cur, 0, sizeof *cur);
    cur->fac = 0xFE; cur->par = (uint8_t)(names[i] & 0xFF); cur->mov = (uint8_t)(names[i] >> 8); cur->w = 16; cur->h = 16;
    int base = (names[i] & 0x100) ? 0x2000 : 0;                                   // OBSEL $60: the second name table
    int opaque = 0;
    for (int py = 0; py < 16; py++)
      for (int pxx = 0; pxx < 16; pxx++) {
        int ch = ((names[i] & 0xFF) + (pxx >> 3) + (py >> 3) * 0x10) & 0xFF;      // OBJ name rows of 16
        int ba = base + ch * 32, row = py & 7, kk = 7 - (pxx & 7);
        uint8_t b0 = vb[ba + row * 2], b1 = vb[ba + row * 2 + 1], b2 = vb[ba + 16 + row * 2], b3 = vb[ba + 16 + row * 2 + 1];
        uint8_t v4 = (uint8_t)(((b0 >> kk) & 1) | (((b1 >> kk) & 1) << 1) | (((b2 >> kk) & 1) << 2) | (((b3 >> kk) & 1) << 3));
        if (!v4) continue;
        uint16_t cw = s->ppu->cgram[pal + v4];
        uint8_t* d = cur->px + (py * 16 + pxx) * 4;
        d[0] = (uint8_t)(((cw & 31) << 3) | ((cw & 31) >> 2));
        d[1] = (uint8_t)((((cw >> 5) & 31) << 3) | (((cw >> 5) & 31) >> 2));
        d[2] = (uint8_t)((((cw >> 10) & 31) << 3) | (((cw >> 10) & 31) >> 2));
        d[3] = 255; opaque++;
      }
    if (opaque) nfr++;
  }
  char path[600]; snprintf(path, sizeof path, "%s.spr", outPath);
  FILE* fp = fopen(path, "wb");
  if (fp) {
    fputc(nfr, fp);
    for (int k = 0; k < nfr; k++) {
      fputc(fr[k].fac, fp); fputc(fr[k].par, fp); fputc(fr[k].mov, fp);
      fputc(fr[k].w, fp); fputc(fr[k].h, fp); fputc((uint8_t)fr[k].ox, fp); fputc((uint8_t)fr[k].oy, fp);
      fwrite(fr[k].px, (size_t)fr[k].w * fr[k].h * 4, 1, fp);
    }
    fclose(fp);
  }
  printf("owsprite: lead %04X attr %02X (OBJ pal %d): %d tile(s) -> %s.spr  (", lead, attr, (attr >> 1) & 7, nfr, outPath);
  for (int k = 0; k < nfr; k++) printf("%03X ", fr[k].par | (fr[k].mov << 8));
  printf(")\n");
  CtOracleDestroy(s); free(rom);
  return nfr ? 0 : 1;
}

// --owboat: the coastal boat sprite, captured without navigating. The 1000 AD overworld has a parked ambient
// object (script@0E04, attr +0F = 0xB4) that bobs a 32x32 ship in place; its anim sub-VM (bank C3 bytecode at
// block +0B/0C) ticks every frame even off screen, so its anim PCs are read from the loaded state, dereferenced
// in the ROM to OAM sprite lists, and decoded from the resident OBJ VRAM. Output <out>.spr feeds
// extract_assets.py -> CT_ASSET_WORLDSPR id 2 -> field.c worldCompose.
static int runOwBoat(const char* romPath, const char* statePath, const char* outPath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  #define C3(addr) rom[0x030000 + (addr)]
  // Assemble one ambient object's sprite into a frame atlas (OWBOAT_OBJ = script addr, default 0x0E04, the
  // boat): collect its anim PCs in bob order, dereference each (op 04 -> sprite list [count {yoff xoff tile
  // attr}]), draw every 16x16 sub-sprite at its offset on a shared canvas, decoded from OBJ VRAM in the object's
  // palette ((+0F>>1)&7). Writes <out>.spr (WORLDSPR layout: nframes, then per frame [idx,0,0,w,h,ox,oy] + w*h*4).
  const uint8_t* vb = (const uint8_t*)s->ppu->vram;
  int target = getenv("OWBOAT_OBJ") ? (int)strtol(getenv("OWBOAT_OBJ"), NULL, 16) : 0x0E04;
  int tb = -1;
  for (int b = 0x0B30; b < 0x1B30; b += 0x40)
    if ((r[b] | (r[b + 1] << 8)) == 0x0F63 && (r[b + 7] | (r[b + 8] << 8)) == target) { tb = b; break; }
  if (tb < 0) { printf("owboat: no object with script@%04X\n", target); CtOracleDestroy(s); free(rom); return 1; }
  int paln = (r[tb + 0x0F] >> 1) & 7, pal = 128 + paln * 16;
  // gather distinct anim PCs in first-seen order
  int pcs[16], npc = 0;
  for (int f = 0; f < 180 && npc < 16; f++) {
    s->input1->currentState = 0; CtOracleRunFrame(s);
    int pc = r[tb + 0x0B] | (r[tb + 0x0C] << 8);
    if (r[tb + 0x0D] != 0xC3) continue;
    int dup = 0; for (int k = 0; k < npc; k++) if (pcs[k] == pc) dup = 1;
    if (!dup) pcs[npc++] = pc;
  }
  // canvas: 48x48 centered (offsets are small signed); anchor at (24,24)
  int CWp = 48, CHp = 48, ANC = 24;
  typedef struct { uint8_t px[48 * 48 * 4]; int used; } BoatFrame;
  static BoatFrame bf[16]; int nbf = 0;
  printf("owboat: target script@%04X block=%04X pal=%d, %d anim steps\n", target, tb, paln, npc);
  for (int k = 0; k < npc; k++) {
    int pc = pcs[k]; if (C3(pc) != 0x04) continue;
    int sp = C3(pc + 1) | (C3(pc + 2) << 8), cnt = C3(sp);
    BoatFrame cur; memset(&cur, 0, sizeof cur);
    printf("  step %d PC C3:%04X count=%d:", k, pc, cnt);
    for (int u = 0; u < cnt; u++) {
      int xoff = (int8_t)C3(sp + 1 + u * 4 + 0), yoff = (int8_t)C3(sp + 1 + u * 4 + 1);  // [xoff,yoff,tile,attr]
      int tile = C3(sp + 1 + u * 4 + 2), attr = C3(sp + 1 + u * 4 + 3);
      int fx = (attr >> 6) & 1, fy = (attr >> 7) & 1, nameBit = attr & 1;
      printf(" {t%02X @%d,%d a%02X}", tile, xoff, yoff, attr);
      for (int py = 0; py < 16; py++)
        for (int pxx = 0; pxx < 16; pxx++) {
          int sxp = fx ? 15 - pxx : pxx, syp = fy ? 15 - py : py;
          int t = (tile + (sxp / 8) + (syp / 8) * 0x10) & 0xFF;
          int ba = t * 32 + (nameBit ? 0x2000 : 0), row = syp & 7, kk = 7 - (sxp & 7);
          uint8_t b0 = vb[ba + row * 2], b1 = vb[ba + row * 2 + 1], b2 = vb[ba + 16 + row * 2], b3 = vb[ba + 16 + row * 2 + 1];
          uint8_t v4 = (uint8_t)(((b0 >> kk) & 1) | (((b1 >> kk) & 1) << 1) | (((b2 >> kk) & 1) << 2) | (((b3 >> kk) & 1) << 3));
          if (!v4) continue;
          int X = ANC + xoff + pxx, Y = ANC + yoff + py;
          if (X < 0 || X >= CWp || Y < 0 || Y >= CHp) continue;
          uint16_t cw = s->ppu->cgram[pal + v4];
          uint8_t* d = cur.px + ((size_t)Y * CWp + X) * 4;
          d[0] = (uint8_t)(((cw & 31) << 3) | ((cw & 31) >> 2));
          d[1] = (uint8_t)((((cw >> 5) & 31) << 3) | (((cw >> 5) & 31) >> 2));
          d[2] = (uint8_t)((((cw >> 10) & 31) << 3) | (((cw >> 10) & 31) >> 2));
          d[3] = 255; cur.used = 1;
        }
    }
    printf("\n");
    if (cur.used) bf[nbf++] = cur;
  }
  // crop to the common bounding box across all frames (so the boat sits tight in the .spr)
  int minx = CWp, miny = CHp, maxx = 0, maxy = 0;
  for (int k = 0; k < nbf; k++)
    for (int Y = 0; Y < CHp; Y++)
      for (int X = 0; X < CWp; X++)
        if (bf[k].px[((size_t)Y * CWp + X) * 4 + 3]) {
          if (X < minx) minx = X; if (X > maxx) maxx = X; if (Y < miny) miny = Y; if (Y > maxy) maxy = Y;
        }
  int ow = maxx - minx + 1, oh = maxy - miny + 1;
  char path[600]; snprintf(path, sizeof path, "%s.spr", outPath);
  FILE* fp = fopen(path, "wb");
  if (fp) {
    fputc(nbf, fp);
    for (int k = 0; k < nbf; k++) {
      fputc(k, fp); fputc(0, fp); fputc(0, fp);
      fputc(ow, fp); fputc(oh, fp); fputc((uint8_t)(minx - ANC), fp); fputc((uint8_t)(miny - ANC), fp);
      for (int Y = miny; Y <= maxy; Y++)
        fwrite(bf[k].px + ((size_t)Y * CWp + minx) * 4, (size_t)ow * 4, 1, fp);
    }
    fclose(fp);
  }
  printf("owboat: %d frames %dx%d (anchor offset %d,%d) -> %s.spr\n",
         nbf, ow, oh, minx - ANC, miny - ANC, outPath);
  #undef C3
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --owbirdtrack: follow one long-lived bird for N frames (position, 16.16 velocity, anim pointer/state B+0B/0E,
// OAM tile) to see velocity changes (turning) and the flap cadence the anim sub-VM produces.
static int runOwBirdTrack(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  int b = 0x0FB0;                                  // the (462,424) bird: longest expected lifetime
  printf("tracking obj %04X script=%04X\n", b, r[b + 7] | (r[b + 8] << 8));
  uint16_t pvf[4] = { 0, 0, 0, 0 };
  uint16_t pAnim = 0xFFFF;
  int lastTile = -1, tileFlips = 0;
  char seq[100]; int nseq = 0;
  for (int f = 0; f < 1400; f++) {
    s->input1->currentState = 0;
    CtOracleRunFrame(s);
    if ((r[b] | (r[b + 1] << 8)) != 0x0F63) { printf("  f%d DIED at pos=(%d,%d)\n", f, r[b + 0x14] | (r[b + 0x15] << 8), r[b + 0x18] | (r[b + 0x19] << 8)); break; }
    uint16_t vf[4] = { (uint16_t)(r[b + 0x1A] | (r[b + 0x1B] << 8)), (uint16_t)(r[b + 0x1C] | (r[b + 0x1D] << 8)),
                       (uint16_t)(r[b + 0x1E] | (r[b + 0x1F] << 8)), (uint16_t)(r[b + 0x20] | (r[b + 0x21] << 8)) };
    if (memcmp(vf, pvf, sizeof vf) != 0) {
      printf("  f%-4d VEL CHANGE -> vx=%04X.%04X vy=%04X.%04X pos=(%d,%d) pc=%04X anim=%04X st=%02X\n",
             f, vf[1], vf[0], vf[3], vf[2],
             r[b + 0x14] | (r[b + 0x15] << 8), r[b + 0x18] | (r[b + 0x19] << 8),
             r[b + 7] | (r[b + 8] << 8), r[b + 0x0B] | (r[b + 0x0C] << 8), r[b + 0x0E]);
      memcpy(pvf, vf, sizeof vf);
    }
    uint16_t an = (uint16_t)(r[b + 0x0B] | (r[b + 0x0C] << 8));
    if (an != pAnim) { printf("  f%-4d animptr -> %04X (st=%02X)\n", f, an, r[b + 0x0E]); pAnim = an; }
    // find this bird's OAM tile by screen pos
    int sx = ((r[b + 0x14] | (r[b + 0x15] << 8)) - (r[0x22] | (r[0x23] << 8)) + 1536 * 2) % 1536;
    int sy = ((r[b + 0x18] | (r[b + 0x19] << 8)) - (r[0x28] | (r[0x29] << 8)) + 1024 * 2) % 1024;
    if (sx < 256 && sy < 224 && nseq < 99) {
      for (int i = 0; i < 128; i++) {
        int ox = s->ppu->oam[i * 2] & 0xFF, oy = (s->ppu->oam[i * 2] >> 8) & 0xFF;
        if (oy >= 0xE0) continue;
        if (ox > sx - 14 && ox < sx + 6 && oy > sy - 14 && oy < sy + 6) {
          int tile = s->ppu->oam[i * 2 + 1] & 0xFF;
          if (tile != lastTile) { if (f < 200) seq[nseq++] = (char)('A' + (tile & 15)); lastTile = tile; tileFlips++; }
          break;
        }
      }
    }
  }
  seq[nseq] = 0;
  printf("tile-change seq (first 200f): %s  (total tile changes: %d)\n", seq, tileFlips);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --owspawnwatch: watch the overworld for new object spawns (any handler): frame, block, handler, script ptr,
// position and velocity of every block that comes alive, plus the registered-script slots. OWSPAWN_BTN = a
// d-pad button to hold (hex).
static int runOwSpawnWatch(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  uint16_t btn = 0;
  if (getenv("OWSPAWN_BTN")) btn = (uint16_t)strtol(getenv("OWSPAWN_BTN"), NULL, 16);
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  uint16_t prevH[64];
  for (int k = 0; k < 64; k++) prevH[k] = (uint16_t)(r[0x0B30 + k * 0x40] | (r[0x0B31 + k * 0x40] << 8));
  int shown = 0;
  for (int f = 0; f < 1800 && shown < 40; f++) {
    s->input1->currentState = btn;
    CtOracleRunFrame(s);
    for (int k = 0; k < 64; k++) {
      int b = 0x0B30 + k * 0x40;
      uint16_t h = (uint16_t)(r[b] | (r[b + 1] << 8));
      if (h != prevH[k]) {
        if (h)
          printf("  f%-4d SPAWN @%04X handler=%04X script=%02X:%04X pos=(%d,%d) vel=(%04X.%04X,%04X.%04X) regs=%04X/%04X/%04X/%04X\n",
                 f, b, h, r[b + 9], r[b + 7] | (r[b + 8] << 8),
                 r[b + 0x14] | (r[b + 0x15] << 8), r[b + 0x18] | (r[b + 0x19] << 8),
                 r[b + 0x1C] | (r[b + 0x1D] << 8), r[b + 0x1A] | (r[b + 0x1B] << 8),
                 r[b + 0x20] | (r[b + 0x21] << 8), r[b + 0x1E] | (r[b + 0x1F] << 8),
                 r[0x1B3B] | (r[0x1B3C] << 8), r[0x1B3D] | (r[0x1B3E] << 8),
                 r[0x1B3F] | (r[0x1B40] << 8), r[0x1B41] | (r[0x1B42] << 8));
        else
          printf("  f%-4d death @%04X (was %04X)\n", f, b, prevH[k]);
        prevH[k] = h;
        shown++;
      }
    }
  }
  printf("owspawnwatch: done (%d events)\n", shown);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --ppuregs: print the PPU layer setup (mode, per-BG tilemap/char addresses) after loading a savestate and
// running a --btnscript.
static int runPpuRegs(const char* romPath, const char* statePath, const char* btnScript) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  if (btnScript) {
    CtBtnScript bs = { btnScript }; uint16_t b; int n;
    while (ctBtnNext(&bs, &b, &n))
      for (int f = 0; f < n; f++) { s->input1->currentState = b; CtOracleRunFrame(s); }
  }
  printf("mode=%d brightness=%d\n", s->ppu->mode, s->ppu->brightness);
  printf("mosaic size=%d bg=%d%d%d%d\n", s->ppu->mosaicSize, s->ppu->bgLayer[0].mosaicEnabled, s->ppu->bgLayer[1].mosaicEnabled,
         s->ppu->bgLayer[2].mosaicEnabled, s->ppu->bgLayer[3].mosaicEnabled);   /* $2106: size-1 in bits 4-7, BG enables in bits 0-3 */
  for (int i = 0; i < 4; i++)
    printf("BG%d tilemapAdr=%04X(w) tileAdr=%04X(w) big=%d wider=%d higher=%d hS=%d vS=%d\n", i + 1,
           s->ppu->bgLayer[i].tilemapAdr, s->ppu->bgLayer[i].tileAdr, s->ppu->bgLayer[i].bigTiles,
           s->ppu->bgLayer[i].tilemapWider, s->ppu->bgLayer[i].tilemapHigher,
           s->ppu->bgLayer[i].hScroll, s->ppu->bgLayer[i].vScroll);
  printf("CGRAM[0..47]:");
  for (int i = 0; i < 48; i++) printf(" %04X", s->ppu->cgram[i]);
  printf("%c", 10);
  FILE* fp = fopen("build/ppuregs.cgram", "wb");
  if (fp) { fwrite(s->ppu->cgram, 2, 256, fp); fclose(fp); }
  fp = fopen("build/ppuregs.oam", "wb");
  if (fp) { fwrite(s->ppu->oam, 2, 512, fp); fwrite(s->ppu->highOam, 1, 32, fp); fclose(fp); }
  // Mode 7 and colour math. The $C3 title overlay drives BG1 through the mode-7 registers every frame (matrix
  // from $7E:005A-0061, scroll from $7E:0A02/0A04; disasm/notes/title_intro.md); the rotation centre is
  // write-only with no WRAM shadow, so the PPU's own value is reported.
  printf("m7: A=%d B=%d C=%d D=%d X=%d Y=%d hofs=%d vofs=%d largeField=%d charFill=%d xFlip=%d yFlip=%d extBg=%d\n",
         (int16_t)s->ppu->m7matrix[0], (int16_t)s->ppu->m7matrix[1], (int16_t)s->ppu->m7matrix[2],
         (int16_t)s->ppu->m7matrix[3], (int16_t)s->ppu->m7matrix[4], (int16_t)s->ppu->m7matrix[5],
         (int16_t)s->ppu->m7matrix[6], (int16_t)s->ppu->m7matrix[7], s->ppu->m7largeField, s->ppu->m7charFill,
         s->ppu->m7xFlip, s->ppu->m7yFlip, s->ppu->m7extBg);
  printf("math: clip=%d preventMath=%d subtract=%d half=%d fixed=(%d,%d,%d) addSub=%d TM=%d%d%d%d%d TS=%d%d%d%d%d\n",
         s->ppu->clipMode, s->ppu->preventMathMode, s->ppu->subtractColor, s->ppu->halfColor,
         s->ppu->fixedColorR, s->ppu->fixedColorG, s->ppu->fixedColorB, s->ppu->addSubscreen,
         s->ppu->layer[0].mainScreenEnabled, s->ppu->layer[1].mainScreenEnabled,
         s->ppu->layer[2].mainScreenEnabled, s->ppu->layer[3].mainScreenEnabled,
         s->ppu->layer[4].mainScreenEnabled, s->ppu->layer[0].subScreenEnabled,
         s->ppu->layer[1].subScreenEnabled, s->ppu->layer[2].subScreenEnabled,
         s->ppu->layer[3].subScreenEnabled, s->ppu->layer[4].subScreenEnabled);
  printf("objSize=%d objTileAdr1=%04X objTileAdr2=%04X\n", s->ppu->objSize, s->ppu->objTileAdr1, s->ppu->objTileAdr2);
  for (int b = 0; b < 4; b++)
    printf("bg%d: map=%04X chr=%04X big=%d/%d scroll=(%d,%d)\n", b + 1, s->ppu->bgLayer[b].tilemapAdr,
           s->ppu->bgLayer[b].tileAdr, s->ppu->bgLayer[b].tilemapWider, s->ppu->bgLayer[b].tilemapHigher,
           s->ppu->bgLayer[b].hScroll, s->ppu->bgLayer[b].vScroll);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --hdma: dump the active HDMA channels of a loaded state and decode each table into its per-scanline writes
// (the overworld's COLDATA ocean gradient, window/brightness ramps). Per channel: the $21xx target, transfer
// mode, direct/indirect, the table address, then the decoded (lineCount, repeat, bytes) entries with a running
// scanline count. $2132 (COLDATA) channels also decode each byte's B/G/R enables and 5-bit intensity.
static int runHdmaProbe(const char* romPath, const char* statePath, const char* btnScript) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  if (btnScript) {
    CtBtnScript bs = { btnScript }; uint16_t b; int n;
    while (ctBtnNext(&bs, &b, &n))
      for (int f = 0; f < n; f++) { s->input1->currentState = b; CtOracleRunFrame(s); }
  } else CtOracleRunFrame(s);
  static const int UNITS[8] = { 1, 2, 2, 4, 4, 4, 2, 4 };     // bytes per HDMA transfer, by mode
  // The colour-math state first: if no HDMA channel drives $2132, the fixed colour is a static register.
  printf("colormath: cgadsub=%02X (half=%d sub=%d | bg1=%d bg2=%d bg3=%d bg4=%d obj=%d bd=%d)"
         " cgwsel=%02X fixed=(%d,%d,%d)\n",
         (s->ppu->halfColor ? 0x40 : 0) | (s->ppu->subtractColor ? 0x80 : 0)
           | (s->ppu->mathEnabled[0] ? 1 : 0) | (s->ppu->mathEnabled[1] ? 2 : 0)
           | (s->ppu->mathEnabled[2] ? 4 : 0) | (s->ppu->mathEnabled[3] ? 8 : 0)
           | (s->ppu->mathEnabled[4] ? 0x10 : 0) | (s->ppu->mathEnabled[5] ? 0x20 : 0),
         s->ppu->halfColor, s->ppu->subtractColor,
         s->ppu->mathEnabled[0], s->ppu->mathEnabled[1], s->ppu->mathEnabled[2],
         s->ppu->mathEnabled[3], s->ppu->mathEnabled[4], s->ppu->mathEnabled[5],
         (s->ppu->addSubscreen ? 2 : 0) | (s->ppu->preventMathMode & 3),
         s->ppu->fixedColorR, s->ppu->fixedColorG, s->ppu->fixedColorB);
  for (int ch = 0; ch < 8; ch++) {
    DmaChannel* c = &s->dma->channel[ch];
    printf("  ch%d: hdmaActive=%d dmaActive=%d bAdr=$21%02X mode=%d ind=%d table=%02X:%04X\n",
           ch, c->hdmaActive, c->dmaActive, c->bAdr, c->mode, c->indirect, c->aBank, c->aAdr);
  }
  int any = 0;
  for (int ch = 0; ch < 8; ch++) {
    DmaChannel* c = &s->dma->channel[ch];
    if (!c->hdmaActive) continue;
    any = 1;
    printf("hdma ch%d: $21%02X mode=%d %s table=%02X:%04X indBank=%02X rep=%d term=%d\n",
           ch, c->bAdr, c->mode, c->indirect ? "INDIRECT" : "direct", c->aBank, c->tableAdr,
           c->indBank, c->repCount, c->terminated);
    // Walk the table from its programmed start ($43x2/3 = aAdr, which the per-frame HDMA init reloads into
    // tableAdr): a line-count byte (bit 7 = repeat, bits 0-6 = count), then the data, inline for direct or a
    // 16-bit pointer into indBank for indirect. 0x00 ends the table.
    uint32_t tp = ((uint32_t)c->aBank << 16) | c->aAdr;
    int line = 0, entries = 0;
    while (entries < 64) {
      uint8_t lc = snes_read(s, tp++); if (!lc) break;
      int rep = (lc & 0x80) ? 1 : 0, cnt = lc & 0x7F;
      uint32_t src;
      if (c->indirect) { uint16_t p = (uint16_t)(snes_read(s, tp) | (snes_read(s, tp + 1) << 8));
                         tp += 2; src = ((uint32_t)c->indBank << 16) | p; }
      else { src = tp; tp += (uint32_t)UNITS[c->mode] * (rep ? cnt : 1); }
      printf("    line %3d..%3d  %s x%-3d :", line, line + cnt - 1, rep ? "rep " : "hold", cnt);
      int show = rep ? cnt : 1;
      for (int k = 0; k < show && k < 8; k++)
        for (int u = 0; u < UNITS[c->mode]; u++) {
          uint8_t v = snes_read(s, src + (uint32_t)k * UNITS[c->mode] + u);
          if (c->bAdr == 0x32) printf(" %c%c%c%02d", (v & 0x20) ? 'R' : '-', (v & 0x40) ? 'G' : '-',
                                      (v & 0x80) ? 'B' : '-', v & 0x1F);
          else printf(" %02X", v);
        }
      if (show > 8) printf(" ...");
      printf("\n");
      line += cnt; entries++;
    }
  }
  if (!any) printf("hdma: no active channels AT THIS SAMPLE POINT (a frame boundary is inside\n"
                   "  vblank, where the ROM may legitimately hold HDMAEN clear) -- the per-scanline\n"
                   "  TRACE below is the authoritative measurement of what the registers actually do.\n");
  // Per-scanline register trace: step the CPU through one frame and sample, at every vPos change, the fixed
  // colour ($2132), the math enables ($2131) and the main/sub screens ($212C/$212D), collapsing identical lines
  // into bands. This measures the effect directly, independent of the HDMA tables.
  printf("scanline trace (one frame):\n");
  // The loaded state sits in vblank (vPos ~225+), so first run until the counter wraps to the next frame's top.
  { int prevV = s->vPos;
    for (int guard = 0; guard < 4000000; guard++) { CtOracleStep(s);
      if (s->vPos < prevV) break; prevV = s->vPos; } }
  int lastV = -1, bandFrom = -1;
  char prevSig[320] = "", curSig[320] = "";
  for (int guard = 0; guard < 4000000; guard++) {
    int v = s->vPos;
    if (v >= 225) break;                                     // visible region done
    CtOracleStep(s);
    if (v == lastV) continue;
    lastV = v;
    int tm = 0, ts = 0;
    for (int i = 0; i < 5; i++) { if (s->ppu->layer[i].mainScreenEnabled) tm |= 1 << i;
                                  if (s->ppu->layer[i].subScreenEnabled) ts |= 1 << i; }
    int math = 0;
    for (int i = 0; i < 6; i++) if (s->ppu->mathEnabled[i]) math |= 1 << i;
    int n = snprintf(curSig, sizeof curSig, "fixed=(%2d,%2d,%2d) math=%02X half=%d sub=%d TM=%02X TS=%02X",
             s->ppu->fixedColorR, s->ppu->fixedColorG, s->ppu->fixedColorB,
             math, s->ppu->halfColor, s->ppu->subtractColor, tm, ts);
    // HDMA_TRACE_BG=1: also the three BG scrolls and the window state, so a shape drawn by per-line scroll or
    // window positions shows as bands too. Unset, the output is unchanged.
    { static int bgTr = -1; if (bgTr < 0) { const char* e = getenv("HDMA_TRACE_BG"); bgTr = (e && *e) ? 1 : 0; }
      if (bgTr && n > 0 && n < (int)sizeof curSig) {
        int tmw = 0, tsw = 0, w1 = 0, w2 = 0;
        for (int i = 0; i < 5; i++) { if (s->ppu->layer[i].mainScreenWindowed) tmw |= 1 << i;
                                      if (s->ppu->layer[i].subScreenWindowed) tsw |= 1 << i; }
        for (int i = 0; i < 6; i++) { if (s->ppu->windowLayer[i].window1enabled) w1 |= 1 << i;
                                      if (s->ppu->windowLayer[i].window2enabled) w2 |= 1 << i; }
        snprintf(curSig + n, sizeof curSig - (size_t)n,
                 " bg1=(%d,%d) bg2=(%d,%d) bg3=(%d,%d) W1=%d..%d W2=%d..%d w1en=%02X w2en=%02X TMW=%02X TSW=%02X clip=%d"
                 " inv3=%d%d log3=%d inv5=%d%d log5=%d en5=%d%d prevent=%d mode=%d bg3prio=%d",
                 s->ppu->bgLayer[0].hScroll, s->ppu->bgLayer[0].vScroll, s->ppu->bgLayer[1].hScroll,
                 s->ppu->bgLayer[1].vScroll, s->ppu->bgLayer[2].hScroll, s->ppu->bgLayer[2].vScroll,
                 s->ppu->window1left, s->ppu->window1right, s->ppu->window2left, s->ppu->window2right,
                 w1, w2, tmw, tsw, s->ppu->clipMode,
                 s->ppu->windowLayer[2].window1inversed, s->ppu->windowLayer[2].window2inversed, s->ppu->windowLayer[2].maskLogic,
                 s->ppu->windowLayer[5].window1inversed, s->ppu->windowLayer[5].window2inversed, s->ppu->windowLayer[5].maskLogic,
                 s->ppu->windowLayer[5].window1enabled, s->ppu->windowLayer[5].window2enabled, s->ppu->preventMathMode,
                 s->ppu->mode, s->ppu->bg3priority);
      } }
    if (strcmp(curSig, prevSig)) {
      if (bandFrom >= 0) printf("  lines %3d..%3d  %s\n", bandFrom, v - 1, prevSig);
      snprintf(prevSig, sizeof prevSig, "%s", curSig);
      bandFrom = v;
    }
  }
  if (bandFrom >= 0) printf("  lines %3d..224  %s\n", bandFrom, prevSig);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --checkowobj: the ambient object VM (CtWorldAmbientFrame) over a private WRAM copy in lockstep with the
// oracle (idle, static camera). Compares each script-VM object's script pointer, wait counter, position and
// velocity per frame while alive on both sides, its death (the 78A1 off-screen check feeding op 52), and the
// anim sub-VM fields (+0B..+0E, +26, C2/0E1D). Not ported: spawning native-handler children.
static int runCheckOwObj(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static uint8_t my[0x20000];
  memcpy(my, r, sizeof my);
  memcpy(my + 0x1E000, rom + 0xFE00, 0x100);        // stage the spawner ROM tables (RNG + launch
  memcpy(my + 0x1E100, rom + 0x06F640, 0x80);       // velocities) where the C natives read them
  CtWorldCam cam; CtWorldCamSeed(&cam, r);
  int tracked[64], nt = 0;
  for (int b = 0x0B30; b < 0x1B30; b += 0x40)
    if ((r[b] | (r[b + 1] << 8)) == 0x0F63) tracked[nt++] = b;
  // Op 0x30 (C2/1CDA) on its own: the ambient objects in every capture are seeded with their anim pointer
  // resolved, so no scene-driven check re-executes the op. C2/1CDA indexes its table ($C3E000) directly by the
  // 8-bit id, so the port is asked for the seven era ids and compared with the ROM's table bytes (file offset
  // 0x3E000 + id*2).
  { static const unsigned short want[7] = { 0xF836, 0xF83A, 0xF83E, 0xF842, 0xF846, 0xF84A, 0xF84E };
    int bad = 0;
    printf("checkowobj: op30 era $75..$7B ->");
    for (int k = 0; k < 7; k++) {
      unsigned got = CtWorldAnimPtrForId(0x75 + k);
      printf(" %04X", got);
      if (got != want[k]) bad++;
    }
    printf(" (%d wrong)\n", bad); }
  printf("checkowobj: %d script-VM objects tracked\n", nt);
  // +0B/+0C/+0D/+0E (the anim sub-VM's script pointer, bank and dwell) and +26 (the flag its sequences
  // INC/zero around the up-stroke) are compared (C2/0E1D is ported).
  static const int OFF[] = { 0x07, 0x08, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x12, 0x13, 0x14, 0x15,
                             0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x20,
                             0x21, 0x22, 0x26 };
  long checked = 0, bad = 0;
  int deaths = 0;
  // The ambient VM's sound requests ($1BE8-$1BEB, committed through C2/2ED9) leave every per-object field above
  // unchanged, so they are graded separately: both sides write the same WRAM image, so the mailbox is compared
  // directly on the frames where either side moves it, and counted in the signature.
  long sndO = 0, sndM = 0, sndBad = 0;
  uint8_t pO[4], pM[4];
  memcpy(pO, r + 0x1BE8, 4); memcpy(pM, my + 0x1BE8, 4);
  for (int f = 0; f < 1000; f++) {
    s->input1->currentState = 0;
    CtOracleRunFrame(s);
    CtWorldDrawListReset(my);                      // C2/032B: the draw list is emptied before every object pass
    CtWorldAmbientFrame(my, &cam, NULL);
    { int chO = memcmp(pO, r + 0x1BE8, 4) != 0, chM = memcmp(pM, my + 0x1BE8, 4) != 0;
      if (chO) sndO++;
      if (chM) sndM++;
      if ((chO || chM) && memcmp(r + 0x1BE8, my + 0x1BE8, 4) != 0) {
        if (sndBad < 6)
          printf("  SOUND MISMATCH f%d: oracle=%02X%02X%02X%02X mine=%02X%02X%02X%02X\n", f,
                 r[0x1BE8], r[0x1BE9], r[0x1BEA], r[0x1BEB], my[0x1BE8], my[0x1BE9], my[0x1BEA], my[0x1BEB]);
        sndBad++;
      }
      memcpy(pO, r + 0x1BE8, 4); memcpy(pM, my + 0x1BE8, 4); }
    for (int k = 0; k < nt; k++) {
      int b = tracked[k];
      if (b < 0) continue;
      int oa = (r[b] | (r[b + 1] << 8)) == 0x0F63, ma = (my[b] | (my[b + 1] << 8)) == 0x0F63;
      if (oa != ma) {
        if (bad < 12) printf("  DEATH MISMATCH f%d obj %04X: oracle alive=%d mine=%d (pc o=%04X m=%04X)\n",
                             f, b, oa, ma, r[b + 7] | (r[b + 8] << 8), my[b + 7] | (my[b + 8] << 8));
        bad++; tracked[k] = -1; continue;
      }
      if (!oa) { tracked[k] = -1; deaths++; continue; }
      for (int i = 0; i < (int)(sizeof(OFF) / sizeof(OFF[0])); i++) {
        checked++;
        if (r[b + OFF[i]] != my[b + OFF[i]]) {
          if (bad < 12) printf("  MISMATCH f%d obj %04X +%02X: oracle=%02X mine=%02X (pc o=%04X m=%04X)\n",
                               f, b, OFF[i], r[b + OFF[i]], my[b + OFF[i]],
                               r[b + 7] | (r[b + 8] << 8), my[b + 7] | (my[b + 8] << 8));
          bad++;
        }
      }
    }
  }
  printf("checkowobj: %ld fields over 1000 frames, %ld mismatches, %d matched deaths%s\n",
         checked, bad, deaths, bad ? "" : " -- EXACT");
  printf("checkowobj: sound requests $1BE8-$1BEB -- oracle %ld, mine %ld, %ld disagreements\n",
         sndO, sndM, sndBad);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --owballoons: capture the Leene's Square fair balloon sprites from the new-game intro pan. They are OBJ
// priority-3 sprites (attr bits 5-4 = 3) at OBJ char base $0000: the booth popper cycles $00/$02/$04/$06/$08
// (palette 0), the rising bunches are tile $0A (16x16, palettes 1/2/3). Settles to the fair hold (~f870) and
// captures the bunches only, deduped by (OAM tile, palette). The .spr header's byte 1 = tile and byte 2 = palette,
// so the renderer picks a frame from the live $0B30 object's +0F nibble and anim counter.
static int runOwBalloons(const char* romPath, const char* statePath, const char* outPath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  for (int f = 0; f < 870; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }  // settle to the fair hold
  typedef struct { uint8_t tile, pal, w; uint8_t px[16 * 16 * 4]; int seen; } BF;
  static BF bf[32]; int nbf = 0;
  for (int f = 0; f < 600; f++) {                           // long window: the spawner cycles all 4 bunch palettes (0/1/2/3)
    s->input1->currentState = 0;
    CtOracleRunFrame(s);
    for (int i = 0; i < 128; i++) {
      int oy = (s->ppu->oam[i * 2] >> 8) & 0xFF;
      if (oy >= 0xE0) continue;
      int tile = s->ppu->oam[i * 2 + 1] & 0xFF, attr = (s->ppu->oam[i * 2 + 1] >> 8) & 0xFF;
      if ((attr & 0x30) != 0x30) continue;                  // OBJ priority 3 only
      if (tile != 0x0A) continue;                           // the rising bunch only (char $0A, 16x16). Chars $00-$08
      // here are the coastal boat (it overwrites the explosion puffs in the new-game pan); tools/owbpal0.py supplies
      // the cream/white pop and the settled bunch palettes from anim_leenes_square.state, overwriting this.
      int curpal = (attr >> 1) & 7, fx = (attr >> 6) & 1, fy = (attr >> 7) & 1;
      int sz = 16;                                          // bunch only
      uint8_t px[16 * 16 * 4]; memset(px, 0, sizeof px);
      int any = 0;
      for (int py = 0; py < sz; py++)
        for (int pxx = 0; pxx < sz; pxx++) {
          int sxp = fx ? sz - 1 - pxx : pxx, syp = fy ? sz - 1 - py : py;
          int t = (tile + (sxp / 8) + (syp / 8) * 0x10) & 0xFF;   // 16x16 = 2x2 tiles; 8x8 = just the base tile
          int ba = t * 32 + ((attr & 1) ? 0x2000 : 0);           // attr&1 = char bit8 -> OBJ page 2 (objTileAdr2 = byte 0x2000)
          int row = syp & 7, kk = 7 - (sxp & 7);
          const uint8_t* vb = (const uint8_t*)s->ppu->vram;
          uint8_t b0 = vb[ba + row * 2], b1 = vb[ba + row * 2 + 1];
          uint8_t b2 = vb[ba + 16 + row * 2], b3 = vb[ba + 16 + row * 2 + 1];
          uint8_t v4 = (uint8_t)(((b0 >> kk) & 1) | (((b1 >> kk) & 1) << 1) | (((b2 >> kk) & 1) << 2) | (((b3 >> kk) & 1) << 3));
          if (!v4) continue;
          any = 1;
          uint16_t cw = s->ppu->cgram[128 + curpal * 16 + v4];
          uint8_t* d = px + (py * sz + pxx) * 4;
          d[0] = (uint8_t)(((cw & 31) << 3) | ((cw & 31) >> 2));
          d[1] = (uint8_t)((((cw >> 5) & 31) << 3) | (((cw >> 5) & 31) >> 2));
          d[2] = (uint8_t)((((cw >> 10) & 31) << 3) | (((cw >> 10) & 31) >> 2));
          d[3] = 255;
        }
      if (!any) continue;                                  // (char $08 is a blank tile -> never captured = the pop fade-out)
      int k;
      for (k = 0; k < nbf; k++) if (bf[k].tile == tile && bf[k].pal == curpal) break;
      if (k == nbf && nbf < 32) { bf[nbf].tile = (uint8_t)tile; bf[nbf].pal = (uint8_t)curpal; bf[nbf].w = (uint8_t)sz; memcpy(bf[nbf].px, px, sizeof px); bf[nbf].seen = 0; nbf++; }
      if (k < nbf) bf[k].seen++;
    }
  }
  char path[600]; snprintf(path, sizeof path, "%s.spr", outPath);
  FILE* fp = fopen(path, "wb");
  if (fp) {
    fputc(nbf, fp);
    for (int k = 0; k < nbf; k++) {
      fputc(k, fp); fputc(bf[k].tile, fp); fputc(bf[k].pal, fp);     // byte1 = OAM base tile, byte2 = palette
      fputc(bf[k].w, fp); fputc(bf[k].w, fp); fputc((uint8_t)-8, fp); fputc((uint8_t)-8, fp);  // w=h: 8 explosion / 16 bunch
      fwrite(bf[k].px, (size_t)bf[k].w * bf[k].w * 4, 1, fp);        // px rows are w-wide; byte count = w*h*4 (field.c advances by it)
    }
    fclose(fp);
  }
  printf("owballoons: %d unique frames -> %s.spr:", nbf, outPath);
  for (int k = 0; k < nbf; k++) printf(" #%d(t%02X p%d x%d)", k, bf[k].tile, bf[k].pal, bf[k].seen);
  printf("\n");
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --owbirds: capture the ambient OBJ frames (birds) and their animation cycle. Idles N frames; each frame
// decodes every non-player OBJ on screen, dedupes by pixel hash, and records the per-frame frame-index sequence
// (the char-upload animation phase). Atlas -> <out>.spr in --owsprite's format (facing = frame index,
// parity/moving = 0).
static int runOwBirds(const char* romPath, const char* statePath, const char* outPath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  typedef struct { uint32_t hash; uint8_t w, h; uint8_t px[16 * 16 * 4]; int seen; } BF;
  static BF bf[16]; int nbf = 0;
  int seq[240]; int nseq = 0;
  for (int f = 0; f < 240; f++) {
    s->input1->currentState = 0;
    CtOracleRunFrame(s);
    int frameIdx = -1;
    for (int i = 0; i < 128; i++) {
      int ox = s->ppu->oam[i * 2] & 0xFF, oy = (s->ppu->oam[i * 2] >> 8) & 0xFF;
      if (oy >= 0xE0) continue;
      if (ox >= 100 && ox <= 150 && oy >= 70 && oy <= 120) continue;   // skip the player
      int tile = s->ppu->oam[i * 2 + 1] & 0xFF, attr = (s->ppu->oam[i * 2 + 1] >> 8) & 0xFF;
      int pal = 128 + ((attr >> 1) & 7) * 16, fx = (attr >> 6) & 1, fy = (attr >> 7) & 1;
      uint8_t px[16 * 16 * 4]; memset(px, 0, sizeof px);
      uint32_t hash = 2166136261u;
      int any = 0;
      for (int py = 0; py < 16; py++)
        for (int pxx = 0; pxx < 16; pxx++) {
          int sxp = fx ? 15 - pxx : pxx, syp = fy ? 15 - py : py;
          int t = (tile + (sxp / 8) + (syp / 8) * 0x10) & 0xFF;
          int ba = t * 32 + ((attr & 1) ? 0x2000 : 0);
          int row = syp & 7, kk = 7 - (sxp & 7);
          const uint8_t* vb = (const uint8_t*)s->ppu->vram;
          uint8_t b0 = vb[ba + row * 2], b1 = vb[ba + row * 2 + 1];
          uint8_t b2 = vb[ba + 16 + row * 2], b3 = vb[ba + 16 + row * 2 + 1];
          uint8_t v4 = (uint8_t)(((b0 >> kk) & 1) | (((b1 >> kk) & 1) << 1) | (((b2 >> kk) & 1) << 2) | (((b3 >> kk) & 1) << 3));
          hash = (hash ^ v4) * 16777619u;
          if (!v4) continue;
          any = 1;
          uint16_t cw = s->ppu->cgram[pal + v4];
          uint8_t* d = px + (py * 16 + pxx) * 4;
          d[0] = (uint8_t)(((cw & 31) << 3) | ((cw & 31) >> 2));
          d[1] = (uint8_t)((((cw >> 5) & 31) << 3) | (((cw >> 5) & 31) >> 2));
          d[2] = (uint8_t)((((cw >> 10) & 31) << 3) | (((cw >> 10) & 31) >> 2));
          d[3] = 255;
        }
      if (!any) continue;
      int k;
      for (k = 0; k < nbf; k++) if (bf[k].hash == hash) break;
      if (k == nbf && nbf < 16) { bf[nbf].hash = hash; bf[nbf].w = 16; bf[nbf].h = 16; memcpy(bf[nbf].px, px, sizeof px); bf[nbf].seen = 0; nbf++; }
      if (k < nbf) { bf[k].seen++; if (frameIdx < 0) frameIdx = k; }
    }
    if (nseq < 240) seq[nseq++] = frameIdx;
  }
  char path[600]; snprintf(path, sizeof path, "%s.spr", outPath);
  FILE* fp = fopen(path, "wb");
  if (fp) {
    fputc(nbf, fp);
    for (int k = 0; k < nbf; k++) {
      fputc(k, fp); fputc(0, fp); fputc(0, fp);
      fputc(bf[k].w, fp); fputc(bf[k].h, fp); fputc((uint8_t)-8, fp); fputc((uint8_t)-8, fp);
      fwrite(bf[k].px, (size_t)bf[k].w * bf[k].h * 4, 1, fp);
    }
    fclose(fp);
  }
  printf("owbirds: %d unique frames -> %s.spr; sightings:", nbf, outPath);
  for (int k = 0; k < nbf; k++) printf(" #%d x%d", k, bf[k].seen);
  printf("\n  first-bird frame sequence: ");
  for (int i = 0; i < 120 && i < nseq; i++) printf("%c", seq[i] < 0 ? '.' : (char)('0' + seq[i]));
  printf("\n");
  CtOracleDestroy(s); free(rom);
  return nbf ? 0 : 1;
}

// --checkfieldcam: enter scene 0x0C (Truce inn, 256x496 mask, so it scrolls vertically) from the overworld
// state, walk up and down, and compare the engine camera ($1D0A<<3 | $1D87&7 etc.) with
// clamp(playerPos - (128,112), maskRect) every frame. The mask is the scene header's scroll mask (bytes 10-13,
// metatiles), i.e. the engine's player clamps $1D1A-$1D1D.
static int runCheckFieldCam(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static const struct { uint16_t b; int n; } GO[] = { {0x40,32}, {0x20,32}, {0x00,30}, {0x100,4}, {0x00,200} };
  for (int p = 0; p < (int)(sizeof(GO)/sizeof(GO[0])); p++)
    for (int f = 0; f < GO[p].n; f++) { s->input1->currentState = GO[p].b; CtOracleRunFrame(s); }
  int loc = r[0x0100] | (r[0x0101] << 8);
  printf("checkfieldcam: in loc %03X; mask clamps $1D1A-1D=%02X %02X %02X %02X\n",
         loc, r[0x1D1A], r[0x1D1B], r[0x1D1C], r[0x1D1D]);
  if (loc != 0x00C) { printf("checkfieldcam: expected loc 00C\n"); CtOracleDestroy(s); free(rom); return 1; }
  int lead = ctFindLeadSlot(s);
  if (lead < 0) { printf("checkfieldcam: no lead\n"); CtOracleDestroy(s); free(rom); return 1; }
  // mask rect in px (from the engine's own clamps): X [1D1A,1D1B], Y [1D1C,1D1D] metatiles inclusive
  int mx0 = r[0x1D1A] * 16, mx1 = (r[0x1D1B] + 1) * 16, my0 = r[0x1D1C] * 16, my1 = (r[0x1D1D] + 1) * 16;
  long checked = 0, bad = 0;
  static const struct { uint16_t b; int n; } PH[] = {
    {0x20,180}, {0x00,20}, {0x10,200}, {0x00,20}, {0x20,100}, {0x40,60}, {0x80,60}, {0x00,30} };
  for (int p = 0; p < (int)(sizeof(PH)/sizeof(PH[0])); p++) {
    for (int f = 0; f < PH[p].n; f++) {
      s->input1->currentState = PH[p].b;
      CtOracleRunFrame(s);
      int px = (r[0x1800 + lead] | (r[0x1801 + lead] << 8)) >> 4;
      int py = (r[0x1880 + lead] | (r[0x1881 + lead] << 8)) >> 4;
      int camX = ((r[0x1D0A] | (r[0x1D0B] << 8)) << 3) + (r[0x1D87] & 7);
      int camY = ((r[0x1D0E] | (r[0x1D0F] << 8)) << 3) + (r[0x1D89] & 7);
      int wantX = px - 128, wantY = py - 112;
      if (wantX < mx0) wantX = mx0; if (wantX > mx1 - 256) wantX = mx1 - 256;
      if (wantY < my0) wantY = my0; if (wantY > my1 - 224) wantY = my1 - 224;
      if (mx1 - mx0 <= 256) wantX = mx0;
      if (my1 - my0 <= 224) wantY = my0;
      checked += 2;
      if (camX != wantX || camY != wantY) {
        if (bad < 14) printf("  f%d.%d player=(%d,%d) cam=(%d,%d) want=(%d,%d)\n", p, f, px, py, camX, camY, wantX, wantY);
        bad += (camX != wantX) + (camY != wantY);
      }
    }
  }
  printf("checkfieldcam: %ld values, %ld mismatches%s\n", checked, bad, bad ? "" : " -- EXACT");
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --owstreamwatch: load the overworld savestate, walk a d-pad script, and report which VRAM words change
// frame to frame: which addresses, how many words, on which camera crossings the tilemap streams.
static int runOwStreamWatch(const char* romPath, const char* statePath) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* r = s->ram;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static uint16_t prev[0x8000];
  memcpy(prev, s->ppu->vram, sizeof(prev));
  static uint16_t prevCg[0x100];
  memcpy(prevCg, s->ppu->cgram, sizeof(prevCg));
  static const struct { uint16_t b; const char* n; } PH[5] = {
    {0x00,"idle"}, {0x20,"Down"}, {0x10,"Up"}, {0x80,"Right"}, {0x40,"Left"} };
  int shown = 0;
  for (int p = 0; p < 5 && shown < 200; p++) {
    printf("-- hold %s --\n", PH[p].n);
    for (int f = 0; f < (p == 0 ? 120 : 40) && shown < 200; f++) {
      s->input1->currentState = PH[p].b;
      CtOracleRunFrame(s);
      const uint16_t* v = s->ppu->vram;
      // report changed words as compact runs
      int i = 0;
      int bg1 = r[0x20] | (r[0x21] << 8), bg1v = r[0x26] | (r[0x27] << 8);
      while (i < 0x8000 && shown < 80) {
        if (v[i] != prev[i]) {
          int j = i;
          while (j < 0x8000 && v[j] != prev[j]) j++;
          printf("  f%-3d cam=(%d,%d) vram[%04X..%04X] %d words (first %04X->%04X)\n",
                 f, bg1, bg1v, i, j - 1, j - i, prev[i], v[i]);
          shown++;
          i = j;
        } else i++;
      }
      memcpy(prev, v, sizeof(prev));
      const uint16_t* cg = s->ppu->cgram;
      for (int ci = 0; ci < 0x100 && shown < 200; ci++) {
        if (cg[ci] != prevCg[ci]) {
          printf("  f%-3d CGRAM[%02X] %04X->%04X\n", f, ci, prevCg[ci], cg[ci]);
          shown++;
        }
      }
      memcpy(prevCg, cg, sizeof(prevCg));
    }
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --owprobe: load the overworld savestate and dump WRAM before/after holding each direction (idle/Right/Down/
// Left/Up, 90 frames each) to <prefix>_<phase>.wram, for locating the player/camera position variables.
static int runOwProbe(const char* romPath, const char* statePath, const char* prefix) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  for (int f = 0; f < 30; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  static const struct { uint16_t b; const char* n; } PH[5] = {
    {0x00,"idle"}, {0x80,"right"}, {0x20,"down"}, {0x40,"left"}, {0x10,"up"} };
  char path[600];
  snprintf(path, sizeof(path), "%s_start.wram", prefix);
  FILE* fp = fopen(path, "wb"); if (fp) { fwrite(s->ram, 0x20000, 1, fp); fclose(fp); }
  for (int p = 0; p < 5; p++) {
    for (int f = 0; f < 90; f++) { s->input1->currentState = PH[p].b; CtOracleRunFrame(s); }
    snprintf(path, sizeof(path), "%s_%s.wram", prefix, PH[p].n);
    fp = fopen(path, "wb"); if (fp) { fwrite(s->ram, 0x20000, 1, fp); fclose(fp); }
    const uint8_t* r = s->ram;
    printf("owprobe %-5s: scroll BG1=(%3d,%3d) BG2=(%3d,%3d) BG3=(%3d,%3d)\n", PH[p].n,
           r[0x20] | (r[0x21] << 8), r[0x26] | (r[0x27] << 8), r[0x22] | (r[0x23] << 8),
           r[0x28] | (r[0x29] << 8), r[0x24] | (r[0x25] << 8), r[0x2A] | (r[0x2B] << 8));
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --cgramseq: boot `start` frames, then dump CGRAM once per frame for `count` frames (prefix0.bin, prefix1.bin,
// ...), to capture palette animation.
static int runDumpCgramSeq(const char* romPath, int start, int count, const char* prefix) {
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  for (int f = 0; f < start; f++) CtOracleRunFrame(s);
  char path[512];
  for (int i = 0; i < count; i++) {
    snprintf(path, sizeof(path), "%s%d.bin", prefix, i);
    FILE* fp = fopen(path, "wb");
    if (fp) { fwrite(s->ppu->cgram, CT_CGRAM_SIZE, 1, fp); fclose(fp); }
    CtOracleRunFrame(s);
  }
  printf("wrote %d CGRAM snapshots (frames %d..%d) -> %s0..%d.bin\n",
         count, start, start + count - 1, prefix, count - 1);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// ---- Agent-facing oracle probes: --read / --monitor / --followscene / --followvm / --teleport ----
// Probes and drivers only: each loads a savestate (or boots), drives the ROM frame by frame (or reads the cart),
// and reports the bytes the ROM produced; no game behaviour is encoded here.
// Input-script grammar (as --btnscript): "hexbtn:frames,hexbtn:frames,...", serial-order button bits B=0x01
// Y=0x02 Sel=0x04 Start=0x08 Up=0x10 Down=0x20 Left=0x40 Right=0x80 A=0x100 X=0x200 L=0x400 R=0x800.

// Resolve a 24-bit SNES address (or a bare <0x20000 offset) to an index into
// s->ram (the flat $7E/$7F WRAM). Returns -1 if the address is not WRAM.
static int ctWramOff(uint32_t addr) {
  uint8_t bank = (uint8_t)(addr >> 16);
  if (bank == 0x7E || bank == 0x7F) return (int)(((bank & 1) << 16) | (addr & 0xFFFF));
  if (addr < 0x20000) return (int)addr;                  // bare flat offset 0..0x1FFFF
  return -1;
}

// Parse a hex address that may be flat ("C03B1B"/"7E0100") or bank-separated
// with '/' ("C0/3B1B" -> 0xC03B1B). Advances *end past what it consumed.
static uint32_t ctParseAddr(const char* s, char** end) {
  char* q; uint32_t v = (uint32_t)strtoul(s, &q, 16);
  if (*q == '/') { uint32_t off = (uint32_t)strtoul(q + 1, &q, 16); v = ((v & 0xFF) << 16) | (off & 0xFFFF); }
  if (end) *end = q;
  return v;
}

// A watched WRAM region or, with `vram` (the spec's `V<word>`, e.g. `V7820:384`), a region of VRAM: `off` is then
// the byte offset (word x 2) and `addr` prints as F0<word> (--monitor only; disasm/notes/battle_hud_upload_pipeline.md
// sec. 4.5).
typedef struct { uint32_t addr; int off; int len; int vram; } CtWatch;

// Parse "ADDR:LEN,ADDR:LEN,..." (LEN optional, default 1, hex addr, decimal len)
// into watch regions. Also accepts named shortcuts. Returns count.
static int ctParseWatch(const char* spec, CtWatch* w, int maxw) {
  int n = 0; const char* p = spec;
  while (*p && n < maxw) {
    while (*p == ',' || *p == ' ') p++;
    if (!*p) break;
    uint32_t addr; int len = 1;
    if (!strncmp(p, "flags", 5))      { addr = 0x7F0000; len = 0x200; p += 5; }
    else if (!strncmp(p, "story", 5)) { addr = 0x7F0000; len = 1;     p += 5; }
    else if (!strncmp(p, "party", 5)) { addr = 0x7E2980; len = 3;     p += 5; }
    else if (!strncmp(p, "loc", 3))   { addr = 0x7E0100; len = 2;     p += 3; }
    else if (*p == 'V' || *p == 'v') {                 // V<word>: a VRAM region (word address, byte length)
      addr = (uint32_t)strtoul(p + 1, (char**)&p, 16) & 0x7FFF;
      if (*p == ':') { p++; len = (int)strtol(p, (char**)&p, 10); }
      if (len < 1) len = 1; if (len > 0x400) len = 0x400;
      w[n].addr = 0xF00000u | addr; w[n].off = (int)addr * 2; w[n].len = len; w[n].vram = 1; n++;
      while (*p && *p != ',') p++;
      continue;
    }
    else {
      addr = ctParseAddr(p, (char**)&p);
      if (*p == ':') { p++; len = (int)strtol(p, (char**)&p, 10); }
    }
    if (len < 1) len = 1; if (len > 0x400) len = 0x400;
    w[n].addr = addr; w[n].off = ctWramOff(addr); w[n].len = len; w[n].vram = 0; n++;
    while (*p && *p != ',') p++;
  }
  return n;
}

// Emit the bytes of a watched region as a hex string into `buf`.
static void ctHexRegion(const uint8_t* ram, int off, int len, char* buf, size_t bn) {
  size_t k = 0; buf[0] = 0;
  for (int i = 0; i < len && k + 3 < bn; i++) {
    int v = (off >= 0 && off + i < CT_WRAM_SIZE) ? ram[off + i] : 0;
    k += (size_t)snprintf(buf + k, bn - k, "%02X", v);
  }
}

// (1) --read <spec> [--from STATE] [--frames N] [--json]: ROM bytes from the cart via snes_read (HiROM), WRAM
// bytes from the live oracle (docs/DEBUG_SURFACE.md).
// Master cycles the CPU gets per frame of a location load: the loader quiesces the PPU and IRQs (C0/0B4E), so
// the only background left is the DRAM refresh, 10480 a frame: 357368 - 10480 = 346888 (measured with
// CT_HOOK_CYCLES=1 over saves/field_re/scene468_stairs_to_120.state's load).
#define CT_LOAD_FRAME_CYCLES 346888

// --loadcost <loc> --from STATE: the port's model of C3/0557 against the ROM, packet by packet, on the packets
// that location's load decompresses. For each, $0300-$0305 are poked as C0/6D2F / C0/A33B / C0/09DD do and the
// real routine runs with the vblank NMI held off; minus the DRAM refresh, that is the ROM's CPU cost, which
// ct_lz_rom_cycles must reproduce (disasm/notes/field_load_cost.md).
static int runLoadCost(const char* romPath, const char* statePath, int loc) {
  uint8_t* rom = NULL;
  Snes* s = statePath ? ctLoadStateOracle(romPath, statePath, &rom) : NULL;
  if (!s) { printf("FAIL: --loadcost needs --from <savestate>\n"); return 2; }
  const uint8_t* rimg = s->cart->rom; long romLen = (long)s->cart->romSize;   /* the cart's own image */
  if (!rimg) { printf("FAIL: no ROM image\n"); CtOracleDestroy(s); free(rom); return 2; }
  // A destination >= $1F0 is the overworld (C0/0066 `CPX #01F0`): grade bank C2's packet list instead, on the
  // same terms.
  if (loc >= 0x1F0) {
    int world = loc - 0x1F0;
    uint32_t src[32]; uint8_t dstb[32];
    int n = ct_lz_world_packets(rimg, (size_t)romLen, world, src, dstb, 32);
    printf("loadcost: world %d -- %d packet(s) from bank C2's list\n", world, n);
    int bad = 0; long tot = 0;
    for (int i = 0; i < n; i++) {
      s->ram[0x0300] = (uint8_t)(src[i] & 0xFF);
      s->ram[0x0301] = (uint8_t)((src[i] >> 8) & 0xFF);
      s->ram[0x0302] = (uint8_t)((src[i] >> 16) & 0xFF);
      s->ram[0x0303] = 0x00; s->ram[0x0304] = 0x30; s->ram[0x0305] = dstb[i];
      CtCallSetup in; memset(&in, 0, sizeof in);
      in.addr = 0xC30557; in.dp = CT_CALL_KEEP; in.db = CT_CALL_KEEP;
      in.m8 = 1; in.x8 = 0; in.isLong = 1; in.maxOps = 4000000; in.noNmi = 1;
      CtCallResult r; memset(&r, 0, sizeof r);
      CtOracleCallRoutine(s, &in, &r);
      long meas = r.cycles - r.refresh;
      long model = ct_lz_rom_cycles(rimg, (size_t)romLen, ct_lz_hirom_offset(src[i]), dstb[i] == 0x7F);
      tot += model;
      if (model != meas) bad++;
      printf("  pkt %2d %06X dst%02X  model %8ld  oracle %8ld  %s\n", i, src[i], dstb[i],
             model, meas, model == meas ? "exact" : "DIFFERS");
    }
    printf("loadcost: world %d model %ld cycles (%.2f frames of the load's %d)\n",
           world, tot, tot / (double)CT_LOAD_FRAME_CYCLES, CT_LOAD_FRAME_CYCLES);
    printf("loadcost: %s -- the decompression model matches the ROM on %d/%d packet(s)\n",
           bad ? "FAIL" : "PASS", n - bad, n);
    CtOracleDestroy(s); free(rom);
    return bad ? 1 : 0;
  }
  const size_t REC = 0x360000u + (size_t)loc * 14;
  unsigned tileset = rimg[REC + 1];
  unsigned mapId = (unsigned)rimg[REC + 4] | ((unsigned)rimg[REC + 5] << 8);
  printf("loadcost: location %d -- tileset %02X, map %04X\n", loc, tileset, mapId);
  struct { size_t src; int odd; const char* what; } pk[16];
  int n = 0;
  if (tileset != 0xFF) {
    for (int i = 0; i < 8; i++) {
      unsigned idx = rimg[0x361C00u + (size_t)tileset * 8 + i];
      if (idx == 0xFF) continue;
      size_t pe = 0x362220u + (size_t)idx * 3;
      pk[n].src = ct_lz_hirom_offset((unsigned)rimg[pe] | ((unsigned)rimg[pe+1] << 8) | ((unsigned)rimg[pe+2] << 16));
      pk[n].odd = (i >= 6); pk[n].what = "tile"; n++;
    }
    size_t pp = 0x362100u + (size_t)tileset * 3;
    pk[n].src = ct_lz_hirom_offset((unsigned)rimg[pp] | ((unsigned)rimg[pp+1] << 8) | ((unsigned)rimg[pp+2] << 16));
    pk[n].odd = 0; pk[n].what = "prop"; n++;
  }
  size_t me = 0x361E00u + (size_t)mapId * 3;
  pk[n].src = ct_lz_hirom_offset((unsigned)rimg[me] | ((unsigned)rimg[me+1] << 8) | ((unsigned)rimg[me+2] << 16));
  pk[n].odd = 0; pk[n].what = "map"; n++;
  // ...and the three C0/00F4 packets past C0/09DD: the BG3 tileset (C0/6DCF, record byte +2 -> $F6:2220,
  // decompressed to $7F:5080 and DMA'd to VRAM $5000), its assembly (C0/0A14, the same byte -> $F6:21C0, $7E:C000)
  // and the location's script (C0/56D4, record word +8 -> $FC:F9F0, $7F:2000). A record whose byte +2 is $FF takes
  // C0/6E22 (`LDA #01 / STA $BB`) and neither BG3 packet.
  { unsigned bg3 = rimg[REC + 2];
    if (bg3 != 0xFF) {
      size_t pe = 0x362220u + (size_t)bg3 * 3, pa = 0x3621C0u + (size_t)bg3 * 3;
      pk[n].src = ct_lz_hirom_offset((unsigned)rimg[pe] | ((unsigned)rimg[pe+1] << 8) | ((unsigned)rimg[pe+2] << 16));
      pk[n].odd = 1; pk[n].what = "bg3"; n++;
      pk[n].src = ct_lz_hirom_offset((unsigned)rimg[pa] | ((unsigned)rimg[pa+1] << 8) | ((unsigned)rimg[pa+2] << 16));
      pk[n].odd = 0; pk[n].what = "asm3"; n++;
    }
    unsigned sid = (unsigned)rimg[REC + 8] | ((unsigned)rimg[REC + 9] << 8);
    size_t ps = ct_lz_hirom_offset(0xFCF9F0u) + (size_t)sid * 3;
    pk[n].src = ct_lz_hirom_offset((unsigned)rimg[ps] | ((unsigned)rimg[ps+1] << 8) | ((unsigned)rimg[ps+2] << 16));
    pk[n].odd = 1; pk[n].what = "scr"; n++; }

  int bad = 0; long totModel = 0, totMeas = 0;
  for (int i = 0; i < n; i++) {
    unsigned addr24 = (unsigned)(((pk[i].src >> 16) + 0xC0) << 16) | (unsigned)(pk[i].src & 0xFFFF);
    s->ram[0x0300] = (uint8_t)(addr24 & 0xFF);
    s->ram[0x0301] = (uint8_t)((addr24 >> 8) & 0xFF);
    s->ram[0x0302] = (uint8_t)((addr24 >> 16) & 0xFF);
    s->ram[0x0303] = 0x00; s->ram[0x0304] = 0x30;                  /* $7E:3000 / $7F:3000 scratch */
    s->ram[0x0305] = pk[i].odd ? 0x7F : 0x7E;
    CtCallSetup in; memset(&in, 0, sizeof in);
    in.addr = 0xC30557; in.dp = CT_CALL_KEEP; in.db = CT_CALL_KEEP;
    in.m8 = 1; in.x8 = 0; in.isLong = 1; in.maxOps = 4000000;
    CtCallResult r; memset(&r, 0, sizeof r);
    in.noNmi = 1;                                                  /* the handler is not this routine's work */
    CtOracleCallRoutine(s, &in, &r);
    long meas = r.cycles - r.refresh;
    long model = ct_lz_rom_cycles(rimg, (size_t)romLen, pk[i].src, pk[i].odd);
    totModel += model; totMeas += meas;
    if (model != meas) bad++;
    printf("  %-4s %06X bank%s  model %8ld  oracle %8ld  %s\n", pk[i].what, (unsigned)addr24,
           pk[i].odd ? "7F" : "7E", model, meas, model == meas ? "exact" : "DIFFERS");
  }
  // ...and the build half of C0/A33B: run the real routine, subtract the map packet's decompression and the
  // refresh, and compare the rest with the model. Only meaningful when the state is at this location (A33B
  // reads its record through $01FE).
  int stateLoc = s->ram[0x0100] | (s->ram[0x0101] << 8);
  if (stateLoc == loc) {
    size_t msrc = ct_lz_hirom_offset((unsigned)rimg[me] | ((unsigned)rimg[me+1] << 8) | ((unsigned)rimg[me+2] << 16));
    long mlz = ct_lz_rom_cycles(rimg, (size_t)romLen, msrc, 0);
    uint8_t* img = (uint8_t*)malloc(0x20000);
    long model = 0;
    if (img) { size_t mlen = ct_lz_decompress_bounded(rimg, (size_t)romLen, img, 0x20000, msrc);
               model = ct_map_load_cycles(rimg, (size_t)romLen, loc);        // the walk (lz.c)
               if (model < 0 && mlen) model = ct_map_build_cycles(img, mlen);   // ...or the model where it stops
               free(img); }
    CtCallSetup in; memset(&in, 0, sizeof in);
    in.addr = 0xC0A33B; in.dp = 0x0100; in.db = CT_CALL_KEEP;
    in.m8 = 1; in.x8 = 0; in.isLong = 0; in.maxOps = 4000000; in.noNmi = 1;
    CtCallResult r; memset(&r, 0, sizeof r);
    CtOracleCallRoutine(s, &in, &r);
    long meas = (r.cycles - r.refresh) - mlz;
    printf("  build  model %8ld  oracle %8ld  diff %+ld\n", model, meas, model - meas);
  } else {
    printf("  build  (state is at location %d, not %d -- A33B not run)\n", stateLoc, loc);
  }
  long dma = 0; int np = 0;
  long agg = ct_lz_load_cost(rimg, (size_t)romLen, loc, &dma, &np);
  printf("loadcost: %d packet(s), model %ld cycles + %ld DMA = %ld (%.2f frames of the load's %d)\n",
         np, agg, dma, agg + dma, (agg + dma) / (double)CT_LOAD_FRAME_CYCLES, CT_LOAD_FRAME_CYCLES);
  printf("loadcost: %s -- the decompression model matches the ROM on %d/%d packet(s)\n",
         bad ? "FAIL" : "PASS", n - bad, n);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

// --callrom: set the CPU up like a JSR site, run one ROM routine to its RTS/RTL, and print the register file
// including the carry (zelda3's RunEmulatedFunc); e.g. a field-VM handler's visit-yield verdict (CLC = end the
// visit, SEC = keep spending the op budget, C0/5AB4). --writes also reports every WRAM byte touched.
// --pokewram "7E0300=A8,0301=D3,..." seeds WRAM arguments before the call (C3/0557 reads its source/destination
// from $0300-$0305): flat WRAM offsets ($7E0000 = 0, $7F0000 = 0x10000; a leading 7E/7F bank is folded), one
// byte each.
static void ctPokeWram(Snes* s, const char* spec) {
  if (!spec) return;
  const char* q = spec;
  while (*q) {
    char* e; long adr = strtol(q, &e, 16);
    if (e == q) break;
    if (adr >= 0x7E0000 && adr <= 0x7FFFFF) adr -= 0x7E0000;
    if (*e == '=') { long v = strtol(e + 1, &e, 16);
      if (adr >= 0 && adr < 0x20000) s->ram[adr] = (uint8_t)v; }
    while (*e && *e != ',') e++;
    q = (*e == ',') ? e + 1 : e;
  }
}

static int runCallRom(const char* romPath, const char* statePath, const char* addrSpec,
                      const CtCallSetup* proto, int settleN, int showWrites, int jsonOut,
                      const char* pokeSpec) {
  uint8_t* rom = NULL; Snes* s;
  if (statePath) { s = ctLoadStateOracle(romPath, statePath, &rom); if (!s) return 2; }
  else {
    int len = 0; rom = CtReadFile(romPath, &len);
    if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
    s = CtOracleCreate(rom, len, NULL);
    if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  }
  for (int f = 0; f < settleN; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  ctPokeWram(s, pokeSpec);

  CtCallSetup in = *proto;
  char* q; in.addr = ctParseAddr(addrSpec, &q);

  if (showWrites) { CtOracleInstallWriteHook(s); CtWriteLogStart(); }
  CtCallResult r;
  int ok = CtOracleCallRoutine(s, &in, &r);
  if (showWrites) CtWriteLogStop();

  // ctParseAddr("C0/5535") -> 0xC05535, a 24-bit SNES address (not a flat ROM offset).
  unsigned bank = (in.addr >> 16) ? (unsigned)(in.addr >> 16) : 0xC0u;
  unsigned off  = (unsigned)(in.addr & 0xFFFF);
  const CtRegs* g = &r.regs;
  int C = g->p & 1, Z = (g->p >> 1) & 1, N = (g->p >> 7) & 1, V = (g->p >> 6) & 1;
  if (jsonOut) {
    printf("{\"addr\":\"%02X/%04X\",\"returned\":%d,\"ops\":%d,\"cycles\":%ld,\"a\":%u,\"x\":%u,\"y\":%u,"
           "\"sp\":%u,\"dp\":%u,\"db\":%u,\"p\":%u,\"C\":%d,\"Z\":%d,\"N\":%d,\"V\":%d}\n",
           bank, off, r.returned, r.ops, r.cycles, g->a, g->x, g->y, g->sp, g->dp, g->db,
           g->p, C, Z, N, V);
  } else {
    printf("callrom: %02X/%04X in a=%04X x=%04X y=%04X %s %s c=%d%s\n", bank,
           off, in.a, in.x, in.y, in.m8 ? "m8" : "m16", in.x8 ? "x8" : "x16",
           in.carryIn, in.isLong ? " (RTL)" : "");
    printf("callrom: %s ops=%d cycles=%ld refresh=%ld a=%04X x=%04X y=%04X sp=%04X dp=%04X db=%02X p=%02X "
           "C=%d Z=%d N=%d V=%d\n", r.returned ? "ret" : "NORETURN", r.ops, r.cycles, r.refresh, g->a, g->x, g->y,
           g->sp, g->dp, g->db, g->p, C, Z, N, V);
    printf("callrom: verdict %s\n", !r.returned ? "UNKNOWN (never returned -- raise --maxops)"
                                  : C ? "SEC (runner keeps spending the visit budget)"
                                      : "CLC (ends the visit)");
  }
  if (g_ctPcHist) { printf("callrom: PC histogram (count x PC)\n");
    for (int a = 0; a < 0x10000; a++) if (g_ctPcHist[a])
      printf("  %04X %u\n", a, g_ctPcHist[a]); }
  if (showWrites) {
    int n = CtWriteLogCount(); const CtWrite* w = CtWriteLogData();
    printf("callrom: %d write(s)\n", n);
    int cap = getenv("CT_CALLROM_ALLWRITES") ? n : 64;   // CT_CALLROM_ALLWRITES=1: every write (tools/race_step_cmp.py)
    for (int i = 0; i < n && i < cap; i++)
      printf("  w %06X = %02X  (by %02X:%04X)\n", w[i].adr, w[i].val, w[i].bank, w[i].pc);
    if (n > cap) printf("  ... %d more\n", n - cap);
  }
  CtOracleDestroy(s); free(rom);
  return ok ? 0 : 1;
}

static int runRead(const char* romPath, const char* statePath, const char* spec,
                   int settleN, int jsonOut) {
  uint8_t* rom = NULL; Snes* s;
  if (statePath) { s = ctLoadStateOracle(romPath, statePath, &rom); if (!s) return 2; }
  else {
    int len = 0; rom = CtReadFile(romPath, &len);
    if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
    s = CtOracleCreate(rom, len, NULL);
    if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  }
  for (int f = 0; f < settleN; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  if (jsonOut) printf("[");
  char tok[256]; const char* p = spec; int first = 1;
  while (*p) {
    while (*p == ',' || *p == ' ') p++;
    if (!*p) break;
    const char* e = p; while (*e && *e != ',') e++;
    size_t tl = (size_t)(e - p); if (tl >= sizeof tok) tl = sizeof tok - 1;
    memcpy(tok, p, tl); tok[tl] = 0; p = e;

    int isRom = 0; const char* a = tok; uint32_t addr = 0; int len = 1;
    if (!strncmp(tok, "rom:", 4))       { isRom = 1; a = tok + 4; }
    else if (!strncmp(tok, "wram:", 5)) { a = tok + 5; }
    else if (!strcmp(tok, "flags"))     { a = NULL; addr = 0x7F0000; len = 0x200; }
    else if (!strcmp(tok, "story"))     { a = NULL; addr = 0x7F0000; len = 1; }
    else if (!strcmp(tok, "party"))     { a = NULL; addr = 0x7E2980; len = 3; }
    else if (!strcmp(tok, "loc"))       { a = NULL; addr = 0x7E0100; len = 2; }
    if (a) {
      char* q; addr = ctParseAddr(a, &q);
      if (*q == '+') len = (int)strtol(q + 1, NULL, 0);
      if (len < 1) len = 1; if (len > 0x400) len = 0x400;
    }
    char hex[2048]; size_t k = 0; hex[0] = 0;
    for (int i = 0; i < len && k + 3 < sizeof hex; i++) {
      int wo = ctWramOff(addr);
      uint8_t v = isRom ? snes_read(s, addr + i)
                        : (uint8_t)((wo >= 0 && wo + i < CT_WRAM_SIZE) ? s->ram[wo + i] : 0);
      k += (size_t)snprintf(hex + k, sizeof hex - k, "%02X", v);
    }
    unsigned u16 = 0;
    if (len >= 2) {
      int wo = ctWramOff(addr);
      uint8_t b0 = isRom ? snes_read(s, addr)     : (uint8_t)(wo >= 0 ? s->ram[wo] : 0);
      uint8_t b1 = isRom ? snes_read(s, addr + 1) : (uint8_t)(wo >= 0 ? s->ram[wo + 1] : 0);
      u16 = b0 | (b1 << 8);
    } else { u16 = (unsigned)strtoul(hex, NULL, 16); }
    if (jsonOut)
      printf("%s{\"spec\":\"%s\",\"src\":\"%s\",\"addr\":\"%06X\",\"len\":%d,\"bytes\":\"%s\",\"u16le\":%u}",
             first ? "" : ",", tok, isRom ? "rom" : "wram", addr, len, hex, u16);
    else
      printf("  %-20s %s[%06X+%d] = %s  (u16le=%u / 0x%X)\n", tok, isRom ? "rom" : "wram",
             addr, len, hex, u16, u16);
    first = 0;
  }
  if (jsonOut) printf("]\n");
  CtOracleDestroy(s); free(rom);
  return 0;
}

// Shared streaming driver: load state, settle, then run the input script (or N
// blank frames), calling back per frame. The callback reads s->ram.
typedef void (*CtFrameCb)(Snes* s, int f, void* ctx);

static int ctStream(const char* romPath, const char* statePath, const char* inputScript,
                    int frames, int settleN, CtFrameCb cb, void* ctx, int jsonWrap) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);   // (prints the core banner first)
  if (!s) return 2;
  if (jsonWrap) printf("[");                                // bracket after the load, so the banner stays out of the JSON
  for (int f = 0; f < settleN; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  int f = 0;
  if (inputScript && *inputScript) {
    // Parsed straight off the argv string, with no fixed buffer, so a long drive script is never truncated.
    CtBtnScript bs = { inputScript }; uint16_t b; int n;
    while (ctBtnNext(&bs, &b, &n))
      for (int k = 0; k < n; k++) { s->input1->currentState = b; CtOracleRunFrame(s); cb(s, f++, ctx); }
  } else {
    for (; f < frames; ) { s->input1->currentState = 0; CtOracleRunFrame(s); cb(s, f++, ctx); }
  }
  if (jsonWrap) printf("]\n");
  CtOracleDestroy(s); free(rom);
  return 0;
}

// (3) --followscene [--from STATE] [--input SCRIPT] [--frames N] [--json]: streams the location word $0100/$0101,
// the transition command $027C, the arrival cell $0102/$0103 and facing $0104; a row whenever loc or $027C
// changes. loc >= 0x1F0 is the overworld (world = loc - 0x1F0), the C0:0066 dispatch test.
typedef struct { int jsonOut, lastLoc, last27C, first, rows; } CtFollowSceneCtx;
static void cbFollowScene(Snes* s, int f, void* vctx) {
  CtFollowSceneCtx* c = (CtFollowSceneCtx*)vctx;
  const uint8_t* r = s->ram;
  int loc = r[0x0100] | (r[0x0101] << 8);
  int cmd = r[0x027C];
  if (!c->first && loc == c->lastLoc && cmd == c->last27C) return;
  int ow = (loc >= 0x1F0);
  if (c->jsonOut)
    printf("%s{\"f\":%d,\"loc\":\"%03X\",\"kind\":\"%s\",\"id\":%d,\"cmd\":%d,\"arrival\":[%d,%d],\"facing\":%d}",
           c->rows ? ",\n" : "", f, loc, ow ? "overworld" : "scene",
           ow ? loc - 0x1F0 : loc, cmd, r[0x0102], r[0x0103], r[0x0104]);
  else if (!c->first && loc != c->lastLoc)
    printf("  f%-5d TRANSITION %03X -> %03X  (%s %d)  arrival=(%d,%d) facing=%d cmd=%d\n",
           f, c->lastLoc, loc, ow ? "world" : "scene", ow ? loc - 0x1F0 : loc,
           r[0x0102], r[0x0103], r[0x0104], cmd);
  else
    printf("  f%-5d loc=%03X (%s %d) cmd=%d arrival=(%d,%d) facing=%d\n",
           f, loc, ow ? "world" : "scene", ow ? loc - 0x1F0 : loc, cmd,
           r[0x0102], r[0x0103], r[0x0104]);
  c->lastLoc = loc; c->last27C = cmd; c->first = 0; c->rows++;
}
static int runFollowScene(const char* romPath, const char* statePath, const char* inputScript,
                          int frames, int settleN, int jsonOut) {
  if (!statePath) { printf("FAIL: --followscene needs --from <savestate>\n"); return 2; }
  CtFollowSceneCtx c = { jsonOut, -1, -1, 1, 0 };
  int rc = ctStream(romPath, statePath, inputScript, frames, settleN, cbFollowScene, &c, jsonOut);
  if (!jsonOut) printf("followscene: %d row(s) over %s\n", c.rows, inputScript ? "input script" : "frames");
  return rc;
}

// (1b) --lifetrace --from STATE [--btnscript S | --input S | --frames N] [--settle N] [--wwatch "ADDR:LEN,..."]
//      [--pcwatch "C0/CAD9,C0/B701,..."]: the ordered intra-frame instrument. --monitor --writer keeps only the
//   last writer per region per frame; this steps the oracle one opcode at a time (as snes_runFrame does) and
//   prints, in order within each frame:
//     W <addr> <- <val>  @bank:pc    every CPU write landing in a watched region
//     X bank:pc A=.. X=.. Y=.. C=..  every execution of a watched PC
//   The write PC is the next instruction's address (a store at C0/CC14 reports C0/CC17). snes_catchupApu() is
//   static in snes.c and not called at the frame boundary; it is a lazy sync (every $2140-43 access calls it), so
//   CPU-visible behaviour is unchanged. The `end-of-frame` line repeats --monitor's row, so the two can be diffed.
typedef struct { uint8_t bank; uint16_t pc; } CtPcW;
static int ctParsePcWatch(const char* spec, CtPcW* w, int maxw) {
  int n = 0; const char* p = spec;
  while (*p && n < maxw) {
    while (*p == ',' || *p == ' ') p++;
    if (!*p) break;
    uint32_t a = ctParseAddr(p, (char**)&p);
    w[n].bank = (uint8_t)(a >> 16); w[n].pc = (uint16_t)a; n++;
    while (*p && *p != ',') p++;
  }
  return n;
}
static int runLifeTrace(const char* romPath, const char* statePath, const char* wspec,
                        const char* pcspec, const char* script, int frames, int settleN) {
  if (!statePath) { printf("FAIL: --lifetrace needs --from <savestate>\n"); return 2; }
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  CtWatch w[32]; int nw = wspec ? ctParseWatch(wspec, w, 32) : 0;
  CtPcW pw[64];  int npw = pcspec ? ctParsePcWatch(pcspec, pw, 64) : 0;
  for (int f = 0; f < settleN; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  CtOracleInstallWriteHook(s);
  const uint8_t* r = s->ram;
  CtBtnScript bs = { script };
  uint16_t btn = 0; int nrep = 0, fno = 0;
  long nW = 0, nX = 0;
  for (;;) {
    if (script && *script) { if (!ctBtnNext(&bs, &btn, &nrep)) break; }
    else { if (fno >= frames) break; btn = 0; nrep = 1; }
    for (int k = 0; k < nrep; k++) {
      s->input1->currentState = btn;
      // The field code runs with DP = $0100, so the direct-page shorthands $6D/$76/$77/$78/$79/$6B live at
      // $016D/$0176/...; a raw r[0x76] reads the wrong byte.
      printf("=== f%d in=%03X BEGIN $76=%02X $77=%02X $78=%02X $79=%02X $09A0=%02X $6B=%02X pool=%02X%02X%02X%02X\n",
             fno, btn, r[0x176], r[0x177], r[0x178], r[0x179], r[0x09A0], r[0x16B],
             r[0x0BC0], r[0x0BC1], r[0x0BC2], r[0x0BC3]);
      CtWriteLogStart();
      int seen = 0;
      for (int phase = 0; phase < 2; phase++) {
        uint32_t fr = s->frames;
        for (;;) {
          if (phase == 0) { if (!s->inVblank) break; }
          else            { if (s->inVblank || fr != s->frames) break; }
          const Cpu* c = s->cpu;
          for (int i = 0; i < npw; i++)
            if (c->k == pw[i].bank && c->pc == pw[i].pc) {
              int dp6d = (c->dp + 0x6D) & 0xFFFF;   // $6D is direct page (DP = $0100 in the field)
              printf("   X %02X/%04X A=%04X X=%04X Y=%04X C=%d D=%04X $6D=%04X\n",
                     c->k, c->pc, c->a, c->x, c->y, c->c ? 1 : 0, c->dp,
                     r[dp6d] | (r[(dp6d + 1) & 0xFFFF] << 8));
              nX++; break;
            }
          cpu_runOpcode(s->cpu);
          int tot = CtWriteLogCount(); const CtWrite* lg = CtWriteLogData();
          for (; seen < tot; seen++) {
            int wo = ctWramOff(lg[seen].adr); if (wo < 0) continue;
            for (int i = 0; i < nw; i++)
              if (!w[i].vram && wo >= w[i].off && wo < w[i].off + w[i].len) {
                printf("   W %06X <- %02X @%02X/%04X\n",
                       lg[seen].adr, lg[seen].val, lg[seen].bank, lg[seen].pc);
                nW++; break;
              }
          }
        }
      }
      CtWriteLogStop();
      printf("--- f%d END $76=%02X $77=%02X $78=%02X $79=%02X $09A0=%02X pool=%02X%02X%02X%02X",
             fno, r[0x176], r[0x177], r[0x178], r[0x179], r[0x09A0],
             r[0x0BC0], r[0x0BC1], r[0x0BC2], r[0x0BC3]);
      for (int i = 0; i < nw; i++) {
        char hex[2048]; ctHexRegion(r, w[i].off, w[i].len, hex, sizeof hex);
        printf("  %06X=%s", w[i].addr, hex);
      }
      printf("\n");
      fno++;
    }
  }
  printf("lifetrace: %d frames, %ld watched writes, %ld watched PC hits\n", fno, nW, nX);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// (2) --monitor <addrs> [--from STATE] [--input SCRIPT] [--frames N] [--diff] [--writer] [--json]: streams
// chosen WRAM regions per frame (only on change with --diff); --writer arms the CPU write hook so each changed
// region also reports its last writer's bank:pc.
typedef struct {
  int jsonOut, diffOnly, writer, nw, rows, havePrev;
  CtWatch w[32];
  uint8_t prev[32][0x400];
} CtMonCtx;
// The bytes a region shows this frame: WRAM, or VRAM through a scratch copy (ctHexRegion then reads it at 0).
static const uint8_t* ctWatchBytes(const Snes* s, const CtWatch* w, int* off) {
  static uint8_t vb[32][0x400]; static int slot = 0;
  if (!w->vram) { *off = w->off; return s->ram; }
  uint8_t* b = vb[slot++ & 31];
  for (int i = 0; i < w->len; i++) { int a = (w->off + i) & 0xFFFF; b[i] = (uint8_t)(s->ppu->vram[a >> 1] >> ((a & 1) * 8)); }
  *off = 0; return b;
}
static void cbMonitor(Snes* s, int f, void* vctx) {
  CtMonCtx* c = (CtMonCtx*)vctx;
  const uint8_t* src[32]; int soff[32];
  for (int i = 0; i < c->nw; i++) src[i] = ctWatchBytes(s, &c->w[i], &soff[i]);
  int anyChange = 0, changed[32];
  for (int i = 0; i < c->nw; i++) {
    int ch = 0;
    for (int b = 0; b < c->w[i].len; b++) {
      int off = soff[i] + b;
      uint8_t v = (off >= 0 && off < CT_WRAM_SIZE) ? src[i][off] : 0;
      if (!c->havePrev || c->prev[i][b] != v) ch = 1;
      c->prev[i][b] = v;
    }
    changed[i] = ch; if (ch) anyChange = 1;
  }
  c->havePrev = 1;
  if (c->diffOnly && !anyChange && f != 0) return;
  char wpc[32][12]; for (int i = 0; i < c->nw; i++) wpc[i][0] = 0;
  if (c->writer) {
    const CtWrite* log = CtWriteLogData(); int n = CtWriteLogCount();
    for (int j = 0; j < n; j++) {
      int wo = ctWramOff(log[j].adr); if (wo < 0) continue;
      for (int i = 0; i < c->nw; i++)
        if (!c->w[i].vram && wo >= c->w[i].off && wo < c->w[i].off + c->w[i].len)
          snprintf(wpc[i], sizeof wpc[i], "%02X:%04X", log[j].bank, log[j].pc);
    }
  }
  if (c->jsonOut) {
    printf("%s{\"f\":%d,\"vals\":{", c->rows ? ",\n" : "", f);
    for (int i = 0; i < c->nw; i++) {
      char hex[2048]; ctHexRegion(src[i], soff[i], c->w[i].len, hex, sizeof hex);
      printf("%s\"%06X\":\"%s\"", i ? "," : "", c->w[i].addr, hex);
    }
    printf("}");
    if (c->writer) {
      printf(",\"writers\":{"); int first = 1;
      for (int i = 0; i < c->nw; i++) if (wpc[i][0]) { printf("%s\"%06X\":\"%s\"", first ? "" : ",", c->w[i].addr, wpc[i]); first = 0; }
      printf("}");
    }
    printf("}");
  } else {
    printf("  f%-5d", f);
    for (int i = 0; i < c->nw; i++) {
      char hex[2048]; ctHexRegion(src[i], soff[i], c->w[i].len, hex, sizeof hex);
      printf("  %06X=%s%s", c->w[i].addr, hex, changed[i] ? "*" : "");
      if (c->writer && wpc[i][0]) printf("(%s)", wpc[i]);
    }
    printf("\n");
  }
  c->rows++;
}
static int runMonitor(const char* romPath, const char* statePath, const char* addrs,
                      const char* inputScript, int frames, int settleN,
                      int diffOnly, int writer, int jsonOut) {
  if (!statePath) { printf("FAIL: --monitor needs --from <savestate>\n"); return 2; }
  if (!addrs) { printf("FAIL: --monitor needs an address spec\n"); return 2; }
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  if (writer) CtOracleInstallWriteHook(s);
  CtMonCtx* c = (CtMonCtx*)calloc(1, sizeof(CtMonCtx));
  c->jsonOut = jsonOut; c->diffOnly = diffOnly; c->writer = writer;
  c->nw = ctParseWatch(addrs, c->w, 32);
  for (int f = 0; f < settleN; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  if (jsonOut) printf("[");
  int f = 0;
  if (inputScript && *inputScript) {
    CtBtnScript bs = { inputScript }; uint16_t b; int n;
    while (ctBtnNext(&bs, &b, &n))
      for (int k = 0; k < n; k++) {
        if (writer) CtWriteLogStart();
        s->input1->currentState = b; CtOracleRunFrame(s);
        if (writer) CtWriteLogStop();
        cbMonitor(s, f++, c);
      }
  } else {
    for (; f < frames; ) {
      if (writer) CtWriteLogStart();
      s->input1->currentState = 0; CtOracleRunFrame(s);
      if (writer) CtWriteLogStop();
      cbMonitor(s, f++, c);
    }
  }
  if (jsonOut) printf("]\n");
  else printf("monitor: %d region(s), %d row(s)\n", c->nw, c->rows);
  free(c); CtOracleDestroy(s); free(rom);
  return 0;
}

// (4) --followvm [--obj K | all] [--from STATE] [--input SCRIPT] [--frames N] [--json]: streams the live
// event-VM per-object state: script IP $1180,X (X = obj*2), state $1100,X, active gate $0F00,X, facing
// $1600,X, world pos $1800/$1880,X, and the raw bytes at $7F2000+IP / $7F2001+IP for cross-checking the IP
// against the disassembled script. It reports memory only and asserts no opcode semantics.
typedef struct { int jsonOut, obj, rows; } CtVmCtx;
static void cbFollowVm(Snes* s, int f, void* vctx) {
  CtVmCtx* c = (CtVmCtx*)vctx;
  const uint8_t* r = s->ram;
  int lo = (c->obj >= 0) ? c->obj : 0, hi = (c->obj >= 0) ? c->obj : 63;
  for (int o = lo; o <= hi; o++) {
    int x = o * 2;
    int ip   = r[0x1180 + x] | (r[0x1181 + x] << 8);
    int st   = r[0x1100 + x];
    int act  = r[0x0F00 + x];
    int face = r[0x1600 + x];
    int px   = (r[0x1800 + x] | (r[0x1801 + x] << 8));
    int py   = (r[0x1880 + x] | (r[0x1881 + x] << 8));
    int b0 = (0x12000 + ip < CT_WRAM_SIZE) ? r[0x12000 + ip] : 0;
    int b1 = (0x12001 + ip < CT_WRAM_SIZE) ? r[0x12001 + ip] : 0;
    if (c->obj < 0 && px == 0xFF00 && act == 0 && ip == 0) continue;   // skip empty slots in --all
    if (c->jsonOut)
      printf("%s{\"f\":%d,\"obj\":%d,\"ip\":\"%04X\",\"state\":\"%02X\",\"active\":\"%02X\",\"facing\":%d,"
             "\"pos\":[%d,%d],\"b@7F2000+ip\":\"%02X\",\"b@7F2001+ip\":\"%02X\"}",
             c->rows ? ",\n" : "", f, o, ip, st, act, face, px >> 4, py >> 4, b0, b1);
    else
      printf("  f%-5d obj%-2d ip=%04X st=%02X act=%02X face=%d pos=(%d,%d) raw@7F2000+ip=%02X %02X\n",
             f, o, ip, st, act, face, px >> 4, py >> 4, b0, b1);
    c->rows++;
  }
}
static int runFollowVm(const char* romPath, const char* statePath, int obj,
                       const char* inputScript, int frames, int settleN, int jsonOut) {
  if (!statePath) { printf("FAIL: --followvm needs --from <savestate>\n"); return 2; }
  CtVmCtx c = { jsonOut, obj, 0 };
  int rc = ctStream(romPath, statePath, inputScript, frames, settleN, cbFollowVm, &c, jsonOut);
  if (!jsonOut) printf("followvm: %d row(s)\n", c.rows);
  return rc;
}

// --followtest <state> [--datf dat] [--input SCRIPT]: the party follower (CtSceneUpdateFollowers) against the
// oracle. Each frame our lead is forced to the oracle lead's position, so only the follower trail is under
// test, and each follower's px is diffed. Use a scene-8 party state and walk via --input (Up=0x10 Down=0x20
// Left=0x40 Right=0x80). Prints the max/first follower divergence.
static int runFollowTest(const char* romPath, const char* statePath, const char* datPath,
                         const char* inputScript) {
  if (!statePath) { printf("FAIL: --followtest needs --from <state>\n"); return 2; }
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* w = s->ram;
  int loc = w[0x100] | (w[0x101] << 8), scene = loc & 0x1FF;
  CtAssets a; uint32_t ln = 0, rl = 0;
  if (!CtAssetsOpen(&a, datPath ? datPath : "ct_assets.dat")) { printf("FAIL: cannot open dat\n"); CtOracleDestroy(s); free(rom); return 2; }
  const uint8_t* hdr = CtAssetGet(&a, CT_ASSET_SCENE_HEADER, (uint32_t)scene, &ln);
  int si = hdr ? (hdr[8] | (hdr[9] << 8)) : 0;
  const uint8_t* raw = CtAssetGet(&a, CT_ASSET_SCRIPT, (uint32_t)si, &rl);
  CtScene* sc = raw ? CtSceneCreate(raw, (int)rl, w + 0x10000, scene) : 0;
  if (!sc) { printf("FAIL: scene %d has no script\n", scene); CtAssetsClose(&a); CtOracleDestroy(s); free(rom); return 2; }
  CtSceneSeedFromWram(sc, w);
  // Both followers: the ROM chains member 3's gap off member 2's cursor, not off the head
  // (disasm/notes/party_follower_ring.md sec. 2), so a model can match member 2 and miss member 3.
  int lead = CtScenePlayerObj(sc), foll = -1, foll2 = -1;
  for (int o = 0; o < CtSceneActorCount(sc); o++) if (o != lead && CtSceneActorMode(sc, o) == 1) { foll = o; break; }
  for (int o = 0; o < CtSceneActorCount(sc); o++) if (o != lead && CtSceneActorMode(sc, o) == 2) { foll2 = o; break; }
  printf("followtest: scene=%d lead=obj%d follower=obj%d follower2=obj%d\n", scene, lead, foll, foll2);
  if (foll < 0) { printf("  (no move-mode-1 follower in this state)\n"); CtSceneFree(sc); CtAssetsClose(&a); CtOracleDestroy(s); free(rom); return 2; }
  int fx2 = foll * 2, gx2 = foll2 * 2;
  CtBtnScript bs = { inputScript ? inputScript : "80:60" }; uint16_t b; int n;
  int f = 0, maxerr = 0, framesOff = 0, firstOff = -1;
  while (ctBtnNext(&bs, &b, &n)) {
    for (int k = 0; k < n; k++) {
      s->input1->currentState = b;
      CtOracleRunFrame(s);
      int olx = (w[0x1800 + lead * 2] | (w[0x1801 + lead * 2] << 8)) >> 4;   // oracle lead px
      int oly = (w[0x1880 + lead * 2] | (w[0x1881 + lead * 2] << 8)) >> 4;
      int ofx = (w[0x1800 + fx2] | (w[0x1801 + fx2] << 8)) >> 4;             // oracle follower px
      int ofy = (w[0x1880 + fx2] | (w[0x1881 + fx2] << 8)) >> 4;
      // The lead's B0 (the push's gate, C0/9E29) is not run here: his script does not run. The visit is read off the
      // oracle's own lead -- his word moved this frame -- which is what a walk's B0 visit leaves (follower_ring sec. 5a).
      { static int pwx = -1, pwy = -1;
        int wx = w[0x1800 + lead * 2] | (w[0x1801 + lead * 2] << 8), wy = w[0x1880 + lead * 2] | (w[0x1881 + lead * 2] << 8);
        CtSceneHostLeadB0(sc, pwx < 0 || wx != pwx || wy != pwy); pwx = wx; pwy = wy; }
      CtSceneSetActorPos(sc, lead, olx, oly);                                // force our lead to match
      // ...and hand our ring the lead's velocity from the oracle too: C0/9E3F pushes $1D32/$1D33 and C0/A26B
      // tests them for "is the lead moving", and the lead here is placed, not walked. $1D2C/$1D2D (the
      // pre-adjust pair) and $1D34 (the shape byte) ride along because the ring stores them per entry.
      { uint8_t* ow = CtSceneMem7E(sc);
        ow[0x1D2C] = w[0x1D2C]; ow[0x1D2D] = w[0x1D2D];
        ow[0x1D32] = w[0x1D32]; ow[0x1D33] = w[0x1D33]; ow[0x1D34] = w[0x1D34]; }
      CtSceneUpdateFollowers(sc);
      int pl, sp, cx, cy, fa; CtSceneActor(sc, foll, &pl, &sp, &cx, &cy, &fa);   // our follower px
      int e = abs(cx - ofx) + abs(cy - ofy);
      if (foll2 >= 0) {                                                      // member 3, chained off member 2
        int ogx = (w[0x1800 + gx2] | (w[0x1801 + gx2] << 8)) >> 4;
        int ogy = (w[0x1880 + gx2] | (w[0x1881 + gx2] << 8)) >> 4;
        int p2, s2, c2x, c2y, f2; CtSceneActor(sc, foll2, &p2, &s2, &c2x, &c2y, &f2);
        int e2 = abs(c2x - ogx) + abs(c2y - ogy);
        if (e2 > e) e = e2;
      }
      if (e > maxerr) maxerr = e;
      if (e > 0) { framesOff++; if (firstOff < 0) firstOff = f; }
      if (getenv("CT_FOLLOWDBG") && (f % 6 == 0 || e > 0))
        printf("  f%-4d lead(%d,%d) ours(%d,%d) oracle(%d,%d) %s\n", f, olx, oly, cx, cy, ofx, ofy, e ? "DIFF" : "");
      f++;
    }
  }
  printf("followtest: %d frames, follower maxerr=%dpx, framesOff=%d, firstOff=%d -> %s\n",
         f, maxerr, framesOff, firstOff, maxerr == 0 ? "BYTE-EXACT" : (maxerr <= 2 ? "near" : "DIVERGED"));
  CtSceneFree(sc); CtAssetsClose(&a); CtOracleDestroy(s); free(rom);
  return maxerr == 0 ? 0 : 1;
}

// (5) --teleport <scene> <tileX> <tileY> <facing> [--from STATE] [--method req|jmp|ow] [--frames N] [--out STATE]
//   The field analogue of --owforce: pokes the location-request record the loader reads ($0100/$0101 = scene,
//   $0102/$0103 = arrival tile, $0104 = facing) and lets the ROM do the fade and load. Success when $0100
//   re-reads as the requested scene.
static int runTeleport(const char* romPath, const char* statePath, int scene, int tx, int ty,
                       int facing, const char* method, int frames, const char* outPath) {
  if (!statePath) { printf("FAIL: --teleport needs --from <savestate>\n"); return 2; }
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  uint8_t* r = s->ram;
  for (int f = 0; f < 10; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  int loc0 = r[0x0100] | (r[0x0101] << 8);
  r[0x0100] = (uint8_t)scene; r[0x0101] = (uint8_t)(scene >> 8);
  r[0x0102] = (uint8_t)tx;    r[0x0103] = (uint8_t)ty;
  r[0x0104] = (uint8_t)(facing & 3);
  // "jmp" (the default): enter the master dispatcher C0:0066 (LDX $0100; CPX #$01F0; < 0x1F0 -> field load path
  // JSR $0B86/$00F4/$B192, >= 0x1F0 -> JML $C20000 overworld), the entry the game uses. "ow" forces the
  // overworld leg C2:0000; "req" pokes the request, sets $027C = 2 and runs (diagnostic).
  int jmp = !method || !strcmp(method, "jmp");
  if (jmp)                                  { s->cpu->k = 0xC0; s->cpu->pc = 0x0066; }
  else if (!strcmp(method, "ow"))           { s->cpu->k = 0xC2; s->cpu->pc = 0x0000; }
  else                                      { r[0x027C] = 2; }   // "req": diagnostic only
  if (frames <= 0) frames = 240;
  for (int f = 0; f < frames; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  int nloc = r[0x0100] | (r[0x0101] << 8);
  int px = r[0x0197]; int pObj = px >> 1;                   // $0197 = lead-PC obj X-offset (index*2)
  int leadX = r[0x1800 + px] | (r[0x1801 + px] << 8);
  int leadY = r[0x1880 + px] | (r[0x1881 + px] << 8);
  int active = 0, placedObjs = 0;
  for (int o = 0; o < 64; o++) {
    int ox = r[0x1800 + o * 2] | (r[0x1801 + o * 2] << 8);
    if (r[0x0F00 + o * 2]) active++;
    if (r[0x0F00 + o * 2] && ox != 0xFF00) placedObjs++;
  }
  // Two outcomes, reported separately:
  //  - scene loaded: loc holds and the destination's objects were populated (the C0:0066 field-load path ran);
  //    a bare $0100 match is not enough.
  //  - player placed: the lead PC ($0197 obj) has a real position (not the 0xFF00 sentinel); the field-load
  //    path spawns it at the arrival tile ($0102/$0103). Both should hold for a clean warp.
  int sceneLoaded = (nloc == (scene & 0x1FF)) && placedObjs > 0;
  int playerPlaced = (leadX != 0xFF00);
  printf("teleport[%s]: from %03X -> requested %03X, now %03X  scene=%s  player=%s\n",
         method ? method : "jmp", loc0, scene & 0x1FF, nloc,
         sceneLoaded ? "LOADED" : "NOT-LOADED", playerPlaced ? "PLACED" : "UNPLACED");
  printf("  leadPC obj=%d pos=(%d,%d)%s facing=%d  party=%02X/%02X/%02X storyline=%02X\n",
         pObj, leadX >> 4, leadY >> 4, playerPlaced ? "" : " [sentinel]", r[0x1600 + px],
         r[0x2980], r[0x2981], r[0x2982], r[0x10000]);
  printf("  objects: %d active, %d placed\n", active, placedObjs);
  int ok = sceneLoaded;
  if (outPath) {
    StateHandler* sh = sh_init(true, NULL, 0);
    snes_handleState(s, sh);
    if (CtLakeStateSavePath(outPath, sh->data, sh->offset) == 0)
      printf("  state (CTLS) -> %s\n", outPath);
    sh_free(sh);
  }
  CtOracleDestroy(s); free(rom);
  return ok ? 0 : 1;
}

// ---- (6) --loadcensus <state>: the per-CPU-step write census of a location load ----
// Logs every CPU write across the transition and reconciles it against before/after images of all 128 KB:
//   CPU    changed and written by a logged instruction (the writer PC is named);
//   DMA?   changed with no logged CPU write (DMA writes via snes_write(), snes/dma.c, not cpu->write: a
//          reported blind spot);
//   IDEM   written but unchanged, invisible to any before/after diff, yet a byte the load owns.
// Stores to $2180 (WMDATA) are charged to the address the $2181-83 latch holds.
// disasm/notes/wram_lifetime.md sec. 7 and disasm/notes/wram_load_census.md.
typedef struct { uint32_t writes; uint16_t firstPc, lastPc; uint8_t firstBank, lastBank; } CtCensusCell;
static CtCensusCell s_census[0x20000];
static uint8_t s_censusBefore[0x20000], s_censusAfter[0x20000];

// Resolve a logged CPU write to a WRAM offset (0..0x1FFFF), or -1 when it is not WRAM.
// Strict on purpose: ctWramOff() maps any bare address below 0x20000 to WRAM, which would bill a bank-$00 PPU
// register write like $002100 to WRAM offset $2100.
static int ctCensusOff(const CtWrite* w, int* viaPort) {
  uint8_t bank = (uint8_t)(w->adr >> 16);
  uint16_t a = (uint16_t)(w->adr & 0xFFFF);
  if (viaPort) *viaPort = 0;
  if (bank == 0x7E) return a;
  if (bank == 0x7F) return 0x10000 | (int)a;
  if (!(bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF))) return -1;
  if (a < 0x2000) return a;                                  // the $7E:0000-1FFF low-RAM mirror
  if (a == 0x2180) { if (viaPort) *viaPort = 1; return (int)(w->ramAdr & 0x1FFFF); }
  return -1;                                                  // hardware register, not WRAM
}

static const char* ctCensusName(int off, char* buf, size_t n) {
  snprintf(buf, n, "%s:%04X", off < 0x10000 ? "7E" : "7F", off & 0xFFFF);
  return buf;
}

// Expand a button script into one entry per frame so both passes drive the machine identically.
// Frames past the end of the script read 0 (no buttons held).
static int ctBtnExpand(const char* script, uint16_t* out, int maxN) {
  CtBtnScript bs = { script }; uint16_t b; int n, f = 0;
  while (f < maxN && ctBtnNext(&bs, &b, &n)) for (int k = 0; k < n && f < maxN; k++) out[f++] = b;
  return f;
}

#define CT_CENSUS_MAXF 4000
static uint16_t s_censusBtn[CT_CENSUS_MAXF];

static int runLoadCensus(const char* romPath, const char* statePath, const char* script,
                         int teleScene, int teleX, int teleY, int teleFace,
                         int pre, int post, uint32_t atOff, int atOn, int spanCap,
                         int nullRun, const char* outPath) {
  if (!statePath) { printf("FAIL: --loadcensus needs a <state>\n"); return 2; }
  int useTele = teleScene >= 0;
  if (!useTele && !(script && *script)) {
    printf("FAIL: --loadcensus needs either --btnscript (natural door) or --censustele s,x,y,f\n");
    return 2;
  }
  int nbtn = useTele ? 0 : ctBtnExpand(script, s_censusBtn, CT_CENSUS_MAXF);
  uint8_t* rom = NULL;
  int T = 0, loc0 = 0, loc1 = 0;

  // ---- Pass 1: find the frame the location word flips (natural drive only). The load begins before that
  // frame (the door handler stages the request and the fade runs first), so the logging window opens `pre`
  // frames earlier; logging the whole drive would overflow the 1M-entry log.
  if (!useTele) {
    Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
    if (!s) return 2;
    for (int f = 0; f < 10; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
    loc0 = s->ram[0x0100] | (s->ram[0x0101] << 8);
    // A control run (--censusnull) must not transition; the scan below proves it over the same window the
    // measured run uses.
    int scanN = nullRun ? pre + post : CT_CENSUS_MAXF;
    for (int f = 0; f < scanN; f++) {
      s->input1->currentState = f < nbtn ? s_censusBtn[f] : 0;
      CtOracleRunFrame(s);
      int loc = s->ram[0x0100] | (s->ram[0x0101] << 8);
      if (loc != loc0) { T = f; loc1 = loc; break; }
    }
    CtOracleDestroy(s); free(rom); rom = NULL;
    // Control run (--censusnull): the same state over the same span with a script that never crosses a door.
    // Its census is the engine's ordinary per-frame churn, to subtract from the load's. A control that
    // transitions anyway is refused.
    if (nullRun) {
      if (loc1) { printf("loadcensus: --censusnull but loc %03X -> %03X TRANSITIONED at f%d -- NOT a control\n",
                         loc0, loc1, T); return 1; }
      T = pre;                                              // window = [0, pre+post) of the same drive
    } else if (!loc1) {
      printf("loadcensus: NO TRANSITION over %d driven frames -- nothing measured\n", nbtn); return 1;
    }
    if (T < pre) pre = T;                                   // cannot open the window before frame 0
  }

  // ---- Pass 2: same state, same input, with the snapshot and the log across the window.
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  uint8_t* r = s->ram;
  for (int f = 0; f < 10; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  if (useTele) loc0 = r[0x0100] | (r[0x0101] << 8);
  for (int f = 0; f < T - pre; f++) { s->input1->currentState = f < nbtn ? s_censusBtn[f] : 0; CtOracleRunFrame(s); }

  memcpy(s_censusBefore, r, 0x20000);
  CtOracleInstallWriteHook(s);
  CtWriteLogStart();
  if (useTele) {
    r[0x0100] = (uint8_t)teleScene; r[0x0101] = (uint8_t)(teleScene >> 8);
    r[0x0102] = (uint8_t)teleX;     r[0x0103] = (uint8_t)teleY;
    r[0x0104] = (uint8_t)(teleFace & 3);
    s->cpu->k = 0xC0; s->cpu->pc = 0x0066;                  // the game's own master dispatcher
    for (int f = 0; f < post; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  } else {
    for (int f = T - pre; f < T + post; f++) {
      s->input1->currentState = f < nbtn ? s_censusBtn[f] : 0;
      CtOracleRunFrame(s);
    }
  }
  CtWriteLogStop();
  memcpy(s_censusAfter, r, 0x20000);
  loc1 = r[0x0100] | (r[0x0101] << 8);

  // ---- Reconcile.
  memset(s_census, 0, sizeof(s_census));
  const CtWrite* log = CtWriteLogData();
  int nlog = CtWriteLogCount();
  int saturated = (nlog >= (1 << 20));
  long viaPortN = 0, nonWram = 0;
  for (int i = 0; i < nlog; i++) {
    int vp = 0, off = ctCensusOff(&log[i], &vp);
    if (off < 0) { nonWram++; continue; }
    if (vp) viaPortN++;
    CtCensusCell* c = &s_census[off];
    if (!c->writes) { c->firstPc = log[i].pc; c->firstBank = log[i].bank; }
    c->lastPc = log[i].pc; c->lastBank = log[i].bank;
    c->writes++;
  }

  long nChanged = 0, nWritten = 0, nCpu = 0, nDma = 0, nIdem = 0;
  for (int o = 0; o < 0x20000; o++) {
    int ch = s_censusBefore[o] != s_censusAfter[o], wr = s_census[o].writes > 0;
    if (ch) nChanged++;
    if (wr) nWritten++;
    if (ch && wr) nCpu++;
    else if (ch) nDma++;
    else if (wr) nIdem++;
  }

  printf("loadcensus: %s  %s  loc %03X -> %03X   window f%d..f%d (transition f%d)\n",
         statePath, useTele ? "method=teleport-jmp (SYNTHETIC entry at C0/0066)" : "method=NATURAL DOOR",
         loc0, loc1, useTele ? 0 : T - pre, useTele ? post : T + post, T);
  printf("loadcensus: %d CPU writes logged%s  (%ld resolved through the $2180 WRAM port, %ld non-WRAM)\n",
         nlog, saturated ? "  ** LOG SATURATED -- the window is TOO WIDE, results are TRUNCATED **" : "",
         viaPortN, nonWram);
  printf("loadcensus: bytes  changed=%ld  written=%ld  |  CPU=%ld  DMA?=%ld (changed, no logged CPU write)"
         "  IDEM=%ld (written, value unchanged -- INVISIBLE to a diff)\n",
         nChanged, nWritten, nCpu, nDma, nIdem);

  // ---- Spans. A byte is interesting if it changed or was written; contiguous runs are merged.
  int shown = 0, total = 0;
  printf("loadcensus: spans (chg = changed bytes, wr = logged writes, cls = CPU/DMA?/IDEM/mixed):\n");
  for (int o = 0; o < 0x20000; ) {
    int ch = s_censusBefore[o] != s_censusAfter[o], wr = s_census[o].writes > 0;
    if (!ch && !wr) { o++; continue; }
    int start = o, chN = 0; long wrN = 0; int hasCpu = 0, hasDma = 0, hasIdem = 0;
    uint32_t pcs[4]; int npc = 0;
    while (o < 0x20000) {
      int c2 = s_censusBefore[o] != s_censusAfter[o], w2 = s_census[o].writes > 0;
      if (!c2 && !w2) break;
      if (c2) chN++;
      wrN += s_census[o].writes;
      if (c2 && w2) hasCpu = 1; else if (c2) hasDma = 1; else hasIdem = 1;
      if (w2) {
        uint32_t k1 = ((uint32_t)s_census[o].firstBank << 16) | s_census[o].firstPc;
        uint32_t k2 = ((uint32_t)s_census[o].lastBank << 16) | s_census[o].lastPc;
        for (int q = 0; q < 2; q++) {
          uint32_t k = q ? k2 : k1; int seen = 0;
          for (int j = 0; j < npc; j++) if (pcs[j] == k) { seen = 1; break; }
          if (!seen && npc < 4) pcs[npc++] = k;
        }
      }
      o++;
    }
    total++;
    if (shown >= spanCap) continue;
    shown++;
    char n1[16], n2[16];
    const char* cls = (hasCpu + hasDma + hasIdem) > 1 ? "mixed" : (hasCpu ? "CPU" : (hasDma ? "DMA?" : "IDEM"));
    printf("  %s-%s  %5d B  chg %5d  wr %6ld  %-5s ", ctCensusName(start, n1, sizeof n1),
           ctCensusName(o - 1, n2, sizeof n2), o - start, chN, wrN, cls);
    for (int j = 0; j < npc; j++) printf(" %02X/%04X", pcs[j] >> 16, pcs[j] & 0xFFFF);
    printf("%s\n", npc == 4 ? " ..." : "");
  }
  // Say what was dropped, so the list does not read as complete.
  if (total > shown) printf("  ... %d further span(s) NOT PRINTED (--censusspans N raises the cap of %d)\n",
                            total - shown, spanCap);
  printf("loadcensus: %d span(s) total\n", total);

  // ---- The DMA leg. A DMA into WRAM goes through snes_writeBBus() (snes/dma.c), never cpu->write, so it
  // lands in the DMA? bucket with no writer. Its setup ($43x0-$43x6, then $420B) is CPU stores and is in the
  // log, so the initiating PC is recoverable; and since `ramAdr` is captured on every logged write, the
  // WRAM-port latch at the $420B is the destination base of any channel pointed at $2180 (WMDATA).
  {
    uint8_t dmaReg[8][8]; memset(dmaReg, 0, sizeof dmaReg);
    int nDma = 0, shownDma = 0;
    for (int i = 0; i < nlog; i++) {
      uint8_t bank = (uint8_t)(log[i].adr >> 16);
      if (!(bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF))) continue;
      uint16_t a = (uint16_t)(log[i].adr & 0xFFFF);
      if (a >= 0x4300 && a <= 0x437F) { int ch = (a >> 4) & 7, rg = a & 7; dmaReg[ch][rg] = log[i].val; continue; }
      if ((a != 0x420B && a != 0x420C) || !log[i].val) continue;
      for (int ch = 0; ch < 8; ch++) {
        if (!(log[i].val & (1 << ch))) continue;
        uint8_t dmap = dmaReg[ch][0], bbad = dmaReg[ch][1];
        uint8_t abank = dmaReg[ch][4];
        uint32_t asrc = ((uint32_t)abank << 16) | ((uint32_t)dmaReg[ch][3] << 8) | dmaReg[ch][2];
        int size = dmaReg[ch][5] | (dmaReg[ch][6] << 8); if (!size) size = 0x10000;
        // Two ways a transfer reaches WRAM (both bypass cpu->write, snes/dma.c):
        //   A->B into $2180 (WMDATA)  -- destination is the WRAM-port latch
        //   B->A with an A-bus bank of $7E/$7F -- destination is the A-bus address itself
        // The A-bus destination may be named through the low-RAM mirror as well as through $7E: C0/58B9
        // clears $7E:1900 by pointing A1B7 at bank $00.
        int aLowMirror = (abank <= 0x3F || (abank >= 0x80 && abank <= 0xBF)) && (asrc & 0xFFFF) < 0x2000;
        int aWram = (abank == 0x7E || abank == 0x7F) || aLowMirror;
        int aOff = abank == 0x7F ? (int)(0x10000 | (asrc & 0xFFFF)) : (int)(asrc & 0xFFFF);
        int toPort = (bbad == 0x80) && !(dmap & 0x80);
        int toAbus = (dmap & 0x80) && aWram;
        nDma++;
        if ((!toPort && !toAbus) || shownDma >= 24) continue;
        shownDma++;
        char nm[16];
        if (toPort)
          printf("  %s ch%d -> %s (WRAM port)  %5d B  from %06X  DMAP=%02X  by %02X/%04X\n",
                 a == 0x420C ? "HDMA" : "DMA ", ch,
                 ctCensusName((int)(log[i].ramAdr & 0x1FFFF), nm, sizeof nm), size, asrc, dmap,
                 log[i].bank, log[i].pc);
        else
          printf("  %s ch%d -> %s (A-bus, B->A from $21%02X%s)  %5d B  DMAP=%02X  by %02X/%04X\n",
                 a == 0x420C ? "HDMA" : "DMA ", ch, ctCensusName(aOff, nm, sizeof nm), bbad,
                 aLowMirror ? ", via the bank-00 low-RAM mirror" : "",
                 size, dmap, log[i].bank, log[i].pc);
      }
    }
    printf("loadcensus: %d DMA transfer(s) fired in the window, %d of them INTO WRAM (listed above)\n",
           nDma, shownDma);
  }

  // ---- Optional: a per-byte map, so a measured run can be subtracted from a control run offline.
  // 0x20000 bytes, one per WRAM offset: bit 0 = changed, bit 1 = written; then the two 128 KB images.
  if (outPath) {
    uint8_t* map = (uint8_t*)malloc(0x20000);
    if (map) {
      for (int o = 0; o < 0x20000; o++)
        map[o] = (uint8_t)((s_censusBefore[o] != s_censusAfter[o] ? 1 : 0) | (s_census[o].writes ? 2 : 0));
      FILE* fp = fopen(outPath, "wb");
      if (fp) {
        fwrite(map, 1, 0x20000, fp);
        fwrite(s_censusBefore, 1, 0x20000, fp);
        fwrite(s_censusAfter, 1, 0x20000, fp);
        fclose(fp);
        printf("loadcensus: per-byte map + before/after images -> %s (3 x 128 KB)\n", outPath);
      } else printf("loadcensus: FAIL writing '%s'\n", outPath);
      free(map);
    }
  }

  // ---- Optional: the ordered write history of one address (the general form of CT_OWWRITEWATCH).
  // `seq` is the write's index in the global ordered log. Two runs of the same state and script produce the
  // same log, so two --censusat histories are comparable on `seq`: that is how "which was written first"
  // is measured across addresses.
  if (atOn) {
    char nm[16];
    printf("loadcensus: write history of %s:\n", ctCensusName((int)atOff, nm, sizeof nm));
    int hits = 0;
    for (int i = 0; i < nlog && hits < 40; i++) {
      int vp = 0, off = ctCensusOff(&log[i], &vp);
      if (off != (int)atOff) continue;
      printf("    [%2d] seq=%-7d = %02X  by %02X/%04X%s\n", hits, i, log[i].val, log[i].bank, log[i].pc,
             vp ? "  (via the $2180 WRAM port)" : "");
      hits++;
    }
    if (!hits) {
      printf("    NO logged CPU write resolved to this offset (before=%02X after=%02X)\n",
             s_censusBefore[atOff], s_censusAfter[atOff]);
      // Near misses: any logged write whose low 16 bits match is reported with the bank it carried, so a
      // "no writer" result does not rest on ctCensusOff() alone.
      int nm2 = 0;
      for (int i = 0; i < nlog && nm2 < 12; i++) {
        if ((log[i].adr & 0xFFFF) != (atOff & 0xFFFF)) continue;
        int vp = 0, off = ctCensusOff(&log[i], &vp);
        if (off == (int)atOff) continue;
        printf("    NEAR MISS: raw adr %06X = %02X by %02X/%04X -> resolved %s\n", log[i].adr,
               log[i].val, log[i].bank, log[i].pc, off < 0 ? "NOT-WRAM" : "another offset");
        nm2++;
      }
      if (!nm2) printf("    (no logged write carries this low word under any bank either)\n");
    }
  }
  CtOracleDestroy(s); free(rom);
  return 0;
}

// --shadow [--frames N] [--loadstate S] [--btnscript B | --btnfile F] [--dump PREFIX] [--stateout S]: the
// routine-level shadow (src/ct_shadow.c, docs/SHADOW_PROPOSAL.md). The oracle plays N frames (from power-on, with
// CT_ORACLE_SRAM for a battery save, or from a state) and every call it makes to a registered routine is graded
// against our C function on a copy of its WRAM. Exits 1 on any mismatch. `--stateout` writes the oracle's state
// (CTLS) at the end and the last line names where the run ended, so a route can be chained one leg at a time.
static int runShadow(int argc, char** argv) {
  const char* romPath = DEFAULT_ROM; const char* statePath = NULL; const char* script = NULL; const char* dump = NULL;
  const char* stateOut = NULL; uint32_t dumpAddr = 0;
  int frames = 3000;
  for (int i = 2; i < argc; i++) {
    if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--loadstate") && i + 1 < argc) statePath = argv[++i];
    else if (!strcmp(argv[i], "--btnscript") && i + 1 < argc) script = argv[++i];
    else if (!strcmp(argv[i], "--dump") && i + 1 < argc) dump = argv[++i];
    else if (!strcmp(argv[i], "--stateout") && i + 1 < argc) stateOut = argv[++i];
    else if (!strcmp(argv[i], "--dumpaddr") && i + 1 < argc) dumpAddr = (uint32_t)strtoul(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--census") && i + 1 < argc) CtShadowSetCensus(atoi(argv[++i]));
    else if (!strcmp(argv[i], "--dumpcall") && i + 1 < argc) CtShadowSetDumpCall(atol(argv[++i]));
    else if (!strcmp(argv[i], "--btnfile") && i + 1 < argc) {
      // A route file (tools/shadow_routes/): the --btnscript grammar over any number of lines; `#` starts a comment, and
      // `(tokens)*N` repeats a group N times (a pad pattern held through a fight or a dialogue).
      int n = 0; uint8_t* f = CtReadFile(argv[++i], &n);
      if (!f) { printf("shadow: cannot read the route '%s'\n", argv[i]); return 2; }
      static char flat[1 << 16], routeBuf[1 << 22]; int o = 0, comment = 0;
      for (int k = 0; k < n && o < (int)sizeof flat - 2; k++) {
        char ch = (char)f[k];
        if (ch == '#') comment = 1;
        if (ch == '\n' || ch == '\r') { comment = 0; if (o && flat[o - 1] != ',') flat[o++] = ','; continue; }
        if (!comment && ch != ' ' && ch != '\t') flat[o++] = ch;
      }
      flat[o] = 0; free(f);
      int r = 0;
      for (const char* p = flat; *p && r < (int)sizeof routeBuf - 2; ) {
        if (*p != '(') { routeBuf[r++] = *p++; continue; }
        const char* close = strchr(p, ')');
        if (!close || close[1] != '*') { printf("shadow: the route's group at '%.20s' is not `(...)*N`\n", p); return 2; }
        int len = (int)(close - p - 1), times = atoi(close + 2);
        for (int t = 0; t < times && r + len + 1 < (int)sizeof routeBuf - 2; t++) {
          memcpy(routeBuf + r, p + 1, (size_t)len); r += len; routeBuf[r++] = ',';
        }
        p = close + 2; while (*p >= '0' && *p <= '9') p++;
        if (*p == ',') p++;
      }
      routeBuf[r] = 0; script = routeBuf;
    }
    else if (!strcmp(argv[i], "--rom") && i + 1 < argc) romPath = argv[++i];
    else { printf("shadow: unknown argument '%s'\n", argv[i]); return 2; }
  }
  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  Snes* s = CtOracleCreate(rom, len, NULL);
  if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  if (statePath) {
    uint8_t* sdata = NULL; int slen = 0, fmt = 0;
    if (CtLakeStateLoadPath(statePath, &sdata, &slen, &fmt) != 0) {
      printf("FAIL: cannot load savestate '%s'\n", statePath); CtOracleDestroy(s); free(rom); return 2;
    }
    StateHandler* sh = sh_init(false, sdata, slen);
    snes_handleState(s, sh);
    sh_free(sh); free(sdata);
  }
  printf("shadow: %d frame(s) from %s%s%s\n", frames, statePath ? statePath : "power-on",
         getenv("CT_ORACLE_LOGICAL") ? ", logical frames" : "", script ? ", with a pad script" : "");
  if (!CtBattleLoadRom(romPath)) printf("shadow: the battle ROM did not load -- CD/16A6 is not graded\n");
  CtShadowInstall(s, dump, dumpAddr);
  CtBtnScript bs = { script }; uint16_t btn = 0; int left = 0;
  for (int f = 0; f < frames; f++) {
    while (left <= 0 && ctBtnNext(&bs, &btn, &left)) {}
    if (left <= 0) btn = 0; else left--;
    s->input1->currentState = btn;
    CtOracleRunFrame(s);
  }
  CtShadowUninstall();
  CtShadowReport(stdout);
  printf("shadow: ended at oracle frame %u, location %04X\n", s->frames, s->ram[0x0100] | (s->ram[0x0101] << 8));
  if (stateOut) {
    StateHandler* sh = sh_init(true, NULL, 0);
    snes_handleState(s, sh);
    if (CtLakeStateSavePath(stateOut, sh->data, sh->offset) == 0) printf("shadow: state (CTLS) -> %s\n", stateOut);
    else printf("shadow: FAILED to write the state to %s\n", stateOut);
    sh_free(sh);
  }
  long bad = CtShadowMismatches();
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}

static void ctLogicalReport(void) {
  fprintf(stderr, "logical-frame: %ld hold(s), %ld cycles held, %ld valve release(s); %ld phase hold(s), %ld cycles\n",
          g_ctLogicalHolds, g_ctLogicalHeld, g_ctLogicalValves, g_ctLogicalPhaseHolds, g_ctLogicalPhaseHeld);
}
// The oracle-only build (ct_oracle.exe, CMakeLists.txt): this main() dispatching only the cartridge's own modes
// (--peek, --monitor, --hdma, --fb). Every other mode answers 97 and the marker below, so the linker decides which
// sources the oracle needs. The suite's oracle cache (tools/ctlib/oracle_cache.py) runs this binary for those
// modes and keys on its bytes, so a port edit leaves the cartridge side cached; on the marker it falls back to
// build/ct.exe.
#ifdef CT_ORACLE_ONLY
static int ctOracleOnlyRefuse(void) {
  fprintf(stderr, "ct_oracle: not an oracle mode -- run build/ct.exe\n");
  return 97;
}
#define CT_NOT_ORACLE(call) ctOracleOnlyRefuse()
#else
#define CT_NOT_ORACLE(call) (call)
#endif

int main(int argc, char** argv) {
#ifndef CT_ORACLE_ONLY   // the translated stages and the native sequences: not the cartridge's modes
  // --datastamp <ct_assets.dat>: was this container made by the extractor this build goes with (assets.h
  // CtAssetsFileCurrent, the test the launcher makes before it starts the game)?
  if (argc == 3 && !strcmp(argv[1], "--datastamp")) {
    int cur = CtAssetsFileCurrent(argv[2]);
    printf("datastamp: %s\n", cur ? "current" : "NOT current (another extractor's, or from before the stamp)");
    return cur ? 0 : 1;
  }
  if (argc == 3 && !strcmp(argv[1], "--mixreplay")) return runMixReplay(argc, argv);
  if ((argc == 3 || argc == 4) && !strcmp(argv[1], "--mixfuzz")) return runMixFuzz(argc, argv);
  if (argc == 4 && (!strcmp(argv[1], "--hdmabuild") || !strcmp(argv[1], "--hdmabuildxlat"))) return runHdmaBuild(argc, argv);
  if (argc == 4 && !strcmp(argv[1], "--hdmabuildcmp")) return runHdmaBuildCmp(argc, argv);
  if ((argc == 3 || argc == 4) && !strcmp(argv[1], "--snddrvfuzz")) return runSndDrvFuzz(argc, argv);
  if (argc >= 4 && !strcmp(argv[1], "--snddrvsongs")) return runSndDrvSongs(argc, argv);
  if ((argc >= 3 && argc <= 5) && !strcmp(argv[1], "--hdmafuzz")) return runHdmaFuzz(argc, argv);
  if ((argc == 3 || argc == 4) && !strcmp(argv[1], "--racestep")) return runRaceStep(argc, argv);
  if (argc == 7 && !strcmp(argv[1], "--racestage")) return runRaceStage(argc, argv);
  if ((argc == 7 || argc == 8) && !strcmp(argv[1], "--seqstage")) return runSeqStage(argc, argv);
#endif
  // CT_ORACLE_VIRTUAL_BEAM (on by default under CT_ORACLE_LOGICAL; 0 turns it off): C3/02DD reads the virtual beam
  // (snes.c g_ctVirtualBeam = 2), the oracle side of every field-wipe / world-window comparison (CLAUDE.md, zelda3 model).
  { const char* vb = getenv("CT_ORACLE_VIRTUAL_BEAM"), *lg = getenv("CT_ORACLE_LOGICAL");   // the rule's oracle = the
    if (vb ? *vb != '0' : (lg && *lg)) g_ctVirtualBeam = 2; }                             //   logical mode + this
  // CT_ORACLE_LOGICAL=1: run by logical frames (snes.c snes_setLogicalFrames; CLAUDE.md, zelda3 model): vblank waits
  // for the CPU to reach a wait loop, so no main-loop iteration spills into the next frame (zelda3's
  // RunOrigAsmCodeOneLoop). CT_ORACLE_LOGICAL_TRACE=1 prints every hold. The run's totals print at exit.
  if (getenv("CT_ORACLE_LOGICAL")) { snes_setLogicalFrames(1); atexit(ctLogicalReport); }
  // ...and NMI-off work starts at phase 0 (snes.c g_ctLogicalLoads; see docs/DECISIONS.md, "NMI-off loads start
  // at phase 0"). CT_ORACLE_LOGICAL_LOADS=0 turns it off, for measurement.
  if (getenv("CT_ORACLE_LOGICAL")) {
    const char* ll = getenv("CT_ORACLE_LOGICAL_LOADS");
    g_ctLogicalLoads = !(ll && ll[0] == '0');
  }
  if (argc >= 2 && !strcmp(argv[1], "--shadow")) return CT_NOT_ORACLE(runShadow(argc, argv));
  const char* romPath = DEFAULT_ROM;
  int frames = 300;
  int doDump = 0;
  int traceN = 0;
  int doPortcheck = 0;
  int doBootcheck = 0;
  long lzOffset = -1;
  int doSheetCheck = 0;
  const char* cgramOut = NULL;
  const char* fbOut = NULL;
  const char* navFromState = NULL;
  const char* serveState = NULL;   // --serve: the oracle session (runServe)
  const char* peekState = NULL;
  const char* peekOut = NULL;
  uint16_t peekBtn = 0;
  uint16_t peekBtn2 = 0;
  int peekFrames2 = 0;
  const char* peekScript = NULL;
  const char* owWatchState = NULL;
  const char* textWatchState = NULL;
  const char* owCamState = NULL;
  const char* owMoveState = NULL;
  const char* owStreamState = NULL;
  const char* owCkStreamState = NULL;
  const char* owEntryState = NULL;
  const char* owReturnState = NULL;
  const char* fieldCamState = NULL;
  const char* owForceState = NULL;
  const char* owForceOut = NULL;
  int owForceWorld = 0;
  const char* owSprState = NULL;
  const char* owSprOut = NULL;
  const char* owBirdState = NULL;
  const char* owBirdOut = NULL;
  const char* owBalloonState = NULL;
  const char* owBalloonOut = NULL;
  const char* owBoatState = NULL;
  const char* owBoatOut = NULL;
  const char* owObjState = NULL;
  const char* owSpawnState = NULL;
  const char* owTrackState = NULL;
  const char* ppuRegsState = NULL;
  const char* hdmaState = NULL;
  const char* owProbeState = NULL;
  const char* owProbePrefix = NULL;
  const char* vramOut = NULL;
  const char* flagsOut = NULL;
  const char* playFlagsOut = NULL;
  const char* oamOut = NULL;
  const char* fxcState = NULL, *arenaState = NULL;
  const char* seqPpuState = NULL; int seqPpuFrames = 1;
  const char* seqPicState = NULL; int seqPicFrames = 1;
  const char* rpcArgs[5] = { 0 };
  const char* gwcState = NULL; int gwcFrames = 0;
  const char* cpuTraceState = NULL, *cpuTraceOut = NULL; int cpuTraceFrames = 1;
  const char* xlatCmpState = NULL; int xlatCmpFrames = 1;
  const char* wipeAuditState = NULL; int wipeAuditFrames = 0;   // --wipeaudit
  const char* wipeDumpState = NULL; int wipeDumpK = 1; const char* wipeDumpIn = NULL; const char* wipeDumpOut = NULL; const char* wipeDumpMask = NULL; uint32_t wipeDumpEntry = 0xC3000E, wipeDumpExit = 0xC022FE, wipeDumpMaskPc = 0xC000CB;
  const char* xlatEnState = NULL; int xlatEnFrames = 1;
  const char* xlatPhState = NULL; uint32_t xlatPhPc = 0; int xlatPhExtra = 0, xlatPhFrames = 1;
  int doFindOam = 0, doCheckS1 = 0, doCheckOAM = 0, doCheckSort = 0, doCheckXform = 0, doMoveTest = 0, doCheckDecode = 0, doCheckMove = 0, doCheckVel = 0, doCheckDir = 0, doCheckPrio = 0, doVerifyFrame = 0, doCheckStep = 0, doPortTick = 0, doPortRun = 0, doCheckJoy = 0, doFindPlayer = 0, doWatchWrite = 0, doCheckMove2 = 0, doPlayerFrame = 0, doWatchCollide = 0, doCheckCollide = 0, doSweepCollide = 0, doSweepClamp = 0, doCheckSolidAt = 0, doCheckCommit = 0, doCheckActor = 0, doCheckClamp = 0, doTraceMove = 0, doCheckCtrl = 0, doSweepActor = 0, doSweepCb3a = 0, doSweepC98a = 0, doSweepCad9 = 0, doSweepDrain = 0, doSweepDraw = 0, doSweepStage2 = 0, doSweepLoader = 0, doSweepSlot = 0, doSweepScreen = 0, doSweepList = 0, doSweepInit = 0, doSweepVram = 0, doSweepAnim = 0, doSweepIris = 0, doSweepPoly = 0, doSweepOp02 = 0, doSweepA88d = 0, doSweepTouch = 0, doSweepAct = 0, doSweepSolid = 0, doSweepOps = 0, doSweepAcfd = 0, doSweepAba2 = 0, doSweepSnap = 0, doSweepOwRegion = 0, doSweepOwMusic = 0, doSweepAiTarget = 0, doSweepAiEval = 0, doSweepTechPass = 0, doSweepBand25A3 = 0, doSweepFxLineLate = 0, fxcF0 = 0, fxcF1 = 0, doSweepMoveClass = 0, doSweepDeadFlag = 0, doSweepDeadFlagPc = 0, doSweepMulDiv = 0, doSweepHitRoll = 0, doSweepStatFetch = 0, doSweepRedirect = 0, doSweepRng = 0, doSweepReval = 0, doTraceNpc = 0, doWatchNpcPos = 0;
  uint32_t watchAddr = 0x7E0700, watchLen = 0x220;     // --findoam watch region (default the OAM buffer)
  const char* saveStateOut = NULL;
  const char* loadStateIn = NULL;
  const char* stairState = NULL;
  int mashFlag = 0, scriptFlag = 0;
  const char* cgramSeq = NULL;
  const char* sceneOut = NULL;
  const char* assetsPath = NULL;
  const char* assetInfo = NULL;
  const char* datOnly = NULL;
  const char* datVerify = NULL;
  const char* datField = NULL;
  const char* fieldDat = NULL;
  const char* vmDat = NULL;
  const char* vmDemoDat = NULL;
  const char* vmDiffState = NULL;
  const char* vmDiffDat = "ct_assets.dat";
  int vmDiffPos = 0; int hookPc = -1, hookWatch = -1;
  const char* textDump = NULL;
  int count = 60;
  int sceneIdx = -1, aframe = 0, full = 0;
  // agent-facing probes (--read/--monitor/--followscene/--followvm/--teleport)
  const char* readSpec = NULL;
  const char* callRomAddr = NULL; int callRomWrites = 0;
  // --callrom defaults are the field event-VM runner's entry state: C0/5A9E `REP #10` leaves the index 16-bit
  // and C0/5AAF `SEP #20` the accumulator 8-bit, with DP = $0100 in the scheduler. dp/db default to keep, so a
  // --from state supplies them; the explicit 0x100 below applies only without a state.
  CtCallSetup callSetup = { 0, 0, 0, 0, CT_CALL_KEEP, CT_CALL_KEEP, 1, 0, 0, 0, 200000 };
  const char* monitorAddrs = NULL;
  int doLifeTrace = 0; const char* lifeW = NULL; const char* lifePc = NULL;
  const char* censusState = NULL;
  int censusTeleS = -1, censusTeleX = 0, censusTeleY = 0, censusTeleF = 0;
  int censusPre = 40, censusPost = 200, censusSpans = 200, censusAtOn = 0, censusNull = 0;
  const char* censusOut = NULL;
  uint32_t censusAt = 0;
  const char* inputScript = NULL;
  const char* teleMethod = "jmp";
  int doFollowScene = 0, doFollowVm = 0, doFollowTest = 0, followObj = -1;
  int teleOn = 0, teleScene = 0, teleX = 0, teleY = 0, teleFace = 0;
  int jsonOut = 0, diffOnly = 0, writerMode = 0, settleN = 0;
  const char* pokeSpec = NULL;   // --pokewram: WRAM bytes seeded before a --callrom
  int loadCostLoc = -1;          // --loadcost <loc>: grade the load's decompression model
  int doAram = 0, doAudioTest = 0, doSongDirs = 0, framesSet = 0; const char* songLoadSpec = NULL; const char* aramAt = NULL;          // --aram [--at ADDR[+N]]: the SPC700/ARAM surface
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--aram")) { doAram = 1; continue; }
    if (!strcmp(argv[i], "--audiotest")) { doAudioTest = 1; continue; }
    if (!strcmp(argv[i], "--songdirs")) { doSongDirs = 1; continue; }
#ifndef CT_ORACLE_ONLY      // (the slim oracle links neither the assets nor the audio)
    if (!strcmp(argv[i], "--lzpack") && i + 2 < argc) return runLzPack(argc, argv, i);
    if (!strcmp(argv[i], "--animoplen") && i + 1 < argc) return runAnimOpLen(argc, argv, i);
    if (!strcmp(argv[i], "--lzassets") && i + 1 < argc) return runLzAssets(argc, argv, i);
    if (!strcmp(argv[i], "--tabassets") && i + 1 < argc) return runTabAssets(argc, argv, i);
    if (!strcmp(argv[i], "--sndassets") && i + 1 < argc) return runSndAssets(argc, argv, i);
    if (!strcmp(argv[i], "--sndtiming") && i + 1 < argc) return runSndTiming(argc, argv, i);
#endif
    if (!strcmp(argv[i], "--songload") && i + 1 < argc) { songLoadSpec = argv[++i]; continue; }
    if (!strcmp(argv[i], "--at") && i + 1 < argc) { aramAt = argv[++i]; continue; }
    if (!strcmp(argv[i], "--scene") && i + 1 < argc) { sceneIdx = atoi(argv[++i]); continue; }
    if (!strcmp(argv[i], "--out") && i + 1 < argc) { sceneOut = argv[++i]; continue; }
    if (!strcmp(argv[i], "--aframe") && i + 1 < argc) { aframe = atoi(argv[++i]); continue; }
    if (!strcmp(argv[i], "--assets") && i + 1 < argc) { assetsPath = argv[++i]; continue; }
    if (!strcmp(argv[i], "--assetinfo") && i + 1 < argc) { assetInfo = argv[++i]; continue; }
    if (!strcmp(argv[i], "--datonly") && i + 1 < argc) { datOnly = argv[++i]; continue; }
    if (!strcmp(argv[i], "--datverify") && i + 1 < argc) { datVerify = argv[++i]; continue; }
    if (!strcmp(argv[i], "--datfield") && i + 1 < argc) { datField = argv[++i]; continue; }
    if (!strcmp(argv[i], "--field") && i + 1 < argc) { fieldDat = argv[++i]; continue; }
    if (!strcmp(argv[i], "--vm") && i + 1 < argc) { vmDat = argv[++i]; continue; }
    if (!strcmp(argv[i], "--vmdemo") && i + 1 < argc) { vmDemoDat = argv[++i]; continue; }
    if (!strcmp(argv[i], "--vmdiff") && i + 1 < argc) { vmDiffState = argv[++i]; continue; }
    if (!strcmp(argv[i], "--datf") && i + 1 < argc) { vmDiffDat = argv[++i]; continue; }
    if (!strcmp(argv[i], "--withpos")) { vmDiffPos = 1; continue; }
    if (!strcmp(argv[i], "--hookpc") && i + 1 < argc) { hookPc = (int)strtol(argv[++i], NULL, 16); continue; }
    if (!strcmp(argv[i], "--hookwatch") && i + 1 < argc) { hookWatch = (int)strtol(argv[++i], NULL, 16); continue; }
    if (!strcmp(argv[i], "--textdump") && i + 1 < argc) { textDump = argv[++i]; continue; }
    if (!strcmp(argv[i], "--full")) { full = 1; continue; }
    if (!strcmp(argv[i], "--frames") && i + 1 < argc) { frames = atoi(argv[++i]); framesSet = 1; }
    else if (!strcmp(argv[i], "--trace") && i + 1 < argc) traceN = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--lz") && i + 1 < argc) lzOffset = strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--sheetcheck")) doSheetCheck = 1;
    else if (!strcmp(argv[i], "--cgram") && i + 1 < argc) cgramOut = argv[++i];
    else if (!strcmp(argv[i], "--fb") && i + 1 < argc) fbOut = argv[++i];
    else if (!strcmp(argv[i], "--vram") && i + 1 < argc) vramOut = argv[++i];
    else if (!strcmp(argv[i], "--dumpflags") && i + 1 < argc) flagsOut = argv[++i];
    else if (!strcmp(argv[i], "--playflags") && i + 1 < argc) playFlagsOut = argv[++i];
    else if (!strcmp(argv[i], "--dumpoam") && i + 1 < argc) oamOut = argv[++i];
    else if (!strcmp(argv[i], "--findoam")) doFindOam = 1;
    else if (!strcmp(argv[i], "--checkstage1")) doCheckS1 = 1;
    else if (!strcmp(argv[i], "--checkoam")) doCheckOAM = 1;
    else if (!strcmp(argv[i], "--checksort")) doCheckSort = 1;
    else if (!strcmp(argv[i], "--checkxform")) doCheckXform = 1;
    else if (!strcmp(argv[i], "--movetest")) doMoveTest = 1;
    else if (!strcmp(argv[i], "--checkdecode")) doCheckDecode = 1;
    else if (!strcmp(argv[i], "--checkmove")) doCheckMove = 1;
    else if (!strcmp(argv[i], "--checkvel")) doCheckVel = 1;
    else if (!strcmp(argv[i], "--checkdir")) doCheckDir = 1;
    else if (!strcmp(argv[i], "--checkprio")) doCheckPrio = 1;
    else if (!strcmp(argv[i], "--verifyframe")) doVerifyFrame = 1;
    else if (!strcmp(argv[i], "--checkstep")) doCheckStep = 1;
    else if (!strcmp(argv[i], "--porttick")) doPortTick = 1;
    else if (!strcmp(argv[i], "--portrun")) doPortRun = 1;
    else if (!strcmp(argv[i], "--checkjoy")) doCheckJoy = 1;
    else if (!strcmp(argv[i], "--findplayer")) doFindPlayer = 1;
    else if (!strcmp(argv[i], "--watchwrite")) doWatchWrite = 1;
    else if (!strcmp(argv[i], "--watchcollide")) doWatchCollide = 1;
    else if (!strcmp(argv[i], "--checkcollide")) doCheckCollide = 1;
    else if (!strcmp(argv[i], "--sweepcollide")) doSweepCollide = 1;
    else if (!strcmp(argv[i], "--sweepclamp")) doSweepClamp = 1;
    else if (!strcmp(argv[i], "--checksolidat")) doCheckSolidAt = 1;
    else if (!strcmp(argv[i], "--checkcommit")) doCheckCommit = 1;
    else if (!strcmp(argv[i], "--checkactor")) doCheckActor = 1;
    else if (!strcmp(argv[i], "--checkclamp")) doCheckClamp = 1;
    else if (!strcmp(argv[i], "--tracemove")) doTraceMove = 1;
    else if (!strcmp(argv[i], "--checkctrl")) doCheckCtrl = 1;
    else if (!strcmp(argv[i], "--sweepactor")) doSweepActor = 1;
    else if (!strcmp(argv[i], "--sweepcb3a")) doSweepCb3a = 1;
    else if (!strcmp(argv[i], "--sweepc98a")) doSweepC98a = 1;
    else if (!strcmp(argv[i], "--sweepcad9")) doSweepCad9 = 1;
    else if (!strcmp(argv[i], "--sweepdrain")) doSweepDrain = 1;
    else if (!strcmp(argv[i], "--sweepaitarget")) doSweepAiTarget = 1;
    else if (!strcmp(argv[i], "--sweepaieval")) doSweepAiEval = 1;
    else if (!strcmp(argv[i], "--sweeptechpass")) doSweepTechPass = 1;
    else if (!strcmp(argv[i], "--sweepband25a3")) doSweepBand25A3 = 1;
    else if (!strcmp(argv[i], "--sweepfxline")) doSweepFxLineLate = 1;
    else if (!strcmp(argv[i], "--sweepshake")) doSweepFxLineLate = 2;
    else if (!strcmp(argv[i], "--sweepbganim")) doSweepFxLineLate = 3;
    else if (!strcmp(argv[i], "--sweepfxshape")) doSweepFxLineLate = 4;
    else if (!strcmp(argv[i], "--sweepfxquad")) doSweepFxLineLate = 5;
    else if (!strcmp(argv[i], "--sweepfxops")) doSweepFxLineLate = 6;
    else if (!strcmp(argv[i], "--sweepfx3d")) doSweepFxLineLate = 7;
    else if (!strcmp(argv[i], "--sweepfx80")) doSweepFxLineLate = 8;
    else if (!strcmp(argv[i], "--sweepfxmisc")) doSweepFxLineLate = 9;
    else if (!strcmp(argv[i], "--sweepfxcompose") && i + 3 < argc) { fxcState = argv[++i]; fxcF0 = atoi(argv[++i]); fxcF1 = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--sweeparenascroll") && i + 3 < argc) { arenaState = argv[++i]; fxcF0 = atoi(argv[++i]); fxcF1 = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--seqppucmp") && i + 2 < argc) { seqPpuState = argv[++i]; seqPpuFrames = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--seqpiccmp") && i + 2 < argc) { seqPicState = argv[++i]; seqPicFrames = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--racepiccmp") && i + 5 < argc) { for (int k = 0; k < 5; k++) rpcArgs[k] = argv[++i]; }
    else if (!strcmp(argv[i], "--gwarpcmp") && i + 2 < argc) { gwcState = argv[++i]; gwcFrames = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--xlatphase") && i + 4 < argc) { xlatPhState = argv[++i]; xlatPhPc = (uint32_t)strtoul(argv[++i], NULL, 16); xlatPhExtra = atoi(argv[++i]); xlatPhFrames = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--xlatentries") && i + 2 < argc) { xlatEnState = argv[++i]; xlatEnFrames = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--xlatcmp") && i + 2 < argc) { xlatCmpState = argv[++i]; xlatCmpFrames = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--calldump") && i + 6 < argc) { wipeDumpState = argv[++i]; wipeDumpK = atoi(argv[++i]); wipeDumpEntry = (uint32_t)strtoul(argv[++i], NULL, 16); wipeDumpExit = (uint32_t)strtoul(argv[++i], NULL, 16); wipeDumpIn = argv[++i]; wipeDumpOut = argv[++i]; wipeDumpMaskPc = 0; }
    else if (!strcmp(argv[i], "--wipeaudit") && i + 2 < argc) { wipeAuditState = argv[++i]; wipeAuditFrames = atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--wipedump") && i + 4 < argc) { wipeDumpState = argv[++i]; wipeDumpK = atoi(argv[++i]); wipeDumpIn = argv[++i]; wipeDumpOut = argv[++i];
                                                                     if (i + 1 < argc && argv[i + 1][0] != '-') wipeDumpMask = argv[++i]; }
    else if (!strcmp(argv[i], "--cputrace") && i + 3 < argc) { cpuTraceState = argv[++i]; cpuTraceFrames = atoi(argv[++i]); cpuTraceOut = argv[++i]; }
    else if (!strcmp(argv[i], "--sweepmoveclass")) doSweepMoveClass = 1;
    else if (!strcmp(argv[i], "--sweepdeadflag")) doSweepDeadFlag = 1;
    else if (!strcmp(argv[i], "--sweepdeadflagpc")) doSweepDeadFlagPc = 1;
    else if (!strcmp(argv[i], "--sweepmuldiv")) doSweepMulDiv = 1;
    else if (!strcmp(argv[i], "--sweephitroll")) doSweepHitRoll = 1;
    else if (!strcmp(argv[i], "--sweepstatfetch")) doSweepStatFetch = 1;
    else if (!strcmp(argv[i], "--sweepredirect")) doSweepRedirect = 1;
    else if (!strcmp(argv[i], "--sweeprng")) doSweepRng = 1;
    else if (!strcmp(argv[i], "--sweeprevalidate")) doSweepReval = 1;
    else if (!strcmp(argv[i], "--sweepdraw")) doSweepDraw = 1;
    else if (!strcmp(argv[i], "--sweepstage2")) doSweepStage2 = 1;
    else if (!strcmp(argv[i], "--sweeploader")) doSweepLoader = 1;
    else if (!strcmp(argv[i], "--sweepslot")) doSweepSlot = 1;
    else if (!strcmp(argv[i], "--sweepscreen")) doSweepScreen = 1;
    else if (!strcmp(argv[i], "--sweeplist")) doSweepList = 1;
    else if (!strcmp(argv[i], "--sweepinit")) doSweepInit = 1;
    else if (!strcmp(argv[i], "--sweepvram")) doSweepVram = 1;
    else if (!strcmp(argv[i], "--sweepanim")) doSweepAnim = 1;
    else if (!strcmp(argv[i], "--sweepiris")) doSweepIris = 1;
    else if (!strcmp(argv[i], "--sweeppoly")) doSweepPoly = 1;
    else if (!strcmp(argv[i], "--sweepop02")) doSweepOp02 = 1;
    else if (!strcmp(argv[i], "--sweepa88d")) doSweepA88d = 1;
    else if (!strcmp(argv[i], "--sweeptouch")) doSweepTouch = 1;
    else if (!strcmp(argv[i], "--sweepact")) doSweepAct = 1;
    else if (!strcmp(argv[i], "--sweepdoorlist")) doSweepAct = 2;   // (the same flag, as --sweepbganim rides doSweepFxLineLate)
    else if (!strcmp(argv[i], "--sweepsolid")) doSweepSolid = 1;
    else if (!strcmp(argv[i], "--sweepops")) doSweepOps = 1;
    else if (!strcmp(argv[i], "--sweepacfd")) doSweepAcfd = 1;
    else if (!strcmp(argv[i], "--sweepaba2")) doSweepAba2 = 1;
    else if (!strcmp(argv[i], "--sweepsnap")) doSweepSnap = 1;
    else if (!strcmp(argv[i], "--sweepowregion")) doSweepOwRegion = 1;
    else if (!strcmp(argv[i], "--sweepowmusic")) doSweepOwMusic = 1;
    else if (!strcmp(argv[i], "--tracenpc")) doTraceNpc = 1;
    else if (!strcmp(argv[i], "--watchnpcpos")) doWatchNpcPos = 1;
    else if (!strcmp(argv[i], "--playermove")) doCheckMove2 = 1;
    else if (!strcmp(argv[i], "--playerframe")) doPlayerFrame = 1;
    else if (!strcmp(argv[i], "--watch") && i + 1 < argc) { watchAddr = (uint32_t)strtoul(argv[++i], NULL, 16);
      if (i + 1 < argc && argv[i + 1][0] != '-') watchLen = (uint32_t)strtoul(argv[++i], NULL, 16); }
    else if (!strcmp(argv[i], "--savestate") && i + 1 < argc) saveStateOut = argv[++i];
    else if (!strcmp(argv[i], "--loadstate") && i + 1 < argc) loadStateIn = argv[++i];
    else if (!strcmp(argv[i], "--stairtest") && i + 1 < argc) stairState = argv[++i];
    else if (!strcmp(argv[i], "--mash")) mashFlag = 1;
    else if (!strcmp(argv[i], "--script")) scriptFlag = 1;
    else if (!strcmp(argv[i], "--from") && i + 1 < argc) navFromState = argv[++i];
    else if (!strcmp(argv[i], "--serve") && i + 1 < argc) serveState = argv[++i];
    else if (!strcmp(argv[i], "--peek") && i + 2 < argc) { peekState = argv[++i]; peekOut = argv[++i]; }
    else if (!strcmp(argv[i], "--btn") && i + 1 < argc) peekBtn = (uint16_t)strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--btn2") && i + 1 < argc) peekBtn2 = (uint16_t)strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--frames2") && i + 1 < argc) peekFrames2 = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--btnscript") && i + 1 < argc) peekScript = argv[++i];
    else if (!strcmp(argv[i], "--owwatch") && i + 1 < argc) owWatchState = argv[++i];
    else if (!strcmp(argv[i], "--textwatch") && i + 1 < argc) textWatchState = argv[++i];
    else if (!strcmp(argv[i], "--checkowcam") && i + 1 < argc) owCamState = argv[++i];
    else if (!strcmp(argv[i], "--checkowmove") && i + 1 < argc) owMoveState = argv[++i];
    else if (!strcmp(argv[i], "--owstreamwatch") && i + 1 < argc) owStreamState = argv[++i];
    else if (!strcmp(argv[i], "--checkowstream") && i + 1 < argc) owCkStreamState = argv[++i];
    else if (!strcmp(argv[i], "--checkowentry") && i + 1 < argc) owEntryState = argv[++i];
    else if (!strcmp(argv[i], "--checkowreturn") && i + 1 < argc) owReturnState = argv[++i];
    else if (!strcmp(argv[i], "--checkfieldcam") && i + 1 < argc) fieldCamState = argv[++i];
    else if (!strcmp(argv[i], "--owforce") && i + 3 < argc) { owForceState = argv[++i]; owForceWorld = atoi(argv[++i]); owForceOut = argv[++i]; }
    else if (!strcmp(argv[i], "--owsprite") && i + 2 < argc) { owSprState = argv[++i]; owSprOut = argv[++i]; }
    else if (!strcmp(argv[i], "--owbirds") && i + 2 < argc) { owBirdState = argv[++i]; owBirdOut = argv[++i]; }
    else if (!strcmp(argv[i], "--owballoons") && i + 2 < argc) { owBalloonState = argv[++i]; owBalloonOut = argv[++i]; }
    else if (!strcmp(argv[i], "--owboat") && i + 2 < argc) { owBoatState = argv[++i]; owBoatOut = argv[++i]; }
    else if (!strcmp(argv[i], "--checkowobj") && i + 1 < argc) owObjState = argv[++i];
    else if (!strcmp(argv[i], "--owspawnwatch") && i + 1 < argc) owSpawnState = argv[++i];
    else if (!strcmp(argv[i], "--owbirdtrack") && i + 1 < argc) owTrackState = argv[++i];
    else if (!strcmp(argv[i], "--ppuregs") && i + 1 < argc) ppuRegsState = argv[++i];
    else if (!strcmp(argv[i], "--hdma") && i + 1 < argc) hdmaState = argv[++i];
    else if (!strcmp(argv[i], "--owprobe") && i + 2 < argc) { owProbeState = argv[++i]; owProbePrefix = argv[++i]; }
    else if (!strcmp(argv[i], "--cgramseq") && i + 1 < argc) cgramSeq = argv[++i];
    else if (!strcmp(argv[i], "--count") && i + 1 < argc) count = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--dump")) doDump = 1;
    else if (!strcmp(argv[i], "--portcheck")) doPortcheck = 1;
    else if (!strcmp(argv[i], "--bootcheck")) doBootcheck = 1;
    else if (!strcmp(argv[i], "--callrom") && i + 1 < argc) callRomAddr = argv[++i];
    else if (!strcmp(argv[i], "--loadcost") && i + 1 < argc) { loadCostLoc = atoi(argv[++i]); continue; }
    else if (!strcmp(argv[i], "--pokewram") && i + 1 < argc) { pokeSpec = argv[++i]; continue; }
    else if (!strcmp(argv[i], "--rega") && i + 1 < argc) callSetup.a = (uint16_t)strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--regx") && i + 1 < argc) callSetup.x = (uint16_t)strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--regy") && i + 1 < argc) callSetup.y = (uint16_t)strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--regdp") && i + 1 < argc) callSetup.dp = (uint32_t)strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--regdb") && i + 1 < argc) callSetup.db = (uint32_t)strtol(argv[++i], NULL, 16);
    else if (!strcmp(argv[i], "--m8"))  callSetup.m8 = 1;
    else if (!strcmp(argv[i], "--m16")) callSetup.m8 = 0;
    else if (!strcmp(argv[i], "--x8"))  callSetup.x8 = 1;
    else if (!strcmp(argv[i], "--x16")) callSetup.x8 = 0;
    else if (!strcmp(argv[i], "--carryin")) callSetup.carryIn = 1;
    else if (!strcmp(argv[i], "--long")) callSetup.isLong = 1;
    else if (!strcmp(argv[i], "--maxops") && i + 1 < argc) callSetup.maxOps = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--writes")) callRomWrites = 1;
    else if (!strcmp(argv[i], "--read") && i + 1 < argc) readSpec = argv[++i];
    else if (!strcmp(argv[i], "--monitor") && i + 1 < argc) monitorAddrs = argv[++i];
    else if (!strcmp(argv[i], "--lifetrace")) doLifeTrace = 1;
    else if (!strcmp(argv[i], "--loadcensus") && i + 1 < argc) censusState = argv[++i];
    else if (!strcmp(argv[i], "--censustele") && i + 4 < argc) {
      censusTeleS = (int)strtol(argv[++i], NULL, 0); censusTeleX = atoi(argv[++i]);
      censusTeleY = atoi(argv[++i]);                 censusTeleF = atoi(argv[++i]);
    }
    else if (!strcmp(argv[i], "--censuspre") && i + 1 < argc) censusPre = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--censuspost") && i + 1 < argc) censusPost = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--censusspans") && i + 1 < argc) censusSpans = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--censusnull")) censusNull = 1;
    else if (!strcmp(argv[i], "--censusout") && i + 1 < argc) censusOut = argv[++i];
    else if (!strcmp(argv[i], "--censusat") && i + 1 < argc) {
      uint32_t a = ctParseAddr(argv[++i], NULL);
      int off = (a >> 16) == 0x7F ? (int)(0x10000 | (a & 0xFFFF))
              : (a >> 16) == 0x7E ? (int)(a & 0xFFFF) : (int)(a & 0x1FFFF);
      censusAt = (uint32_t)off; censusAtOn = 1;
    }
    else if (!strcmp(argv[i], "--wwatch") && i + 1 < argc) lifeW = argv[++i];
    else if (!strcmp(argv[i], "--pcwatch") && i + 1 < argc) lifePc = argv[++i];
    else if (!strcmp(argv[i], "--followscene")) doFollowScene = 1;
    else if (!strcmp(argv[i], "--followvm")) doFollowVm = 1;
    else if (!strcmp(argv[i], "--followtest")) doFollowTest = 1;
    else if (!strcmp(argv[i], "--obj") && i + 1 < argc) followObj = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--input") && i + 1 < argc) inputScript = argv[++i];
    else if (!strcmp(argv[i], "--method") && i + 1 < argc) teleMethod = argv[++i];
    else if (!strcmp(argv[i], "--settle") && i + 1 < argc) settleN = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--json")) jsonOut = 1;
    else if (!strcmp(argv[i], "--diff")) diffOnly = 1;
    else if (!strcmp(argv[i], "--writer")) writerMode = 1;
    else if (!strcmp(argv[i], "--teleport") && i + 4 < argc) {
      teleOn = 1; teleScene = (int)strtol(argv[++i], NULL, 0);
      teleX = atoi(argv[++i]); teleY = atoi(argv[++i]); teleFace = atoi(argv[++i]);
    }
    else if (argv[i][0] == '-') {
      /* Typo'd / incomplete mode flags used to fall through silently into M0 or a
         wrong ROM path. Reject hard so agents and scripts cannot mistake a no-op. */
      fprintf(stderr, "ct: unknown or incomplete flag '%s'\n", argv[i]);
      fprintf(stderr, "     (positional non-flag args are ROM paths; modes need their args, e.g. --vmdiff STATE)\n");
      return 2;
    } else {
      romPath = argv[i];
    }
  }
  CtRomSetPath(romPath);                      // the game's own tables are read from this ROM (rom_verify.h)

  if (loadCostLoc >= 0) return CT_NOT_ORACLE(runLoadCost(romPath, navFromState, loadCostLoc));
  if (doPortcheck) return CT_NOT_ORACLE(runPortCheck(romPath));
  if (doBootcheck) return CT_NOT_ORACLE(runBootCheck(romPath));
  if (callRomAddr) {
    if (callSetup.dp == CT_CALL_KEEP && !navFromState) callSetup.dp = 0x0100;  // scheduler DP
    return CT_NOT_ORACLE(runCallRom(romPath, navFromState, callRomAddr, &callSetup, settleN, callRomWrites, jsonOut, pokeSpec));
  }
  if (readSpec) return CT_NOT_ORACLE(runRead(romPath, navFromState, readSpec, settleN, jsonOut));
  if (doLifeTrace) return CT_NOT_ORACLE(runLifeTrace(romPath, navFromState, lifeW, lifePc,
      inputScript ? inputScript : peekScript, frames, settleN));
  if (censusState) return CT_NOT_ORACLE(runLoadCensus(romPath, censusState,
      inputScript ? inputScript : peekScript, censusTeleS, censusTeleX, censusTeleY, censusTeleF,
      censusPre, censusPost, censusAt, censusAtOn, censusSpans, censusNull, censusOut));
  if (monitorAddrs) return runMonitor(romPath, navFromState, monitorAddrs,
      inputScript ? inputScript : peekScript, frames, settleN, diffOnly, writerMode, jsonOut);
  if (doFollowScene) return CT_NOT_ORACLE(runFollowScene(romPath, navFromState,
      inputScript ? inputScript : peekScript, frames, settleN, jsonOut));
  if (doFollowVm) return CT_NOT_ORACLE(runFollowVm(romPath, navFromState, followObj,
      inputScript ? inputScript : peekScript, frames, settleN, jsonOut));
  if (doFollowTest) return CT_NOT_ORACLE(runFollowTest(romPath, navFromState, vmDiffDat, inputScript));
  if (teleOn) return CT_NOT_ORACLE(runTeleport(romPath, navFromState, teleScene, teleX, teleY, teleFace,
      teleMethod, frames, sceneOut));
  if (lzOffset >= 0) return CT_NOT_ORACLE(runLzTest(romPath, lzOffset));
  if (doSheetCheck) return CT_NOT_ORACLE(runSheetCheck(romPath));
  if (songLoadSpec) return CT_NOT_ORACLE(runSongLoad(romPath, songLoadSpec, navFromState));
  if (doSongDirs) return CT_NOT_ORACLE(runSongDirs(romPath, navFromState));
  if (doAudioTest) return CT_NOT_ORACLE(runAudioTest(romPath, framesSet ? frames : 25));
  if (doAram) return CT_NOT_ORACLE(runAramDump(romPath, navFromState, frames, sceneOut, aramAt));
  if (cgramOut) return CT_NOT_ORACLE(runDumpCgram(romPath, frames, cgramOut));
  if (fbOut) return runDumpFb(romPath, frames, scriptFlag, fbOut);
  if (vramOut) return CT_NOT_ORACLE(runDumpVram(romPath, frames, vramOut));
  if (serveState) return runServe(romPath, serveState);
  if (peekState) return runPeek(romPath, peekState, frames, peekBtn, peekFrames2, peekBtn2, peekScript, peekOut);
  if (owWatchState) return CT_NOT_ORACLE(runOwWatch(romPath, owWatchState));
  if (textWatchState) return CT_NOT_ORACLE(runTextWatch(romPath, textWatchState));
  if (owCamState) return CT_NOT_ORACLE(runCheckOwCam(romPath, owCamState));
  if (owMoveState) return CT_NOT_ORACLE(runCheckOwMove(romPath, owMoveState));
  if (owStreamState) return CT_NOT_ORACLE(runOwStreamWatch(romPath, owStreamState));
  if (owCkStreamState) return CT_NOT_ORACLE(runCheckOwStream(romPath, owCkStreamState));
  if (owEntryState) return CT_NOT_ORACLE(runCheckOwEntry(romPath, owEntryState));
  if (owReturnState) return CT_NOT_ORACLE(runCheckOwReturn(romPath, owReturnState));
  if (fieldCamState) return CT_NOT_ORACLE(runCheckFieldCam(romPath, fieldCamState));
  if (owForceState) return CT_NOT_ORACLE(runOwForce(romPath, owForceState, owForceWorld, owForceOut));
  if (owSprState) return CT_NOT_ORACLE(runOwSprite(romPath, owSprState, owSprOut));
  if (owBirdState) return CT_NOT_ORACLE(runOwBirds(romPath, owBirdState, owBirdOut));
  if (owBalloonState) return CT_NOT_ORACLE(runOwBalloons(romPath, owBalloonState, owBalloonOut));
  if (owBoatState) return CT_NOT_ORACLE(runOwBoat(romPath, owBoatState, owBoatOut));
  if (owObjState) return CT_NOT_ORACLE(runCheckOwObj(romPath, owObjState));
  if (owSpawnState) return CT_NOT_ORACLE(runOwSpawnWatch(romPath, owSpawnState));
  if (owTrackState) return CT_NOT_ORACLE(runOwBirdTrack(romPath, owTrackState));
  if (ppuRegsState) return CT_NOT_ORACLE(runPpuRegs(romPath, ppuRegsState, peekScript));
  if (hdmaState) return runHdmaProbe(romPath, hdmaState, peekScript);
  if (owProbeState) return CT_NOT_ORACLE(runOwProbe(romPath, owProbeState, owProbePrefix));
  if (saveStateOut) return CT_NOT_ORACLE(runSaveState(romPath, frames, mashFlag, saveStateOut));
  if (loadStateIn) return CT_NOT_ORACLE(runLoadState(romPath, loadStateIn, flagsOut));
  if (stairState) return CT_NOT_ORACLE(runStairTest(romPath, stairState));
  if (flagsOut) return CT_NOT_ORACLE(runDumpFlags(romPath, frames, flagsOut));
  if (playFlagsOut) return CT_NOT_ORACLE(runPlayFlags(romPath, frames, playFlagsOut));
  if (oamOut) return CT_NOT_ORACLE(runDumpOam(romPath, frames, mashFlag, scriptFlag, oamOut));
  if (doFindOam) return CT_NOT_ORACLE(runFindOam(romPath, frames, mashFlag, scriptFlag, watchAddr, watchLen));
  if (doCheckS1) return CT_NOT_ORACLE(runCheckStage1(romPath));
  if (doCheckOAM) return CT_NOT_ORACLE(runCheckOAM(romPath));
  if (doCheckSort) return CT_NOT_ORACLE(runCheckSort(romPath));
  if (doCheckXform) return CT_NOT_ORACLE(runCheckXform(romPath));
  if (doMoveTest) return CT_NOT_ORACLE(runMoveTest(romPath));
  if (doCheckDecode) return CT_NOT_ORACLE(runCheckDecode(romPath));
  if (doCheckMove) return CT_NOT_ORACLE(runCheckMove(romPath));
  if (doCheckVel) return CT_NOT_ORACLE(runCheckVel(romPath));
  if (doCheckDir) return CT_NOT_ORACLE(runCheckDir(romPath));
  if (doCheckPrio) return CT_NOT_ORACLE(runCheckPrio(romPath));
  if (doVerifyFrame) return CT_NOT_ORACLE(runVerifyFrame(romPath));
  if (doCheckStep) return CT_NOT_ORACLE(runCheckStep(romPath));
  if (doPortTick) return CT_NOT_ORACLE(runPortTick(romPath));
  if (doPortRun) return CT_NOT_ORACLE(runPortRun(romPath));
  if (doCheckJoy) return CT_NOT_ORACLE(runCheckJoy(romPath));
  if (doFindPlayer) return CT_NOT_ORACLE(runFindPlayer(romPath));
  if (doWatchWrite) return CT_NOT_ORACLE(runWatchWrite(romPath));
  if (doWatchCollide) return CT_NOT_ORACLE(runWatchCollide(romPath));
  if (doCheckCollide) return CT_NOT_ORACLE(runCheckCollide(romPath));
  if (doSweepCollide) return CT_NOT_ORACLE(runSweepCollide(romPath));
  if (doSweepClamp) return CT_NOT_ORACLE(runSweepClamp(romPath));
  if (doCheckSolidAt) return CT_NOT_ORACLE(runCheckSolidAt(romPath));
  if (doCheckCommit) return CT_NOT_ORACLE(runCheckCommit(romPath));
  if (doCheckActor) return CT_NOT_ORACLE(runCheckActor(romPath));
  if (doCheckClamp) return CT_NOT_ORACLE(runCheckClamp(romPath));
  if (doTraceMove) return CT_NOT_ORACLE(runTraceMove(romPath));
  if (doCheckCtrl) return CT_NOT_ORACLE(runCheckCtrl(romPath));
  if (doSweepActor) return CT_NOT_ORACLE(runSweepActor(romPath));
  if (doSweepCb3a) return CT_NOT_ORACLE(runSweepCb3a(romPath));
  if (doSweepC98a) return CT_NOT_ORACLE(runSweepC98a(romPath));
  if (doSweepCad9) return CT_NOT_ORACLE(runSweepCad9(romPath));
  if (doSweepDrain) return CT_NOT_ORACLE(runSweepDrain(romPath));
  if (doSweepAiTarget) return CT_NOT_ORACLE(runSweepAiTarget(romPath));
  if (doSweepAiEval) return CT_NOT_ORACLE(runSweepAiEval(romPath));
  if (doSweepTechPass) return CT_NOT_ORACLE(runSweepTechPass(romPath));
  if (doSweepBand25A3) return CT_NOT_ORACLE(runSweepBand25A3(romPath));
  if (doSweepFxLineLate == 4) return CT_NOT_ORACLE(runSweepFxShape(romPath));
  if (doSweepFxLineLate == 5) return CT_NOT_ORACLE(runSweepFxQuad(romPath));
  if (doSweepFxLineLate == 6) return CT_NOT_ORACLE(runSweepFxOps(romPath));
  if (doSweepFxLineLate == 7) return CT_NOT_ORACLE(runSweepFx3d(romPath));
  if (doSweepFxLineLate == 8) return CT_NOT_ORACLE(runSweepFx80(romPath));
  if (doSweepFxLineLate == 9) return CT_NOT_ORACLE(runSweepFxMisc(romPath));
  if (doSweepFxLineLate == 3) return CT_NOT_ORACLE(runSweepBgAnim(romPath));
  if (doSweepFxLineLate == 2) return CT_NOT_ORACLE(runSweepShake(romPath));
  if (doSweepFxLineLate) return CT_NOT_ORACLE(runSweepFxLine(romPath));
  if (arenaState) return CT_NOT_ORACLE(runSweepArenaScroll(romPath, arenaState, fxcF0, fxcF1));
  if (fxcState) return CT_NOT_ORACLE(runSweepFxCompose(romPath, fxcState, fxcF0, fxcF1));
  if (seqPpuState) return CT_NOT_ORACLE(runSeqPpuCmp(romPath, seqPpuState, seqPpuFrames));
  if (seqPicState) return CT_NOT_ORACLE(runSeqPicCmp(romPath, seqPicState, seqPicFrames));
  if (gwcState) return CT_NOT_ORACLE(runGwarpCmp(romPath, gwcState, gwcFrames));
  if (rpcArgs[0]) return CT_NOT_ORACLE(runRacePicCmp(romPath, rpcArgs[0], rpcArgs[1], atoi(rpcArgs[2]), (int)strtol(rpcArgs[3], NULL, 16), atoi(rpcArgs[4])));
  if (cpuTraceState) return CT_NOT_ORACLE(runCpuTrace(romPath, cpuTraceState, cpuTraceFrames, cpuTraceOut));
  if (xlatCmpState) return CT_NOT_ORACLE(runXlatCmp(romPath, xlatCmpState, xlatCmpFrames));
  if (wipeAuditState) return CT_NOT_ORACLE(runWipeAudit(romPath, wipeAuditState, wipeAuditFrames));
  if (wipeDumpState) return CT_NOT_ORACLE(runWipeDump(romPath, wipeDumpState, wipeDumpK, wipeDumpIn, wipeDumpOut, wipeDumpMask, wipeDumpEntry, wipeDumpExit, wipeDumpMaskPc));
  if (xlatEnState) return CT_NOT_ORACLE(runXlatEntries(romPath, xlatEnState, xlatEnFrames));
  if (xlatPhState) return CT_NOT_ORACLE(runXlatPhase(romPath, xlatPhState, xlatPhPc, xlatPhExtra, xlatPhFrames));
  if (doSweepMoveClass) return CT_NOT_ORACLE(runSweepMoveClass(romPath));
  if (doSweepDeadFlag) return CT_NOT_ORACLE(runSweepDeadFlag(romPath));
  if (doSweepDeadFlagPc) return CT_NOT_ORACLE(runSweepDeadFlagPc(romPath));
  if (doSweepMulDiv) return CT_NOT_ORACLE(runSweepMulDiv(romPath));
  if (doSweepHitRoll) return CT_NOT_ORACLE(runSweepHitRoll(romPath));
  if (doSweepStatFetch) return CT_NOT_ORACLE(runSweepStatFetch(romPath));
  if (doSweepRedirect) return CT_NOT_ORACLE(runSweepRedirect(romPath));
  if (doSweepRng) return CT_NOT_ORACLE(runSweepRng(romPath));
  if (doSweepReval) return CT_NOT_ORACLE(runSweepRevalidate(romPath));
  if (doSweepDraw) return CT_NOT_ORACLE(runSweepDraw(romPath));
  if (doSweepStage2) return CT_NOT_ORACLE(runSweepStage2(romPath));
  if (doSweepLoader) return CT_NOT_ORACLE(runSweepLoader(romPath));
  if (doSweepSlot) return CT_NOT_ORACLE(runSweepSlot(romPath));
  if (doSweepScreen) return CT_NOT_ORACLE(runSweepScreen(romPath));
  if (doSweepList) return CT_NOT_ORACLE(runSweepList(romPath));
  if (doSweepInit) return CT_NOT_ORACLE(runSweepInit(romPath));
  if (doSweepVram) return CT_NOT_ORACLE(runSweepVram(romPath));
  if (doSweepAnim) return CT_NOT_ORACLE(runSweepAnim(romPath));
  if (doSweepIris) return CT_NOT_ORACLE(runSweepIris(romPath));
  if (doSweepPoly) return CT_NOT_ORACLE(runSweepPoly(romPath));
  if (doSweepOp02) return CT_NOT_ORACLE(runSweepOp02(romPath));
  if (doSweepA88d) return CT_NOT_ORACLE(runSweepA88d(romPath));
  if (doSweepTouch) return CT_NOT_ORACLE(runSweepTouch(romPath));
  if (doSweepAct == 2) return CT_NOT_ORACLE(runSweepDoorList(romPath));
  if (doSweepAct) return CT_NOT_ORACLE(runSweepAct(romPath));
  if (doSweepSolid) return CT_NOT_ORACLE(runSweepSolid(romPath));
  if (doSweepOps) return CT_NOT_ORACLE(runSweepOps(romPath));
  if (doSweepAcfd) return CT_NOT_ORACLE(runSweepAcfd(romPath));
  if (doSweepAba2) return CT_NOT_ORACLE(runSweepAba2(romPath));
  if (doSweepSnap) return CT_NOT_ORACLE(runSweepSnap(romPath));
  if (doSweepOwRegion) return CT_NOT_ORACLE(runSweepOwRegion(romPath));
  if (doSweepOwMusic) return CT_NOT_ORACLE(runSweepOwMusic(romPath));
  if (doTraceNpc) return CT_NOT_ORACLE(runTraceNpc(romPath));
  if (doWatchNpcPos) return CT_NOT_ORACLE(runWatchNpcPos(romPath));
  if (doCheckMove2) return CT_NOT_ORACLE(runPlayerMove(romPath));
  if (doPlayerFrame) return CT_NOT_ORACLE(runPlayerFrame(romPath));
  if (cgramSeq) return CT_NOT_ORACLE(runDumpCgramSeq(romPath, frames, count, cgramSeq));
  if (assetInfo) return CT_NOT_ORACLE(runAssetInfo(assetInfo));
  if (datVerify) return CT_NOT_ORACLE(runDatVerify(romPath, datVerify));
  if (datField) return CT_NOT_ORACLE(runDatField(datField, sceneIdx >= 0 ? sceneIdx : 5));
  if (fieldDat) return CT_NOT_ORACLE(runField(fieldDat, sceneIdx >= 0 ? sceneIdx : 5, sceneOut));
  if (vmDat) return CT_NOT_ORACLE(runVm(vmDat, sceneIdx, frames));
  if (vmDemoDat) return CT_NOT_ORACLE(runVmDemo(vmDemoDat, sceneIdx >= 0 ? sceneIdx : 8));
  if (hookPc >= 0) return CT_NOT_ORACLE(runHookPc(romPath, navFromState,
                                    hookPc, hookWatch, peekScript, frames > 0 ? frames : 20));
  if (vmDiffState) return CT_NOT_ORACLE(runVmDiff(romPath, vmDiffState, vmDiffDat, frames > 0 ? frames : 300, vmDiffPos));
  if (textDump) return CT_NOT_ORACLE(runTextDump(textDump));
  if (datOnly && sceneIdx >= 0) return CT_NOT_ORACLE(runSceneFromDat(datOnly, sceneIdx, aframe, full, sceneOut));
  if (sceneIdx >= 0) return CT_NOT_ORACLE(runScene(romPath, sceneIdx, aframe, full, sceneOut, assetsPath));
#ifdef CT_ORACLE_ONLY
  return CT_NOT_ORACLE(0);                    // the M0 harness and --trace below
#endif

  // --trace N: emit the executed instruction stream from reset to stdout, one
  // line per opcode "KK PPPP M X E" (program bank, pc, M flag, X flag, emu).
  // A 65816 disassembler (tools/disasm65816.py) turns this into annotated asm.
  if (traceN > 0) {
    int len = 0;
    uint8_t* rom = CtReadFile(romPath, &len);
    if (!rom) { fprintf(stderr, "cannot read ROM '%s'\n", romPath); return 2; }
    int type = -1;
    Snes* s = CtOracleCreate(rom, len, &type);
    if (!s) { fprintf(stderr, "oracle load failed\n"); free(rom); return 3; }
    if (navFromState) {                            // trace from a savestate (e.g. standing on the overworld)
      int slen2 = 0, fmt2 = 0; uint8_t* sdata2 = NULL;
      if (CtLakeStateLoadPath(navFromState, &sdata2, &slen2, &fmt2) != 0) {
        fprintf(stderr, "cannot load state '%s'\n", navFromState); return 2;
      }
      StateHandler* sh2 = sh_init(false, sdata2, slen2);
      snes_handleState(s, sh2); sh_free(sh2); free(sdata2);
      for (int sf = 0; sf < 30; sf++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
    } else if (scriptFlag) {                       // drive to Crono's room, settle, then walk (hold Right) so
      if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }                            // the player's input-driven mover runs its full path
      for (int sf = 0; sf < 180; sf++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
    }
    static const uint16_t wdirs[4] = { 0x80, 0x20, 0x40, 0x10 };   // cycle Right/Down/Left/Up so the
    for (int i = 0; i < traceN; i++) {                              // player's mover runs for every heading
      if (scriptFlag || navFromState) s->input1->currentState = wdirs[(i / 100000) % 4];
      const Cpu* c = s->cpu;
      printf("%02X %04X %04X %d %d %d\n", c->k, c->pc, c->dp, c->mf ? 1 : 0, c->xf ? 1 : 0, c->e ? 1 : 0);
      CtOracleStep(s);
    }
    CtOracleDestroy(s);
    free(rom);
    return 0;
  }

  printf("=== Chrono Trigger C - M0 harness ===\n");
  printf("ROM: %s   frames: %d\n", romPath, frames);

  int len = 0;
  uint8_t* rom = CtReadFile(romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
  printf("ROM size: %d bytes (%d KB)\n\n", len, len / 1024);

  int pass = 1;
  const char* typeNames[4] = { "(none)", "LoROM", "HiROM", "ExHiROM" };

  // [1] Oracle A loads CT; assert HiROM.
  int typeA = -1;
  Snes* A = CtOracleCreate(rom, len, &typeA);
  if (!A) { printf("FAIL: oracle failed to load ROM\n"); free(rom); return 3; }
  printf("[1] Oracle loaded: cart type %d (%s), SRAM %u bytes\n",
         typeA, (typeA >= 0 && typeA < 4) ? typeNames[typeA] : "?", (unsigned)A->cart->ramSize);
  if (typeA == 2) printf("    PASS: HiROM confirmed\n");
  else { printf("    FAIL: expected HiROM (2)\n"); pass = 0; }

  // [2] Determinism: oracle B, same ROM, compare each frame.
  Snes* B = CtOracleCreate(rom, len, NULL);
  CtSnapshot* sa = (CtSnapshot*)malloc(sizeof(CtSnapshot));
  CtSnapshot* sb = (CtSnapshot*)malloc(sizeof(CtSnapshot));
  int detDiffs = 0, firstBad = -1;
  for (int f = 0; f < frames; f++) {
    CtOracleRunFrame(A);
    CtOracleRunFrame(B);
    CtSnapshotFromOracle(A, sa);
    CtSnapshotFromOracle(B, sb);
    int d = CtVerifyEq(sa, sb, "det", 4);
    if (d && firstBad < 0) firstBad = f;
    detDiffs += d;
  }
  printf("[2] Determinism over %d frames: %d diffs", frames, detDiffs);
  if (detDiffs == 0) printf("  PASS\n");
  else { printf("  FAIL (first bad frame %d)\n", firstBad); pass = 0; }

  // [3] Boot sanity: did the game render anything?
  int vramNonZero = 0, cgramNonZero = 0;
  for (int i = 0; i < CT_VRAM_SIZE; i++) if (sa->vram[i]) { vramNonZero = 1; break; }
  for (int i = 0; i < CT_CGRAM_SIZE; i++) if (sa->cgram[i]) { cgramNonZero = 1; break; }
  printf("[3] Boot sanity: VRAM %s, CGRAM %s, oracle frame count = %u\n",
         vramNonZero ? "populated" : "EMPTY", cgramNonZero ? "populated" : "EMPTY",
         (unsigned)A->frames);
  if (vramNonZero && cgramNonZero) printf("    PASS: CT booted to a rendered screen\n");
  else printf("    WARN: graphics not populated within %d frames\n", frames);

  // [4] Negative test: corrupt one byte and confirm exactly one diff is caught.
  CtSnapshot* sc = (CtSnapshot*)malloc(sizeof(CtSnapshot));
  memcpy(sc, sa, sizeof(CtSnapshot));
  sc->ram[0x12345] ^= 0xFF;
  int neg = CtVerifyEq(sa, sc, "neg", 2);
  printf("[4] Negative test (flip WRAM 0x12345): %d diff(s) detected", neg);
  if (neg == 1) printf("  PASS\n");
  else { printf("  FAIL: comparator not detecting changes\n"); pass = 0; }

  // [5] Port copy-stub wiring: g_ram must equal the oracle's WRAM.
  CtBootRunFrame(A);
  int portMismatch = memcmp(g_ram, A->ram, CT_WRAM_SIZE) ? 1 : 0;
  printf("[5] Port copy-stub wiring: g_ram %s oracle WRAM", portMismatch ? "!=" : "==");
  if (!portMismatch) printf("  PASS\n");
  else { printf("  FAIL\n"); pass = 0; }

  if (doDump) { printf("[dump]\n"); dumpWram(A); }

  printf("\n=== M0 %s ===\n", pass ? "PASS" : "FAIL");

  free(sa); free(sb); free(sc);
  CtOracleDestroy(A); CtOracleDestroy(B);
  free(rom);
  return pass ? 0 : 1;
}
