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
#include "harness_sweep_battle.h"
#include "harness_util.h"
#include "harness_fieldcheck.h"
#include "harness_ow.h"
#include "harness_seq.h"
#include "harness_probe.h"
#include "harness_audio.h"
#include "harness_portrun.h"
#include "main_args.h"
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

// ---- Button-script cursor, shared by every drive mode: CtBtnScript / ctBtnNext, in harness_util.h ----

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

Snes* ctLoadStateOracle(const char* romPath, const char* statePath, uint8_t** romOut);  // fwd (harness_util.h)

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

const char* DEFAULT_ROM = "Chrono_Trigger_USA_SNES.sfc";   // (harness_util.h)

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
int runLzPack(int argc, char** argv, int i) {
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
int runAnimOpLen(int argc, char** argv, int i) {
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
int runLzAssets(int argc, char** argv, int i) {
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
int runTabAssets(int argc, char** argv, int i) {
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

// (--audiotest / --songdirs / --songload, the mixer and driver fuzzers, --sndassets / --sndtiming: harness_audio.c)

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

// (--checkstage1 / --checkprio / --checkstep / --porttick / --portrun / --verifyframe: harness_portrun.c)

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
int ctFindLeadSlot(Snes* s) {
  int best = ctLeadPass(s, 0x1880, 0x20, 0x10);            // Y: Down then Up
  if (best < 0) best = ctLeadPass(s, 0x1800, 0x80, 0x40);  // X: Right then Left
  return best;   // byte offset into the actor tables, or -1
}

// Load a LakeSnes savestate into a fresh oracle. Returns NULL on failure.
// Accepts CTLS-wrapped (CRC-checked) or legacy raw handleState streams.
Snes* ctLoadStateOracle(const char* romPath, const char* statePath, uint8_t** romOut) {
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
int ctWramOff(uint32_t addr);   // fwd (PEEK_WRITEWATCH; harness_util.h)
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

// (MainArgs and its parser mainParseArgs: main_args.h / main_args.c)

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
  static MainArgs m; mainArgsInit(&m);
  { int rc = mainParseArgs(&m, argc, argv); if (rc != MAIN_ARGS_GO) return rc; }
  CtRomSetPath(m.romPath);                      // the game's own tables are read from this ROM (rom_verify.h)

  if (m.loadCostLoc >= 0) return CT_NOT_ORACLE(runLoadCost(m.romPath, m.navFromState, m.loadCostLoc));
  if (m.doPortcheck) return CT_NOT_ORACLE(runPortCheck(m.romPath));
  if (m.doBootcheck) return CT_NOT_ORACLE(runBootCheck(m.romPath));
  if (m.callRomAddr) {
    if (m.callSetup.dp == CT_CALL_KEEP && !m.navFromState) m.callSetup.dp = 0x0100;  // scheduler DP
    return CT_NOT_ORACLE(runCallRom(m.romPath, m.navFromState, m.callRomAddr, &m.callSetup, m.settleN, m.callRomWrites, m.jsonOut, m.pokeSpec));
  }
  if (m.readSpec) return CT_NOT_ORACLE(runRead(m.romPath, m.navFromState, m.readSpec, m.settleN, m.jsonOut));
  if (m.doLifeTrace) return CT_NOT_ORACLE(runLifeTrace(m.romPath, m.navFromState, m.lifeW, m.lifePc,
      m.inputScript ? m.inputScript : m.peekScript, m.frames, m.settleN));
  if (m.censusState) return CT_NOT_ORACLE(runLoadCensus(m.romPath, m.censusState,
      m.inputScript ? m.inputScript : m.peekScript, m.censusTeleS, m.censusTeleX, m.censusTeleY, m.censusTeleF,
      m.censusPre, m.censusPost, m.censusAt, m.censusAtOn, m.censusSpans, m.censusNull, m.censusOut));
  if (m.monitorAddrs) return runMonitor(m.romPath, m.navFromState, m.monitorAddrs,
      m.inputScript ? m.inputScript : m.peekScript, m.frames, m.settleN, m.diffOnly, m.writerMode, m.jsonOut);
  if (m.doFollowScene) return CT_NOT_ORACLE(runFollowScene(m.romPath, m.navFromState,
      m.inputScript ? m.inputScript : m.peekScript, m.frames, m.settleN, m.jsonOut));
  if (m.doFollowVm) return CT_NOT_ORACLE(runFollowVm(m.romPath, m.navFromState, m.followObj,
      m.inputScript ? m.inputScript : m.peekScript, m.frames, m.settleN, m.jsonOut));
  if (m.doFollowTest) return CT_NOT_ORACLE(runFollowTest(m.romPath, m.navFromState, m.vmDiffDat, m.inputScript));
  if (m.teleOn) return CT_NOT_ORACLE(runTeleport(m.romPath, m.navFromState, m.teleScene, m.teleX, m.teleY, m.teleFace,
      m.teleMethod, m.frames, m.sceneOut));
  if (m.lzOffset >= 0) return CT_NOT_ORACLE(runLzTest(m.romPath, m.lzOffset));
  if (m.doSheetCheck) return CT_NOT_ORACLE(runSheetCheck(m.romPath));
  if (m.songLoadSpec) return CT_NOT_ORACLE(runSongLoad(m.romPath, m.songLoadSpec, m.navFromState));
  if (m.doSongDirs) return CT_NOT_ORACLE(runSongDirs(m.romPath, m.navFromState));
  if (m.doAudioTest) return CT_NOT_ORACLE(runAudioTest(m.romPath, m.framesSet ? m.frames : 25));
  if (m.doAram) return CT_NOT_ORACLE(runAramDump(m.romPath, m.navFromState, m.frames, m.sceneOut, m.aramAt));
  if (m.cgramOut) return CT_NOT_ORACLE(runDumpCgram(m.romPath, m.frames, m.cgramOut));
  if (m.fbOut) return runDumpFb(m.romPath, m.frames, m.scriptFlag, m.fbOut);
  if (m.vramOut) return CT_NOT_ORACLE(runDumpVram(m.romPath, m.frames, m.vramOut));
  if (m.serveState) return runServe(m.romPath, m.serveState);
  if (m.peekState) return runPeek(m.romPath, m.peekState, m.frames, m.peekBtn, m.peekFrames2, m.peekBtn2, m.peekScript, m.peekOut);
  if (m.owWatchState) return CT_NOT_ORACLE(runOwWatch(m.romPath, m.owWatchState));
  if (m.textWatchState) return CT_NOT_ORACLE(runTextWatch(m.romPath, m.textWatchState));
  if (m.owCamState) return CT_NOT_ORACLE(runCheckOwCam(m.romPath, m.owCamState));
  if (m.owMoveState) return CT_NOT_ORACLE(runCheckOwMove(m.romPath, m.owMoveState));
  if (m.owStreamState) return CT_NOT_ORACLE(runOwStreamWatch(m.romPath, m.owStreamState));
  if (m.owCkStreamState) return CT_NOT_ORACLE(runCheckOwStream(m.romPath, m.owCkStreamState));
  if (m.owEntryState) return CT_NOT_ORACLE(runCheckOwEntry(m.romPath, m.owEntryState));
  if (m.owReturnState) return CT_NOT_ORACLE(runCheckOwReturn(m.romPath, m.owReturnState));
  if (m.fieldCamState) return CT_NOT_ORACLE(runCheckFieldCam(m.romPath, m.fieldCamState));
  if (m.owForceState) return CT_NOT_ORACLE(runOwForce(m.romPath, m.owForceState, m.owForceWorld, m.owForceOut));
  if (m.owSprState) return CT_NOT_ORACLE(runOwSprite(m.romPath, m.owSprState, m.owSprOut));
  if (m.owBirdState) return CT_NOT_ORACLE(runOwBirds(m.romPath, m.owBirdState, m.owBirdOut));
  if (m.owBalloonState) return CT_NOT_ORACLE(runOwBalloons(m.romPath, m.owBalloonState, m.owBalloonOut));
  if (m.owBoatState) return CT_NOT_ORACLE(runOwBoat(m.romPath, m.owBoatState, m.owBoatOut));
  if (m.owObjState) return CT_NOT_ORACLE(runCheckOwObj(m.romPath, m.owObjState));
  if (m.owSpawnState) return CT_NOT_ORACLE(runOwSpawnWatch(m.romPath, m.owSpawnState));
  if (m.owTrackState) return CT_NOT_ORACLE(runOwBirdTrack(m.romPath, m.owTrackState));
  if (m.ppuRegsState) return CT_NOT_ORACLE(runPpuRegs(m.romPath, m.ppuRegsState, m.peekScript));
  if (m.hdmaState) return runHdmaProbe(m.romPath, m.hdmaState, m.peekScript);
  if (m.owProbeState) return CT_NOT_ORACLE(runOwProbe(m.romPath, m.owProbeState, m.owProbePrefix));
  if (m.saveStateOut) return CT_NOT_ORACLE(runSaveState(m.romPath, m.frames, m.mashFlag, m.saveStateOut));
  if (m.loadStateIn) return CT_NOT_ORACLE(runLoadState(m.romPath, m.loadStateIn, m.flagsOut));
  if (m.stairState) return CT_NOT_ORACLE(runStairTest(m.romPath, m.stairState));
  if (m.flagsOut) return CT_NOT_ORACLE(runDumpFlags(m.romPath, m.frames, m.flagsOut));
  if (m.playFlagsOut) return CT_NOT_ORACLE(runPlayFlags(m.romPath, m.frames, m.playFlagsOut));
  if (m.oamOut) return CT_NOT_ORACLE(runDumpOam(m.romPath, m.frames, m.mashFlag, m.scriptFlag, m.oamOut));
  if (m.doFindOam) return CT_NOT_ORACLE(runFindOam(m.romPath, m.frames, m.mashFlag, m.scriptFlag, m.watchAddr, m.watchLen));
  if (m.doCheckS1) return CT_NOT_ORACLE(runCheckStage1(m.romPath));
  if (m.doCheckOAM) return CT_NOT_ORACLE(runCheckOAM(m.romPath));
  if (m.doCheckSort) return CT_NOT_ORACLE(runCheckSort(m.romPath));
  if (m.doCheckXform) return CT_NOT_ORACLE(runCheckXform(m.romPath));
  if (m.doMoveTest) return CT_NOT_ORACLE(runMoveTest(m.romPath));
  if (m.doCheckDecode) return CT_NOT_ORACLE(runCheckDecode(m.romPath));
  if (m.doCheckMove) return CT_NOT_ORACLE(runCheckMove(m.romPath));
  if (m.doCheckVel) return CT_NOT_ORACLE(runCheckVel(m.romPath));
  if (m.doCheckDir) return CT_NOT_ORACLE(runCheckDir(m.romPath));
  if (m.doCheckPrio) return CT_NOT_ORACLE(runCheckPrio(m.romPath));
  if (m.doVerifyFrame) return CT_NOT_ORACLE(runVerifyFrame(m.romPath));
  if (m.doCheckStep) return CT_NOT_ORACLE(runCheckStep(m.romPath));
  if (m.doPortTick) return CT_NOT_ORACLE(runPortTick(m.romPath));
  if (m.doPortRun) return CT_NOT_ORACLE(runPortRun(m.romPath));
  if (m.doCheckJoy) return CT_NOT_ORACLE(runCheckJoy(m.romPath));
  if (m.doFindPlayer) return CT_NOT_ORACLE(runFindPlayer(m.romPath));
  if (m.doWatchWrite) return CT_NOT_ORACLE(runWatchWrite(m.romPath));
  if (m.doWatchCollide) return CT_NOT_ORACLE(runWatchCollide(m.romPath));
  if (m.doCheckCollide) return CT_NOT_ORACLE(runCheckCollide(m.romPath));
  if (m.doSweepCollide) return CT_NOT_ORACLE(runSweepCollide(m.romPath));
  if (m.doSweepClamp) return CT_NOT_ORACLE(runSweepClamp(m.romPath));
  if (m.doCheckSolidAt) return CT_NOT_ORACLE(runCheckSolidAt(m.romPath));
  if (m.doCheckCommit) return CT_NOT_ORACLE(runCheckCommit(m.romPath));
  if (m.doCheckActor) return CT_NOT_ORACLE(runCheckActor(m.romPath));
  if (m.doCheckClamp) return CT_NOT_ORACLE(runCheckClamp(m.romPath));
  if (m.doTraceMove) return CT_NOT_ORACLE(runTraceMove(m.romPath));
  if (m.doCheckCtrl) return CT_NOT_ORACLE(runCheckCtrl(m.romPath));
  if (m.doSweepActor) return CT_NOT_ORACLE(runSweepActor(m.romPath));
  if (m.doSweepCb3a) return CT_NOT_ORACLE(runSweepCb3a(m.romPath));
  if (m.doSweepC98a) return CT_NOT_ORACLE(runSweepC98a(m.romPath));
  if (m.doSweepCad9) return CT_NOT_ORACLE(runSweepCad9(m.romPath));
  if (m.doSweepDrain) return CT_NOT_ORACLE(runSweepDrain(m.romPath));
  if (m.doSweepAiTarget) return CT_NOT_ORACLE(runSweepAiTarget(m.romPath));
  if (m.doSweepAiEval) return CT_NOT_ORACLE(runSweepAiEval(m.romPath));
  if (m.doSweepTechPass) return CT_NOT_ORACLE(runSweepTechPass(m.romPath));
  if (m.doSweepBand25A3) return CT_NOT_ORACLE(runSweepBand25A3(m.romPath));
  if (m.doSweepFxLineLate == 4) return CT_NOT_ORACLE(runSweepFxShape(m.romPath));
  if (m.doSweepFxLineLate == 5) return CT_NOT_ORACLE(runSweepFxQuad(m.romPath));
  if (m.doSweepFxLineLate == 6) return CT_NOT_ORACLE(runSweepFxOps(m.romPath));
  if (m.doSweepFxLineLate == 7) return CT_NOT_ORACLE(runSweepFx3d(m.romPath));
  if (m.doSweepFxLineLate == 8) return CT_NOT_ORACLE(runSweepFx80(m.romPath));
  if (m.doSweepFxLineLate == 9) return CT_NOT_ORACLE(runSweepFxMisc(m.romPath));
  if (m.doSweepFxLineLate == 3) return CT_NOT_ORACLE(runSweepBgAnim(m.romPath));
  if (m.doSweepFxLineLate == 2) return CT_NOT_ORACLE(runSweepShake(m.romPath));
  if (m.doSweepFxLineLate) return CT_NOT_ORACLE(runSweepFxLine(m.romPath));
  if (m.arenaState) return CT_NOT_ORACLE(runSweepArenaScroll(m.romPath, m.arenaState, m.fxcF0, m.fxcF1));
  if (m.fxcState) return CT_NOT_ORACLE(runSweepFxCompose(m.romPath, m.fxcState, m.fxcF0, m.fxcF1));
  if (m.seqPpuState) return CT_NOT_ORACLE(runSeqPpuCmp(m.romPath, m.seqPpuState, m.seqPpuFrames));
  if (m.seqPicState) return CT_NOT_ORACLE(runSeqPicCmp(m.romPath, m.seqPicState, m.seqPicFrames));
  if (m.gwcState) return CT_NOT_ORACLE(runGwarpCmp(m.romPath, m.gwcState, m.gwcFrames));
  if (m.rpcArgs[0]) return CT_NOT_ORACLE(runRacePicCmp(m.romPath, m.rpcArgs[0], m.rpcArgs[1], atoi(m.rpcArgs[2]), (int)strtol(m.rpcArgs[3], NULL, 16), atoi(m.rpcArgs[4])));
  if (m.cpuTraceState) return CT_NOT_ORACLE(runCpuTrace(m.romPath, m.cpuTraceState, m.cpuTraceFrames, m.cpuTraceOut));
  if (m.xlatCmpState) return CT_NOT_ORACLE(runXlatCmp(m.romPath, m.xlatCmpState, m.xlatCmpFrames));
  if (m.wipeAuditState) return CT_NOT_ORACLE(runWipeAudit(m.romPath, m.wipeAuditState, m.wipeAuditFrames));
  if (m.wipeDumpState) return CT_NOT_ORACLE(runWipeDump(m.romPath, m.wipeDumpState, m.wipeDumpK, m.wipeDumpIn, m.wipeDumpOut, m.wipeDumpMask, m.wipeDumpEntry, m.wipeDumpExit, m.wipeDumpMaskPc));
  if (m.xlatEnState) return CT_NOT_ORACLE(runXlatEntries(m.romPath, m.xlatEnState, m.xlatEnFrames));
  if (m.xlatPhState) return CT_NOT_ORACLE(runXlatPhase(m.romPath, m.xlatPhState, m.xlatPhPc, m.xlatPhExtra, m.xlatPhFrames));
  if (m.doSweepMoveClass) return CT_NOT_ORACLE(runSweepMoveClass(m.romPath));
  if (m.doSweepDeadFlag) return CT_NOT_ORACLE(runSweepDeadFlag(m.romPath));
  if (m.doSweepDeadFlagPc) return CT_NOT_ORACLE(runSweepDeadFlagPc(m.romPath));
  if (m.doSweepMulDiv) return CT_NOT_ORACLE(runSweepMulDiv(m.romPath));
  if (m.doSweepHitRoll) return CT_NOT_ORACLE(runSweepHitRoll(m.romPath));
  if (m.doSweepStatFetch) return CT_NOT_ORACLE(runSweepStatFetch(m.romPath));
  if (m.doSweepRedirect) return CT_NOT_ORACLE(runSweepRedirect(m.romPath));
  if (m.doSweepRng) return CT_NOT_ORACLE(runSweepRng(m.romPath));
  if (m.doSweepReval) return CT_NOT_ORACLE(runSweepRevalidate(m.romPath));
  if (m.doSweepDraw) return CT_NOT_ORACLE(runSweepDraw(m.romPath));
  if (m.doSweepStage2) return CT_NOT_ORACLE(runSweepStage2(m.romPath));
  if (m.doSweepLoader) return CT_NOT_ORACLE(runSweepLoader(m.romPath));
  if (m.doSweepSlot) return CT_NOT_ORACLE(runSweepSlot(m.romPath));
  if (m.doSweepScreen) return CT_NOT_ORACLE(runSweepScreen(m.romPath));
  if (m.doSweepList) return CT_NOT_ORACLE(runSweepList(m.romPath));
  if (m.doSweepInit) return CT_NOT_ORACLE(runSweepInit(m.romPath));
  if (m.doSweepVram) return CT_NOT_ORACLE(runSweepVram(m.romPath));
  if (m.doSweepAnim) return CT_NOT_ORACLE(runSweepAnim(m.romPath));
  if (m.doSweepIris) return CT_NOT_ORACLE(runSweepIris(m.romPath));
  if (m.doSweepPoly) return CT_NOT_ORACLE(runSweepPoly(m.romPath));
  if (m.doSweepOp02) return CT_NOT_ORACLE(runSweepOp02(m.romPath));
  if (m.doSweepA88d) return CT_NOT_ORACLE(runSweepA88d(m.romPath));
  if (m.doSweepTouch) return CT_NOT_ORACLE(runSweepTouch(m.romPath));
  if (m.doSweepAct == 2) return CT_NOT_ORACLE(runSweepDoorList(m.romPath));
  if (m.doSweepAct) return CT_NOT_ORACLE(runSweepAct(m.romPath));
  if (m.doSweepSolid) return CT_NOT_ORACLE(runSweepSolid(m.romPath));
  if (m.doSweepOps) return CT_NOT_ORACLE(runSweepOps(m.romPath));
  if (m.doSweepAcfd) return CT_NOT_ORACLE(runSweepAcfd(m.romPath));
  if (m.doSweepAba2) return CT_NOT_ORACLE(runSweepAba2(m.romPath));
  if (m.doSweepSnap) return CT_NOT_ORACLE(runSweepSnap(m.romPath));
  if (m.doSweepOwRegion) return CT_NOT_ORACLE(runSweepOwRegion(m.romPath));
  if (m.doSweepOwMusic) return CT_NOT_ORACLE(runSweepOwMusic(m.romPath));
  if (m.doTraceNpc) return CT_NOT_ORACLE(runTraceNpc(m.romPath));
  if (m.doWatchNpcPos) return CT_NOT_ORACLE(runWatchNpcPos(m.romPath));
  if (m.doCheckMove2) return CT_NOT_ORACLE(runPlayerMove(m.romPath));
  if (m.doPlayerFrame) return CT_NOT_ORACLE(runPlayerFrame(m.romPath));
  if (m.cgramSeq) return CT_NOT_ORACLE(runDumpCgramSeq(m.romPath, m.frames, m.count, m.cgramSeq));
  if (m.assetInfo) return CT_NOT_ORACLE(runAssetInfo(m.assetInfo));
  if (m.datVerify) return CT_NOT_ORACLE(runDatVerify(m.romPath, m.datVerify));
  if (m.datField) return CT_NOT_ORACLE(runDatField(m.datField, m.sceneIdx >= 0 ? m.sceneIdx : 5));
  if (m.fieldDat) return CT_NOT_ORACLE(runField(m.fieldDat, m.sceneIdx >= 0 ? m.sceneIdx : 5, m.sceneOut));
  if (m.vmDat) return CT_NOT_ORACLE(runVm(m.vmDat, m.sceneIdx, m.frames));
  if (m.vmDemoDat) return CT_NOT_ORACLE(runVmDemo(m.vmDemoDat, m.sceneIdx >= 0 ? m.sceneIdx : 8));
  if (m.hookPc >= 0) return CT_NOT_ORACLE(runHookPc(m.romPath, m.navFromState,
                                    m.hookPc, m.hookWatch, m.peekScript, m.frames > 0 ? m.frames : 20));
  if (m.vmDiffState) return CT_NOT_ORACLE(runVmDiff(m.romPath, m.vmDiffState, m.vmDiffDat, m.frames > 0 ? m.frames : 300, m.vmDiffPos));
  if (m.textDump) return CT_NOT_ORACLE(runTextDump(m.textDump));
  if (m.datOnly && m.sceneIdx >= 0) return CT_NOT_ORACLE(runSceneFromDat(m.datOnly, m.sceneIdx, m.aframe, m.full, m.sceneOut));
  if (m.sceneIdx >= 0) return CT_NOT_ORACLE(runScene(m.romPath, m.sceneIdx, m.aframe, m.full, m.sceneOut, m.assetsPath));
#ifdef CT_ORACLE_ONLY
  return CT_NOT_ORACLE(0);                    // the M0 harness and --trace below
#endif

  // --trace N: emit the executed instruction stream from reset to stdout, one
  // line per opcode "KK PPPP M X E" (program bank, pc, M flag, X flag, emu).
  // A 65816 disassembler (tools/disasm65816.py) turns this into annotated asm.
  if (m.traceN > 0) {
    int len = 0;
    uint8_t* rom = CtReadFile(m.romPath, &len);
    if (!rom) { fprintf(stderr, "cannot read ROM '%s'\n", m.romPath); return 2; }
    int type = -1;
    Snes* s = CtOracleCreate(rom, len, &type);
    if (!s) { fprintf(stderr, "oracle load failed\n"); free(rom); return 3; }
    if (m.navFromState) {                            // trace from a savestate (e.g. standing on the overworld)
      int slen2 = 0, fmt2 = 0; uint8_t* sdata2 = NULL;
      if (CtLakeStateLoadPath(m.navFromState, &sdata2, &slen2, &fmt2) != 0) {
        fprintf(stderr, "cannot load state '%s'\n", m.navFromState); return 2;
      }
      StateHandler* sh2 = sh_init(false, sdata2, slen2);
      snes_handleState(s, sh2); sh_free(sh2); free(sdata2);
      for (int sf = 0; sf < 30; sf++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
    } else if (m.scriptFlag) {                       // drive to Crono's room, settle, then walk (hold Right) so
      if (HarnessDriveScript(s) != 0) { CtOracleDestroy(s); free(rom); return 4; }                            // the player's input-driven mover runs its full path
      for (int sf = 0; sf < 180; sf++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
    }
    static const uint16_t wdirs[4] = { 0x80, 0x20, 0x40, 0x10 };   // cycle Right/Down/Left/Up so the
    for (int i = 0; i < m.traceN; i++) {                              // player's mover runs for every heading
      if (m.scriptFlag || m.navFromState) s->input1->currentState = wdirs[(i / 100000) % 4];
      const Cpu* c = s->cpu;
      printf("%02X %04X %04X %d %d %d\n", c->k, c->pc, c->dp, c->mf ? 1 : 0, c->xf ? 1 : 0, c->e ? 1 : 0);
      CtOracleStep(s);
    }
    CtOracleDestroy(s);
    free(rom);
    return 0;
  }

  printf("=== Chrono Trigger C - M0 harness ===\n");
  printf("ROM: %s   frames: %d\n", m.romPath, m.frames);

  int len = 0;
  uint8_t* rom = CtReadFile(m.romPath, &len);
  if (!rom) { printf("FAIL: cannot read ROM '%s'\n", m.romPath); return 2; }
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
  for (int f = 0; f < m.frames; f++) {
    CtOracleRunFrame(A);
    CtOracleRunFrame(B);
    CtSnapshotFromOracle(A, sa);
    CtSnapshotFromOracle(B, sb);
    int d = CtVerifyEq(sa, sb, "det", 4);
    if (d && firstBad < 0) firstBad = f;
    detDiffs += d;
  }
  printf("[2] Determinism over %d frames: %d diffs", m.frames, detDiffs);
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
  else printf("    WARN: graphics not populated within %d frames\n", m.frames);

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

  if (m.doDump) { printf("[dump]\n"); dumpWram(A); }

  printf("\n=== M0 %s ===\n", pass ? "PASS" : "FAIL");

  free(sa); free(sb); free(sc);
  CtOracleDestroy(A); CtOracleDestroy(B);
  free(rom);
  return pass ? 0 : 1;
}
