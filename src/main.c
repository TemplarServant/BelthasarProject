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
#include "harness_serve.h"
#include "harness_assets.h"
#include "harness_dumps.h"
#include "harness_census.h"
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

// (the packed field's demo and checks, the dat / lz / sheet / asset-pack modes: harness_assets.c)

const char* DEFAULT_ROM = "Chrono_Trigger_USA_SNES.sfc";   // (harness_util.h)

// (the oracle dumps and state modes: harness_dumps.c)

// (the location load's write census (--loadcensus) and the shadow check (--shadow): harness_census.c)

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
