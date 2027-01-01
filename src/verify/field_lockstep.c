// The lockstep oracle inside Belthasar (field_lock.h).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "ct_vm.h"
#include "field_vm.h"
#include "battle.h"
#include "audio.h"
#include "field_host.h"
#include "field_collide.h"
#include "touchpad.h"
#include "ct_cpu_infra.h"
#include "ct_lake_state.h"
#include "field_lock.h"
#include "field_main.h"
#include "snes.h"
#include "statehandler.h"
#include "world.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "world_ram.h"

// ---- CT_FIELDLOCK: the oracle, running inside Belthasar ----
// The oracle (the LakeSnes core) and the engine in one binary, grading the WRAM --vmdiff cannot see (the battle staging
// $019D/$01A3, the battle boot $AEC6, the host's own stores) with --vmdiff's write mask (ct_vm.h) union a per-frame
// shadow diff. The lead is synced at the ROM's phase: the VM reads $1801 as of the end of the previous frame (C0/881E
// -> C0/5A46 -> C0/A810's commit, writer C0:AB28), so the previous frame's is injected. disasm/notes/field_tick.md.
static Snes* g_lockOracle = NULL;         // the oracle running beside the port (NULL: no CT_FIELDLOCK)
static uint8_t* g_lockRom = NULL;
static int g_lockPrevX = -1, g_lockPrevY = -1;   // the lead's previous-frame place, injected at the ROM's phase
extern int g_ctLogicalHoldApu;             // snes/snes.c: the APU through a logical-frame hold
static int      g_lockFirstF = -1, g_lockDiffs = 0;

void fieldLockInit(const char* statePath) {
  // A player runs one frame of SPC per displayed frame, so a stage's holds do not run the APU (snes.c).
  // CT_XLAT_HOLDAPU=1 keeps the oracle's way.
  g_ctLogicalHoldApu = getenv("CT_XLAT_HOLDAPU") ? 1 : 0;
  long rl = 0; const uint8_t* rb = CtBattleDumpRom(&rl);  // the dump (the oracle runs the ROM's code), even with no ROM-free one
  if (!rb || rl <= 0) { fprintf(stderr, "[fieldlock] no ROM image -- disabled\n"); return; }
  g_lockRom = (uint8_t*)malloc((size_t)rl);
  if (!g_lockRom) return;
  memcpy(g_lockRom, rb, (size_t)rl);
  uint8_t* sdata = NULL; int slen = 0, fmt = 0;
  if (CtLakeStateLoadPath(statePath, &sdata, &slen, &fmt) != 0) {
    fprintf(stderr, "[fieldlock] cannot load '%s' -- disabled\n", statePath);
    free(g_lockRom); g_lockRom = NULL; return;
  }
  g_lockOracle = CtOracleCreate(g_lockRom, (int)rl, NULL);
  if (!g_lockOracle) { fprintf(stderr, "[fieldlock] oracle init failed\n"); free(sdata); return; }
  StateHandler* sh = sh_init(false, sdata, slen);
  snes_handleState(g_lockOracle, sh);
  sh_free(sh); free(sdata);
  CtVmWmaskEnable(1);
  CtVmWmaskResetW(fieldWram(), g_lockOracle->ram);
  fprintf(stderr, "[fieldlock] oracle up from %s\n", statePath);
}
// CT_AUDIO_SEEDSTATE=<lake .state>: the SPC half of the lockstep alone -- a harness whose image is a state's WRAM hands
// the port that state's own SPC, DSP and ARAM, loaded into a scratch oracle (its ->apu). CT_SEED_VRAM=<a cartridge's
// .vram, 64 KB, or the oracle state (CTLS)>: the seed's VRAM into the field's VRAM image, which the
// sprites' tiles come from; a state's VRAM is its payload's 0x10000 bytes at 131537. No word is marked known (g_ringKnown).
// --loadwram and --battletest call it. disasm/notes/oam.md.
int fieldSeedVramFromEnv(const char* tag) {
  const char* vp = getenv("CT_SEED_VRAM");
  FILE* vf = vp && *vp ? fopen(vp, "rb") : NULL;
  if (!vf) { fieldCharsKnown(0); return 0; }      // (a WRAM seed alone: the image is not the cartridge's)
  static uint8_t vb[0x10000];
  size_t n = fread(vb, 1, sizeof vb, vf); fclose(vf);
  if (n >= 4 && !memcmp(vb, "CTLS", 4)) {
    uint8_t* pl = NULL; int pn = 0; n = 0;
    if (CtLakeStateLoadPath(vp, &pl, &pn, NULL) == 0 && pn >= 131537 + 0x10000) { memcpy(vb, pl + 131537, 0x10000); n = 0x10000; }
    free(pl);
  }
  for (size_t k = 0; k + 1 < n; k += 2) g_fieldVram[k / 2] = (uint16_t)(vb[k] | (vb[k + 1] << 8));
  fieldCharsKnown(n >= 0x4000); if (n < 0xC000) fieldLowKnown(0x5000, 0x1000, 0);   // (the cartridge's words: both character ranges known)
  // CT_SEED_VRAM_KNOWN=1: ...and its three tilemaps ($6000-$77FF) are known word by word, and the seed's own build of
  // them from the map (fieldSeedVramTilemaps) is left out -- the words a fight's line scroll brings in from the hidden
  // columns are then the console's (tools/battle_ab.py vram=True; battle_dual_triple_techs.md, "the picture's edge").
  g_seedVramKnown = n >= 0x10000 && getenv("CT_SEED_VRAM_KNOWN") && atoi(getenv("CT_SEED_VRAM_KNOWN"));
  if (g_seedVramKnown) memset(g_ringKnown, 1, sizeof g_ringKnown);
  fprintf(stderr, "[%s] VRAM seeded from %s (%u bytes)\n", tag, vp, (unsigned)n);
  return n >= 0x2000;
}

static Snes* seedStateLoad(const char* statePath) {
  long rl = 0; const uint8_t* rb = CtBattleDumpRom(&rl);   // the dump: the state's SPC runs the ROM's driver
  if (!rb || rl <= 0) { fprintf(stderr, "[seedstate] no ROM image -- ignored\n"); return NULL; }
  uint8_t* rom = (uint8_t*)malloc((size_t)rl);            // the oracle keeps its ROM: this copy lives with it
  if (!rom) return NULL;
  memcpy(rom, rb, (size_t)rl);
  uint8_t* sdata = NULL; int slen = 0, fmt = 0;
  if (CtLakeStateLoadPath(statePath, &sdata, &slen, &fmt) != 0) {
    fprintf(stderr, "[seedstate] cannot load '%s' -- ignored\n", statePath); free(rom); return NULL;
  }
  Snes* s = CtOracleCreate(rom, (int)rl, NULL);
  if (!s) { fprintf(stderr, "[seedstate] oracle init failed -- ignored\n"); free(sdata); free(rom); return NULL; }
  StateHandler* sh = sh_init(false, sdata, slen);
  snes_handleState(s, sh);
  sh_free(sh); free(sdata);
  fprintf(stderr, "[seedstate] the SPC from %s\n", statePath);
  return s;
}
static int g_lockHopF = -1;       // the frame the run crossed field -> overworld (-1 = never)
static int g_lockOwFrames = 0;    // frames graded on the overworld

// One oracle frame per engine frame, the CT_PROJECT comparisons and the per-projection verdict, reached from both
// the field and the overworld paths. Neither needs a scene: the projections read the host's single $7E image (one
// CtWram for the whole process; worldInit takes the same one). The lead sync and the camera-cell injection are
// field-only and stay at their call site.
// Phase: the oracle runs its whole frame before ours, so a quantity the ROM commits late in the frame (`loc`, for
// one) reads one frame ahead on the oracle side. That is a property of the comparison, not of the engine.
static void fieldLockFrame(uint16_t ob, int frameNo, int tframes, int inWorld, int owPx, int owPy) {
  if (!g_lockOracle) return;
  g_lockOracle->input1->currentState = ob;
  CtOracleRunFrame(g_lockOracle);
  if (inWorld) { if (g_lockHopF < 0) g_lockHopF = frameNo; g_lockOwFrames++; }

  static int pinit = 0; static unsigned pmask = 0; static int pseen[7]; static int pdiv = 0;
  static int pat[7] = { -1, -1, -1, -1, -1, -1, -1 };    // the frame each projection first diverged
  static int pow[7] = { 0, 0, 0, 0, 0, 0, 0 };          // ...and whether that was on the overworld
  static int plast[7] = { -1, -1, -1, -1, -1, -1, -1 };  // the last frame it disagreed (see RECONVERGED)
  static int pn = 1;                             // how many samples of each divergence to print
  if (!pinit) {
    pinit = 1; const char* e = getenv("CT_PROJECT");
    // CT_PROJECT_N=<k>: print the first k samples of each divergence. One sample cannot tell a defect from the
    // phase offset above: a quantity that disagrees at fN and agrees again at fN+1 is the seam, one that stays
    // apart is a real divergence.
    { const char* k = getenv("CT_PROJECT_N"); if (k && *k) { pn = atoi(k); if (pn < 1) pn = 1; } }
    if (e && *e) {
      if (strstr(e, "all")) pmask = 0x7F;
      else { if (strstr(e, "mail")) pmask |= 1; if (strstr(e, "song")) pmask |= 2;
             if (strstr(e, "tilemap")) pmask |= 4; if (strstr(e, "loc")) pmask |= 8;
             if (strstr(e, "pos")) pmask |= 16; if (strstr(e, "box")) pmask |= 32; if (strstr(e, "pad")) pmask |= 64; }
      fprintf(stderr, "project: watching%s%s%s%s%s%s%s (ours vs oracle, per frame)\n",
              (pmask & 1) ? " mail" : "", (pmask & 2) ? " song" : "",
              (pmask & 4) ? " tilemap" : "", (pmask & 8) ? " loc" : "", (pmask & 16) ? " pos" : "",
              (pmask & 32) ? " box" : "", (pmask & 64) ? " pad" : "");
    }
  }
  if (!pmask) return;
  const uint8_t* o = g_lockOracle->ram;            // the oracle's $7E
  uint8_t* m = CtWramSys(fieldWram());             // ours -- the SAME image on both sides of the hop
  if (!m) return;
  // Records every frame the quantity disagrees (plast) and prints the first pn of them; the verdict uses plast to
  // tell a transition that heals from one that does not (the RECONVERGED arm below).
  #define PDIV(bit, idx, fmt, ...) do { if (pmask & (bit)) {                                     \
        plast[idx] = frameNo;                                                                    \
        if (!pseen[idx]) { pat[idx] = frameNo; pow[idx] = inWorld; pdiv++; }                     \
        if (pseen[idx] < pn) { pseen[idx]++;                                                     \
          fprintf(stderr, "project: f%d DIVERGE %s" fmt "\n", frameNo,                           \
                  inWorld ? "[ow] " : "", __VA_ARGS__); } } } while (0)
  if ((pmask & 1) && memcmp(m + 0x1E00, o + 0x1E00, 4))
    PDIV(1, 0, "mail ours=%02X %02X %02X %02X oracle=%02X %02X %02X %02X",
         m[BR_SOUND_CMD], m[BR_SOUND_CMD + 1], m[BR_SOUND_CMD + 2], m[BR_SOUND_CMD + 3], o[BR_SOUND_CMD], o[BR_SOUND_CMD + 1], o[BR_SOUND_CMD + 2], o[BR_SOUND_CMD + 3]);
  if ((pmask & 2) && (m[MR_WORLD_SONG_PLAYING] != o[MR_WORLD_SONG_PLAYING] || m[MR_FIELD_SONG_ID] != o[MR_FIELD_SONG_ID]))
    PDIV(2, 1, "song ours $02AE=%02X $29AE=%02X oracle $02AE=%02X $29AE=%02X",
         m[MR_WORLD_SONG_PLAYING], m[MR_FIELD_SONG_ID], o[MR_WORLD_SONG_PLAYING], o[MR_FIELD_SONG_ID]);
  if (pmask & 4) { uint32_t a = ctFnv32(m + 0x5800, 0x1800), b = ctFnv32(o + 0x5800, 0x1800);
    if (a != b) PDIV(4, 2, "tilemap $5800..6FFF ours fnv=%08X oracle fnv=%08X", a, b); }
  if ((pmask & 8) && (m[MR_FIELD_LOCATION] != o[MR_FIELD_LOCATION] || m[MR_FIELD_LOCATION + 1] != o[MR_FIELD_LOCATION + 1]))
    PDIV(8, 3, "loc ours=%02X%02X oracle=%02X%02X", m[MR_FIELD_LOCATION + 1], m[MR_FIELD_LOCATION], o[MR_FIELD_LOCATION + 1], o[MR_FIELD_LOCATION]);
  // box: the textbox machine C0/1F87 -- $0129 its state (1-5 open ramp, 6 typewriter, 7 waiting, 0D close ramp),
  // $0126 the window, $0134 the accepted-press latch (FFFF = a press spent, C0/1AB4-1ABD), $0131 the line cursor
  // (which of the window's four lines is typing). It grades our press handling and the page layout; the vmdiff
  // mirrors the oracle's own accept instead.
  if ((pmask & 32) && (m[MR_FIELD_TEXTBOX_STATE] != o[MR_FIELD_TEXTBOX_STATE] || m[MR_FIELD_TEXTBOX_SIDE] != o[MR_FIELD_TEXTBOX_SIDE] || m[FR_TEXTBOX_WAIT] != o[FR_TEXTBOX_WAIT] || m[FR_TEXTBOX_WAIT + 1] != o[FR_TEXTBOX_WAIT + 1]
                       || m[FR_TEXTBOX_LINE] != o[FR_TEXTBOX_LINE]))
    PDIV(32, 5, "box ours $0129=%02X $0126=%02X $0134=%02X%02X $0131=%02X oracle $0129=%02X $0126=%02X $0134=%02X%02X $0131=%02X",
         m[MR_FIELD_TEXTBOX_STATE], m[MR_FIELD_TEXTBOX_SIDE], m[FR_TEXTBOX_WAIT + 1], m[FR_TEXTBOX_WAIT], m[FR_TEXTBOX_LINE], o[MR_FIELD_TEXTBOX_STATE], o[MR_FIELD_TEXTBOX_SIDE], o[FR_TEXTBOX_WAIT + 1], o[FR_TEXTBOX_WAIT], o[FR_TEXTBOX_LINE]);
  // pad: the NMI's pad latch $00F0-$00FF (C2/84D2), fieldPadNmi's bytes, read by field ops 0x2D/0x34-0x39, C0/0097
  // and overworld op 0x23. Both machines get the same controller word, so this grades the phase as well as the decode.
  if ((pmask & 64) && memcmp(m + 0x00F0, o + 0x00F0, 16))
    PDIV(64, 6, "pad ours $F0..FF=%02X%02X %02X%02X %02X%02X %02X%02X %02X%02X %02X%02X %02X%02X %02X%02X oracle=%02X%02X %02X%02X %02X%02X %02X%02X %02X%02X %02X%02X %02X%02X %02X%02X",
         m[0xF0], m[0xF1], m[0xF2], m[0xF3], m[0xF4], m[0xF5], m[0xF6], m[0xF7], m[0xF8], m[0xF9], m[0xFA], m[0xFB], m[0xFC], m[0xFD], m[0xFE], m[0xFF],
         o[0xF0], o[0xF1], o[0xF2], o[0xF3], o[0xF4], o[0xF5], o[0xF6], o[0xF7], o[0xF8], o[0xF9], o[0xFA], o[0xFB], o[0xFC], o[0xFD], o[0xFE], o[0xFF]);
  // pos: the overworld player. $0D84/$0D88 is the lead world position (C2/3404's block, B+$14/$18). Ours is the port's $0283/$0285. Overworld only (owPx < 0 on the field); the only projection that sees the player move.
  if ((pmask & 16) && inWorld && owPx >= 0) {
    int opx = o[WR_PARTY_X] | (o[WR_PARTY_X + 1] << 8), opy = o[WR_PARTY_Y] | (o[WR_PARTY_Y + 1] << 8);
    int bpx = o[0x0D84] | (o[0x0D85] << 8), bpy = o[0x0D88] | (o[0x0D89] << 8);
    if (owPx != opx || owPy != opy)
      PDIV(16, 4, "pos ours=(%d,%d) oracle $0283/$0285=(%d,%d) [$0D84=(%d,%d)]",
           owPx, owPy, opx, opy, bpx, bpy);
  }
  #undef PDIV

  static int said = 0;                             // one pinnable verdict PER projection, at the end
  if (!said && tframes > 0 && frameNo >= tframes - 2) {
    said = 1;
    // The hop is part of the verdict: a run that never reached the overworld says so, and cannot read as a clean
    // crossing. Two lines: a frame-free one for checks to pin, and the numbers for a human.
    fprintf(stderr, "project: hop     %s\n", g_lockHopF < 0 ? "NONE -- never left the field" : "CROSSED -- graded on both sides");
    if (g_lockHopF >= 0) fprintf(stderr, "project: hop at f%d, %d frames on the overworld\n", g_lockHopF, g_lockOwFrames);
    // Three verdicts: CLEAN, DIVERGED (still apart at the end) and RECONVERGED (apart for a window, then together
    // to the end -- a settle-time offset, e.g. `pos` while the two overworld entries finish at their own pace).
    static const char* nm[7] = { "mail", "song", "tilemap", "loc", "pos", "box", "pad" };
    for (int k = 0; k < 7; k++) if (pmask & (1u << k)) {
      const char* ow = pow[k] ? " (on the overworld)" : "";
      if (pat[k] < 0)
        fprintf(stderr, "project: %-7s CLEAN over %d frames\n", nm[k], frameNo + 1);
      else if (plast[k] < frameNo - 1)
        fprintf(stderr, "project: %-7s RECONVERGED%s -- apart f%d..f%d, together for the last %d\n",
                nm[k], ow, pat[k], plast[k], frameNo - plast[k]);
      else
        fprintf(stderr, "project: %-7s DIVERGED%s over %d frames\n", nm[k], ow, frameNo + 1);
    }
  }
}

// Close the frame's window and report every claimed byte that now disagrees. Wram-addressed, so it
// keeps grading with no scene -- see the CtVmWmask*W note in ct_vm.h.
void fieldLockGrade(int frameNo) {
  if (!g_lockOracle) return;
  CtVmWmaskFramePostW(fieldWram(), g_lockOracle->ram);
  CtVmByteDiff bd[16];
  int nb = CtSceneDiffWramMaskedW(fieldWram(), g_lockOracle->ram, frameNo, bd, 16);
  for (int k = 0; k < nb; k++) {
    if (g_lockFirstF < 0) g_lockFirstF = frameNo;
    g_lockDiffs++;
    fprintf(stderr, "  [fieldlock] f%-4d $%06X m=%02X ours=%02X oracle=%02X seed=%02X\n",
            bd[k].frame, bd[k].addr, bd[k].mask, bd[k].ours, bd[k].oracle, bd[k].seed);
  }
  // CT_FIELDLOCK_CENSUS=<f>: the mask census on the host's own $7E image at frame f. ct.exe's --vmdiff census grades
  // the field VM alone, so the bytes only the live engine writes show up as the difference between the two lists.
  { static int at = -2;
    if (at == -2) { const char* e = getenv("CT_FIELDLOCK_CENSUS"); at = e ? atoi(e) : -1; }
    if (at >= 0 && frameNo == at) {
      int mk, ex, oc, un, dr; CtVmWmaskStats(&mk, &ex, &oc, &un, &dr);
      fprintf(stderr, "  [census] LIVE ENGINE at f%d -- mask %d / excluded %d / oracle-changed %d /"
                      " unmodelled %d / dropped %d\n", frameNo, mk, ex, oc, un, dr);
      CtVmWmaskCensusReport(0);
    }
  }
}

void fieldLockOracleFrame(FieldMain* fm) {
  if (g_lockOracle && fm->f.vm) {                       // one oracle frame per engine frame
    fieldLockFrame(fm->pad.serial,
                   fm->frameNo, fm->args.frames, 0, -1, -1);
    const uint8_t* w = g_lockOracle->ram;
    int L = CtScenePlayerObj(fm->f.vm);
    if (L >= 0) {                                   // lead sync at the ROM's own phase
      int lx = L * 2;
      int ox = g_lockPrevX, oy = g_lockPrevY;
      g_lockPrevX = w[0x1800 + lx] | (w[0x1801 + lx] << 8);
      g_lockPrevY = w[0x1880 + lx] | (w[0x1881 + lx] << 8);
      if (ox < 0) { ox = g_lockPrevX; oy = g_lockPrevY; }
      fm->lead.px = ox / 16.0; fm->lead.py = oy / 16.0;
      CtSceneSetActorPosF(fm->f.vm, L, fm->lead.px, fm->lead.py);
      CtVmWmaskExclude(0x7E1800 + (uint32_t)lx, 2);  // injected -> equal by construction
      CtVmWmaskExclude(0x7E1880 + (uint32_t)lx, 2);
    }
    { uint8_t* ms = CtSceneMem7E(fm->f.vm);              // the camera cells, same argument as --vmdiff
      if (ms) { ms[FR_CAM_LEFT] = w[FR_CAM_LEFT]; ms[FR_CAM_RIGHT] = w[FR_CAM_RIGHT];
                ms[FR_CAM_TOP] = w[FR_CAM_TOP]; ms[FR_CAM_BOTTOM] = w[FR_CAM_BOTTOM]; } }
    CtVmWmaskExclude(0x7E1D0A, 1); CtVmWmaskExclude(0x7E1D0C, 1);
    CtVmWmaskExclude(0x7E1D0E, 1); CtVmWmaskExclude(0x7E1D10, 1);
    CtVmWmaskFramePreW(fieldWram());                // after every injection
  }
}
void fieldLockWorldFrame(FieldMain* fm) {
  if (!g_lockOracle) return;
  fieldLockFrame(fm->pad.serial, fm->frameNo, fm->args.frames, 1, CtWorldScrollAt(fm->world.data.wram, WR_PARTY_X), CtWorldScrollAt(fm->world.data.wram, WR_PARTY_Y));
  CtVmWmaskFramePreW(fieldWram());               // no injection on this side
}

// ---- The state a run was seeded from ----
static Snes* g_seed;
int fieldSeedState(const char* path) {
  g_seed = g_lockOracle;
  if (!g_seed && path && *path) g_seed = seedStateLoad(path);
  return g_seed != NULL;
}
int fieldSeedStateVram(uint16_t* vram) {
  if (!g_seed || !g_seed->ppu) return 0;
  memcpy(vram, g_seed->ppu->vram, 0x10000);
  return 1;
}
void fieldSeedStateSound(CtAudio* a) { if (g_seed) CtAudioSeedFromApu(a, g_seed->apu); }
