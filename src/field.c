// field.c -- the interactive field in C + SDL2 (the Belthasar host): the player walks a scene, NPC scripts run on
// the C VM, dialogue, doors, foreground priority, camera and collision. Reads ct_assets.dat only.
//
//   Arrow keys : walk    X (hold) : run (pad B, the Dash row, $00F8 bit 1)    Space / Z / Enter : talk / advance (A)
//   C : menu (the SNES X button; B = X key / Backspace closes it)    Esc : quit
// Usage: Belthasar[.exe] --assets ct_assets.dat [--scene N] [--loadflags <f>]
//        [--selftest [out.raw]] [--talk <obj>] [--gotoexit]      (the debug modes: docs/DEBUG_SURFACE.md)
//   --boot            the game's cold entry (disasm/notes/boot_loader.md): C0/0057's SRAM scan, then scene 0's
//                     boot script (title, then the load screen or a new game). Enter = START. The 8 KB battery
//                     is ct_sram.srm (CT_SRAM overrides it; CT_SRAM_FRESH=1 boots an erased cart).
//   --loadcheck <srm> run FF/FAA3 over an SRAM image and print each slot's unpacked fields.
//   --sramcheck <srm> run the ROM's FF/FBE7 checksum over an SRAM image, per slot.
#ifndef __ANDROID__                // Android: SDL's activity calls main as SDL_main (SDL_main.h renames it)
#define SDL_MAIN_HANDLED
#endif
#include "rom_verify.h"
#include "romview.h"     // the ROM's small tables in ct_assets.dat (CT_ASSET_TABLE)
#include "SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <math.h>
#ifdef __APPLE__
#include "macos.h"
#endif
#include "scene.h"
#include "assets.h"
#include "lz.h"          // ct_lz_load_cost: the ROM's cost of a location load
#include "ct_vm.h"
#include "field_vm.h"     // ct_vm.c / scene.c calls kept out of the oracle's headers
#include "ct_cpu_infra.h"    // the oracle, linked in for CT_FIELDLOCK
#include "ct_lake_state.h"
#include "battle.h"      // the battle module (the op 0xD8 handoff)
#include "objslot.h"     // FD/E292, FD/E39C: the location's colour animation records
#include "settings.h"    // player options (ct_settings.ini)
#include "overlay.h"     // the F1 options overlay (a stub without third_party/imgui)
#include "touchpad.h"    // on-screen gamepad (on by default on Android only)
#ifdef __ANDROID__
#include "android.h"     // the device's data paths
#endif
#include "launcher.h"    // data folder and ROM screen (Windows, Linux)
#include "present.h"     // window and render backend
#include "motion.h"      // internal scale and frames between (mods)
#include "fieldnative.h" // frames between, drawn from the map layers and sprites
#include "widext.h"      // widescreen margins from ct_wide.dat (a mod)
#include "tileanim.h"    // FD/DE98, FD/E022: animated BG tiles
#ifdef CT_DATAFREE
#include "datapack.h"    // data-free build: the tables below come from the pack
#endif
#include "tables/ow_gullmap.h" // ROM tile -> captured gull atlas slot
#include "oam.h"            // CtActorScreenCoords
#include "menu.h"
#include "menu_cost.h"         // the menu open's NMI-off stretch, priced
#include "field_cost.h"        // the reload after a menu close, priced (C0/01A5, C0/286C)
#include "title_intro.h"        // the X-button menu entry (C0/192F -> C2/8000 mode 1)
#include "audio.h"       // sound: driver upload, $2140-43 ports
#include "seq_xlat.h"    // $C3 stages translated from the ROM
#include "wipe.h"        // window wipe C3/01E4, C3/02DD; overworld window object C6/E241
#include "seq_gwarp.h"   // the gate warp (op 0xFF $80-$8F, bank $FD)
#include "seq_race.h"    // the race (entry 0, `FF 00` / `FF 09`): logic
#include "seq_pic.h"     // the race's picture (src/seq_racepic.c)
#include "seq_ending.h"   // the ending's $C3 stage (FF 2A/2B/2E/2F)
#include "seq_endingpic.h"   // its picture (entries 11, 14, 15)
#include "seq_entry3.h"   // entry 3 (FF 23, after the Blackbird)
#include "seq_entry4.h"   // entry 4 (FF 24, the Tyranno Lair: Lavos falls)
#include "debug_sections.h"
#include "seq_entry5pic.h"
#include "seq_entry5.h"   // entry 5 (C0/260E's A = 85: the vortex after Magus)
#include "seq_entry6.h"   // entry 6 (FF 26, the Epoch into Lavos's shell)
#include "seq_entry7.h"   // entry 7 (FF 07, the Day of Lavos after the lost final battle)
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "field_canvas.h"  // the compositor's surface the other drawers plot through
#include "battle_draw.h"   // the battle's picture (src/battle_draw.c)
#include "scene_art.h"     // scene adjustments' art past a stage's edge (a mod)
#include "tables/ct_charbase.h" // $CC:0000 character base stats (new game)
#include "collision.h"   // CtCollisionShapeSolid (C0/9AD3)
#include "player.h"      // CtPlayerControl, input -> velocity (C0/881E)
#include "move.h"        // CtPlayerAnimSelect, the lead's facing/anim (C0/9E84)
#include "tables/ct_ng_pan.h"      // new-game pan: start camera and length
#include "tables/atbsel.h"         // new-game ATB mode selector frames (battle_atbmode.md)
#include "world.h"       // the overworld engine
#include "ct_owobj.h"    // overworld object block layout (shared with world.c)
#include "tables/ow_era_placard.h"   // the era placard, captured per era from the oracle
#include "ct_owobj.h"        // (the placard is an overworld object)
#include "field_modes.h"
#include "field_treasure.h"
#include "field_window.h"
#include "field_sfx.h"
#include "field_caption.h"
#include "field_winrom.h"
#include "field_collide.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "field_load.h"
#include "field_battle.h"
#include "field_pad.h"
#include "field_menubuf.h"
#include "field_lock.h"
#include "field_main.h"
#include "field_menu.h"   // (the field_*.c files: field.c split up, docs/ROADMAP.md D8)
#include "crash_report.h"


HostDbg dbg;   // the debug env vars, read once at main() entry (field_host.h)
static int g_noPace = 0;            // CT_NOPACE: no 60fps governor / vsync (headless drives)
int g_ruleAudio = 0;         // the rule (CtAudioRuleOn) applies to this run's SPC: it stands for the cartridge's
                                    //   (not a WRAM-seeded run without the oracle's SPC); set in main()
static int g_vmTickedFrame;         // this frame ran the event VM's tick (CtSceneTick): the look-ahead follows it
static int g_fieldIrqLine = -1;     // the field's V-IRQ line this frame (211, or -1): the line a field script's JSL meets
static int g_sndPaced = 0;          // a paced real-time host (not --selftest, not CT_NOPACE): the SPC runs one frame per
                                    //   engine frame (hostPace), so the driver answers a post as the console's does

// ---- Host clock: one clock for the picture and the sound ----
// A host mechanism, shaped like the vendored LakeSnes loop: frame k is due at T0 + k/60 s and the SPC runs one frame
// (17088 APU cycles) per engine frame. Behind -> no sleep and no present until caught up; a stall over HOST_STALL_MS is
// dropped for both at once. disasm/notes/audio_output_pacing.md.
#define HOST_FRAME_MS (1000.0 / 60.0)   // the frame the SPC's 17088 cycles are defined at (32040*32/60)
#define HOST_STALL_MS 250.0             // behind by more than this = a stall: drop it instead of fast-forwarding
static double g_hostT0 = -1.0;          // ms (performance counter), the anchor frame k is counted from
static long   g_hostFrames = 0;         // engine frames paced since the anchor
static int    g_hostSkipPresent = 0;    // a whole frame behind: this pass's present is skipped
static double g_hostSkipLate = 0.0;     // ...how late the pass that chose the skip ended
static long   g_hostPresentSkips = 0, g_hostReanchors = 0;   // CT_AUDIO_PACE reports these
static double g_hostDroppedMs = 0.0;
// CT_PACE_SIM=<hz>[,lock] (check): the host clock on a virtual time line, for the pace's own logic -- no real waiting, the
// same numbers on any machine. The clock reads a counter that only the pace moves: a sleep adds its milliseconds, each
// present adds a pass's work (3 ms) and then waits for the next refresh of a screen of <hz>, as a VSync'd swap does.
// `,lock` turns the mod "follow the screen's refresh" on (settings.h displaySync) for the run. With CT_PACE_LOG.
static double g_simHz = -1.0, g_simNow = 1000.0; static int g_simLock = 0;
static double hostSimHz(void) {
  if (g_simHz < 0) { const char* e = getenv("CT_PACE_SIM"); g_simHz = e ? atof(e) : 0.0; if (g_simHz < 1.0) g_simHz = 0.0;
                     g_simLock = e && strstr(e, ",lock") != NULL; }
  return g_simHz;
}
static double hostNowMs(void) {
  if (hostSimHz() > 0) return g_simNow;
  return (double)SDL_GetPerformanceCounter() * 1000.0 / (double)SDL_GetPerformanceFrequency();
}
static void hostSleepMs(Uint32 d) { if (hostSimHz() > 0) g_simNow += d ? (double)d : 0.05; else SDL_Delay(d); }
// CT_HOST_TRACE=1 (debug): a stderr line per pass that ends a whole frame or more behind, per re-anchor, and per
// audio block the level gate drops.
static int hostTrace(void) {
  static int tr = -1;
  if (tr < 0) { const char* e = getenv("CT_HOST_TRACE"); tr = (e && *e) ? 1 : 0; }
  return tr;
}
static double g_hostWorkT = -1.0;       // (CT_HOST_TRACE=2: where the last pace ended -- a pass's work starts there)
// ---- The screen's refresh as the clock (a mod: settings.h displaySync; disasm/notes/host_display_sync.md) ----
// hostSwap is the paced loops' present: it notes when the swap came back, which under VSync is a refresh of the screen.
// CT_FAKE_VSYNC_HZ=<hz> (probe): a display for a machine without one -- the swap then waits for the next refresh of a screen
// of that rate, as a VSync'd swap does. CT_PACE_LOG=<path> (probe): a line per paced frame, `frame ms presented locked queue
// ratio work present` (the engine frame, the time its present came back or the pace began, 1 if it was presented, 1 while the
// mod holds the clock, the sound queue in bytes, the sound's resampling ratio, the pass's work before its present and the
// present call's own time in ms -- the latter holds the wait for the refresh on a real VSync'd screen, not on the probe's);
// tools/pace_judder.py reads it.
static double g_swapRetMs = -1.0; static int g_swapDone = 0, g_swapHz = 60;   // (Hz: the screen's rate as SDL names it)
static int hostRefreshHz(CtPresenter* pr);
static int g_dispSyncOn = 0;            // the mod holds the clock this frame
static double g_dispSyncPeriod = HOST_FRAME_MS;   // ...and the screen's refresh period as the presents measure it (ms)
static long g_paceQueueB = 0; static double g_paceRatio = 1.0;   // (the log's: the sound queue, the ratio)
static double hostFakeVsyncHz(void) {
  static double hz = -1.0;
  if (hz < 0) { const char* e = getenv("CT_FAKE_VSYNC_HZ"); hz = e ? atof(e) : 0.0; if (hz < 1.0) hz = 0.0; }
  return hz;
}
static double g_paceEndMs = -1.0, g_swapWorkMs = 0.0, g_swapOwnMs = 0.0;   // (the log's: a pass's work before its present,
static void hostSwap(CtPresenter* pr) {                                    //  and the present call's own time)
  if (hostSimHz() > 0) {                 // the check's virtual screen: the pass's work, then the next refresh
    g_simNow += 3.0; g_swapWorkMs = 3.0; g_swapOwnMs = 0.0;
    const double per = 1000.0 / g_simHz;
    g_simNow = (floor(g_simNow / per) + 1.0) * per;
    g_swapRetMs = g_simNow; g_swapDone = 1; g_swapHz = (int)(g_simHz + 0.5);
    return;
  }
  { double t = hostNowMs(); g_swapWorkMs = g_paceEndMs >= 0 ? t - g_paceEndMs : 0.0;
    CtPresentSwap(pr);
    g_swapOwnMs = hostNowMs() - t; }
  double hz = hostFakeVsyncHz();
  if (hz > 0) {                          // the next refresh of the probe's screen
    static double a = -1.0; double now = hostNowMs(), per = 1000.0 / hz;
    if (a < 0) a = now;
    double next = a + (floor((now - a) / per) + 1.0) * per;
    while (hostNowMs() < next) { }       // (spun, not slept: a sleep that wakes late would be a refresh this screen never had)
  }
  g_swapRetMs = hostNowMs(); g_swapDone = 1; g_swapHz = hz > 0 ? (int)(hz + 0.5) : hostRefreshHz(pr);
}
static void hostPaceLog(double ms, int presented) {
  static FILE* f; static int tried;
  if (!tried) { tried = 1; const char* e = getenv("CT_PACE_LOG"); if (e && *e) f = fopen(e, "w"); }
  if (f) { fprintf(f, "%ld %.3f %d %d %ld %.6f %.2f %.2f\n", g_hostFrames, ms, presented, g_dispSyncOn, g_paceQueueB, g_paceRatio,
                   presented ? g_swapWorkMs : 0.0, presented ? g_swapOwnMs : 0.0); fflush(f); }
}
static void hostPaceDo(void);
static void hostPace(void) {             // called once per engine frame, after its present
  // CT_HOST_TRACE=2 (debug): also a line per pass whose own work (logic, picture, present; not the sleep) took
  // over CT_HOST_TRACE_MS (default 8) ms.
  static double thr = -1.0;
  if (thr < 0) { const char* e = getenv("CT_HOST_TRACE"), *m = getenv("CT_HOST_TRACE_MS");
                 thr = (e && atoi(e) >= 2) ? (m ? atof(m) : 8.0) : 0.0; }
  if (thr > 0 && g_hostWorkT >= 0) {
    double work = hostNowMs() - g_hostWorkT;
    if (work > thr) fprintf(stderr, "host: frame %ld work %.1f ms\n", g_hostFrames + 1, work);
  }
  hostPaceDo();
  g_hostWorkT = g_paceEndMs = hostNowMs();
}
// The mod's clock. While the presents come back a refresh apart at about 60 Hz (45 in a row inside 59.25-60.75 Hz), the
// refresh is the clock: no sleep to the own deadline, and the own clock is moved to follow (T0), so leaving is seamless. A
// present that took two refreshes or more (the pass's work ran over one) is paid back by passes without a present, as the
// own clock pays a late frame; presents that come back too soon three times (the swap is not waiting: VSync refused by the
// driver, a window off screen) hand the clock back -- for 5 s the first time, for the run's rest the second. A pass that
// presented nothing of its own accord (not a paid-back one) is timed by the own clock, which has followed.
static int hostDisplaySync(double now) {
  static double lastRet = -1.0, holdOff = 0.0; static int steady = 0, fast = 0, debt = 0, failed = 0, mySkip = 0;
  const int presented = g_swapDone; g_swapDone = 0;
  const double iv = (presented && lastRet >= 0) ? g_swapRetMs - lastRet : -1.0;
  lastRet = presented ? g_swapRetMs : -1.0;
  const int want = ((g_hostInteractive && CtSettingsGet()->displaySync && (CtSettingsGet()->vsync || hostFakeVsyncHz() > 0)) ||
                    (hostSimHz() > 0 && g_simLock)) && g_swapHz >= 59 && g_swapHz <= 61 && failed < 2;
  const int skipped = mySkip; mySkip = 0;
  const double lo = 1000.0 / 60.75, hi = 1000.0 / 59.25;
  if (!want) { g_dispSyncOn = 0; steady = fast = debt = 0; return 0; }
  if (iv >= lo && iv <= hi) { steady++; g_dispSyncPeriod += (iv - g_dispSyncPeriod) * (steady < 45 ? 0.1 : 0.01); }
  else if (iv >= 0) { steady = 0; if (!g_dispSyncOn) g_dispSyncPeriod = HOST_FRAME_MS; }
  if (!g_dispSyncOn) {
    if (steady < 45 || now < holdOff) return 0;
    g_dispSyncOn = 1; fast = debt = 0;
    if (hostTrace()) fprintf(stderr, "host: frame %ld -- the screen's refresh takes the clock\n", g_hostFrames);
  }
  if (iv >= 0 && iv < lo) { if (++fast >= 3) {
      g_dispSyncOn = 0; steady = 0; holdOff = now + 5000.0; failed++;
      if (hostTrace()) fprintf(stderr, "host: frame %ld -- presents %.1f ms apart, the own clock again\n", g_hostFrames, iv);
      return 0; } }
  else if (iv >= 0) fast = 0;
  if (!presented && !skipped) return 0;
  // A refresh missed (the pass's work ran over it) is told on the screen's own timeline, not by the time between two
  // presents: `due` is when this present was to come back, a refresh after the last and pulled a tenth toward each one that
  // comes back near it. A thread that merely woke late (under three quarters of a refresh) missed nothing.
  { static double due = -1.0;
    if (presented) {
      if (due < 0 || iv < 0 || iv > HOST_STALL_MS) due = g_swapRetMs;
      else {
        due += g_dispSyncPeriod;
        int missed = (int)floor((g_swapRetMs - due) / g_dispSyncPeriod + 0.25);
        if (missed > 0) { debt += missed; due += missed * g_dispSyncPeriod; if (debt > 6) debt = 0; }
        due += (g_swapRetMs - due) * 0.1;
      }
    } else if (!skipped) due = -1.0; }
  g_hostFrames++;
  g_hostT0 = now - (double)g_hostFrames * HOST_FRAME_MS;   // (the own clock follows)
  g_hostSkipPresent = mySkip = debt > 0; if (debt > 0) debt--;
  return 1;
}
static void hostPaceDo(void) {
  double now = hostNowMs();
  if (g_hostT0 < 0) g_hostT0 = now;
  { const int presented = g_swapDone; const double at = presented ? g_swapRetMs : now;
    if (hostDisplaySync(now)) { hostPaceLog(at, presented); return; }
    g_hostFrames++;
    hostPaceLog(at, presented); }
  double due = g_hostT0 + (double)g_hostFrames * HOST_FRAME_MS;
  // CT_HOST_TIMER_MS=<q> (debug): round every sleep up to a multiple of q ms, the coarse timer a minimised window
  // gets on Windows 11 (15.6 ms). The passes after an oversleep must pay it back.
  static int timerQ = -1;
  if (timerQ < 0) { const char* e = getenv("CT_HOST_TIMER_MS"); timerQ = e ? atoi(e) : 0; }
  if (now < due) {                       // ahead: Delay to ~1 ms short of the deadline, then yield to it
    for (;;) {
      double rem = due - hostNowMs();
      if (rem <= 0) break;
      Uint32 d = rem > 2.0 ? (Uint32)(rem - 1.0) : 0;
      if (timerQ > 0 && d > 0) d = (d + (Uint32)timerQ - 1) / (Uint32)timerQ * (Uint32)timerQ;
      hostSleepMs(d);
    }
    g_hostSkipPresent = 0;
    return;
  }
  double late = now - due;
  int tr = hostTrace();
  if (late > HOST_STALL_MS) {            // a stall: re-anchor, picture and sound drop it together
    if (tr) fprintf(stderr, "host: frame %ld late %.1f ms -- STALL, re-anchored\n", g_hostFrames, late);
    g_hostT0 += late; g_hostDroppedMs += late; g_hostReanchors++;
    g_hostSkipPresent = 0;
    return;
  }
  // A skipped present that did not bring the clock closer: the passes' own work is over the frame (a room that costs more
  // than 16.7 ms on this machine), not a hitch, so skipping cannot catch up -- it would skip every present until the
  // stall above (about 3 pictures a second at 20 ms a pass, issue #66). Drop the debt instead and run at the work's pace.
  if (g_hostSkipPresent && late >= g_hostSkipLate) {
    if (tr) fprintf(stderr, "host: frame %ld late %.1f ms -- the skip did not catch up, re-anchored\n", g_hostFrames, late);
    g_hostT0 += late; g_hostDroppedMs += late; g_hostReanchors++;
    g_hostSkipPresent = 0;
    return;
  }
  g_hostSkipPresent = late >= HOST_FRAME_MS;
  g_hostSkipLate = late;
  if (tr && g_hostSkipPresent) fprintf(stderr, "host: frame %ld late %.1f ms -- next present skipped\n", g_hostFrames, late);
}
// The sound while the screen's refresh is the clock (the mod above): a frame's 800 samples are made once a refresh, so a
// screen at 59.94 Hz makes 47952 a second for a device that plays 48000. Each frame's block is stretched or shrunk (linear,
// the phase carried across blocks) by the measured refresh period over the 60 Hz frame -- at most 1.25%, the lock's own
// range -- and by up to 0.3% more toward a queue of four frames, the queue's level smoothed over about a second since the
// device takes it in 2048-sample bites. Past eight frames a block is dropped, as the own clock's gate does.
static void hostSyncSound(SDL_AudioDeviceID dev, int16_t* in, int n, Uint32 q, int frameNo) {
  static double qEma = -1.0, pos = 0.0; static int16_t last[2]; static int16_t out[(960 + 16) * 2];
  const double target = (double)n * 4 * 4;
  if (qEma < 0) qEma = (double)q;
  qEma += ((double)q - qEma) * 0.02;
  double lvl = (target - qEma) / target * 0.01;
  if (lvl > 0.003) lvl = 0.003; if (lvl < -0.003) lvl = -0.003;
  double ratio = g_dispSyncPeriod / HOST_FRAME_MS * (1.0 + lvl);
  g_paceRatio = ratio;
  { const CtSettings* st = CtSettingsGet();
    if (st->mute || st->volume < 100) { int g = st->mute ? 0 : st->volume; for (int i = 0; i < n * 2; i++) in[i] = (int16_t)(in[i] * g / 100); } }
  const double step = 1.0 / ratio; int m = 0;
  while (pos < (double)n && m < 960 + 16) {
    int i = (int)pos; double fr = pos - i;
    const int16_t* a = i ? in + (i - 1) * 2 : last; const int16_t* b = in + i * 2;
    out[m * 2] = (int16_t)(a[0] + (b[0] - a[0]) * fr); out[m * 2 + 1] = (int16_t)(a[1] + (b[1] - a[1]) * fr);
    m++; pos += step;
  }
  pos -= (double)n; last[0] = in[(n - 1) * 2]; last[1] = in[(n - 1) * 2 + 1];
  if (q <= (Uint32)n * 4 * 8) SDL_QueueAudio(dev, out, (Uint32)m * 4);
  else if (hostTrace()) fprintf(stderr, "host: frame %d audio block dropped by the level gate (queue %u B)\n", frameNo, (unsigned)q);
}
// Picture placement (settings.h): fit (letterboxed), integer (the largest whole multiple of the lines) or stretched,
// at square pixels (8:7) or 4:3. Only an interactive run (g_hostInteractive) places it; a headless one copies the
// full target under the logical size.
int g_hostInteractive = 0;
static int g_hostOutW, g_hostOutH;       // the output's size as the last draw found it
static int hostDisplayPic(int* W, int* H);
// Free sync mode (a mod: settings.h `sync`, the F1 overlay's Sync tab): waits that exist only because the SNES's CPU,
// SPC or DMA was busy (song uploads that park the field's scripts or the battle's boot and exit, a location load, the
// reload after the menu, the overworld's inline sound JSL) cost no frames. The scripts, fades and designed waits are
// unchanged. Frame-perfect (the default, and always headless) keeps the waits.
static int hostSyncFree(void) { return g_hostInteractive && CtSettingsGet()->sync == CT_SYNC_FREE; }
// CT_COSTBIAS (a MEASUREMENT switch, ROADMAP D6 -- never the game's): move one class of priced stretch by whole frames and
// see what else moves. `load:1,reload:1,menu:1,stage:1,snd:1` (a class absent = 0; negatives allowed, a hold never goes
// below its floor). Each application prints `costbias: <class> f<frame> <was> -> <is>`. Unset: nothing is touched.
// tools/cost_bias_cmp.py runs the scenarios and compares the `costsig:` lines (CT_COSTSIG) that anchor state on events.
int CtCostBias(const char* cls);   // (audio.c: every target that links the sound has it)
static int costBiased(const char* cls, int frame, int v, int floor) {
  int d = CtCostBias(cls); if (!d) return v;
  int r = v + d; if (r < floor) r = floor;
  printf("costbias: %s f%d %d -> %d\n", cls, frame, v, r);
  return r;
}
// CT_COSTSIG=1 (measurement, with the above): one line per ANCHOR -- an event of the game, not a frame number -- with the
// state a player's game is made of: the play clock $7E:0400-0403, the field's random cursor $7E:01F8, and FNV-1a/32 of
// the party and inventory block $7E:2400-2CFF and of the story's flags $7F:0000-03FF. Two runs whose lines differ only in
// `f` differ only in timing.
static uint32_t costFnv(const uint8_t* p, size_t n) { uint32_t h = 2166136261u; while (n--) { h ^= *p++; h *= 16777619u; } return h; }
static void costSig(const char* what, int frame, int arg) {
  static int on = -1; if (on < 0) on = getenv("CT_COSTSIG") ? 1 : 0;
  if (!on) return;
  const uint8_t* w = CtWramSys(fieldWram()); if (!w) return;
  printf("costsig: %s %03X f%d clock=%02X%02X%02X%02X rng=%02X party=%08X story=%08X\n", what, arg, frame,
         w[0x403], w[0x402], w[0x401], w[0x400], w[0x1F8], costFnv(w + 0x2400, 0x900), costFnv(w + 0x10000, 0x400));
}
// Instant sound uploads (a mod: settings.h instantUploads; the free mode implies it): a song or sound-set upload costs
// no frames. The sound machine takes the upload's time between two frames (src/audio.c CtAudioSetInstant), so the new
// song starts with the scene. Off (the default, and always headless): the SNES's timing.
int hostSoundInstant(void) { return g_hostInteractive && (CtSettingsGet()->sync == CT_SYNC_FREE || CtSettingsGet()->instantUploads); }
// The overscan scale (a mod, settings.h CT_SCALE_OVERSCAN): the lines it cuts at the picture's bottom, for the boxes of
// "Fill the bottom lines" (fillBoxDyOf); 0 in every other mode and headless.
int g_overscanCutBottom;
static void hostDstRect(CtPresenter* pr, SDL_Rect* r) {
  int ow = CAMW, oh = CAMH;
  CtPresentOutputSize(pr, &ow, &oh);
  const CtSettings* st = CtSettingsGet();
  g_hostOutW = ow; g_hostOutH = oh;                 // (what "the display's" picture is sized from)
  { int dw, dh, dk = hostDisplayPic(&dw, &dh);      // the display's picture: W x H at its whole factor, centred
    if (dk) { g_overscanCutBottom = 0; r->w = dw * dk; r->h = dh * dk; r->x = (ow - r->w) / 2; r->y = (oh - r->h) / 2; return; } }
  int pw = hostWideW();                             // the picture's width (the widescreen's, else 256)
  double par = st->aspect == CT_ASPECT_4_3 ? 7.0 / 6.0 : 1.0;
  double aw = (double)pw * par, ah = (double)CAMH;
  int w, h;
  g_overscanCutBottom = 0;
  if (st->scaleMode == CT_SCALE_STRETCH) { r->x = 0; r->y = 0; r->w = ow; r->h = oh; return; }
  // Overscan: the integer factor that fills the height, k = ceil(oh / 224), and the lines that do not fit cut where the
  // game never puts anything -- first the bottom's 13 (211-223: the V-IRQ blanks them on the field and in fights, C0/0B44
  // VTIME 211, D1/FE97; a menu's are its frame's stone), then the top's 8 (above the dialogue window's top place, TB_TOPY);
  // the sides lose whole widescreen columns, never the 256 in the middle. The cut is whole lines and columns, so every
  // backend crops the picture's pixels exactly; what is left over (under one line) stays black. More to cut: the plain
  // integer scale below.
  if (st->scaleMode == CT_SCALE_OVERSCAN && oh > CAMH) {
    const int blankBottom = CAMH - 211, boxTop = 8;
    int k = (oh + CAMH - 1) / CAMH, lines = oh / k, cut = CAMH - lines;
    int cutB = cut < blankBottom ? cut : blankBottom, cutT = cut - cutB;
    double colW = k * par;                          // one column on the screen
    int cols = (int)(ow / colW);
    if (cols > pw) cols = pw;
    cols -= (pw - cols) & 1;                        // (the same number of columns cut on each side)
    if (cutT <= boxTop && cols >= CAMW) {
      int cutL = (pw - cols) / 2;
      r->h = k * CAMH; r->w = (int)(pw * colW + 0.5);
      r->y = (oh - lines * k) / 2 - cutT * k;
      r->x = (int)floor((ow - cols * colW) / 2 - cutL * colW + 0.5);
      g_overscanCutBottom = cutB;
      return;
    }
  }
  if (st->scaleMode == CT_SCALE_INTEGER || st->scaleMode == CT_SCALE_OVERSCAN) {
    int k = oh / CAMH;
    for (; k > 1; k--) { int kw = (int)(k * CAMH * aw / ah + 0.5); if (kw <= ow) break; }
    if (k < 1) k = 1;
    h = k * CAMH; w = (int)(h * aw / ah + 0.5);
  } else {
    w = ow; h = (int)(ow * ah / aw + 0.5);
    if (h > oh) { h = oh; w = (int)(oh * aw / ah + 0.5); }
  }
  r->x = (ow - w) / 2; r->y = (oh - h) / 2; r->w = w; r->h = h;
}
// Virtual gamepad (touchpad.h): read and drawn while g_touchOn (an interactive run, the option on, no physical
// controller in use), except while the options overlay is open. g_padUsed: a controller's button or stick moved since
// the last touch. Being connected is not enough, since a phone's own keys can enumerate as a controller.
int g_touchOn = 0; static int g_hostInOptions = 0, g_padUsed = 0;
static void hostDrawPicture(CtPresenter* pr) {
  if (g_hostInteractive) { SDL_Rect d; hostDstRect(pr, &d); CtPresentDraw(pr, &d, CtSettingsGet()->linearFilter);
    if (g_touchOn && !g_hostInOptions) {
      int ow = 0, oh = 0; CtPresentOutputSize(pr, &ow, &oh); CtTouchPadSetOutput(ow, oh);
      CtTouchDraw td; CtTouchPadBuild(&td); CtOverlayTouchDraw(&td); } }
  else CtPresentDraw(pr, NULL, 0);
}
// The window's size for the options: the picture at `windowScale` (4:3 widens it).
static void hostWindowSize(int* w, int* h) {
  const CtSettings* st = CtSettingsGet();
  int k = st->windowScale < 1 ? 1 : st->windowScale;
  *h = CAMH * k;
  *w = (int)(hostWideW() * k * (st->aspect == CT_ASPECT_4_3 ? 7.0 / 6.0 : 1.0) + 0.5);
}
// Apply the picture options to a live window (the overlay changed them).
static void hostApplyVideo(CtPresenter* pr) {
  const CtSettings* st = CtSettingsGet();
  SDL_Window* win = CtPresentWindow(pr);
#ifdef __APPLE__
  int aspectW = hostWideW(), aspectH = CAMH;
  if (st->aspect == CT_ASPECT_4_3) { aspectW *= 7; aspectH *= 6; }
  { const int freeAspect = st->fullscreen || st->widescreen == CT_WIDE_DISPLAY;   // (the display's picture: any shape)
    CtMacSetWindowAspect(win, freeAspect ? 0 : aspectW, freeAspect ? 0 : aspectH); }
#endif
  int fsNow = (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN_DESKTOP;
  if (st->fullscreen != fsNow) SDL_SetWindowFullscreen(win, st->fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
  if (!st->fullscreen) {
    int w, h, cw, ch; hostWindowSize(&w, &h); SDL_GetWindowSize(win, &cw, &ch);
    static int lastScale = -1, lastAspect = -1, lastWide = -1;
    if (lastScale != st->windowScale || lastAspect != st->aspect || lastWide != st->widescreen) {   // only when the size
      if (lastScale >= 0 && (cw != w || ch != h)) SDL_SetWindowSize(win, w, h);   // options changed: a window the player
      lastScale = st->windowScale; lastAspect = st->aspect; lastWide = st->widescreen;   // dragged keeps its size otherwise
    }
  }
  CtPresentSetVsync(pr, st->vsync);                   // (the filter is the draw's: hostDrawPicture)
}
// Mouse cursor (host UI): hidden while the game runs, at once in fullscreen, after HOST_CURSOR_IDLE_MS without motion
// in a window. The F1 overlay shows it while it draws. Touch's synthesized mouse events do not count as motion.
#define HOST_CURSOR_IDLE_MS 2000
static Uint32 g_hostCursorMoveMs;
static void hostCursorEvent(const SDL_Event* e) {
  if (e->type == SDL_MOUSEMOTION && e->motion.which != SDL_TOUCH_MOUSEID) g_hostCursorMoveMs = SDL_GetTicks();
}
static void hostCursorUpdate(CtPresenter* pr) {
  if (!g_hostInteractive) return;
  int fs = (SDL_GetWindowFlags(CtPresentWindow(pr)) & SDL_WINDOW_FULLSCREEN) != 0;
  int show = !fs && SDL_GetTicks() - g_hostCursorMoveMs < HOST_CURSOR_IDLE_MS;
  if (show != (SDL_ShowCursor(SDL_QUERY) == SDL_ENABLE)) SDL_ShowCursor(show ? SDL_ENABLE : SDL_DISABLE);
}
static void dbgInit(void) {
  static int done; if (done) return; done = 1;   // once (guarded like ct_vm.c's dbgFlags)
  dbg.fadeTrace = getenv("CT_FADETRACE"); dbg.owIdleShot = getenv("CT_OWIDLE_SHOT");
  dbg.owDbg = getenv("CT_OWDBG"); dbg.worldDbg = getenv("WORLD_DBG");
  dbg.panShot = getenv("CT_PANSHOT"); dbg.bg3Dbg = getenv("CT_BG3DBG");
  // CT_NOPACE: drop the 60 fps governor and vsync for a headless drive that is not --selftest. The governors only
  // sleep, so no engine state changes. It also picks the software renderer (the accelerated one paces on vsync).
  g_noPace = getenv("CT_NOPACE") != NULL;
  dbg.playerObj = getenv("CT_PLAYEROBJ"); dbg.saveStateAt = getenv("CT_SAVESTATE_AT");
  dbg.stateRound = getenv("CT_STATEROUNDTRIP");
  dbg.saveState = getenv("CT_SAVESTATE"); dbg.talkAt = getenv("CT_TALKAT");
  dbg.touchAt = getenv("CT_TOUCHAT"); dbg.activate = getenv("CT_ACTIVATE");
  dbg.callFn = getenv("CT_CALLFN");
  dbg.testFollow = getenv("CT_TESTFOLLOW"); dbg.tbText = getenv("CT_TBTEXT");
  dbg.tbTrace = getenv("CT_TBTRACE");
  dbg.nameAs = getenv("CT_NAMEAS");
  dbg.actDbg = getenv("CT_ACTDBG"); dbg.tbAutoAdv = getenv("TB_AUTOADV");
  dbg.drawListDbg = getenv("CT_DRAWLISTDBG"); dbg.drawListOff = getenv("CT_DRAWLIST");
  dbg.run = getenv("CT_RUN"); dbg.touchDbg = getenv("CT_TOUCHDBG");
  dbg.ngSkip = getenv("CT_NGSKIP"); dbg.trigDbg = getenv("CT_TRIGDBG");
  dbg.changeLoc = getenv("CT_CHANGELOC"); dbg.catTrace = getenv("CT_CATTRACE");
  dbg.storyDbg = getenv("CT_STORYDBG"); dbg.storyObj = getenv("CT_STORYOBJ");
  dbg.dumpAll = getenv("CT_DUMPALL"); dbg.dumpMapAt = getenv("CT_DUMPMAP_AT");
  dbg.noAnim = getenv("CT_NOANIM"); dbg.camInfo = getenv("CT_CAMINFO");
  dbg.posAll = getenv("CT_POSALL"); dbg.noNpc = getenv("CT_NONPC");
  dbg.hideObj = getenv("CT_HIDEOBJ"); dbg.stenDbg = getenv("CT_STENDBG");
  dbg.pdbg = getenv("CT_PDBG"); dbg.drawDbg = getenv("CT_DRAWDBG");
  dbg.noSten = getenv("CT_NOSTEN"); dbg.stenDx = getenv("CT_STENDX");
  dbg.stenDy = getenv("CT_STENDY"); dbg.stenViz = getenv("CT_STENVIZ");
  dbg.noFg = getenv("CT_NOFG");
  dbg.atbSel = getenv("CT_ATBSEL"); dbg.atbSelShot = getenv("CT_ATBSELSHOT");
  dbg.atbSelShotAt = getenv("CT_ATBSELSHOT_AT");
}


static void fieldRingDump(const char* pre, int frameNo);   // (CT_SHOTS_RING; defined with the VRAM image)
static void fieldVramShotDump(const char* pre, int frameNo);   // (CT_SHOTS_VRAM; the same)
// CT_SHOTS=<prefix> with CT_SHOTS_AT=<f1,f2,...> and/or CT_SHOTS_EVERY=<n>: dump the presented frame, whatever mode
// drew it, to <prefix>_f<frameNo>.raw (tools/ctlib/fb.py's format). CT_SHOTS_LUMA=1 prints each frame's mean RGB byte;
// CT_SHOTS_EXIT=1 ends the run after the last CT_SHOTS_AT frame. Called at every SDL present site; docs/DEBUG_SURFACE.md.
static int g_shotsExit = 0;
// The WRAM a stage running over its own copy owns this frame (the gate warp's g_gwWram), NULL = the field's. The
// memmon below reads it, so a byte the program keeps there (the warp's $7F:0000 scratch, FD/EAA6) is sampled as the
// cartridge's --monitor samples it.
static const uint8_t* g_memmonStage = NULL;
// C0/EC60's head, `LDA $0158 / INC A / AND #83FF / STA $0158`: the field frame's wait counts the lead's idle frames. The
// main loop's call is in the frame loop below; the menu's two field loops (the fade before it, the resume) call it too.
static void fieldWaitEC60(uint8_t* w) {
  if (!w) return;
  int c = ((w[0x0158] | (w[0x0159] << 8)) + 1) & 0x83FF;
  w[0x0158] = (uint8_t)c; w[0x0159] = (uint8_t)(c >> 8);
}
static void presentShot(const uint8_t* fb, int w, int h, int frameNo, int loc, const char* mode) {
  static const char* pre = (const char*)1; static const char* at; static int every, luma;
  if (pre == (const char*)1) { pre = getenv("CT_SHOTS"); at = getenv("CT_SHOTS_AT");
                               every = getenv("CT_SHOTS_EVERY") ? atoi(getenv("CT_SHOTS_EVERY")) : 0;
                               luma = getenv("CT_SHOTS_LUMA") != NULL; }
  if (luma) { uint64_t s = 0; size_t n = (size_t)w * h * 3;
              for (size_t i = 0; i < n; i++) s += fb[i];
              printf("shotluma: f%d loc=%03X %s mean=%d\n", frameNo, loc, mode, n ? (int)(s / n) : 0); }
  // CT_FIELD_MEMMON="0153:1,0351:1,...": the port's side of the oracle's `--monitor 7E0153:1,...` -- the named bytes
  // after every presented frame, one `fmemmon f<N> loc=<L>` line per frame whose bytes changed (`*` marks them).
  // CT_BATTLE_MEMMON is the battle host's twin. An address above FFFF is flat, bank $7F (`10052` = $7F0052).
  { static const char* fm = (const char*)1; if (fm == (const char*)1) fm = getenv("CT_FIELD_MEMMON");
    const uint8_t* m7 = fm && *fm ? (g_memmonStage ? g_memmonStage : CtWramSys(fieldWram())) : NULL;   // flat 128 KB
    if (m7) {
      static uint8_t prev[0x20000]; static int primed = 0;
      static char line[32768]; int n = snprintf(line, sizeof line, "fmemmon f%d loc=%03X", frameNo, loc), changed = !primed;
      for (const char* q = fm; *q && n < (int)sizeof line - 64; ) {
        // `V<word>:<len>`: the battle strip's VRAM image (CtBattleStripVramLive: BG3 words $7800-$791F, BG1
        // $7A00-$7ABF), printed as `F0<word>=`; the oracle's `--monitor V7820:384` is its twin.
        if (*q == 'V' || *q == 'v') {
          char* e; long w = strtol(q + 1, &e, 16), len = 1;
          if (*e == ':') len = strtol(e + 1, &e, 16);
          const uint8_t* sv = CtBattleStripVramLive();
          static uint8_t vprev[0x10000]; long b0 = (w & 0x7FFF) * 2;
          n += snprintf(line + n, sizeof line - (size_t)n, "  F0%04lX=", w & 0x7FFF);
          int ch = !primed;
          for (long i = 0; i < len && n < (int)sizeof line - 8; i++) {
            long b = (b0 + i) & 0xFFFF; uint8_t v = 0;
            if (sv && b >= 0xF000 && b < 0xF000 + CT_BSTRIP_TEXT_SIZE) v = sv[b - 0xF000];
            else if (sv && b >= 0xF400 && b < 0xF400 + 0x180) v = sv[CT_BSTRIP_FRAME_OFS + (b - 0xF400)];
            if (vprev[b] != v) ch = 1;
            vprev[b] = v;
            n += snprintf(line + n, sizeof line - (size_t)n, "%02X", v);
          }
          if (ch) n += snprintf(line + n, sizeof line - (size_t)n, "*");
          changed |= ch;
          q = e; while (*q == ',') q++;
          continue;
        }
        char* e; long a = strtol(q, &e, 16), len = 1;
        if (*e == ':') len = strtol(e + 1, &e, 16);
        if (a < 0 || a > 0x1FFFF) break;
        if (a + len > 0x20000) len = 0x20000 - a;
        int ch = !primed || memcmp(prev + a, m7 + a, (size_t)len) != 0;
        changed |= ch;
        n += snprintf(line + n, sizeof line - (size_t)n, "  %04lX=", a);   // %04 -> 5 digits above FFFF
        for (long i = 0; i < len && n < (int)sizeof line - 8; i++) n += snprintf(line + n, sizeof line - (size_t)n, "%02X", m7[a + i]);
        if (ch) n += snprintf(line + n, sizeof line - (size_t)n, "*");
        memcpy(prev + a, m7 + a, (size_t)len);
        q = e; while (*q == ',') q++;
      }
      primed = 1;
      if (changed) printf("%s\n", line);
    } }
  // CT_NAMEDUMP_AT=<f1,f2,...>: print `names: f<N> loc=<L> $2C23=<the eight 6-byte name records> $2C53=<gold>` at
  // those presented frames (what the battle HUD and dialogue codes 0x13-0x20 read).
  { static const char* nd = (const char*)1; if (nd == (const char*)1) nd = getenv("CT_NAMEDUMP_AT");
    if (nd) { char key[16]; snprintf(key, sizeof key, "%d", frameNo); const char* q = nd; int hit = 0;
      while (*q && !hit) { size_t l = strcspn(q, ","); if (l == strlen(key) && !strncmp(q, key, l)) hit = 1; q += l; if (*q) q++; }
      if (hit) { const uint8_t* wr = CtWramSys(fieldWram());
        printf("names: f%d loc=%03X $2C23=", frameNo, loc);
        for (int i = 0; i < 48; i++) printf("%02X", wr ? wr[0x2C23 + i] : 0);
        printf(" $2C53=%02X%02X%02X\n", wr ? wr[0x2C53] : 0, wr ? wr[0x2C54] : 0, wr ? wr[0x2C55] : 0); } } }
  // CT_SHOTS_THUMBS=<path> (+ CT_SHOTS_THUMBS_EVERY=n, default 2): the presented frame as a 128x112 thumbnail record
  // [u32 frame][u16 $0100][128*112*3 RGB] (2x2 blocks averaged) -- the same records ct.exe's PEEK_THUMBS writes.
  // CT_SHOTS_THUMBS_FROM / _TO: only the frames of that window (tools/stage_rule_cmp.py: a stage's every frame).
  { static FILE* th = (FILE*)1; static int thn = 2, thFrom = 0, thTo = 0x7FFFFFFF;
    if (th == (FILE*)1) { const char* tp = getenv("CT_SHOTS_THUMBS"); th = (tp && *tp) ? fopen(tp, "wb") : NULL;
                          if (getenv("CT_SHOTS_THUMBS_EVERY")) thn = atoi(getenv("CT_SHOTS_THUMBS_EVERY"));
                          if (getenv("CT_SHOTS_THUMBS_FROM")) thFrom = atoi(getenv("CT_SHOTS_THUMBS_FROM"));
                          if (getenv("CT_SHOTS_THUMBS_TO")) thTo = atoi(getenv("CT_SHOTS_THUMBS_TO"));
                          if (thn < 1) thn = 1; }
    if (th && w == 256 && h == 224 && (frameNo % thn) == 0 && frameNo >= thFrom && frameNo <= thTo) {
      uint8_t rec[6 + 128 * 112 * 3]; uint32_t fr = (uint32_t)frameNo; uint16_t lc = (uint16_t)loc;
      memcpy(rec, &fr, 4); memcpy(rec + 4, &lc, 2);
      for (int ty = 0; ty < 112; ty++) for (int tx = 0; tx < 128; tx++)
        for (int c = 0; c < 3; c++) {
          int v = fb[((ty * 2) * 256 + tx * 2) * 3 + c] + fb[((ty * 2) * 256 + tx * 2 + 1) * 3 + c]
                + fb[((ty * 2 + 1) * 256 + tx * 2) * 3 + c] + fb[((ty * 2 + 1) * 256 + tx * 2 + 1) * 3 + c];
          rec[6 + (ty * 128 + tx) * 3 + c] = (uint8_t)(v / 4);
        }
      fwrite(rec, sizeof rec, 1, th);
    } }
  if (!pre) return;
  int want = every > 0 && frameNo % every == 0;
  // CT_SHOTS_PAL=1: write the host's CGRAM SHADOW ($7E:0920, 512 bytes -- what the NMI uploads, C2/01A6) next to
  // each shot as <prefix>_f<N>.pal. The cartridge's side of the same bytes is `ct.exe --monitor 7E0920:512`.
  if (!want && at) {
    for (const char* p = at; *p; ) {
      if (atoi(p) == frameNo) { want = 1; break; }
      while (*p && *p != ',') p++;
      if (*p == ',') p++;
    }
  }
  if (at && getenv("CT_SHOTS_EXIT")) {                   // the last listed frame, reached -> ask the loop to stop
    int last = -1;
    for (const char* p = at; *p; ) { int v = atoi(p); if (v > last) last = v;
      while (*p && *p != ',') p++; if (*p == ',') p++; }
    if (last >= 0 && frameNo >= last) g_shotsExit = 1;
  }
  if (!want) return;
  char path[512]; snprintf(path, sizeof path, "%s_f%d.raw", pre, frameNo);
  FILE* of = fopen(path, "wb");
  if (of) { uint32_t wh[2] = { (uint32_t)w, (uint32_t)h };
            fwrite(wh, 4, 2, of); fwrite(fb, (size_t)w * h * 3, 1, of); fclose(of); }
  if (getenv("CT_SHOTS_RING")) fieldRingDump(pre, frameNo);   // <prefix>_f<n>.ring: the field's three tilemaps as this
                                                              //   image holds them ($6000-$77FF, words) + a byte a word: known
  if (getenv("CT_SHOTS_VRAM")) fieldVramShotDump(pre, frameNo);   // <prefix>_f<n>.vram / .wram: the VRAM image, the WRAM
  if (getenv("CT_SHOTS_PAL")) {
    const uint8_t* wr = CtWramSys(fieldWram());
    snprintf(path, sizeof path, "%s_f%d.pal", pre, frameNo);
    FILE* pf = fopen(path, "wb");
    if (pf) { if (wr) fwrite(wr + 0x0920, 1, 512, pf); fclose(pf); }
  }
  printf("shots: f%d loc=%03X %s\n", frameNo, loc, mode);
}

uint32_t ctFnv32(const uint8_t* p, size_t n) {          // FNV-1a, the suite's usual signature
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}

// The world runs on the host's WRAM (worldInit): the song shadows and the sound mailbox are CPU-global, and CtWram's
// flat 128 KB ($7E at 0, $7F at 0x10000) is the view world.c's `ram + 0x10000 + pc` script reads want. It is never
// freed here; it outlives every world and scene, as WRAM does.
// Painted cells (the scene adjustments, a mod): tools/map_editor.py paints blocks into the cells past a world map's own
// patch and saves ct_mapedits.dat: "CTME", u32 version, u32 count, [version 2: u8 fill[8], the era each world's sides
// are filled from, 0xFF = the default], then per edit u8 world, u8 layer (0 BG1, 1 BG2), u8 x, u8 y (the 96 x 64 grid),
// u8 block, u8 0. Read from CT_MAPEDITS, else the working folder, else the executable's, and re-read every 60 frames.
// The sides are the fill era's grids (600 A.D. by default) with the painted cells over them, drawn with the patch
// world's own blocks and tiles.
FILE* mapEditsOpen(void) {
  const char* e = getenv("CT_MAPEDITS");
  if (e && *e) return fopen(e, "rb");
  FILE* f = fopen("ct_mapedits.dat", "rb");
  if (!f) { char* base = SDL_GetBasePath(); char path[1024];
            snprintf(path, sizeof path, "%sct_mapedits.dat", base ? base : ""); SDL_free(base); f = fopen(path, "rb"); }
  return f;
}

// The sequence overlay's common init ($7E:3063, the first JSR of every `JML $C3:0000`), its WRAM half: the stores and
// fills of 3063 / 3092 / 30BD / 30E9 / 30F6 / 30F9, for the native entries (the title, the credits). It clears $1BF6,
// whose fade-out bit world 7's `28 00` leaves set (C2/20D1) and the next world's `29 01` tests (C2/2116). $3177's four
// sound commands are the title's sound model's (title_intro.c, audio.c). disasm/notes/sequence_table.md.
static void seqCommonInitWram(uint8_t* w, uint8_t seq) {
  if (!w) return;
  static const uint16_t Z[] = { 0x0380, 0x0381, 0x0390, 0x0392, 0x0394, 0x0391, 0x0393, 0x0395, 0x0396, 0x0388, 0x038D, 0x038C, 0x0366 };
  w[0x038E] = 0x04; w[0x038F] = 0x04;
  for (size_t i = 0; i < sizeof Z / sizeof Z[0]; i++) w[Z[i]] = 0;
  memset(w + 0x0000, 0, 0x0100);
  if (seq & 0x80) { memset(w + 0x0920, 0, 0x14E0); return; }
  memset(w + 0x0900, 0, 0x1500);
  if (!(seq & 0x20)) w[0x038A] = 0;
  memset(w + 0x0700, 0xE0, 0x0200);
  w[0x0013] = 0x00; w[0x0014] = 0x09;
}

// The $C3 overlay NMI's direct-page counter: C3/08D0 sets D = 0 and every NMI does `REP #20 / INC $08` (C3/090F), a
// 16-bit frame count the native title/credits machine (title_intro.c) does not keep and the sequences never read. The
// field does: C3/02DD (the seed) folds $0008 into $0386, so the field's window wipes depend on what the last sequence
// left there (sequence_table.md sec. 11.13). seqCommonInitWram clears the direct page first, so the count starts at 0.
static void seqNmiCount(void) {
  uint8_t* w = CtWramSys(fieldWram());
  unsigned v = ((unsigned)(w[0x08] | (w[0x09] << 8)) + 1u) & 0xFFFF;
  w[0x08] = (uint8_t)v; w[0x09] = (uint8_t)(v >> 8);
}

// The new-game 1000 A.D. overworld intro pan. It starts from the capture instant of saves/field_re/start_scene.state (the intro object
// snapshot and NG_PAN_START); the cutscene's own object scripts then move the camera (C2/066C, C2/0568 -> world.c
// obScroll): up (Y 331->187), up-left (X 376->312, Y ->112), settle, down-left (X ->264, Y ->192), and at frame
// NG_PAN_FRAMES the script asks for loc $10F (271).
#define NG_PAN_END NG_PAN_FRAMES
int g_itemDemo = 0;       // --itemdemo / CT_ITEMDEMO: seed a testable item-menu scenario at char-init

// The character sheet ($7E2600, 8 records x 0x50), seeded once per session. The ROM seeds it at new game (C2/956E) and
// it then lives in $2600 across scenes and battles (the battle writes HP/MP back at its end, C1/B442). The sheet is
// seeded on the first fieldLoad only and afterwards lives in $7E. A --loadwram or state load still overwrites $2600
// after fieldLoad. Mirrors g_carryParty/g_carryConfig2990 (ct_vm.c); gold, pendant and inventory keep their own seed.
int g_sheetSeeded = 0;    // the base sheets are seeded once; $2600 then lives in $7E

// A window's rows for the widescreen's assembly (fieldWideAssemble): the field's curtain and the overworld's window 1, its
// edges in the view's columns, scaled across the wide picture there; and the colour it shows.
uint8_t g_wipeOn[CAMH], g_wipeBd[3];
int16_t g_wipeL[CAMH], g_wipeR[CAMH];

// C2/03EF + C2/2C93, the world rebuilt after a screen of its own (the time gauge's C2/2665, the world map's C2/25F0);
// the Black Omen's packets (C2/2D91) are priced apart (owBlackOmenCyc). The cycle counts:
// disasm/notes/ow_time_gauge.md.
#ifndef CT_OW_2C93_REST
#endif
// The world map's picture (C2/631F: BGMODE 7, OBSEL 63): BG1 the mode-7 plane C2/63DF built, under the mosaic of `$1F`;
// the markers and the label OBJ; the backdrop CGRAM 0 with the fixed colour added, its blue a line at a time (C2/68F4's
// ramp). disasm/notes/ow_world_map.md.
#ifndef OW_MAP_FIXLINE
#endif


// The battle's OBJ palette per pixel (the sprites' colour math, battle_effects.c CtBattleFxObjMath). While the battle compose
// records it (g_bObjPalMask != NULL), every plot stamps its pixel with the OBJ palette the drawer is plotting with --
// g_bObjPalCur, the palette field (bits 1-3) of the OAM attribute the ROM gives those cells -- or 0xFF when the drawer is
// not a sprite (g_bObjPalCur < 0), so a pixel something else painted over is no sprite's any more.
static uint8_t* g_bObjPalMask = NULL;
int g_bObjPalCur = -1;
// The picture's owners (motion.h): while the field compositor draws, g_mot is this frame's record and every pixel it puts
// down says what it moves with -- g_motOwn for what plot() draws (the object being drawn), the map's own passes tag theirs.
CtMotFrame* g_mot;
int g_motOwn;
CtMotFrame g_motBuf[2];                   // this frame's record and the previous one's (hostPresent swaps them)
int g_motIdx;
int g_motViewX;                           // the 256-wide view's left in this frame's picture (the widescreen's sides)
// The widescreen field (settings.h widescreen): the field's compositor draws a picture wider than 256 -- the same passes,
// the camera FIELD_WX pixels further left -- and the 256-wide view in its middle is what the text box, the wipe and the
// rest draw on, as always. g_fw / g_fx are the picture being composed: its width and the view's left (256 / 0 outside
// the compositor, and always without the option).
// (FIELD_WMAX, the widest picture: field_host.h)
#define CT_TALL_HMAX 448                         // the display's picture's lines at most (hostDisplayPic: under 2 x 224)
int g_fw = CAMW, g_fx = 0;
static uint8_t g_wfb[FIELD_WMAX * CAMH * 3];     // the wide picture (the compositor's target while it is wide)
static uint8_t g_wide[FIELD_WMAX * CAMH * 3];    // the frame shown: the wide picture's sides around the finished view
// The widescreen battle (a mod): the arena composed wide -- the field map at the battle's row scroll, the room's end black,
// the flee mosaic, the effect layer's BG3 and colour math (CtBattleFxLayerComposeWide), the crit flash, the brightness --
// whose sides go round the battle's own 256 view (its combatants, HUD and popups stay the view's). 0 = not this frame.
static uint8_t g_bwFb[FIELD_WMAX * CAMH * 3], g_bwPre[FIELD_WMAX * CAMH * 3];   // (Pre: before the brightness)
static int g_bwW, g_bwX, g_bwXc;                  // (X: where the battle's 256 view stands in it; Xc: the middle)
static uint8_t g_bWorld[CAMW * CAMH * 3];         // the battle's view before its screen-fixed boxes (the results, the HUD)
uint8_t g_bBoxRow[CAMH];                   // (the view's rows those boxes drew, whole: 256 columns each)
static uint8_t g_bMotCanvas[CAMW * CAMH * 3];     // the battle's frames between: the arena before the combatants
static uint8_t g_bwBand[CAMH];                    // (the rows whose wide arena borrows an arena row's scroll: the HUD band's)
static int g_wideBeyond;                          // (this frame's fieldBeyondLayers past the room's edge, for the native drawer)
static int g_wideCut, g_wideCutL, g_wideCutR;     // (...and where it ends on each side: CtSceneLayers.cut)
static uint8_t g_seqWide[FIELD_WMAX * CAMH * 3];  // a translated stage's picture, wide (its PPU's side columns); 0 = none
static int g_seqWideW;
static uint8_t g_seqTall[FIELD_WMAX * CAMH * 3];  // ...its extra lines in the taller picture (seq_pic.h g_seqPicTallOut, R6)
static int g_seqTallW, g_seqTallTop, g_seqTallBottom;   // (this frame's: 0 = none)
static uint8_t g_motPic[FIELD_WMAX * CAMH * 3];  // the picture as the compositor left it, before the overlays
// The picture's width under the option: 224 lines at the aspect, with the pixel the picture options give (square, or the
// 4:3 television's 7:6). 256 = off, and always headless.
// "The display's" (settings.h CT_WIDE_DISPLAY; docs/ROADMAP.md R1): the picture's size in SNES pixels from the output's
// (the window's or the screen's, as the last draw found it) -- the largest whole factor k that fits 224 lines, then W = width
// / k (even, the 256 the least, FIELD_WMAX the most) and H = height / k lines (under 448). Returns k, or 0 when the option
// is off, the run is headless or the output is smaller than the SNES's picture.
static int hostDisplayPic(int* W, int* H) {
  const CtSettings* st = CtSettingsGet();
  if (!g_hostInteractive || st->widescreen != CT_WIDE_DISPLAY || g_hostOutH < CAMH || g_hostOutW < CAMW) return 0;
  int k = g_hostOutH / CAMH;
  while (k > 1 && g_hostOutW / k < CAMW) k--;
  int w = (g_hostOutW / k) & ~1, h = g_hostOutH / k;
  if (w > FIELD_WMAX) w = FIELD_WMAX;
  if (W) *W = w; if (H) *H = h;
  return k;
}
// The picture's height: 224, or the display's lines under that option (the game's 224 in its middle).
int hostPicH(void) { int h = CAMH; return hostDisplayPic(NULL, &h) ? h : CAMH; }
int hostWideW(void) {
  const CtSettings* st = CtSettingsGet();
  { int w = CAMW; if (hostDisplayPic(&w, NULL)) return w; }
  if (!g_hostInteractive || st->widescreen <= CT_WIDE_OFF || st->widescreen > CT_WIDE_21_9) return CAMW;
  static const double ar[] = { 0.0, 16.0 / 9.0, 16.0 / 10.0, 21.0 / 9.0 };
  double par = st->aspect == CT_ASPECT_4_3 ? 7.0 / 6.0 : 1.0;
  int w = ((int)(ar[st->widescreen] * CAMH / par + 0.5)) & ~1;
  return w < CAMW ? CAMW : w > FIELD_WMAX ? FIELD_WMAX : w;
}
// A 256-wide frame (a menu, the overworld, a battle, a sequence) in the widescreen's picture: centred, black sides.
static uint8_t g_pillar[FIELD_WMAX * CAMH * 3];
static const uint8_t* hostFitWidth(const uint8_t* img, int* w) {
  int W = hostWideW();
  if (*w >= W) return img;
  int x0 = (W - *w) / 2;
  memset(g_pillar, 0, (size_t)W * CAMH * 3);
  for (int y = 0; y < CAMH; y++) memcpy(g_pillar + ((size_t)y * W + x0) * 3, img + (size_t)y * *w * 3, (size_t)*w * 3);
  *w = W;
  return g_pillar;
}

// The picture at the internal scale (settings.h renderScale): the frame redrawn by CtMotRaster at k x 256 by k x 224 from
// its owners. At 1x (the default, and always headless) it is the composed frame itself.
static uint8_t* g_hostPic; static size_t g_hostPicN;
static const uint8_t* g_hostLastUp; static int g_hostLastUpW, g_hostLastUpH;   // what went to the screen last (F5's picture)
// The field's extra lines (a mod, the display's picture: docs/ROADMAP.md R2): the whole W x H picture the field drew for
// the frame being presented (fieldTallRows), with the game's 224 lines from row g_tallVy. g_tallNext: the field drew one
// for the picture it hands to hostPresentMot next; g_tallCur: the picture on the screen has one (hostPresentMot moves it).
static uint8_t* g_tallPic; static size_t g_tallN; static int g_tallW, g_tallH, g_tallVy, g_tallNext, g_tallCur;
static uint8_t g_tallPal[CT_MOT_W * 448];   // (per extra-line pixel: the OBJ palette on top, 0xFF = the map; the colour math)
static uint8_t g_tallCov[CT_MOT_W * 448];   // (...a fight's: the arena's layer under each pixel, for its effects)
static uint8_t g_tallMap[CT_MOT_W * 448];   // (...and 1 where it is the room's map: the colour math's operand; 0 past an edge)
// CT_TALL_NOFX (measurement): the extra lines without the per-line effects' rules (R4) -- the windows, the colour math,
// BG3's line scroll run over them -- for tools/display_tall_cmp.py's count of what they change.
static int tallNoFx(void) { static int v = -1; if (v < 0) v = getenv("CT_TALL_NOFX") ? 1 : 0; return v; }
// The game's 224 lines (at the internal scale h / 224) in the picture's own height (hostPicH): the field's extra lines
// around them where it drew them (g_tallCur: from row g_tallVy, each line k times), else centred with black above and
// below (the menus, the fights, the world map: R5-R6). The picture itself when the height is the game's.
static const uint8_t* hostPadH(const uint8_t* pic, int w, int* h) {
  static uint8_t* tall; static size_t tallN;
  const int H = hostPicH(), k = *h / CAMH;
  if (H <= CAMH || k < 1 || *h != CAMH * k) return pic;
  const int rows = g_tallCur && g_tallPic && g_tallH == H && g_tallW * k == w;
  const size_t n = (size_t)w * H * k * 3, row = (size_t)w * 3, top = (size_t)(rows ? g_tallVy : (H - CAMH) / 2) * k;
  if (tallN < n) { free(tall); tall = (uint8_t*)malloc(n); tallN = tall ? n : 0; }
  if (!tall) return pic;
  if (!rows) memset(tall, 0, n);
  else for (int y = 0; y < H; y++) {               // (the extra lines at k x k, nearest)
    if (y >= g_tallVy && y < g_tallVy + CAMH) continue;
    uint8_t* d = tall + (size_t)y * k * row; const uint8_t* s = g_tallPic + (size_t)y * g_tallW * 3;
    if (k == 1) memcpy(d, s, row);
    else { for (int x = 0; x < g_tallW; x++) for (int i = 0; i < k; i++) memcpy(d + ((size_t)x * k + i) * 3, s + (size_t)x * 3, 3);
           for (int i = 1; i < k; i++) memcpy(d + (size_t)i * row, d, row); }
  }
  memcpy(tall + top * row, pic, (size_t)*h * row);
  *h = H * k;
  return tall;
}
static void hostUpload(CtPresenter* pr, const uint8_t* pic, int w, int h) {
  pic = hostPadH(pic, w, &h);
  CtPresentSetPicSize(pr, w, h); CtPresentUpload(pr, pic);
  g_hostLastUp = pic; g_hostLastUpW = w; g_hostLastUpH = h;
}
// The title sequence's own picture (title_intro.h CtTitleIntroRenderEx): when a frame was the $C3 machine's, the host
// draws it itself at the options -- the mode-7 pendulum past the 256 columns (the widescreen), at k x, and between two
// frames with the matrix interpolated. g_hostTi is that frame's machine; g_hostTiPrev the latch the frame before it drew.
static const CtTitleIntro* g_hostTi;
// A sequence stage's picture between two frames (the frames between, a mod; seq_pic.h CtSeqPicBetween): the records of this
// frame and the one before, the stage's memories, and whether this frame's picture is one the drawer reproduces (it redrew
// it at t = 256 and got the frame, byte for byte -- else the frame is shown still, as before).
static CtSeqPicRec g_seqRecs[2]; static int g_seqRecIdx;
static const CtSeqPic* g_hostSeqMem; static int g_hostSeqOk;
static uint8_t g_hostSeqBuf[FIELD_WMAX * CAMH * 3];
static uint8_t* g_hostSeqK; static size_t g_hostSeqKN;   // (the picture at k x, CtSeqPicBetweenK)
static const CtSeqPicRec* hostSeqPrev(void) { return &g_seqRecs[g_seqRecIdx ^ 1]; }   // (not valid when that present drew no stage)
static struct CtTiLatch g_hostTiPrev; static int g_hostTiPrevOk, g_hostTiChain;
// CT_TALL_NOTITLE (measurement): the title's taller picture with black bands, as before R6.
static int tallNoTitle(void) { static int v = -1; if (v < 0) v = getenv("CT_TALL_NOTITLE") ? 1 : 0; return v; }
static void hostUploadPictureAt(CtPresenter* pr, const uint8_t* fb, int w, int t, int interp) {
  int k = g_hostInteractive ? CtSettingsGet()->renderScale : 1;
  if (k < 1) k = 1; if (k > 4) k = 4;
  if (interp && k == 1) k = 4;                     // (between two frames a whole pixel is too coarse a step)
  const int tallH = hostPicH() > CAMH && hostPicH() - CAMH <= CAMH && !tallNoTitle() ? hostPicH() : CAMH;
  if (g_hostTi && (k > 1 || hostWideW() > CAMW || t < 256 || tallH > CAMH)) {
    int W = hostWideW();
    size_t n = (size_t)W * k * tallH * k * 3;
    if (g_hostPicN < n) { free(g_hostPic); g_hostPic = (uint8_t*)malloc(n); g_hostPicN = g_hostPic ? n : 0; }
    if (g_hostPic) {                               // (the taller picture: the pendulum's plane past the top and bottom, R6)
      const int top = (tallH - CAMH) / 2;
      CtTitleIntroRenderTall(g_hostTi, g_hostTiPrevOk ? &g_hostTiPrev : NULL, t, g_hostPic, W, (W - CAMW) / 2, k, top, tallH - CAMH - top);
      hostUpload(pr, g_hostPic, W * k, tallH * k);
      return;
    }
  }
  g_seqPicBetweenWhole = getenv("CT_SEQBETWEEN_WHOLE") != NULL;
  if (g_hostSeqOk && t < 256 && g_hostSeqMem && k > 1 && !g_seqPicBetweenWhole) {   // a stage's picture between its
    const int sw = CAMW + 2 * g_seqRecs[g_seqRecIdx].side, W = sw > hostWideW() ? sw : hostWideW(); //  two frames, its places
    size_t n = (size_t)W * k * CAMH * k * 3;                                                         //  k times finer
    if (g_hostSeqKN < (size_t)sw * k * CAMH * k * 3) {
      free(g_hostSeqK); g_hostSeqK = (uint8_t*)malloc((size_t)sw * k * CAMH * k * 3); g_hostSeqKN = g_hostSeqK ? (size_t)sw * k * CAMH * k * 3 : 0; }
    if (g_hostPicN < n) { free(g_hostPic); g_hostPic = (uint8_t*)malloc(n); g_hostPicN = g_hostPic ? n : 0; }
    if (g_hostPic && g_hostSeqK && CtSeqPicBetweenK(g_hostSeqMem, &g_seqRecs[g_seqRecIdx], hostSeqPrev(), t, k, g_hostSeqK)) {
      const int x0 = (W - sw) / 2 * k;                   // (pillarboxed as hostFitWidth does)
      if (W > sw) memset(g_hostPic, 0, n);
      for (int y = 0; y < CAMH * k; y++)
        memcpy(g_hostPic + ((size_t)y * W * k + x0) * 3, g_hostSeqK + (size_t)y * sw * k * 3, (size_t)sw * k * 3);
      hostUpload(pr, g_hostPic, W * k, CAMH * k);
      return;
    }
  }
  if (g_hostSeqOk && t < 256 && g_hostSeqMem &&     // (at 1x: whole pixels)
      CtSeqPicBetween(g_hostSeqMem, &g_seqRecs[g_seqRecIdx], hostSeqPrev(), t, g_hostSeqBuf)) {
    fb = g_hostSeqBuf; w = CAMW + 2 * g_seqRecs[g_seqRecIdx].side;
  }
  fb = hostFitWidth(fb, &w);
  if (k == 1) { hostUpload(pr, fb, w, CAMH); return; }
  size_t n = (size_t)w * k * CAMH * k * 3;
  if (g_hostPicN < n) { free(g_hostPic); g_hostPic = (uint8_t*)malloc(n); g_hostPicN = g_hostPic ? n : 0; }
  if (!g_hostPic) { hostUpload(pr, fb, w, CAMH); return; }
  // the frames between: natively where the frame allows it (fieldnative.c), else the reprojection
  // (between two frames, the newest one too: the continuous places trail the drawn ones, so t = 256 is theirs as well --
  //  not interpolating, the frame as drawn)
  const int noFrac = g_ctMotNoFrac; if (!interp) g_ctMotNoFrac = 1;
  if (!((t < 256 || interp) && !getenv("CT_NATIVE_OFF") && (CtFieldRasterNative(&g_motBuf[g_motIdx], &g_motBuf[g_motIdx ^ 1], fb, w, t, k, g_hostPic) ||
                                                           owRasterNative(&g_motBuf[g_motIdx], &g_motBuf[g_motIdx ^ 1], fb, w, t, k, g_hostPic))))
    CtMotRaster(&g_motBuf[g_motIdx], &g_motBuf[g_motIdx ^ 1], fb, w, t, k, g_hostPic);
  g_ctMotNoFrac = noFrac;
  hostUpload(pr, g_hostPic, w * k, CAMH * k);
}
static void hostUploadPicture(CtPresenter* pr, const uint8_t* fb) { hostUploadPictureAt(pr, fb, CAMW, 256, 0); }
// This frame's picture is the title machine's: the latch it drew from, and the one before it (if that frame drew it too).
static void hostTitleDrew(const CtTitleIntro* ti) {
  static struct CtTiLatch last; static int lastOk;
  if (!g_hostTiChain) lastOk = 0;                  // (the chain broke: the frame before drew no title)
  { static int lastMode = -1;                      // ...or another BG mode: the pendulum's mode 7 -> the logo's mode 2 --
    if (ti->mode != lastMode) lastOk = 0;          //   its BG1 scroll is another layer's, and a frame between drew the
    lastMode = ti->mode; }                         //   parked TRIGGER halfway onto the screen (a flash)
  g_hostTiPrev = last; g_hostTiPrevOk = lastOk;
  last = ti->l; lastOk = 1;
  g_hostTi = ti;
  if (getenv("CT_TITLEEX_CHECK")) {                // (check) the host's render at 1x, no shift, no motion == the ROM's picture
    static uint8_t a[CAMW * CAMH * 3], b[CAMW * CAMH * 3]; static long frames, bad, px;
    CtTitleIntroRender(ti, a, CAMW, CAMH); CtTitleIntroRenderEx(ti, NULL, 256, b, CAMW, 0, 1);
    long d = 0; for (int i = 0; i < CAMW * CAMH * 3; i += 3) if (memcmp(a + i, b + i, 3)) d++;
    frames++; if (d) { bad++; px += d; }
    if (frames % 200 == 0) printf("titleex: %ld frames, %ld differ (%ld px), mode %d\n", frames, bad, px, ti->mode);
  }
  if (getenv("CT_TITLEEX_TRACE")) {                // (probe) per title frame: its scroll, and the pixels the frame halfway to
    static int n; static uint8_t *cur, *half, *last; const int W = 398, k = 1;   //   it (t = 128) has that are in neither
    if (!cur) { cur = (uint8_t*)calloc((size_t)W * CAMH * 3, 1); half = (uint8_t*)malloc((size_t)W * CAMH * 3);   // this frame nor
                last = (uint8_t*)calloc((size_t)W * CAMH * 3, 1); }                                              // the one before
    long odd = 0, moved = 0;
    if (cur && half && last) {
      memcpy(last, cur, (size_t)W * CAMH * 3);
      CtTitleIntroRenderEx(ti, NULL, 256, cur, W, (W - CAMW) / 2, k);
      CtTitleIntroRenderEx(ti, g_hostTiPrevOk ? &g_hostTiPrev : NULL, 128, half, W, (W - CAMW) / 2, k);
      for (int i = 0; i < W * CAMH; i++) {
        int dc = memcmp(half + i * 3, cur + i * 3, 3) != 0, dl = memcmp(half + i * 3, last + i * 3, 3) != 0;
        if (dc && dl) odd++;
        if (memcmp(cur + i * 3, last + i * 3, 3)) moved++;
      }
    }
    printf("titletrace: %d mode %d bg1h %d bg1v %d tm %02X moved %ld half-odd %ld\n", n++, ti->mode, ti->l.bg1h, ti->l.bg1v, ti->tm, moved, odd); }
  if (getenv("CT_TITLEEX_BENCH")) {                // (probe) the host's render at 4x, 16:9 wide, between two frames: ms a render
    static uint8_t* big; static double ms[8]; static int n[8];
    const int W = 398, k = 4, md = ti->mode & 7;
    if (!big) big = (uint8_t*)malloc((size_t)W * k * CAMH * k * 3);
    double t0 = hostNowMs();
    if (big) CtTitleIntroRenderEx(ti, g_hostTiPrevOk ? &g_hostTiPrev : NULL, 128, big, W, (W - CAMW) / 2, k);
    ms[md] += hostNowMs() - t0; n[md]++;
    if (n[md] % 200 == 0) printf("titleex-bench: mode %d %.2f ms/render (%d renders)\n", md, ms[md] / n[md], n[md]);
  }
}
// The frames between (settings.h interpolate): the game keeps its 60 frames a second -- the logic, the sound, the pacing
// (hostPace) are untouched -- and the field's picture is presented at the screen's rate in between. Frame N's slot is the
// 16.7 ms from its due time; a present at fraction t of it shows the camera and every object t of the way from where
// frame N-1 had them to where N has them (CtMotRaster from the owners). That is one frame of delay: N is reached as
// N+1 is computed. Only where it can show anything: an interactive run, a screen faster than 60 Hz (or no vsync).
static int hostRefreshHz(CtPresenter* pr) {
  static int hz = 60, age = 0;
  if (age-- <= 0) {                                // (re-read now and then: the window may move to another display)
    SDL_DisplayMode m; int d = SDL_GetWindowDisplayIndex(CtPresentWindow(pr));
    hz = (d >= 0 && SDL_GetCurrentDisplayMode(d, &m) == 0 && m.refresh_rate > 0) ? m.refresh_rate : 60;
    age = 120;
  }
  return hz;
}
static int hostInterp(CtPresenter* pr) {
  const CtSettings* st = CtSettingsGet();
  if (!g_hostInteractive || g_noPace || !st->interpolate || getenv("CT_OVERLAY_SHOT")) return 0;
  return !st->vsync || hostRefreshHz(pr) > 61;
}
// CT_INTERP_TRACE=1: every 300 frames, the presents a frame got and the redraw's cost
static long g_interpPresents, g_interpFrames; static double g_interpMs;
// CT_MOTCHECK=1 (=2: every frame): the owners against the game itself. Each frame that moved is put back where the
// previous frame had everything (CtMotRaster at t = 0, 1x) and compared with the previous frame as the game composed it.
// What still differs is what the owners cannot explain: an animation's new pose, a tile that animated, a pixel whose
// owner is wrong. Printed at the exit beside the plain difference of the two frames.
static int g_motCheck = -1;
static long g_motChkFrames, g_motChkPlain, g_motChkReproj;
static uint8_t g_motPrevFb[FIELD_WMAX * CAMH * 3]; static int g_motPrevOk, g_motPrevW;
static void motCheckReport(void) {
  if (!g_motChkFrames) { printf("motion: no frame moved\n"); return; }
  printf("motion: %ld frames moved; pixels off the previous frame: plain %ld/frame, reprojected %ld/frame (%.1f%%)\n",
         g_motChkFrames, g_motChkPlain / g_motChkFrames, g_motChkReproj / g_motChkFrames,
         g_motChkPlain ? 100.0 * (double)g_motChkReproj / (double)g_motChkPlain : 0.0);
}
static void motCheck(const CtMotFrame* cur, const CtMotFrame* prev, const uint8_t* fb, int w, int frameNo) {
  if (g_motCheck < 0) { const char* e = getenv("CT_MOTCHECK"); g_motCheck = e && *e ? atoi(e) : 0; if (g_motCheck) atexit(motCheckReport); }
  if (!g_motCheck) return;
  static uint8_t back[FIELD_WMAX * CAMH * 3];
  if (g_motPrevOk && g_motPrevW == w && cur->valid && prev->valid) {
    g_ctMotNoFrac = 1; CtMotRaster(cur, prev, fb, w, 0, 1, back); g_ctMotNoFrac = 0;
    if (memcmp(back, fb, (size_t)w * CAMH * 3) ||       // something moved (or the frame CT_MOTDUMP names: a still frame
        (getenv("CT_MOTDUMP") && atoi(getenv("CT_MOTDUMP")) == frameNo)) {   //  still has frames between, a slow pan's)
      long plain = 0, rep = 0;
      for (int i = 0; i < w * CAMH; i++) {
        const uint8_t* p = g_motPrevFb + i * 3;
        if (memcmp(fb + i * 3, p, 3)) plain++;
        if (memcmp(back + i * 3, p, 3)) rep++;
      }
      g_motChkFrames++; g_motChkPlain += plain; g_motChkReproj += rep;
      { const char* dm = getenv("CT_MOTDUMP");      // CT_MOTDUMP=<frame>: build/_mot_{prev,cur,back,own}.ppm
        if (dm && atoi(dm) == frameNo) {
          const uint8_t* img[3] = { g_motPrevFb, fb, back }; const char* nm[4] = { "prev", "cur", "back", "own" };
          static uint8_t ownRgb[FIELD_WMAX * CAMH * 3];
          for (int i = 0; i < w * CAMH; i++) { int o = cur->own[i];
            ownRgb[i * 3] = (uint8_t)(o == CT_MOT_FIXED ? 255 : (o & CT_MOT_FRONT) ? 255 : 0);
            ownRgb[i * 3 + 1] = (uint8_t)(o == CT_MOT_BG1 ? 90 : o == CT_MOT_BG2 ? 150 : o == CT_MOT_BG3 ? 220 : (o == CT_MOT_BG1F || o == CT_MOT_BG2F) ? 255 : 0);
            ownRgb[i * 3 + 2] = (uint8_t)((o & 0x7F) >= CT_MOT_SPR ? 80 + (o & 0x7F) * 8 : (o == CT_MOT_CAPB || o == CT_MOT_CAPF) ? 255 : 0); }
          for (int k = 0; k < 4; k++) { char path[64]; snprintf(path, sizeof path, "build/_mot_%s.ppm", nm[k]);
            FILE* pf = fopen(path, "wb"); if (!pf) continue;
            fprintf(pf, "P6\n%d %d\n255\n", w, CAMH); fwrite(k < 3 ? img[k] : ownRgb, 1, (size_t)w * CAMH * 3, pf); fclose(pf); }
          static uint8_t big[FIELD_WMAX * 4 * CAMH * 4 * 3];   // ...and the frames between at 4x: _mot_t000.ppm .. _mot_t256.ppm
          int step = getenv("CT_MOTDUMP_STEP") ? atoi(getenv("CT_MOTDUMP_STEP")) : 64; if (step < 1) step = 64;   // (every t-th)
          for (int t = 0; t <= 256; t = t < 256 && t + step > 256 ? 256 : t + step) { char path[64]; snprintf(path, sizeof path, "build/_mot_t%03d.ppm", t);
            if (!(CtFieldRasterNative(cur, prev, fb, w, t, 4, big) || owRasterNative(cur, prev, fb, w, t, 4, big))) CtMotRaster(cur, prev, fb, w, t, 4, big);
            FILE* pf = fopen(path, "wb"); if (!pf) continue;
            fprintf(pf, "P6\n%d %d\n255\n", w * 4, CAMH * 4); fwrite(big, 1, (size_t)w * 4 * CAMH * 4 * 3, pf); fclose(pf); } } }
      if (g_motCheck > 1) printf("motion: f%d cam (%d,%d) %d objects: plain %ld, reprojected %ld\n", frameNo,
                                 cur->camX - prev->camX, cur->camY - prev->camY, cur->nspr, plain, rep);
      if (g_motCheck > 2) printf("motion:   cam %d,%d -> %d,%d o2 %d,%d -> %d,%d o3 %d,%d -> %d,%d bg3 %d,%d -> %d,%d\n",
                                 prev->camX, prev->camY, cur->camX, cur->camY, prev->o2x, prev->o2y, cur->o2x, cur->o2y,
                                 prev->o3x, prev->o3y, cur->o3x, cur->o3y, prev->bg3X, prev->bg3Y, cur->bg3X, cur->bg3Y);
      if (g_motCheck > 3) { printf("motion:   q cam %.3f,%.3f spr", cur->qcx, cur->qcy);
                            for (int i = 0; i < cur->nspr && i < 12; i++) printf(" %d@%d,%d(%.3f,%.3f)", cur->sprKey[i], cur->sprX[i], cur->sprY[i], cur->qsx[i], cur->qsy[i]); printf("\n"); }
    }
  }
  memcpy(g_motPrevFb, fb, (size_t)w * CAMH * 3); g_motPrevOk = 1; g_motPrevW = w;
}
// Present this frame's picture (`w` wide: 256, or the widescreen field's), `motion` = its owners were recorded.
static const uint8_t* g_lastShown; static int g_lastShownW = CAMW;   // the frame last presented (the probe redraws it)
// F5's pictures (debug): ct_debug_NNN_frame.ppm = the frame the game composed (1x), ct_debug_NNN_screen.ppm = what was on
// the screen (the internal scale's picture or a frame between, when a mod draws one), and one line in ct_debug_log.txt with
// the two motion frames the screen's picture was drawn from -- so a picture the F5 state does not bring back (the
// presenter's, outside the WRAM and the VM) can still be read.
static void hostDebugPictures(int n) {
  char p[64];
  if (g_lastShown) { snprintf(p, sizeof p, "ct_debug_%03d_frame.ppm", n); FILE* f = fopen(p, "wb");
    if (f) { fprintf(f, "P6 %d %d 255 ", g_lastShownW, CAMH); fwrite(g_lastShown, 1, (size_t)g_lastShownW * CAMH * 3, f); fclose(f); } }
  if (g_hostLastUp) { snprintf(p, sizeof p, "ct_debug_%03d_screen.ppm", n); FILE* f = fopen(p, "wb");
    if (f) { fprintf(f, "P6 %d %d 255 ", g_hostLastUpW, g_hostLastUpH); fwrite(g_hostLastUp, 1, (size_t)g_hostLastUpW * g_hostLastUpH * 3, f); fclose(f); } }
  FILE* lf = fopen("ct_debug_log.txt", "a");
  if (!lf) return;
  for (int i = 0; i < 2; i++) { const CtMotFrame* m = &g_motBuf[i];
    fprintf(lf, "     motion[%d]%s valid %d scene %X cam (%d,%d) o2 (%d,%d) o3 (%d,%d) native %d own[0] %02X\n", i,
            i == g_motIdx ? " (next)" : "", m->valid, m->scene, m->camX, m->camY, m->o2x, m->o2y, m->o3x, m->o3y,
            m->native != NULL, m->own[0]); }
  fprintf(lf, "     screen %dx%d settings: render_scale %d interpolation %d\n", g_hostLastUpW, g_hostLastUpH,
          CtSettingsGet()->renderScale, CtSettingsGet()->interpolate);
  fclose(lf);
}
static int g_presentFrame0 = 0;                   // the first present's number: the main loop's first frame (the attract
                                                  //   vehicle's -27), so the probes below name the frames as CT_SHOTS does
// This present's frame as a stage's picture: is it the one the stage's compositor recorded (CtSeqPicBetween at t = 256 gives
// the frame shown)? CT_SEQBETWEENCHECK=1 (check; =2 lists the frames): the same question on every stage frame of a headless
// run, and what the drawer does between -- at exit, `seqbetween: N stage frames, D differ at t=256; M moved between (K of
// them back on the previous frame at t=0); lines still S, moved V, past the reach C`.
static int g_seqChk = -1; static long g_seqChkN, g_seqChkBad, g_seqChkMoved, g_seqChkBack;
static long g_seqChkKBad, g_seqChkKFiner, g_seqChkKPics;   // (the same at 4x: CtSeqPicBetweenK)
static long g_seqChkM7Finer;                               // (mode 7's centre and scroll finer than a step at t = 128)
static void hostSeqReport(void) {
  printf("seqbetween: %ld stage frames, %ld differ at t=256; %ld moved between (%ld of them back on the previous frame at t=0); "
         "lines still %ld, moved %ld, past the reach %ld\n", g_seqChkN, g_seqChkBad, g_seqChkMoved, g_seqChkBack,
         g_seqPicBetweenStat[0], g_seqPicBetweenStat[1], g_seqPicBetweenStat[2]);
  printf("seqbetween at 4x: %ld differ at t=256 from the frame's pixels 4 x 4; %ld of the moved finer than a pixel at t=128 "
         "(%ld whole-pixel pictures drawn for them)\n", g_seqChkKBad, g_seqChkKFiner, g_seqChkKPics);
  printf("seqbetween mode 7: %ld of the moved drawn otherwise at t=128 with the centre and scroll finer than a step\n", g_seqChkM7Finer);
}
// (the check's) does the 4x picture `k4` hold, pixel for pixel, the 1x picture `one` (w x CAMH) each 4 x 4?
static int hostSeqIs4x(const uint8_t* k4, const uint8_t* one, int w) {
  for (int y = 0; y < CAMH * 4; y++)
    for (int x = 0; x < w * 4; x++)
      if (memcmp(k4 + ((size_t)y * w * 4 + x) * 3, one + ((size_t)(y >> 2) * w + (x >> 2)) * 3, 3)) return 0;
  return 1;
}
static void hostSeqFrame(const CtMotFrame* cur, const uint8_t* fb, int w, int interp, int frameNo) {
  static uint8_t prevFb[FIELD_WMAX * CAMH * 3]; static int prevW; static long presentNo, prevNo = -9;
  presentNo++;
  if (g_seqChk < 0) { g_seqChk = getenv("CT_SEQBETWEENCHECK") ? atoi(getenv("CT_SEQBETWEENCHECK")) : 0; if (g_seqChk) atexit(hostSeqReport); }
  const CtSeqPicRec* rc = &g_seqRecs[g_seqRecIdx];
  g_hostSeqOk = 0;
  g_seqPicBetweenWhole = getenv("CT_SEQBETWEEN_WHOLE") != NULL;
  if (!(interp || g_seqChk) || cur->valid || g_hostTi || !g_hostSeqMem || !rc->valid || w != CAMW + 2 * rc->side) return;
  long stat[3]; memcpy(stat, g_seqPicBetweenStat, sizeof stat);
  if (!CtSeqPicBetween(g_hostSeqMem, rc, hostSeqPrev(), 256, g_hostSeqBuf)) return;
  g_hostSeqOk = !memcmp(g_hostSeqBuf, fb, (size_t)w * CAMH * 3);
  memcpy(g_seqPicBetweenStat, stat, sizeof stat);
  if (!g_seqChk) return;
  g_seqChkN++; if (!g_hostSeqOk) g_seqChkBad++;
  static uint8_t* k4; if (!k4) k4 = (uint8_t*)malloc((size_t)FIELD_WMAX * 4 * CAMH * 4 * 3);
  { long st[3]; memcpy(st, g_seqPicBetweenStat, sizeof st);
    if (k4 && g_hostSeqOk && CtSeqPicBetweenK(g_hostSeqMem, rc, hostSeqPrev(), 256, 4, k4) && !hostSeqIs4x(k4, fb, w)) g_seqChkKBad++;
    memcpy(g_seqPicBetweenStat, st, sizeof st); }
  if (!g_hostSeqOk && g_seqChk > 1) printf("seqbetween: f%d differs at t=256\n", frameNo);
  if (g_hostSeqOk && hostSeqPrev()->valid) {
    static uint8_t half[FIELD_WMAX * CAMH * 3];
    CtSeqPicBetween(g_hostSeqMem, rc, hostSeqPrev(), 128, half);
    if (memcmp(half, fb, (size_t)w * CAMH * 3)) {
      g_seqChkMoved++;
      { long st[3]; memcpy(st, g_seqPicBetweenStat, sizeof st);
        static uint8_t whole[FIELD_WMAX * CAMH * 3];
        const int wh = g_seqPicBetweenWhole; g_seqPicBetweenWhole = 1;
        if (CtSeqPicBetween(g_hostSeqMem, rc, hostSeqPrev(), 128, whole) && memcmp(whole, half, (size_t)w * CAMH * 3)) g_seqChkM7Finer++;
        g_seqPicBetweenWhole = wh;
        if (k4 && CtSeqPicBetweenK(g_hostSeqMem, rc, hostSeqPrev(), 128, 4, k4) && !hostSeqIs4x(k4, half, w)) {
          g_seqChkKFiner++; g_seqChkKPics += g_seqPicBetweenPics; }
        memcpy(g_seqPicBetweenStat, st, sizeof st); }
      memcpy(stat, g_seqPicBetweenStat, sizeof stat);
      CtSeqPicBetween(g_hostSeqMem, rc, hostSeqPrev(), 0, half);
      memcpy(g_seqPicBetweenStat, stat, sizeof stat);
      int back = prevNo == presentNo - 1 && prevW == w && !memcmp(half, prevFb, (size_t)w * CAMH * 3);
      if (back) g_seqChkBack++;
      if (g_seqChk > 1) printf("seqbetween: f%d moved between%s\n", frameNo, back ? ", t=0 is the previous frame" : "");
      { const char* d = getenv("CT_SEQBETWEEN_DUMP");            // (probe) <prefix>@<frame>: that frame's t = 0, 128 and the frame
        if (d && strchr(d, '@') && atoi(strchr(d, '@') + 1) == frameNo) {
          for (int q = 0; q < 3; q++) {
            char path[600]; snprintf(path, sizeof path, "%.*s_t%d.ppm", (int)(strchr(d, '@') - d), d, q * 128);
            if (q < 2) CtSeqPicBetween(g_hostSeqMem, rc, hostSeqPrev(), q * 128, half);
            FILE* pf = fopen(path, "wb");
            if (pf) { fprintf(pf, "P6 %d %d 255 ", w, CAMH); fwrite(q < 2 ? half : fb, 1, (size_t)w * CAMH * 3, pf); fclose(pf); } }
          if (k4 && CtSeqPicBetweenK(g_hostSeqMem, rc, hostSeqPrev(), 128, 4, k4)) {   // (...and t = 128 at 4x)
            char path[600]; snprintf(path, sizeof path, "%.*s_k4_t128.ppm", (int)(strchr(d, '@') - d), d);
            FILE* pf = fopen(path, "wb");
            if (pf) { fprintf(pf, "P6 %d %d 255 ", w * 4, CAMH * 4); fwrite(k4, 1, (size_t)w * 4 * CAMH * 4 * 3, pf); fclose(pf); } }
          memcpy(g_seqPicBetweenStat, stat, sizeof stat); } }
    }
  }
  memcpy(prevFb, fb, (size_t)w * CAMH * 3); prevW = w; prevNo = presentNo;
}
// ...and the next frame's record: the other one, empty until a stage draws into it.
static void hostSeqNext(int interp) {
  g_seqRecIdx ^= 1; g_seqRecs[g_seqRecIdx].valid = 0;
  g_seqPicRec = (interp || g_seqChk > 0) ? &g_seqRecs[g_seqRecIdx] : NULL;
}
static void hostPresentMot(CtPresenter* pr, const uint8_t* fb, int w, int motion) {
  static int frameNo = INT_MIN;
  if (frameNo == INT_MIN) frameNo = g_presentFrame0;
  g_lastShown = fb; g_lastShownW = w;
  g_tallCur = g_tallNext; g_tallNext = 0;          // (the field's extra lines go with its picture, and only with it)
  { static const char* ws = (const char*)1; static int wsEvery = 0, wsFrom = 0;   // CT_WIDESHOTS=<prefix> (probe): every
    if (ws == (const char*)1) { ws = getenv("CT_WIDESHOTS");                     //   CT_WIDESHOTS_EVERY (60) presented frames
      wsEvery = getenv("CT_WIDESHOTS_EVERY") ? atoi(getenv("CT_WIDESHOTS_EVERY")) : 60;   // from CT_WIDESHOTS_FROM, the
      wsFrom = getenv("CT_WIDESHOTS_FROM") ? atoi(getenv("CT_WIDESHOTS_FROM")) : 0; }    //   picture as presented (its
    if (ws && wsEvery > 0 && frameNo >= wsFrom && (frameNo - wsFrom) % wsEvery == 0) {    //   width), raw like CT_SHOTS
      char path[600]; snprintf(path, sizeof path, "%s_f%d.raw", ws, frameNo);
      FILE* f = fopen(path, "wb");
      if (f) { int ph = CAMH; const uint8_t* pp = hostPadH(fb, w, &ph);   // (at the picture's own height: the display's)
               uint32_t wh[2] = { (uint32_t)w, (uint32_t)ph }; fwrite(wh, 4, 2, f); fwrite(pp, 1, (size_t)w * ph * 3, f); fclose(f); } } }
  { static int pt = -1; if (pt < 0) pt = getenv("CT_PRESENTTRACE") ? 1 : 0;   // CT_PRESENTTRACE=1: each present's number
    if (pt) printf("present: f%d w%d motion %d title %d\n", frameNo, w, motion, g_hostTi != NULL); }
  CtMotFrame* cur = &g_motBuf[g_motIdx];
  if (!motion || cur->w != w) cur->valid = 0;
  CtMotFit(cur);                                   // the self-scrolling layers' continuous offsets
  { static int nc = -1; static long ncFrames, ncBad, ncPx; static int ncDumped;   // CT_NATIVECHECK=1 (check): the native
    if (nc < 0) nc = getenv("CT_NATIVECHECK") ? 1 : 0;                         //   drawer at t = 256, 1x == the frame
    static uint8_t nb[FIELD_WMAX * CAMH * 3];
    { static int cen = -1; if (cen < 0) cen = getenv("CT_NATIVE_CENSUS") ? 1 : 0;   // (probe) how each frame's in-betweens
      if (cen) {                                                                     //   would be drawn, per scene, at exit
        enum { CEN_N = 64 }; static int sc[CEN_N], cnt[CEN_N][4], ns; static int armed;
        int kind = !cur->valid ? 3 : cur->native ? 0 : cur->owNative ? 1 : 2;
        { static int runK = -1, runFrom; int k2 = kind == 3 && g_hostTi ? 4 : kind;   // ...and the runs of frames of a kind
          if (k2 != runK) { if (runK >= 0 && frameNo - runFrom >= 8) printf("native-census-run: f%d-f%d %s\n", runFrom, frameNo - 1,
                              runK == 0 ? "field" : runK == 1 ? "overworld" : runK == 2 ? "reprojected" : runK == 3 ? "still" : "sequence");
                            runK = k2; runFrom = frameNo; } }
        int key = cur->valid ? cur->scene : -1, j = 0;
        while (j < ns && sc[j] != key) j++;
        if (j == ns && ns < CEN_N) sc[ns++] = key;
        if (j < CEN_N) cnt[j][kind]++;
        if (!armed) { armed = 1; }
        if (frameNo % 1000 == 999) { for (int q = 0; q < ns; q++)
            printf("native-census: f%d scene %X field %d overworld %d reprojected %d still %d\n", frameNo, sc[q], cnt[q][0], cnt[q][1], cnt[q][2], cnt[q][3]);
          memset(cnt, 0, sizeof cnt); ns = 0; } } }
    if (getenv("CT_NATIVE_BENCH") && cur->valid) {   // (probe) a frame between at 4x, ms a draw, field and overworld apart
      static uint8_t* big; static double ms[2]; static long n[2];
      if (!big) big = (uint8_t*)malloc((size_t)FIELD_WMAX * 4 * CAMH * 4 * 3);
      double t0 = hostNowMs(); int kind = -1;
      if (big && cur->native && CtFieldRasterNative(cur, &g_motBuf[g_motIdx ^ 1], fb, w, 128, 4, big)) kind = 0;
      else if (big && cur->owNative && owRasterNative(cur, &g_motBuf[g_motIdx ^ 1], fb, w, 128, 4, big)) kind = 1;
      if (kind >= 0) { ms[kind] += hostNowMs() - t0;
        if (++n[kind] % 200 == 0) printf("native-bench: %s %d wide, %.2f ms a draw (%ld draws)\n", kind ? "overworld" : "field", w, ms[kind] / n[kind], n[kind]); }
    }
    if (nc) g_ctMotNoFrac = 1;                      // (the drawers' own fidelity: the frame's whole places, no continuous ones)
    if (nc && cur->valid && !cur->native && cur->owNative && owRasterNative(cur, &g_motBuf[g_motIdx ^ 1], fb, w, 256, 1, nb)) {
      static long owFrames, owBad, owPx;              // (the overworld's, apart: the field's line keeps its own count)
      long d = 0; for (int i = 0; i < w * CAMH; i++) if (memcmp(nb + i * 3, fb + i * 3, 3)) d++;
      owFrames++; if (d) { owBad++; owPx += d; }
      if (d && getenv("CT_NATIVECHECK")[0] == '2') printf("nativediff-ow: f%d scene %X px %ld\n", frameNo, cur->scene, d);
      if (d && owBad == 1) { FILE* pf = fopen("build/_native_ow_mine.ppm", "wb");
        if (pf) { fprintf(pf, "P6 %d %d 255 ", w, CAMH); fwrite(nb, 1, (size_t)w * CAMH * 3, pf); fclose(pf); }
        pf = fopen("build/_native_ow_fb.ppm", "wb");
        if (pf) { fprintf(pf, "P6 %d %d 255 ", w, CAMH); fwrite(fb, 1, (size_t)w * CAMH * 3, pf); fclose(pf); } }
      if (owFrames % 100 == 0) printf("nativecheck-ow: %ld frames, %ld differ, %ld px\n", owFrames, owBad, owPx);
    }
    if (nc && cur->valid && cur->native && CtFieldRasterNative(cur, &g_motBuf[g_motIdx ^ 1], fb, w, 256, 1, nb)) {
      long d = 0; for (int i = 0; i < w * CAMH; i++) if (memcmp(nb + i * 3, fb + i * 3, 3)) d++;
      ncFrames++; if (d) { ncBad++; ncPx += d; }
      if (cur->nativeFx) {                             // (the frames with the iris / colour window / caption plane, apart too)
        static long fxFrames, fxBad, fxPx; const CtFieldNativeFx* fx = (const CtFieldNativeFx*)cur->nativeFx;
        fxFrames++; if (d) { fxBad++; fxPx += d; }
        if (fxFrames % 100 == 0) printf("nativecheck-fx: %ld frames (iris %d colour %d caption %d now), %ld differ, %ld px\n",
                                        fxFrames, fx->irisOn, fx->colOn, fx->capOn, fxBad, fxPx); }
      if (d && nc && getenv("CT_NATIVECHECK")[0] == '2') printf("nativediff: f%d scene %X px %ld\n", frameNo, cur->scene, d);
      { const char* ds = getenv("CT_NATIVEDUMP_SCENE"); if (ds && (int)strtol(ds, NULL, 16) != cur->scene) d = d ? -d : 0; }
      if (d > 0 && !ncDumped && ncBad >= 1) { ncDumped = 1;
        FILE* pf = fopen("build/_native_mine.ppm", "wb"); if (pf) { fprintf(pf, "P6 %d %d 255 ", w, CAMH); fwrite(nb, 1, (size_t)w * CAMH * 3, pf); fclose(pf); }
        pf = fopen("build/_native_fb.ppm", "wb"); if (pf) { fprintf(pf, "P6 %d %d 255 ", w, CAMH); fwrite(fb, 1, (size_t)w * CAMH * 3, pf); fclose(pf); }
        printf("nativecheck: first mismatch at present %d scene %X: %ld px\n", frameNo, cur->scene, d);
        for (int i = 0, shown = 0; i < w * CAMH && shown < 4; i++) if (memcmp(nb + i * 3, fb + i * 3, 3)) {   // (what was there)
          int x = i % w, y = i / w; shown++;
          printf("nativecheck:   px (%d,%d) own %02X mine %d,%d,%d fb %d,%d,%d; its sprite pixels:", x, y, cur->own[i],
                 nb[i * 3], nb[i * 3 + 1], nb[i * 3 + 2], fb[i * 3], fb[i * 3 + 1], fb[i * 3 + 2]);
          for (int n = 0; n < cur->nspx; n++) if (cur->spx[n].x == x && cur->spx[n].y == y)
            printf(" [#%d own %02X hole %d %d,%d,%d]", n, cur->spx[n].own, cur->spx[n].hole, cur->spx[n].r, cur->spx[n].g, cur->spx[n].b);
          printf("\n"); }
        if (cur->native) { const CtSceneLayers* L = (const CtSceneLayers*)cur->native;
          printf("nativecheck:   cam %d,%d o2 %d,%d o3 %d,%d main %X sub %X blend %X subop %d half %d sizes", cur->camX, cur->camY,
                 cur->o2x, cur->o2y, cur->o3x, cur->o3y, L->mainT, L->subT, L->blendEn, L->subOp, L->half);
          for (int i = 0; i < 6; i++) printf(" %dx%d", L->w[i], L->h[i]);
          printf("\n"); } }
      if (ncFrames % 500 == 0) printf("nativecheck: %ld frames, %ld differ, %ld px\n", ncFrames, ncBad, ncPx);
    }
    if (nc) g_ctMotNoFrac = 0; }
  motCheck(cur, &g_motBuf[g_motIdx ^ 1], fb, w, frameNo++);
  int interp = hostInterp(pr), presents = 0;
  hostSeqFrame(cur, fb, w, interp, frameNo - 1);
  if (g_hostSkipPresent) { g_hostPresentSkips++; hostUploadPictureAt(pr, fb, w, 256, 0); g_motIdx ^= 1; hostSeqNext(interp); return; }
  if (getenv("CT_INTERP_TRACE") && atoi(getenv("CT_INTERP_TRACE")) > 1)
    fprintf(stderr, "interp: f%d valid %d t0 %.0f slot+%.1f ms\n", frameNo, cur->valid, g_hostT0,
            g_hostT0 >= 0 ? hostNowMs() - (g_hostT0 + (double)g_hostFrames * HOST_FRAME_MS) : 0.0);
  if (interp && (cur->valid || g_hostTi || g_hostSeqOk) && g_hostT0 >= 0) {
    const CtSettings* st = CtSettingsGet();
    double slot = g_hostT0 + (double)g_hostFrames * HOST_FRAME_MS;   // this frame's due time (hostPace's)
    double cost = 0.0;                             // (the last frame between's draw and present)
    for (;;) {
      double t0 = hostNowMs(), tt = (t0 - slot) / HOST_FRAME_MS;
      if (tt >= 1.0 || (presents && tt > 1.0 - 60.0 / hostRefreshHz(pr) && st->vsync)) break;
      // Not one that would end past the slot: its overrun starts the next frame late, and in a room whose own work is
      // near the frame (Death Peak) every frame then ran late (issue #66).
      if (presents && t0 + cost > slot + HOST_FRAME_MS) break;
      hostUploadPictureAt(pr, fb, w, tt <= 0 ? 0 : (int)(tt * 256.0), 1);
      g_interpMs += hostNowMs() - t0;
      hostDrawPicture(pr); hostSwap(pr); presents++;
      cost = hostNowMs() - t0;
      if (!st->vsync) SDL_Delay(1);
    }
  }
  if (!presents) { hostUploadPictureAt(pr, fb, w, 256, interp); hostDrawPicture(pr); hostSwap(pr); presents = 1; }
  g_interpPresents += presents;
  if (++g_interpFrames % 300 == 0 && getenv("CT_INTERP_TRACE")) {
    fprintf(stderr, "interp: %.2f presents/frame, redraw %.2f ms/present (%d Hz, interp %d)\n",
            (double)g_interpPresents / 300.0, g_interpMs / (double)g_interpPresents, hostRefreshHz(pr), interp);
    g_interpPresents = 0; g_interpMs = 0; }
  g_motIdx ^= 1;                                   // the next frame records into the other one
  hostSeqNext(interp);
}
// A sprite on the sub screen alone (scene.c CtFieldSceneMainScreen): per screen pixel, set each frame from the bake, 1 where
// the main screen's top layer there has colour math, and that layer's colour before the math. drawSprite adds (subtracts,
// halves) the sprite's colour to it in 5 bits, as ppu_handlePixel does with the sub pixel the sprite is. Example: the
// Manoria cathedral (loc 081, header $B4: TM BG3, TS BG1 BG2 OBJ, CGADSUB $24), whose sunbeams brighten the sprites under them.
uint8_t g_objSubOn, g_objSubSub, g_objSubHalf;
// ...and OBJ on NO screen that reaches the picture: TM without OBJ (bit 4) and no sub-screen OBJ the math can show (TS
// without OBJ, CGWSEL not adding the sub screen, or CGADSUB with no layer in the math): the sprites draw nothing. Kept
// per line (g_objNoScreenRow), as TM / TS are channel 4's data and CGADSUB channel 6's; g_objNoScreen = some line has
// it. disasm/notes/field_hdma_tables.md.
int g_objNoScreen;
uint8_t g_objNoScreenRow[CAMH];
uint8_t g_objSubMask[FIELD_WMAX * CAMH], g_objSubRgb[FIELD_WMAX * CAMH * 3];
// g_objSubMask is a level: a sprite pixel of priority p is the sub pixel there when p < the mask (the main pixel is
// a BG's that beats it and has the math) and p >= g_objSubTop (it wins the sub screen's own BG pixel). OBJ on the sub
// screen alone: 4 and 0, every sprite pixel. g_objSubDone marks the pixels a sprite was mixed into this frame, for
// the foreground's re-draw to leave them (g_objSubBoth: OBJ on both screens).
uint8_t g_objSubTop[FIELD_WMAX * CAMH], g_objSubDone[FIELD_WMAX * CAMH], g_objSubBoth;
int g_objSubMixed;                        // sprite pixels mixed that way this frame (OBJ on both screens)
// ...and a fight's sprites are the same OBJ layer under the same screens: g_bObjSubPrio is the OBJ priority of the
// battle sprite being drawn (its attribute's bits 4-5; -1: not one), and plot() makes its pixel the sub pixel of a
// main-screen BG pixel that beats it and has the math, as drawSprite does for the field's. disasm/notes/oam.md.
int g_bObjSubPrio = -1;
uint8_t* g_bObjPrioMask;                  // (below: the OBJ priority on top, per pixel of a fight's picture)
// The PPU's per-line OBJ limits in a fight (snes/ppu.c ppu_evaluateSprites): the first 32 entries in range are kept and
// their 8-pixel slivers fetched from the last kept entry back, at most 34. The painter's first walk lists the entries
// (mode 1: the list's last is OAM's first), battleObjCellLimits works out the slivers each keeps, and the drawing walk
// (mode 2) plots those. disasm/notes/battle_enemy_cells.md.
static struct { int16_t x, y; uint8_t size; } g_bCell[256];
static uint8_t g_bCellKeepTab[256][16];          // per listed entry and sprite row: the slivers drawn (bit per 8 px)
static int g_bCellN, g_bCellSeq;
int g_bCellMode;                               // mode 0 = off, 1 = list, 2 = draw
static const uint8_t* g_bCellKeep; static int g_bCellX, g_bCellY;
int battleObjCellBegin(int x, int y, int size) {
  if (g_bCellMode == 1) {
    if (g_bCellN < 256) { g_bCell[g_bCellN].x = (int16_t)x; g_bCell[g_bCellN].y = (int16_t)y; g_bCell[g_bCellN].size = (uint8_t)size; g_bCellN++; }
    return 0;
  }
  if (g_bCellMode == 2) {
    const int k = g_bCellSeq++;
    g_bCellKeep = (k < g_bCellN && g_bCell[k].x == x && g_bCell[k].y == y && g_bCell[k].size == size) ? g_bCellKeepTab[k] : NULL;
    g_bCellX = x; g_bCellY = y;
  }
  return 1;
}
void battleObjCellEnd(void) { g_bCellKeep = NULL; }
static void battleObjCellLimits(void) {
  memset(g_bCellKeepTab, 0, sizeof g_bCellKeepTab);
  for (int p = 0; p < 224; p++) {                          // the picture's rows = the PPU's lines 1-224
    int found[32], nf = 0;
    for (int k = g_bCellN - 1; k >= 0; k--) {              // range: the first 32 in range, OAM index 0 up
      const int row = p - g_bCell[k].y, size = g_bCell[k].size, x = g_bCell[k].x;
      if (row < 0 || row >= size || x <= -size || x > 255) continue;
      if (nf == 32) break;                                 // range over
      found[nf++] = k;
    }
    int tiles = 0;
    for (int q = nf - 1; q >= 0 && tiles <= 34; q--) {     // time: the slivers, last found first, at most 34
      const int k = found[q], row = p - g_bCell[k].y, size = g_bCell[k].size, x = g_bCell[k].x;
      for (int col = 0; col < size; col += 8)
        if (col + x > -8 && col + x < 256) { if (++tiles > 34) break; g_bCellKeepTab[k][row] |= (uint8_t)(1 << (col >> 3)); }
    }
  }
  { static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_OBJLINETRACE"); tr = (e && *e) ? 1 : 0; }
    if (tr) { printf("objline n=%d:", g_bCellN);           // the list in OAM order: x,y,size and * where a sliver is lost
      for (int k = g_bCellN - 1; k >= 0; k--) { int lost = 0;
        for (int r = 0; r < g_bCell[k].size; r++) { const int p = g_bCell[k].y + r;
          if (p < 0 || p >= 224) continue;
          for (int col = 0; col < g_bCell[k].size; col += 8)
            if (col + g_bCell[k].x > -8 && col + g_bCell[k].x < 256 && !((g_bCellKeepTab[k][r] >> (col >> 3)) & 1)) lost = 1; }
        printf(" %d,%d,%d%s", g_bCell[k].x, g_bCell[k].y, g_bCell[k].size, lost ? "*" : ""); }
      putchar(10); } }
}
void plot(uint8_t* fb, int x, int y, int r, int g, int b) {
  if (g_bCellKeep) { const int rr = y - g_bCellY, cc = x - g_bCellX;   // a sliver the line's limit dropped (above)
    if (rr >= 0 && rr < 16 && cc >= 0 && cc < 16 && !((g_bCellKeep[rr] >> (cc >> 3)) & 1)) return; }
  if (x >= 0 && x < g_fw && y >= 0 && y < CAMH) { size_t o = ((size_t)y * g_fw + x) * 3;
    int sub = 0;
    if (g_bObjSubPrio >= 0 && g_objSubOn) {                // a battle sprite's pixel (above)
      size_t i = (size_t)y * g_fw + x;
      g_objSubDone[i] = 0;
      if (g_bObjSubPrio < g_objSubMask[i] && g_bObjSubPrio >= g_objSubTop[i]) {
        const uint8_t* m = g_objSubRgb + i * 3; int c[3] = { r, g, b };
        for (int k = 0; k < 3; k++) {                       // ppu_handlePixel: main5 +/- sub5, halved, clamped
          int d = m[k] >> 3, sv = c[k] >> 3, r5 = g_objSubSub ? d - sv : d + sv;
          if (g_objSubHalf) r5 >>= 1;
          if (r5 < 0) r5 = 0; if (r5 > 31) r5 = 31;
          c[k] = (r5 << 3) | (r5 >> 2);
        }
        r = c[0]; g = c[1]; b = c[2]; sub = 1; g_objSubDone[i] = 1;
      }
    }
    fb[o] = r; fb[o + 1] = g; fb[o + 2] = b;
    // (the priority of the sprite on top here: every pixel it draws, whatever colour was under it -- a number's white
    //  over a PC's white is still the number's. Leg 43 f654-f664: six pixels of a rising number over Marle's cells, the
    //  number OBJ 3 and the cells OBJ 2 under a BG priority tile -- the tile took them back.)
    if (g_bObjPrioMask && g_bObjSubPrio >= 0 && g_fw == CAMW) g_bObjPrioMask[(size_t)y * CAMW + x] = (uint8_t)g_bObjSubPrio;
    if (g_bObjPalMask) g_bObjPalMask[(size_t)y * g_fw + x] = (uint8_t)((g_bObjPalCur < 0 || sub) ? 0xFF : g_bObjPalCur);   // (a BG pixel is on top of a mixed one)
    if (g_mot) { g_mot->own[(size_t)y * g_fw + x] = (uint8_t)g_motOwn; int n0 = g_mot->nspx; CtMotSpritePixel(g_mot, x, y, r, g, b, g_motOwn);
                 if (g_mot->nspx > n0) g_mot->spx[n0].pal = (uint8_t)(g_bObjPalCur < 0 ? 0xFF : g_bObjPalCur & 7); } }
}

// Window 1's edges as HDMA channel 5 hands them out: the channel's table in the set FD/C2C1 built this frame (`$0153`
// bit 0 clear = set A, $7F:1133; set = set B, $7F:13EB). DMAP 41, indirect: `<count> <addr16>` entries, a count above
// $80 one word (WH0, WH1) a line, else one word held, 00 the end. Screen row y takes the table's line y.
// disasm/notes/field_hdma_tables.md. g_fillBoxOn / g_fillBoxDy: the bottom lines drawn (a mod; fillBoxBegin below).
int g_fillBoxOn;
int g_fillBoxDy;


// Position-based sprite priority (C0/9B41 -> $6E/$6F -> $0C00/$0C01): the foot tile sets each sprite half's OAM
// priority. Top half = prop1&0x40 ($6E, zb bit7), bottom half = prop2&0x40 ($6F, zb bit6); a set flag = that half is
// OAM priority 3 (in front of the foreground), else priority 2.
static void footPrio(const Coll* c, int wx, int wy, int* topF, int* botF) {
  // Foot tile = (worldX.hi, worldY.hi) = floor(footPixel/16) (C0/9AA1 AND $1E). wx/wy are (int)(word/16) (an
  // object's fx/fy, the lead's px/py), so the tile is plain wy/16, also for a mover resting on a tile's top edge.
  *topF = 0; *botF = 0;
  if (!c->shp) return;
  int tx = wx / 16, ty = wy / 16;
  if (tx < 0 || ty < 0 || tx >= c->cw || ty >= c->ch) return;
  int i = ty * c->cw + tx;
  *topF = (c->zb[i] & 0x80) ? 1 : 0;                       // prop1&0x40 ($6E -> $0C00, top half)
  *botF = (c->zb[i] & 0x40) ? 1 : 0;                       // prop2&0x40 ($6F -> $0C01, bottom half)
}


// The mode-3 open prelude: C2/8096, the five mailbox commands the shell posts before any screen appears (C2/80AA $70,
// 80B6 $18 id $FF, 80C9 $19, 80D2 $82, 80E5 $83; the table below). None goes through C2/EB03, so none is throttled or
// arms $0D76. The naming screen opens through the same `JSL $C2:8000`, so both callers use this.
// disasm/notes/menu_sfx.md. Its place in SPC time: the first store stands 263,564 master cycles past the vblank and the
// open's frame is two of the SPC's -- menuPreludeSpc runs the lead before the posts and one more frame after.
// disasm/notes/field_load_cost.md.
#define MENU_PRELUDE_SPC_LEAD 263500L
static void menuPreludeSpc(int phase);
static void menuShellPrelude(uint8_t* m, const char* who) {
  if (!m) return;
  const struct { uint8_t cmd, id, pan; int wid, wpan; } P[5] = {
    { 0x70, 0x00, 0x00, 1, 0 },   // C2/80AA-80B2   (STZ $1E01; no pan write)
    { 0x18, 0xFF, 0x80, 1, 1 },   // C2/80B6-80C5
    { 0x19, 0xFF, 0x80, 0, 0 },   // C2/80C9-80CE   (operands carried from the post above)
    { 0x82, 0x01, 0xFF, 1, 1 },   // C2/80D2-80E1
    { 0x83, 0x01, 0xFF, 0, 0 },   // C2/80E5-80EA   (operands carried)
  };
  menuPreludeSpc(0);
  for (int i = 0; i < 5; i++) {
    m[0x1E00] = P[i].cmd;
    if (P[i].wid)  m[0x1E01] = P[i].id;
    if (P[i].wpan) m[0x1E02] = P[i].pan;
    fieldSoundFlush(m);
    g_mnSfxPosts++; g_mnSfxEvents++; g_mnSfxSeen = 1;
  }
  menuPreludeSpc(1);
  if (getenv("CT_MENUSFX"))
    printf("menusfx-menu: %s prelude 5 -> 70/00, 18/FF, 19/FF, 82/01, 83/01 (C2/8096, unthrottled)\n", who);
}

// The description typewriter. `step` = drawn frames since the row changed; < 0 = settled. The ROM redraws this text 2
// characters a frame on every row change (C2/E5D3 stages it at C2/E239; $0DC9 = 2 at C2/E5FB; the task yield C2/821E),
// and a line ends with one frame that draws nothing (the newline 0x05 and the terminator 0x00 return early from
// C2/58B2). The pens are ROM data (the $C2:60E6 width table over the $FF:CF3B string, from the $0DD2 = 8 indent).
// disasm/notes/battle_atbmode.md. The two rows below are the bake's (the oracle frame's lines):
#define ATBSEL_LINE1_Y 161   // the band split, measured: line 0 inks y146..159, line 1 y162..173
#define ATBSEL_DESC_Y0 128    // the top of the rows the typewriter may blank: 8 above the description window's
                              // ($FF:C429 op 04, tile row 16 = the picture's line 128, the bake's row 136)
int atbSelRevealFrames(int row) {
  return ctAtbSelPenN[row][0] + 1 + ctAtbSelPenN[row][1] + 1;   // +1 newline, +1 terminator
}
// The cut for line `li` at `step`: -1 = nothing drawn yet, >= 0 = a screen x, INT_MAX-ish = all of it.
static int atbSelLineCut(int row, int li, int step) {
  int n0 = ctAtbSelPenN[row][0], n1 = ctAtbSelPenN[row][1];
  if (step < 0) return 1 << 20;                       // settled
  if (li == 0) {
    if (step >= n0) return 1 << 20;                   // line 0 finished (the newline frame and on)
    return CT_ATBSEL_TEXT_X + ctAtbSelPen[row][0][step];
  }
  int s1 = step - n0 - 1;                             // line 1 starts after line 0 + the newline frame
  if (s1 < 0) return -1;                              // not started: the whole line is still empty
  if (s1 >= n1) return 1 << 20;
  return CT_ATBSEL_TEXT_X + ctAtbSelPen[row][1][s1];
}

void drawAtbSelScreen(uint8_t* fb, int row, int fade, int step) {
  // The bake is the oracle's FRAME, its row y the picture's line y - NS_HEAD (see NS_HEAD): the frame's 8-line head is
  // not drawn, and the picture's last 8 lines -- below the bake, black on the cartridge (its ink ends on line 206) --
  // are cleared.
  memset(fb + (size_t)(224 - NS_HEAD) * CAMW * 3, 0, (size_t)NS_HEAD * CAMW * 3);
  for (int y = NS_HEAD; y < CT_ATBSEL_HGT; y++) {
    for (int x = 0; x < CT_ATBSEL_W; x++) {
      uint8_t pidx = ctAtbSelFrame0[y][x];
      if (row == 1 && x >= CT_ATBSEL_PATCH_X && x < CT_ATBSEL_PATCH_X + CT_ATBSEL_PATCH_W &&
                       y >= CT_ATBSEL_PATCH_Y && y < CT_ATBSEL_PATCH_Y + CT_ATBSEL_PATCH_H)
        pidx = ctAtbSelPatch1[y - CT_ATBSEL_PATCH_Y][x - CT_ATBSEL_PATCH_X];
      // mid-reveal: right of the write head the line still shows the empty box, inside the description window only
      // (BG1 there: $FF:C429, C2/E576's display list, op 04 at tile (2,16), 28 x 10); the hand is a sprite, which the
      // typewriter never touches. disasm/notes/battle_atbmode.md.
      if (step >= 0 && x >= CT_ATBSEL_EMPTY_X && x < CT_ATBSEL_EMPTY_X + CT_ATBSEL_EMPTY_W &&
                       y >= ATBSEL_DESC_Y0 && y < CT_ATBSEL_EMPTY_Y + CT_ATBSEL_EMPTY_H) {
        int li = (y >= ATBSEL_LINE1_Y) ? 1 : 0;         // the two text bands
        if (x >= atbSelLineCut(row, li, step))
          pidx = ctAtbSelEmpty[y - CT_ATBSEL_EMPTY_Y][x - CT_ATBSEL_EMPTY_X];
      }
      const uint8_t* c = ctAtbSelPal[pidx];
      plot(fb, x, y - NS_HEAD, c[0], c[1], c[2]);
    }
  }
  if (fade < 16) {                                       // fade in/out: mirrors drawNameScreen's ramp
    uint8_t* p = fb;
    for (int i = 0; i < CAMW * 224; i++, p += 3) {
      p[0] = (uint8_t)(p[0] * fade / 16); p[1] = (uint8_t)(p[1] * fade / 16); p[2] = (uint8_t)(p[2] * fade / 16);
    }
  }
}


// ---- scene state (rebuilt on a door transition) ----
// (Field, the scene state: field_collide.h)
// The canvas pixel the screen shows at map pixel (x, y): the BG tilemap repeats the map (C0/7612 `AND $1E` / `AND $1F`
// over the metatile column and row), so a camera whose screen runs past the canvas reads the map again from its start.
static inline size_t fieldBaseAt(const Field* f, int x, int y) {
  x %= f->W; if (x < 0) x += f->W;
  y %= f->H; if (y < 0) y += f->H;
  return (size_t)y * (size_t)f->W + (size_t)x;
}
// The widescreen's sides (a mod) end at the room's horizontal scroll mask: past it are tiles the camera never shows
// (other rooms; Crono's house 002 is a 1024-wide map, the room 256..512). A room as wide as its whole map ends at its
// edge too. What goes on past the edge is a background (fieldBeyondPixel), the Steam margins, or black
// (docs/WIDESCREEN.md, "Past a room's edge"). [x0, x1) = the columns the sides may show. A mask wider than the map is
// the ROM's camera wrapping the map itself (1B1's 0..1024 over a 256 map): no edge.
static void fieldWideMask(const Field* f, int w, int* x0, int* x1) {
  (void)w;
  int roomW = f->mx1 - f->mx0;
  if (roomW > f->W) { *x0 = -(1 << 30); *x1 = 1 << 30; }
  else { *x0 = f->mx0; *x1 = f->mx1; }
}
// The widescreen's camera (a mod) is the Steam release's (docs/WIDESCREEN.md, "The camera"; ROADMAP X4): where the 256
// view stands in a picture `w` wide whose ROM camera is at camx. The Steam field centres the 256 columns (0x5889D0-
// 0x5889FE) and clamps the camera it shows to the room (0x55A020 at the load, every frame at 0x589ED6-0x589F7D):
// shown = clamp(the ROM's camera, L * 16 + m, (R + 1) * 16 - 256 - m), L / R the scroll mask's columns, m the side's
// width (the port's own, 71 px at 16:9); a room narrower than the picture (low > high) is held at the bounds' midpoint.
// Steam's exceptions, by location: m = 0 for 06C, 106, 107 and 15B (its jump table 0x55A2C0/0x55A2C8); 1A7's right
// bound at 256 and 1EE's left at 1024. Not ported: the Blackbird's passages (170 / 171) take m = 0 on two Steam state
// bits ([0x81B4C4] + 0x1136C bit 7 or + 0x11374 & 0x11) not mapped to the SNES's RAM; clamped here. A room that wraps
// (fieldWideMask: no edge) is not clamped. The ROM's camera is untouched: only the view moves in the picture.
// With the Steam margins drawn the room's extended sides are part of the room (the owner, 2026-11-02): the view is held
// only where the wide screen's edge meets the margins' end, so a room begins with its margins shown and its camera
// centred while they last (the attract's Dragon Tank, 01C: 96 px of margins a side, never held; 0E6's robots: 64, held
// in the 7 px nearest each end). Without them it is held at the room's edge, as Steam's.
static int fieldWideExtSpan(const Field* f, int* lo, int* hi);
static int fieldWideViewX(const Field* f, int w, int camx) {
  const int m0 = (w - CAMW) / 2;
  int x0, x1; fieldWideMask(f, w, &x0, &x1);
  if (x0 < -(1 << 29)) return m0;
  int elo, ehi;
  if (fieldWideExtSpan(f, &elo, &ehi)) { if (elo < x0) x0 = elo; if (ehi > x1) x1 = ehi; }
  int m = m0;
  if (f->loc == 0x06C || f->loc == 0x106 || f->loc == 0x107 || f->loc == 0x15B) m = 0;
  if (f->loc == 0x1A7) x1 = 256;
  if (f->loc == 0x1EE) x0 = 1024;
  const int lo = x0 + m, hi = x1 - CAMW - m;
  const int shown = lo > hi ? (lo + hi) >> 1 : camx < lo ? lo : camx > hi ? hi : camx;
  int vx = camx - shown + m0;
  return vx < 0 ? 0 : vx > w - CAMW ? w - CAMW : vx;
}
// The widescreen's sky offsets (the scene adjustments, a mod: settings.h sceneAdjust): a room whose BG2 map begins with
// rows of one flat colour over its sky shows them as a band when the ROM's camera reaches them (Magus's castle 0A5: 5
// lines of dark grey at the top of the pan), a band across the wide picture. In the widescreen the sky is drawn that
// many lines higher for the whole visit. The ROM's camera and layers are untouched; the lines are BG2's offset in the
// picture only. 0 = none. docs/WIDESCREEN.md, "Scene adjustments".
static int fieldWideBg2Dy(void) {
  static const struct { uint16_t loc; int8_t dy; } kSky[] = { { 0x0A5, 5 } };
  if (!g_hostInteractive || hostWideW() <= CAMW || !CtSettingsGet()->sceneAdjust) return 0;
  const uint8_t* s = CtWramSys(fieldWram());
  const int loc = s[0x100] | (s[0x101] << 8);
  for (size_t i = 0; i < sizeof kSky / sizeof kSky[0]; i++) if (kSky[i].loc == loc) return kSky[i].dy;
  return 0;
}
// A background the room hides (widescreen, a mod): a layer that scrolls on its own ($1D35 / $1D36: one the sides would
// carry past the room's edge) but that the room's front layers cover everywhere is no sky; the SNES shows it only
// through a window (the Telepod's warp in 008: its BG3 swirl shows where the gate's iris takes BG1 and BG2 off). Returns
// the bits (2 BG2, 4 BG3) of `bits` the front layers cover over the whole scroll mask, sampled every 4 pixels.
// Kept per room (location, scene, scroll mask, bits): a re-bake re-reads only what can have changed cheaply. A layer seen
// is re-checked at the one sample that showed it (a rescan when that sample is covered now: a map still streaming in);
// a layer hidden is kept, and rescanned every 64th bake. A room that re-bakes every frame (Death Peak 0F4/0F5, the
// wind's tile copies) paid the whole scan each frame -- a quarter of the frame in 16:9 (issue #66).
static int fieldHiddenCovered(const CtSceneLayers* L, int front, int mx, int my, int o2x, int o2y) {
  static const int bitOf[6] = { 4, 2, 1, 2, 1, 4 };
  for (int i = 0; i < 6; i++) {
    if (!(bitOf[i] & front) || !(L->mainT & bitOf[i]) || !L->cov[i] || L->w[i] <= 0 || L->h[i] <= 0) continue;
    int ox = bitOf[i] == 2 ? o2x : 0, oy = bitOf[i] == 2 ? o2y : 0;
    int lx = ((mx + ox) % L->w[i] + L->w[i]) % L->w[i], ly = ((my + oy) % L->h[i] + L->h[i]) % L->h[i];
    if (L->cov[i][(size_t)ly * L->w[i] + lx] != 0) return 1;
  }
  return 0;
}
static int fieldHiddenBg(const Field* f, int bits) {
  static const void* lastSd; static const void* lastBase; static int lastLoc = -1, lastBits = -1, lastHid;
  static int lastMask[4], wit[2][2], age;          // (wit: per layer, the uncovered sample that showed it)
  if (!f->sd || !(bits & 6)) return 0;
  const int sameRoom = f->sd == lastSd && f->loc == lastLoc && bits == lastBits && f->mx0 == lastMask[0]
                       && f->mx1 == lastMask[1] && f->my0 == lastMask[2] && f->my1 == lastMask[3];
  if (sameRoom && f->base == lastBase) return lastHid;   // (the same bake: again)
  CtSceneLayers L; int o2x, o2y, o3x, o3y;
  if (!CtFieldSceneLayers(f->sd, &L) || !CtFieldSceneLayerOffsetsBaked(f->sd, &o2x, &o2y, &o3x, &o3y)) return 0;
  int x0 = f->mx0, x1 = f->mx1, y0 = f->my0, y1 = f->my1;
  if (x1 - x0 > 2048) x1 = x0 + 2048;
  if (y1 - y0 > 2048) y1 = y0 + 2048;
  const int rescanHidden = !sameRoom || (++age & 63) == 0;
  int hid = 0;
  for (int b = 2; b <= 4; b += 2) {
    if (!(bits & b)) continue;
    const int front = b == 4 ? 3 : 1, k = b >> 2;  // (the layers in front of it on the main screen)
    if (sameRoom && (lastHid & b) && !rescanHidden) { hid |= b; continue; }
    if (sameRoom && !(lastHid & b) && wit[k][0] >= 0 && !fieldHiddenCovered(&L, front, wit[k][0], wit[k][1], o2x, o2y))
      continue;                                    // (still seen where it was)
    int covered = x1 > x0 && y1 > y0;
    wit[k][0] = wit[k][1] = -1;
    for (int my = y0; covered && my < y1; my += 4)
      for (int mx = x0; covered && mx < x1; mx += 4)
        if (!fieldHiddenCovered(&L, front, mx, my, o2x, o2y)) { covered = 0; wit[k][0] = mx; wit[k][1] = my; }
    if (covered) hid |= b;
  }
  if (!sameRoom) age = 0;
  lastSd = f->sd; lastBase = f->base; lastLoc = f->loc; lastBits = bits; lastHid = hid;
  lastMask[0] = f->mx0; lastMask[1] = f->mx1; lastMask[2] = f->my0; lastMask[3] = f->my1;
  return hid;
}
// Where the Steam release draws over a room's background (widescreen, a mod): the locations whose background layers (the
// map header's md[1..3]: BG2 / BG3 detached or scrolling on their own) the sides would carry past the room's edge, but
// where the Steam release draws scenery of its own beside the edge: 1 the left side, 2 the right, 3 both.
// tools/steam_bgcover.py prints this table from a Steam copy (location numbers and sides only; none of its data is here).
// Without the Steam margins drawn, such a side ends black past the edge. docs/WIDESCREEN.md, "Past a room's edge".
static const struct { uint16_t loc; uint8_t sides; } kSteamCovers[] = {
  {0x008, 3}, {0x014, 3}, {0x01C, 3}, {0x020, 3}, {0x053, 3}, {0x055, 3}, {0x06B, 3}, {0x071, 3}, {0x085, 3}, {0x087, 3},
  {0x0AC, 3}, {0x0B0, 3}, {0x0DD, 2}, {0x0F4, 3}, {0x0F5, 3}, {0x0F6, 3}, {0x0F7, 3}, {0x104, 3}, {0x106, 3}, {0x107, 3},
  {0x109, 3}, {0x110, 3}, {0x133, 3}, {0x15D, 3}, {0x16B, 3}, {0x16D, 2}, {0x16F, 3}, {0x188, 3}, {0x189, 3}, {0x18A, 3},
  {0x18B, 3}, {0x1A6, 3}, {0x1AD, 3}, {0x1B0, 3}, {0x1BE, 3}, {0x1C1, 3}, {0x1C9, 3}, {0x1CB, 3}, {0x1D2, 3}, {0x1D3, 3},
  {0x1E1, 3}, {0x1EF, 3},
};
static int fieldSteamCovers(int loc) {
  for (size_t i = 0; i < sizeof kSteamCovers / sizeof kSteamCovers[0]; i++) if (kSteamCovers[i].loc == loc) return kSteamCovers[i].sides;
  return 0;
}
// The Steam margins (a mod: settings.h wideSteamMargins, widext.h; ROADMAP X4): past a room's edge, the strip the Steam
// release draws there, from the player's own ct_wide.dat, baked once per location with the Steam release's tiles and the
// room's palette (CtFieldSceneBakeExt). Its column c is the room's metatile column c - xo. NULL: the option off, or no
// margins here. A fill (one tile everywhere, 266 of the 412 locations: the dark around an interior, the black of space)
// is not scenery: where the room has something of its own past the edge (fieldBeyondPixel) that shows, and the fill
// stands only where the side would be black. Plane 3 is BG2's low tiles, which the Steam release scrolls with BG2, so it
// is baked apart (rgb2/cov2) and read at BG2's own scroll (fieldWideExtPixel's o2x / o2y).
typedef struct { void* sd; int loc, w, h, xo, fill, mx0, mx1; uint8_t* rgb; uint8_t* cov; uint8_t* rgb2; uint8_t* cov2; } FieldWideExtPic;
static const FieldWideExtPic* fieldWideExtPic(const Field* f) {
  static FieldWideExtPic p;
  if (!CtSettingsGet()->wideSteamMargins || !f->sd) return NULL;
  if (p.sd == f->sd && p.loc == f->loc) return p.rgb ? &p : NULL;
  free(p.rgb); free(p.cov); free(p.rgb2); free(p.cov2); memset(&p, 0, sizeof p);
  p.sd = f->sd; p.loc = f->loc;
  CtWideExt e;
  if (!CtWideExtGet(f->loc, &e)) return NULL;
  p.w = e.w; p.h = e.h; p.xo = (e.w - f->mx1 / 16) / 2; p.mx0 = f->mx0; p.mx1 = f->mx1;
  { int v0 = 0; p.fill = 1;                         // (one tile in every drawn cell of every plane)
    for (int i = 0; i < 5 * e.w * e.h && p.fill; i++) { int v = e.planes[i]; if (v) { if (!v0) v0 = v; else if (v != v0) p.fill = 0; } } }
  size_t px = (size_t)e.w * 16 * e.h * 16;
  p.rgb = (uint8_t*)malloc(px * 3); p.cov = (uint8_t*)malloc(px); p.rgb2 = (uint8_t*)malloc(px * 3); p.cov2 = (uint8_t*)malloc(px);
  if (!p.rgb || !p.cov || !p.rgb2 || !p.cov2 ||
      !CtFieldSceneBakeExt(f->sd, e.planes, e.w, e.h, e.slotChips, e.nMeta, e.metaIds, e.metaCorners, e.pageSheet, e.steamPal, 0x17, p.rgb, p.cov) ||
      !CtFieldSceneBakeExt(f->sd, e.planes, e.w, e.h, e.slotChips, e.nMeta, e.metaIds, e.metaCorners, e.pageSheet, e.steamPal, 0x08, p.rgb2, p.cov2)) {
    free(p.rgb); free(p.cov); free(p.rgb2); free(p.cov2); p.rgb = p.cov = p.rgb2 = p.cov2 = NULL; return NULL;
  }
  return &p;
}
// The backdrop, CGRAM 0 (the field's last upload, C0/712E), as RGB: what shows under the margins where nothing is drawn.
static void fieldBackdropRgb(uint8_t* out) {
  uint16_t c0 = (uint16_t)(g_fieldCgram[0] | (g_fieldCgram[1] << 8));
  for (int ch = 0; ch < 3; ch++) { int v = (c0 >> (5 * ch)) & 31; out[ch] = (uint8_t)((v << 3) | (v >> 2)); }
}
// Is map column mx inside the margins' own columns (the Steam release's 4 to 6 a side, xo columns beside each edge of
// the room's scroll mask)? Past them the margins have no say (the 16:9 side is 71 px, wider than the fair's 64). The
// margins' array is laid from the map's column 0, so a room that does not begin at the map's left edge has the map's
// other rooms in it on its left. (*lo: the left side's first map column of them, *hi: the right side's first past them.)
static void fieldWideExtCols(const FieldWideExtPic* p, int* lo, int* hi) {
  static int dx = -99999, dxl, dxr;                 // (fieldWideExtPixel's study knobs, the same place)
  if (dx == -99999) { dx = getenv("CT_WIDE_EXT_DX") ? atoi(getenv("CT_WIDE_EXT_DX")) : 0;
                      dxl = getenv("CT_WIDE_EXT_DXL") ? atoi(getenv("CT_WIDE_EXT_DXL")) : 0;
                      dxr = getenv("CT_WIDE_EXT_DXR") ? atoi(getenv("CT_WIDE_EXT_DXR")) : 0; }
  *lo = p->mx0 - p->xo * 16 + dx + dxl; *hi = p->mx1 + p->xo * 16 + dx + dxr;
}
static int fieldWideExtInCols(const FieldWideExtPic* p, int mx) {
  int lo, hi; fieldWideExtCols(p, &lo, &hi);
  return mx >= lo && mx < hi;
}
// The map columns the room's margins reach, for the camera (fieldWideViewX): 0 = no margins drawn here.
static int fieldWideExtSpan(const Field* f, int* lo, int* hi) {
  const FieldWideExtPic* p = fieldWideExtPic(f);
  if (!p) return 0;
  fieldWideExtCols(p, lo, hi);
  return 1;
}
// The margins' pixel at map pixel (mx, my) -- BG2's plane at (mx + o2x, my + o2y), under the rest, unless bg2 is 0.
// Returns its layer (scene.c CtFieldSceneBakeExt: 1 under the sprites, 2 or 4 over them; 8 = BG2's plane, under them
// too, which a fight's colour math takes as BG2), 0 = nothing. A BG2 the ROM marks a background (fieldBeyondLayers) is
// drawn live instead: the margins hold one still picture of it, and it moves.
static int fieldWideExtPixel(const FieldWideExtPic* p, int mx, int my, int o2x, int o2y, int bg2, uint8_t* out) {
  static int dx = -99999, dy, dxl, dxr;            // CT_WIDE_EXT_DX / _DY (+ _DXL / _DXR per side): pixels added to the
  if (dx == -99999) { dx = getenv("CT_WIDE_EXT_DX") ? atoi(getenv("CT_WIDE_EXT_DX")) : 0;    //   margins' place (study knobs)
                      dy = getenv("CT_WIDE_EXT_DY") ? atoi(getenv("CT_WIDE_EXT_DY")) : 0;
                      dxl = getenv("CT_WIDE_EXT_DXL") ? atoi(getenv("CT_WIDE_EXT_DXL")) : 0;
                      dxr = getenv("CT_WIDE_EXT_DXR") ? atoi(getenv("CT_WIDE_EXT_DXR")) : 0; }
  if (!fieldWideExtInCols(p, mx)) return 0;         // (past its own columns: nothing of the margins)
  mx -= dx + (mx < p->mx0 ? dxl : dxr); my -= dy;
  int ex = mx + p->xo * 16, W = p->w * 16, H = p->h * 16;
  const uint8_t* pal = CtFieldScenePalette(p->sd);   // (a pixel holds its CGRAM index: the live palette colours it)
  if (!pal) return 0;
  if (ex >= 0 && ex < W && my >= 0 && my < H) {
    size_t q = (size_t)my * W + ex;
    if (p->cov[q]) { memcpy(out, pal + p->rgb[q * 3] * 3, 3); return p->cov[q]; }
  }
  if (!bg2) return 0;
  ex += o2x; my += o2y;                              // (BG2's plane, at BG2's scroll, wrapping down the map's height as
  my = ((my % H) + H) % H;                           //  the layer does)
  if (ex < 0 || ex >= W) return 0;
  size_t q = (size_t)my * W + ex;
  if (!p->cov2[q]) return 0;
  memcpy(out, pal + p->rgb2[q * 3] * 3, 3); return 8;
}
// The widescreen's still backdrop (a mod): a layer the ROM detaches from the camera ($1D36 bit 1 BG2 / bit 2 BG3: the map
// header's md[1] bits 4/5, C0/A3A9-A3BF) and moves neither at a speed of its own ($1D37/$1D38, $1D39/$1D3A: md[2]/md[3])
// nor by op E6's drift ($1D26-$1D29) never moves on the screen: its 256 columns are all of it, painted for them (the
// Skywalk's sky, 01C, 05A, 15B). Past them the PPU would repeat its period with a seam at each edge, so the widescreen's
// sides mirror it instead: the bake (scene.c CtFieldSceneSetStill), the layers drawn past the room's edge
// (fieldStillCol), the frames between (fieldnative.c). A layer that moves is painted to repeat, so it repeats.
// It stands still on the wide screen: its 256 columns in the picture's middle, where the view is except at a room's edge
// (fieldWideViewX, the Steam release's clamped camera).
static int g_wideStill, g_wideStillVx, g_wideStillVw;   // this frame's still layers (BL2 2, BL3 4), the 256 view's map
                                                        //   column, and the map column of the picture's middle 256
static int fieldWideStillBits(const uint8_t* pg) {
  int det = pg[0x1D36], bits = 0;
  if ((det & 0x02) && !pg[0x1D37] && !pg[0x1D38] && !pg[0x1D26] && !pg[0x1D27]) bits |= 2;
  if ((det & 0x04) && !pg[0x1D39] && !pg[0x1D3A] && !pg[0x1D28] && !pg[0x1D29]) bits |= 4;
  return bits;
}
// The map column layer `bit` is sampled at for map column mx: a still backdrop's, held to the picture's middle and
// mirrored past it.
static int fieldStillCol(int bit, int mx) {
  if (!(g_wideStill & bit)) return mx;
  int s = ((mx - g_wideStillVw) % 512 + 512) % 512;
  return g_wideStillVx + (s < 256 ? s : 511 - s);
}
// ...and over them the room's BG3 (the fog, the snow, a light), as the bake composes it (fieldnative.c, the same rules): the
// margins stand for BG1/BG2 on both screens; each screen takes its top layer -- BG3 priority 1, then BG1/BG2, then BG3
// priority 0 -- and where the main one is in the colour math (CGADSUB) the sub one is added or subtracted, halved or not
// (Death Peak's snow: BG3 priority 1 over a sub screen of BG1/BG2, averaged). BG3 is sampled at its own offset, past the
// edge as in it -- only when it is a background (fieldBeyondLayers: Death Peak's snow, $1D35 bit 2). A BG3 that
// scrolls with the map is the map's, and past the room's edge it belongs to other rooms, as BG1/BG2 do. The Steam
// release draws BG3 inside the room's scroll mask only (0x4DE2F0's BG3 layer, 0x4DF5D0 over the mask). (Layer bits:
// BG1 1, BG2 2, BG3 4.)
// BG3's scroll a line at a time (HDMA channel 3; set where the layer offsets are, each frame): canvas row g_bg3RowY0 + r
// shows BG3 g_bg3RowDx[r] pixels further along than its offset.
static int16_t g_bg3RowDx[CAMH]; static int g_bg3RowOn, g_bg3RowY0;
static void fieldWideExtBg3(const CtSceneLayers* L, int mx, int my, int o3x, int o3y, uint8_t* d) {
  if (g_bg3RowOn && my >= g_bg3RowY0 && my - g_bg3RowY0 < CAMH) o3x += g_bg3RowDx[my - g_bg3RowY0];
  const uint8_t* b[2] = { NULL, NULL };            // [0] BG3 priority 0, [1] priority 1 (CtSceneLayers 0 and 5)
  for (int k = 0; k < 2; k++) {
    int i = k ? 5 : 0;
    if (!L->rgb[i] || L->w[i] <= 0 || L->h[i] <= 0) continue;
    int lx = ((fieldStillCol(4, mx) + o3x) % L->w[i] + L->w[i]) % L->w[i], ly = ((my + o3y) % L->h[i] + L->h[i]) % L->h[i];
    size_t q = (size_t)ly * L->w[i] + lx;
    if (L->cov[i][q]) b[k] = L->rgb[i] + q * 3;
  }
  uint8_t ext[3]; memcpy(ext, d, 3);
  const uint8_t* m = NULL; int mb = 0;
  if ((L->mainT & 4) && b[1]) { m = b[1]; mb = 4; }
  else if (L->mainT & 3) { m = ext; mb = L->mainT & 3; }
  else if ((L->mainT & 4) && b[0]) { m = b[0]; mb = 4; }
  const uint8_t* sb = NULL;
  if ((L->subT & 4) && b[1]) sb = b[1];
  else if (L->subT & 3) sb = ext;
  else if ((L->subT & 4) && b[0]) sb = b[0];
  if (!m) { if (sb) memcpy(d, sb, 3); return; }
  memcpy(d, m, 3);
  if (!sb || !(mb & L->blendEn)) return;
  for (int ch = 0; ch < 3; ch++) {
    int c = d[ch] >> 3, v = sb[ch] >> 3, r = L->subOp ? c - v : c + v;
    if (L->half) r >>= 1;
    if (r < 0) r = 0; if (r > 31) r = 31;
    d[ch] = (uint8_t)((r << 3) | (r >> 2));
  }
}
// Past a room's edge (the widescreen, where fieldWideMask keeps the edge): the map there holds other rooms, but a
// background -- a layer the ROM detaches from the camera or scrolls at a speed of its own -- goes on past the edge. The
// ROM marks them: C0/A33B's layer decode sets $1D36 (detached: bit 1 BG2, bit 2 BG3 -- the skywalk's sky 01C, Flea's
// stars 0AD) and $1D35 (its own speed -- 0AD's stars, Death Peak's snow 104). Those layers are drawn there, the top
// opaque one (else the backdrop colour); with none, the side is black. A layer merely offset from BG1 is the room's
// (0DB's chamber, shaken by the machine's fall, has $1D35 = $1D36 = 0).
// Bits as the bake's (BL2 2, BL3 4); g_wideBg is this frame's (the field's page, or the fight's saved one).
static int g_wideBg;
static int fieldBeyondLayers(void) { return g_wideBg; }
static int fieldBeyondPixel(const CtSceneLayers* L, int det, int mx, int my, int o2x, int o2y, int o3x, int o3y, uint8_t* out) {
  static const int bitOf[6] = { 4, 2, 1, 2, 1, 4 };
  for (int i = 5; i >= 0; i--) {
    if (!(det & bitOf[i]) || !(L->mainT & bitOf[i]) || !L->rgb[i] || L->w[i] <= 0 || L->h[i] <= 0) continue;
    int ox = bitOf[i] == 2 ? o2x : o3x, oy = bitOf[i] == 2 ? o2y : o3y;
    int lx = ((fieldStillCol(bitOf[i], mx) + ox) % L->w[i] + L->w[i]) % L->w[i], ly = ((my + oy) % L->h[i] + L->h[i]) % L->h[i];
    size_t q = (size_t)ly * L->w[i] + lx;
    if (!L->cov[i][q]) continue;
    memcpy(out, L->rgb[i] + q * 3, 3); return bitOf[i];
  }
  memcpy(out, L->backdrop, 3); return 0;
}

// ---- The process-lifetime $7E (disasm/notes/wram_lifetime.md, wram_load_census.md) ----
// In the ROM these 64 KB outlive every scene: a location change writes an enumerable set of spans into a surviving
// image and clears four windows, all by DMA (C0/2DF1). So there is one image, created once and handed to every scene
// (and to the overworld, which keeps the sound mailbox $1E00-$1E03 in it too).
static CtWram* g_wram = NULL;
CtWram* fieldWram(void) { if (!g_wram) g_wram = CtWramCreate(); return g_wram; }

// ---- The cart's SRAM: 8 KB at $30:6000-7FFF, where the save files live ----
// Image offset = addr - 0x6000: the slots $6000/$6A00/$7400, the signature/checksum tables $30:7FF8/$7FF0. A fresh cart
// reads $FF, and the checksum FF/FBE7 spans the whole $0A00 slot (the 0x1CC tail bytes too). It persists to a file as
// the battery does; CT_SRAM overrides the path. disasm/notes/save_write.md.
// (CT_SRAM_BYTES: field_menu.h)
static uint8_t g_sram[CT_SRAM_BYTES];
static int g_sramReady = 0;
static const char* fieldSramPath(void) {
  const char* p = getenv("CT_SRAM");
  return (p && *p) ? p : "ct_sram.srm";
}
static int g_sramForceFresh = 0;                  // the attract vehicle (`--scene 433` from cold): a blank cart
#define ATTRACT_LOC 433                           // loc 1B1: where scene 0's boot script (0x001B) sends a blank cart
#define ATTRACT_FRAME0 91                         // and the power-on run's frame the cold start's frame 0 stands for
uint8_t* fieldSram(void) {
  if (!g_sramReady) {
    memset(g_sram, 0xFF, sizeof g_sram);          // an erased cart
    // CT_SRAM_FRESH=1 boots from the erased cart and ignores any file on disk, so a save-write check is
    // idempotent (a second run would otherwise find the slot the first one wrote).
    if (!getenv("CT_SRAM_FRESH") && !g_sramForceFresh) {
      FILE* f = fopen(fieldSramPath(), "rb");
      if (f) { size_t n = fread(g_sram, 1, sizeof g_sram, f); (void)n; fclose(f); }
    }
    g_sramReady = 1;
  }
  return g_sram;
}
void fieldSramStore(void) {                // only ever called by an actual save
  FILE* f = fopen(fieldSramPath(), "wb");
  if (f) { fwrite(g_sram, 1, sizeof g_sram, f); fclose(f); }
}

// (CT_WRAMLIFE=1 / --wramlife, the $7E lifetime probe: field_load.c)
int g_wramLifeOn = 0;

static void fieldFree(Field* f) {
  if (f->base) free(f->base);
  if (f->prio) free(f->prio);
  if (f->vm) CtSceneFree(f->vm);
  if (f->sd) CtFieldSceneClose(f->sd);
  free(f->C.shp); free(f->C.zb); free(f->C.mv);
  f->C.shp = f->C.zb = f->C.mv = NULL;
  f->base = NULL; f->prio = NULL; f->vm = NULL; f->sd = NULL;
}
// ---- C0/1B53: the location song (disasm/notes/audio_commands.md sec. 7) ----
// The loader chain is C0/00F4 = 092B -> 1B53 (the song) -> 0960, so the song is committed before the scene script
// exists (an init's op 0xEA overrides it): it runs before CtSceneCreate and is handed over as a carry. It stages
// $1E00-$1E03 and stores $7E29AE with plain writes (C0/1B5F-1B86), APU or not. Returns the song id, or -1 when the
// record's bit 7 is set (C0/1B7D's BMI skips both the store and the play).
CtAudio* g_fieldAudio = NULL;
static void menuPreludeSpc(int phase) {          // the menu open's SPC time (menuShellPrelude)
  if (!g_fieldAudio || !g_ruleAudio || hostSyncFree() || hostSoundInstant()) return;   // (not under the sync / upload mods)
  if (phase == 0) CtAudioAdvance(g_fieldAudio, MENU_PRELUDE_SPC_LEAD);
  else CtAudioFrame(g_fieldAudio);
}
// The VM's `JSL $C7:0004` and its two APU out-port polls ($ED waits on $2141, $EE on $2143), routed to the sound
// module; with no sink installed the polls read 0, so a headless run never waits on an absent APU.

// The fight's V-IRQ. Every fight NMI -- D1/E77C (IRQ vector D1/FE97, installed by D1/F1B0) and the exit tail's D1/F4C0
// (CD/0418) -- opens with `LDA #A1 / STA $4200` (D1/E792, D1/F4D6): the V-IRQ armed at the field's VTIME 211 (C0/0B47
// `LDA #00D3 / STA $4209`). D1/FE97 then waits for that line's H-blank (D1/FEB8 `LDA $4212 / AND #40 / BEQ`), beam time
// on both sides like the field's C0/ECEB: about 1,050 cycles a frame, the only beam time outside bank C7.
#define FIGHT_IRQ_LINE 211
// A field script's JSL meets the field's V-IRQ (g_fieldIrqLine, set per frame in main()), a fight's JSL the fight's
// (FIGHT_IRQ_LINE); every other post of this host (menus, shops, the world) meets none (CtAudioSetRuleIrq -1, the default).
static void fieldSoundPost(void* ctx, uint8_t* mem7E) {
  if (g_ruleAudio) CtAudioSetRuleIrq((CtAudio*)ctx, g_fieldIrqLine);
  CtAudioService((CtAudio*)ctx, mem7E);
  if (g_ruleAudio) CtAudioSetRuleIrq((CtAudio*)ctx, -1);
}
// The battle's JSL under the rule (CtBattleSoundSink.postRule; CtAudioRuleOn): it starts where the battle NMI's own waits
// left the beam (its last raster wait's line, else the pad latch's auto-read, else the vblank), and every NMI the JSL
// spans waits the same. Returns the vblanks it crossed.
static int fieldSoundPostBattleRule(void* ctx, uint8_t* mem7E, int nmiLine, int padLatch) {
  CtAudio* a = (CtAudio*)ctx; int fr = 0;
  long at = nmiLine ? CtAudioRuleLineAt(nmiLine) : (padLatch ? CtAudioRulePadWait() : 0);
  CtAudioSetRulePost(a, at, at); CtAudioSetRuleIrq(a, FIGHT_IRQ_LINE);
  CtAudioService(a, mem7E);
  CtAudioLastPostRaster(a, &fr, NULL, NULL);
  CtAudioSetRulePost(a, CtAudioRulePadWait(), CtAudioRulePadWait());   // back to the field's own
  CtAudioSetRuleIrq(a, -1);
  return hostSoundInstant() ? 0 : fr;                // (instant uploads: the fight never stalls on its SPC)
}
static void fieldSoundFrameSpc(void* ctx) { CtAudioFrame((CtAudio*)ctx); }   // a headless fight's frame of SPC (the rule)
// The event VM's sink: the same JSL, priced (the loader clock's frames crossed and return line), so the VM loses the
// frames a synchronous song upload costs the ROM (song_load_freeze.md section 6).
int g_sndTraceFrame = 0;   // CT_SNDTRACE: the field loop's frame, stamped on every post below
static int g_loadSpcLead = 0;   // this iteration loads a location: its sound posts run before the SPC's slice (below)
static int g_titleOpenSpc = 0;     // this iteration opens the title (`FF 02`): its sound posts come before the frame's slice
static int g_dfRebootLoad = 0;     // op 0xDF / 0xE1 rebooted this iteration (C0/3B71's spin saw the vblank): the load follows
static int g_stageRebootLoad = 0;  // an overlay machine's END rebooted this iteration (no $3177): the load follows on the next
#define LOAD_SPC_LEAD (5751L + 3060L)   // master cycles from the vblank to C0/1B73's JSL C7:0004 (the traces' mean)
#define LOAD_NMIOFF_AT (5751L - 716L)   // ...and to C0/0B5D's NMI-off write, where the walk's W starts (0B5D -> 0B86: 716)
static uint32_t g_loadSpcBase = 0;     // a field load's SPC cycle at that vblank, and the iteration that loaded
static int g_loadSpcBaseOn = 0, g_loadSpcBaseF = 0;
#define STAGE_END_SPC_LEAD (4252L + 218L + 4008L)   // the vblank -> C0/1B73's JSL out of an overlay machine's END (below)
// ...and an END that runs the teardown $3177 (five driver resets, $7E:377E's posts and echo polls): from the last echo
// poll's exit (`7E:37A5 RTS`) to C0/1B73's `JSL C7:0004` via 303B's `JML C0:0000`, C0/0B5A and C0/0B86 (measured with
// --cputrace on the attract's first title exit). The teardown's posts leave the SPC at that exit.
#define STAGE_TEARDOWN_SPC_LEAD 4148L
// The Gate warp's exit (FD's tail -- FD/EAB7's restore, FD/EAC8's blank -- then `JML $C0:0000`, C0/0B5A, C0/0B86): the
// load's first `JSL C7:0004` (C0/1B73) makes its first store 63,866 master cycles past the vblank on the rule's cartridge
// (MEASURED, route leg 29's arrival in loc 008: `$2143 = FF at C7/0623` on line 9 h 1122, PEEK_APUTRACE); the lead is that
// less the JSL's own way to its first store.
#define GATE_WARP_SPC_LEAD 63090L
// Ops DF / E1's reboot (C0/3B71's spin -> C0/3B79-3B8F -> C0/0B4E -> `BRL C0:0000` -> C0/0B5A -> C0/0B86): the field
// NMI's pad latch, the NMI-off stretch to C0/0B86 (line 229 h 190, 5,646 past the vblank), then C0/0B86 -> the JSL as in
// LOAD_SPC_LEAD (measured with --cputrace on the attract's hub DF and on the staff roll's E1 05B -> 05C).
#define REBOOT_SPC_LEAD (5646L + 3060L)
// The reset (C0/000E), measured from power-on with --cputrace: C0/0053's `JSL C7:0000` at 676,798 (after the clears'
// DMA); the upload and its tail to C0:0057 (CtAudioColdBoot); C0/0057's C2/8D6A SRAM scan to C0/005D, 102,888 on a blank
// cart; C0/005D -> C0/0066 -> C0/0B86 -> the first location JSL at C0/1B73, 3,946 more.
#define LD_FRAME_MASTER 357368L        // a frame, 262 lines of 1,364 master cycles
// The title's opening (entry 2, `FF 02`): one NMI-off stretch from C3:0014 (`STA $4200 = 01`, 4,468 past the vblank) to
// $7E:3019's `STA $4200 = A1`, measured with --cputrace: C3:0014 -> the first $377E of $3177's driver reset; the last
// $377E's return (30F6) -> $3775's JSL C7:0004 for the song; the spin's end ($5AB1) -> $3019's NMI on. The JSLs and the
// spin are the loader clock's own.
#define TITLE_OPEN_AT 4468L
#define TITLE_RESET_LEAD 5950182L
#define TITLE_SONG_LEAD 5669358L
#define TITLE_TAIL 302722L
#define POWERON_TO_C7 676798L          // power-on (c 0) -> C0/0053's JSL C7:0000: the SPC's time before the upload
#define RESET_SRAM_SCAN 102888L        // C0/0057 -> C0/005D, the blank cart's scan (CPU work in the reset's black)
#define RESET_LOAD_SPC_LEAD (RESET_SRAM_SCAN + 3946L)   // the upload's RTL -> the reset load's first JSL C7:0004

// C0/000E, the cold init a running game jumps into (C0:FF00 -> FD:C000 -> C0:000E): C0/2DF1's three clears ($7E:0000 x
// $0500, $7E:0700 x $E900, $7F:5080 x $5080), `JSL C7:0000` (C0/0053) and the SRAM scan (C0/0057, $7F0061). Returns the
// WRAM; *cyc is the CPU time owed as the load's black frames, *wall the driver upload's. reset.md.
static uint8_t* fieldColdInit(CtAudio* audio, const char* why, int frameNo, long* cyc, long* wall) {
  uint8_t* cw = CtWramSys(fieldWram());
  memset(cw + 0x0000, 0, 0x0500); memset(cw + 0x0700, 0, 0xE900); memset(cw + 0x15080, 0, 0x5080);
  // The DMA's own time (dma.c dma_doDma: a transfer's 8-cycle overhead, 8 per channel, 8 per byte).
  *cyc = 8L * (0x0500 + 0xE900 + 0x5080) + 3L * 16 + RESET_SRAM_SCAN;
  if (audio) { long long um = 0; int uf = 0;
    if (CtAudioColdBoot(audio, &um, &uf)) *wall = (long)um;
    CtAudioSeedMailboxPage(audio, cw);
    printf("reset: C0/0053 JSL C7:0000 re-uploaded the driver on the running SPC: %lld master cycles, %d frame(s)\n", um, uf); }
  cw[0x10061] = (uint8_t)CtMenuSaveBootScan(fieldSram(), CT_SRAM_BYTES, cw, ctCharBase, (long)sizeof ctCharBase);
  printf("reset: %s -> C0/000E cold init at f%d%s: WRAM cleared, $7F0061=%d, reboot into loc %03X\n",
         why, frameNo, strcmp(why, "CF/E702 JML C0:FF00") ? "" : " ($BB00 reached 0)",
         cw[0x10061], cw[0x0100] | (cw[0x0101] << 8));
  return cw;
}
// The wall cycles a load's sound JSLs took, from what the sink reports for them (CtSceneLoadSongPrice /
// CtSceneLoadPostsFlush: NMIs crossed << 10 | the end line, for a clock that began on line 12): the elapsed lines are the
// (end - 12) + 262k whose run from line 12 reaches line 225 exactly that many times; 1364 cycles a line.
static long loadSinkWall(int sp) {
  int nmi = sp >> 10, el = sp & 1023;
  for (int k = 0; k < 400; k++) {
    long e = (long)el - 12 + 262L * k;
    if (e < 0) continue;
    int hits = (12 + e >= 225) ? (int)((12 + e - 225) / 262) + 1 : 0;
    if (hits == nmi) return e * 1364L;
  }
  return 0;
}
// CT_LITTAPE=<file> (tools/playthrough.py cmp --clock): the cartridge's lit frames, one decimal a line, ascending.
// CT_CLKTAPE=<file> (the same mode): the frames the play clock `$0400` ticks again after a pause of two frames or more
// -- where an NMI-off load ends (a room entered by op DE / DF / E1 lights itself from its script). field_load_cost.md.
static int fieldTapeNext(const char* env, int frame) {
  static int* tt[2]; static int nn[2] = { -1, -1 };
  int w = env[3] == 'C';                                   // CT_CLKTAPE / CT_LITTAPE
  int* t = tt[w]; int n = nn[w];
  if (n < 0) {
    n = 0; const char* f = getenv(env); FILE* fp = (f && *f) ? fopen(f, "r") : NULL;
    if (fp) { int cap = 256, v; t = (int*)malloc(sizeof(int) * (size_t)cap);
              while (t && fscanf(fp, "%d", &v) == 1) { if (n == cap) { cap *= 2; t = (int*)realloc(t, sizeof(int) * (size_t)cap); if (!t) break; } t[n++] = v; }
              fclose(fp); if (!t) n = 0; }
    tt[w] = t; nn[w] = n;
  }
  for (int k = 0; k < n; k++) if (t[k] > frame) return t[k];
  return -1;
}
static int fieldLitTapeNext(int frame) { return fieldTapeNext("CT_LITTAPE", frame); }
static int fieldClkTapeNext(int frame) { return fieldTapeNext("CT_CLKTAPE", frame); }
// C7/0A39-0A51, what a song command leaves in the mailbox's third and fourth bytes (ct_vm.h CtSoundSink.songBytes): only
// a command the dispatch takes to C7/01A1 ($10, $11, $14, $15 with the driver latch up) with a song id under the count.
static int fieldSoundSongBytes(void* ctx, const uint8_t* mem7E, uint8_t out[2]) {
  CtAudio* a = (CtAudio*)ctx; int edl = 0, scalar = 0;
  if (!a || !mem7E || !(mem7E[0x1E05] & 0x80)) return 0;
  uint8_t c = mem7E[0x1E00];
  if (c != 0x10 && c != 0x11 && c != 0x14 && c != 0x15) return 0;
  if (mem7E[0x1E01] >= CtAudioSongCount(a) || !CtAudioSongRecord(a, mem7E[0x1E01], &edl, &scalar)) return 0;
  out[0] = (uint8_t)scalar; out[1] = (uint8_t)edl;
  return 1;
}
static int g_loadPostLine = -1;        // a load's queued JSL placed inside its frame: the line it begins on (else the caller's)
static int fieldSoundPostVm(void* ctx, uint8_t* mem7E, int startLine) {
  if (g_loadPostLine >= 0) startLine = g_loadPostLine;
  CtAudio* a = (CtAudio*)ctx; int fr = 0, el = startLine;
  uint8_t c0 = mem7E ? mem7E[0x1E00] : 0, c1 = mem7E ? mem7E[0x1E01] : 0;
  // The HDMA the JSL meets is the room's own: the field's mean is the six-channel program's, and a room with other
  // channels live (`$0128`, their tables) spends what its program costs over that one (audio.c CtAudioFieldHdmaOver) --
  // the Gate's warp, leg 84's `10 37`: 21,300 master a frame on the cartridge for the mean's 14,310.
  if (g_ruleAudio) { CtAudioSetRuleIrq(a, g_fieldIrqLine); CtAudioSetRuleHdmaOver(a, CtAudioFieldHdmaOver(a, mem7E)); }
  CtAudioSetPostLine(a, startLine); CtAudioService(a, mem7E); CtAudioLastPostRaster(a, &fr, &el, NULL);
  if (g_ruleAudio) { CtAudioSetRuleIrq(a, -1); CtAudioSetRuleHdmaOver(a, 0); }
  if (getenv("CT_SNDTRACE") && c0)
    fprintf(stderr, "[snd] vm f%d cmd=%02X p1=%02X from line %d: %d NMI(s) crossed, returns on line %d\n", g_sndTraceFrame, c0, c1, startLine, fr, el);
  return (hostSoundInstant() ? 0 : fr) * 1024 + el;  // (instant uploads: the upload parks nothing)
}
// The `JSL $C7:0004` a stager performs for itself (the field VM's sound ops, the scene-load staging and the overworld
// entry do it inline in the ROM). No audio -> inert; the mailbox stays staged, as when the driver latch is down.
void fieldSoundFlush(uint8_t* mem7E) { if (g_fieldAudio && mem7E) CtAudioService(g_fieldAudio, mem7E); }
// The race's sound (seq_race.h CtRaceIo, ctx = the host's WRAM): a script's `F6` and the bump's `19 98 80` post the
// mailbox $1E00-$1E03 the stage wrote, like every other `JSL $C7:0004`; the engine's pitch writes the SPC's input ports
// ($2141 = pitch, $2140 = $89: `$7E:4BD2` / `4BD7`).
// While the race opens (g_raceOpening) its posts are inside the setup's NMI-off stretch (song $2C's `JSR $375F` at
// $7E:3B51), so their SPC time (the C7 code's real cycles) is summed into that stretch.
static int g_raceOpening = 0; static long long g_raceOpenPostMaster = 0;
// A $C3 stage's opening is one NMI-off stretch from C3:0014, and its driver reset ($7E:3177, the first $7E:377E) comes
// TITLE_RESET_LEAD master cycles after it, itself TITLE_OPEN_AT past the vblank -- the same code for every entry. The
// port posts when it opens the stage, so the SPC first runs what is left of that lead (CtAudioAdvance): the song the
// field left plays on through the decompression. disasm/notes/field_load_cost.md.
#define STAGE_OPEN_RESET_LEAD (TITLE_OPEN_AT + TITLE_RESET_LEAD - LD_FRAME_MASTER)
static void stageOpenSpcLead(CtAudio* audio, int seqId) {
  if (!audio || !g_ruleAudio || hostSyncFree() || hostSoundInstant()) return;
  if (seqId & 0xA0) return;                       // $0384 bit 5 / bit 7: no driver reset in the init (30BD / 30E9)
  CtAudioAdvance(audio, STAGE_OPEN_RESET_LEAD);
}
// ...but the posts of the setup's last NMI ($7E:3013 JSL C3/08D0, seq_race.h g_ctRaceOpenNmi) the cartridge sends at the
// stretch's end, after the black frames: kept here ($1E00-$1E03 as written) and posted as the hold runs out. (The
// attract's second race posts its curtain sound in that NMI; at the opening it would sound 45 frames early.)
static uint8_t g_raceDeferred[8][4]; static int g_raceDeferredN;
static void raceSndPost(void* c) {
  if (g_ctRaceOpenNmi) { if (g_raceDeferredN < 8) memcpy(g_raceDeferred[g_raceDeferredN++], (uint8_t*)c + 0x1E00, 4);
                        ((uint8_t*)c)[0x1E00] = 0; return; }   // ($C7:0192's STZ $00, as the JSL's own exit: the host's catch-all must not send it)
  fieldSoundFlush((uint8_t*)c);
  if (g_raceOpening && g_fieldAudio) g_raceOpenPostMaster += CtAudioLastPostRaster(g_fieldAudio, NULL, NULL, NULL);
}
static void raceSndSfx(void* c, uint8_t a, uint8_t b, uint8_t d) {
  (void)a; (void)b; (void)d;
  if (g_ctRaceOpenNmi) { if (g_raceDeferredN < 8) memcpy(g_raceDeferred[g_raceDeferredN++], (uint8_t*)c + 0x1E00, 4);
                        ((uint8_t*)c)[0x1E00] = 0; return; }   // ($C7:0192's STZ $00, as the JSL's own exit: the host's catch-all must not send it)
  fieldSoundFlush((uint8_t*)c);
}
static void raceSndDeferredFlush(uint8_t* w) {          // (the hold's end: the setup's last NMI's posts, in order)
  if (!g_raceDeferredN || !w) return;
  uint8_t keep[4]; memcpy(keep, w + 0x1E00, 4);
  for (int i = 0; i < g_raceDeferredN; i++) { memcpy(w + 0x1E00, g_raceDeferred[i], 4); fieldSoundFlush(w); }
  memcpy(w + 0x1E00, keep, 4); g_raceDeferredN = 0;
}
static void raceSndApu(void* c, uint8_t pitch) {
  (void)c;
  if (g_fieldAudio) { CtAudioPortWrite(g_fieldAudio, 1, pitch); CtAudioPortWrite(g_fieldAudio, 0, 0x89); }
}
// The frames the stage's last song post (C3/09A4's JSL C7/0004) kept the CPU in the driver's handshake: the NMIs it crossed
// on the host's own sound processor. `$0388` stays set through them (the race's win reads it: $7E:4677 / $7E:4755).
static int raceSndPostFrames(void* c) {
  (void)c; int fr = 0;
  if (g_fieldAudio) CtAudioLastPostRaster(g_fieldAudio, &fr, NULL, NULL);
  return fr;
}
// A script's `F5` (C3/0C2A) reads the SPC's output port 2 -- the song's marker -- off the host's own sound processor.
static uint8_t raceSndPort(void* c, int n) {
  (void)c; uint8_t in[4], out[4];
  if (!g_fieldAudio) return 0;
  CtAudioPorts(g_fieldAudio, in, out); return out[n & 3];
}
// A native stage's opening, priced whole (disasm/notes/sequence_table.md sec. 15). The stretch is the rule's NMI-off one:
// C0/3FD3's JSR C0/0B4E turns the NMI off at C0/0B5D and the stretch starts there at phase 0, less the three vblank lines'
// refresh the hold does not return (122). C3:0000 runs 204 cycles after C0/0B5D; the overlay's work to $7E:3010 is
// C3:0000 -> C3/0557 (716), the decompression (`oc`, net of DRAM refresh, hence x 1364 / 1324), $7E:3000 -> the setup (the
// common init $3063, its DMAs and the $3043 dispatch: 54380), the setup (`os`) and $388B (4704). The stretch crosses
// floor(C / 357368) frame boundaries; `JSR $31B0` then waits for the next vblank, so the stage's first NMI is the frame
// after. The race prices its own song post on the host's SPC (sequence_table.md sec. 12).
static int seqOpeningHold(long oc, long os) {
  long long c = (long long)oc * 1364 / 1324 + 716 + 54380 + os + 4704;
  return costBiased("stage", -1, (int)((c + 204 + 122) / 357368) + 1, 1);
}
// A $C3 stage's picture: the stage's PPU state (the compositor's arrays and registers, the HDMA channels, the ports),
// filled by the stage's own code (seq_racepic.c, seq_entry3pic.c) and drawn after each NMI. Opened with the stage: the
// registers reset, VRAM the field's (g_fieldVram; entry 3 draws with the tiles and maps loc 06B left). Only stages whose
// picture is ported get it.
static CtSeqStagePic g_stagePic;
// Entry 5's opening keeps the screen on (C0/260E's waits run the field's own NMI; C3:003B turns the NMI back on before the
// overlay's decompression, C3:0548 storing INIDISP 0F): the room as the field left it stays on the screen until the stage's
// first NMI. MEASURED on the rule's cartridge, playthrough leg 95: f83984-f83987, the room, unchanged.
static uint8_t g_e5Hold[CAMW * CAMH * 3];
uint16_t g_fieldVram[0x8000];
// The three field tilemaps of that image ($6000-$77FF, 64x32 each) word by word: 1 = the word is one the field's own
// writers put there and this image saw (the entry's fill, the edge streamer: fieldVramSink) -- the cartridge's VRAM
// holds the same; 0 = not known (a seeded start, whatever a fight, a menu, the overworld or a stage left there).
// Only known words are drawn in place of the map's (fieldRingOverrides).
// The image outlives a room's load: a location's fill (C0/0A96-0AF3) writes each camera-built layer's first 32x32 half
// (C0/7F62) and C0/87F1's one column; the other half keeps what VRAM held. Only a program the image does not follow (a
// fight's boot, the overworld, a stage) makes the next fill forget it. disasm/notes/field_bg_tilemap.md.
int g_ringForeign;
// The bytes of the WRAM map's page ($7E:3000-$7FFF) the port vouches for (move.c g_ctMapVouch, which bgRec reads for a
// cell outside its layer's own map): none once another program has had the RAM.
extern uint8_t g_ctMapVouch[0x5000];
extern uint8_t* g_ctLzMapVouch;                          // (lz.c ct_lz_map_to_wram marks the cells it writes)
// ...and move.c's provenance of $7E:C800-$DFFF (the column tails, CtVmBgWramMark): the same writers the port does not
// follow -- a fight (the boot), a menu (the open), the overworld, a stage -- leave it not known; the load's packets and
// map image, and a seed, make it known again.
void CtVmBgWramMark(int lo, int hi, int known);
void CtVmBgKnownFightEnter(const uint8_t* r); void CtVmBgKnownFightLeave(const uint8_t* r);
extern void (*g_ctLzMapImageHook)(int lo, int hi);
void fieldLzImageKnown(int lo, int hi) { CtVmBgWramMark(lo, hi, 1); }
void fieldMapVouchForget(void) { memset(g_ctMapVouch, 0, sizeof g_ctMapVouch); CtVmBgWramMark(0xC800, 0xE000, 0); }
void fieldRingForget(void) { memset(g_ringKnown, 0, sizeof g_ringKnown); }
// The field menu's VRAM in the image ($6000-$77FF; C2/8000 -> C2/8096): C2/940D's clear (a fixed-source DMA from VMADD
// 0000: every word 0000), C2/968D's font ($7100-$77FF from tile 0x20), and the screens' queued records (C2/8385 /
// C2/838E, drained by C2/8663 from the menu's NMI), whose buffers the port does not keep: those words are not known
// after a menu. The census of records and callers: disasm/notes/field_bg_tilemap.md.
static void fieldRingSpan(int lo, int hi, int known) {          // words [lo, hi]: 0000 known, or not known
  for (int a = lo; a <= hi; a++) { g_fieldVram[a] = 0; g_ringKnown[a - 0x6000] = (uint8_t)known; }
}
static void fieldRingMenuOpen(int exch, int loader, int mb) {
  mbOpen(mb);
  // C2/94F4 clears the whole VRAM (DMA 0, a fixed zero from C2:9510) and C2/869C ships the menu's own characters over
  // $0000-$197F and $1E00-$1FBF ($7E:2E00.., FF:E55C): BG1/BG2's characters 0-255 are the menu's, which this image does
  // not follow. MEASURED on the rule's cartridge (a DMA probe over playthrough leg 93: four opens, each the same four DMAs).
  fieldLowKnown(0x1000, 0x1000, 0);
  fieldRingSpan(0x6000, 0x77FF, 1);                             // C2/940D
  if (menuFontC2) {                                             // C2/968D's C2:FC77
    for (int k = 0; k < 0x700; k++) {
      g_fieldVram[0x7100 + k] = (uint16_t)(menuFontC2[0x200 + 2 * k] | (menuFontC2[0x201 + 2 * k] << 8));
      g_ringKnown[0x1100 + k] = 1;
    }
  } else fieldRingSpan(0x7100, 0x77FF, 0);
  fieldRingSpan(0x7000, 0x70FF, 0);                             // FC77's $4E00-$4FFF, then C2/D156's D198
  fieldRingSpan(0x6000, 0x63FF, 0);                             // FBF8 / FBFF / FC0D (the first half)
  fieldRingSpan(0x6800, 0x6B3F, 0);                             // FC1B / FC29 / C2/FB92
  if (!mb) fieldRingSpan(0x6400, 0x67FF, 0);                    // FBF8 / FC06 (the second half)
  if (!mb) fieldRingSpan(0x6F40, 0x6FFF, 0);                    // FC37 / FC3E / FC45
  // (In the model's mode the rest of the second halves keeps C2/940D's 0000 until a record lands there.)
  // ...but the last column of rows 26-28 ($6F5F / $6F7F / $6F9F) is known: FC45 / FC3E carry it from $7E:5CBE / 5CFE /
  // 5D3E, which C2/968D's tail zero-fills on every entry (C2/9819 -> C2/9512). field_bg_tilemap.md, "Source notes".
  for (int r = 26; r <= 28; r++) fieldRingSpan(0x6C1F + 32 * r, 0x6C1F + 32 * r, 1);
  if (exch || loader) fieldRingSpan(0x6800, 0x6FFF, 0);         // FC14
  if (loader) fieldRingSpan(0x7108, 0x7407, 0);                 // E88A
}
// C2/CE8A `LDX #CE96 / JSR C2/8385` right after C2/CE86's FF/F677: VRAM $7000-$72FF <- $7E:B000, $600 bytes.
static void fieldRingMenuExchChars(const uint8_t* s7, int ok) {
  for (int k = 0; k < 0x300; k++) {
    g_fieldVram[0x7000 + k] = ok ? (uint16_t)(s7[0xB000 + 2 * k] | (s7[0xB001 + 2 * k] << 8)) : 0;
    g_ringKnown[0x1000 + k] = (uint8_t)(ok != 0);
  }
}
// A door / chest handler writes its block to VRAM itself (C0/0D78..1454, C0/1705), words the port's image does not
// take: BG1's cells of those metatiles are no longer known (the picture there is the map's). A chip stands at the
// tilemap's origin ($1D99 / $1D9A) plus its distance from the window's first ($1D0A / $1D0E), C0/7F9A.
// (fieldVramSink: field_caption.h)
// The chest handler's half, C0/16E5-1701: the lid's family into $0161 (0 = $FE, 1 = $E0) and the WRAM map's cell
// $7E:3000,X bumped (the edge streamer builds from it). Returns the family, -1 for a cell that is no lid (16FE BRA
// ->1770: no request). The four tilemap words (C0/1705-1767) and the IRQ arm C0/EFD6: field_treasure_chests.md.
static int fieldChestBump(uint8_t* w7, int ci) {
  int v = w7[0x3000 + (ci & 0xFFFF)];
  w7[0x0161] = (uint8_t)(v != 0xFE);                               // 16E5 STZ $61 / 16F8 INC $61
  if (v != 0xFE && v != 0xE0) return -1;
  w7[0x3000 + (ci & 0xFFFF)] = (uint8_t)(v + 1);
  return v == 0xE0;
}
// The IRQ's half, C0/EFD6-F05D: the four words.
void fieldChestVram(uint8_t* w7, int ci, int fam) {
  int Y = ((ci & 0xFF) * 2 - w7[0x1D0A] + w7[0x1D99]) & 0x3F, X = (((ci >> 8) & 0xFF) * 2 - w7[0x1D0E] + w7[0x1D9A]) & 0x1F;
  int base = w7[0x1D7C] | (w7[0x1D7D] << 8), rec = fam ? 0xBF08 : 0xBFF8;
  g_ctVramMapDma = 1;
  for (int k = 0; k < 4; k++) {
    int y = (Y + (k & 1)) & 0x3F, x = (X + (k >> 1)) & 0x1F;
    fieldVramSink(base + x * 32 + (y < 0x20 ? y : y - 0x20 + 0x400), w7 + rec + k * 2, 2);
  }
  g_ctVramMapDma = 0;
}
void fieldRingForgetRect(const uint8_t* pg, int x0, int y0, int x1, int y1) {
  int base = pg[0x1D7C] | (pg[0x1D7D] << 8);
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++)
      for (int k = 0; k < 4; k++) {
        int col = (pg[0x1D99] + x * 2 + (k & 1) - pg[0x1D0A]) & 63, row = (pg[0x1D9A] + y * 2 + k / 2 - pg[0x1D0E]) & 31;
        int a = base + ((col & 32) ? 0x400 : 0) + row * 32 + (col & 31);
        if (a >= 0x6000 && a < 0x7800) g_ringKnown[a - 0x6000] = 0;
      }
}
static void fieldRingDump(const char* pre, int frameNo) {
  char path[512]; snprintf(path, sizeof path, "%s_f%d.ring", pre, frameNo);
  FILE* rf = fopen(path, "wb");
  if (!rf) return;
  for (int i = 0; i < 0x1800; i++) { uint8_t b[2] = { (uint8_t)g_fieldVram[0x6000 + i], (uint8_t)(g_fieldVram[0x6000 + i] >> 8) }; fwrite(b, 1, 2, rf); }
  fwrite(g_ringKnown, 1, sizeof g_ringKnown, rf);
  fclose(rf);
}
static void fieldVramShotDump(const char* pre, int frameNo) {   // CT_SHOTS_VRAM: the image (64 KB, words LE) and the WRAM
  char path[512]; snprintf(path, sizeof path, "%s_f%d.vram", pre, frameNo);
  FILE* vf = fopen(path, "wb");
  if (vf) { for (int i = 0; i < 0x8000; i++) { uint8_t b[2] = { (uint8_t)g_fieldVram[i], (uint8_t)(g_fieldVram[i] >> 8) }; fwrite(b, 1, 2, vf); } fclose(vf); }
  const uint8_t* wr = CtWramSys(fieldWram());
  snprintf(path, sizeof path, "%s_f%d.wram", pre, frameNo);
  FILE* wf = wr ? fopen(path, "wb") : NULL;
  if (wf) { fwrite(wr, 1, 0x20000, wf); fclose(wf); }
  snprintf(path, sizeof path, "%s_f%d.cgram", pre, frameNo);     // ...and the CGRAM image the field draws with
  FILE* cf = fopen(path, "wb");
  if (cf) { fwrite(g_fieldCgram, 1, sizeof g_fieldCgram, cf); fclose(cf); }
}
// The gate warp's own machine (seq_gwarp.c): its program's state, the WRAM it runs over (the field's, copied at the jump
// and handed back at its `JML $C0:0000`) and its last picture (the frame of the JML draws none).
static CtGwarp g_gwarp;
static uint8_t g_gwWram[0x20000];
static uint8_t g_gwPic[CAMW * CAMH * 3];
static void stagePicOpen(void) {
  fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget();                  // (a stage writes VRAM of its own)
  fieldLowKnown(0x1000, 0x1000, 0);                                             // (...until it hands its image back)
  memset(&g_stagePic, 0, sizeof g_stagePic); CtSeqPicReset(&g_stagePic.p);
  g_hostSeqMem = &g_stagePic.p;
  memcpy(g_stagePic.p.vram, g_fieldVram, sizeof g_stagePic.p.vram);
  if (getenv("CT_STAGEPIC_TRACE")) { long n = 0; for (int i = 0; i < 0x8000; i++) n += g_fieldVram[i] != 0;
    { const char* dp = getenv("CT_STAGEPIC_VRAMDUMP"); FILE* df = dp ? fopen(dp, "wb") : NULL; if (df) { fwrite(g_fieldVram, 2, 0x8000, df); fclose(df); } }
    fprintf(stderr, "stagepic: open, the field VRAM has %ld nonzero words (1000: %04X 6140: %04X 6800: %04X)\n", n, g_fieldVram[0x1000], g_fieldVram[0x6140], g_fieldVram[0x6800]); }
}
// The field's PPU as a stage entered with A's bit 7 finds it (entry 5, C0/260E's A = 85: C3:003B skips the common init's PPU
// reset, so the room's picture stands and the stage's setup changes only what it needs): FD/C0D7, the field's own init
// (`D = $2100`: BGMODE 09, BG12NBA 11, BG34NBA 05, OBSEL 00, SETINI 00), the map bases channel 0's records leave ($7F:14F0-14F3,
// FD/C129-C151: BG1SC .. BG4SC), and the fixed colour of the field's NMI (C0/EC3D-EC45: COLDATA E0, then $0121).
static void stagePicFieldRegs(const uint8_t* w) {
  CtSeqPic* p = &g_stagePic.p;
  CtSeqPicWrite(p, 0x05, 0x09, 0); CtSeqPicWrite(p, 0x0B, 0x11, 0); CtSeqPicWrite(p, 0x0C, 0x05, 0);   // FD/C0E0-C0EA
  CtSeqPicWrite(p, 0x01, 0x00, 0); CtSeqPicWrite(p, 0x33, 0x00, 0);                                   // FD/C0F8-C0FC
  for (int k = 0; k < 4; k++) CtSeqPicWrite(p, (uint8_t)(0x07 + k), w[0x114F0 + k], 0);               // channel 0's records
  CtSeqPicWrite(p, 0x32, 0xE0, 0); CtSeqPicWrite(p, 0x32, w[0x0121], 0);                            // C0/EC3D-EC45
}
// `$213F`'s bit 7, the PPU's field, as a stage's NMI reads it (`LDA $213E` 16-bit, the ending's $9E7B / $9A0C): it flips every
// frame. Its phase is a cold boot's -- the first frame odd (ppu.c ppu_handleFrameStart), the port's frame f the cartridge's f + 2;
// a run started from a WRAM image keeps that phase from its own first frame.
static int fieldPpuField(void* c) { (void)c; return !(g_sndTraceFrame & 1); }
// The widescreen mod for a native stage's picture: seq_pic.c draws the sides into g_seqWide (seq_pic.h g_seqPicWideSide),
// black while the stage's opening holds, and the host shows them round the 256 (g_seqWideW). `art`: the stage's art past
// its edge (scene_art.h), from the Steam release (the Steam margins mod) or the scene adjustments mod (settings.h
// sceneAdjust), drawn in place of the layers `skip` leaves out.
// CT_TALL_NOSTAGE (measurement): a stage's taller picture with black bands, as before R6.
static int tallNoStage(void) { static int v = -1; if (v < 0) v = getenv("CT_TALL_NOSTAGE") ? 1 : 0; return v; }
static void stageWideBegin(int skip, int skipModes, CtSeqPicArtFn art) {
  int sw = hostWideW(); g_seqWideW = 0; g_seqPicWideSkip = skip; g_seqPicWideSkipModes = skipModes; g_seqPicArt = NULL;
  g_seqTallW = 0; g_seqPicTallOut = NULL; g_seqPicTallTop = g_seqPicTallBottom = 0;
  { const int H = hostPicH(), w = sw > CAMW && sw <= FIELD_WMAX ? sw : CAMW;   // (the taller picture: its lines past the
    if (H > CAMH && H - CAMH <= CAMH && !tallNoStage()) {                     //  screen's top and bottom, a mod -- R6)
      g_seqTallTop = (H - CAMH) / 2; g_seqTallBottom = H - CAMH - g_seqTallTop; g_seqTallW = w;
      g_seqPicTallTop = g_seqTallTop; g_seqPicTallBottom = g_seqTallBottom; g_seqPicTallOut = g_seqTall;
      memset(g_seqTall, 0, (size_t)w * (H - CAMH) * 3);                       // (black while the stage's opening holds)
    } }
  if (sw > CAMW && sw <= FIELD_WMAX) {
    g_seqPicWideSide = (sw - CAMW) / 2; g_seqPicWideOut = g_seqWide; memset(g_seqWide, 0, (size_t)sw * CAMH * 3);
    g_seqWideW = sw;
    const int steam = CtSettingsGet()->wideSteamMargins, own = CtSettingsGet()->sceneAdjust;
    if (art == CtSceneArtEntry3 && g_hostInteractive) {               // (entry 3: the Steam release's art, the adjustments')
      if (steam || own) { CtSceneArtEntry3Set(steam, own); g_seqPicArt = art; g_seqPicWideSkip = 0; }
    } else if (art == CtSceneArtEntry6 && g_hostInteractive) {        // (entry 6: no copy of its BG1; the Steam cockpit walls)
      CtSceneArtEntry6Set(steam); g_seqPicArt = art;
    }
  }
}
static void stageWideEnd(void) { g_seqPicTallOut = NULL; g_seqPicTallTop = g_seqPicTallBottom = 0; g_seqPicWideSide = 0; g_seqPicWideSkip = 0; g_seqPicWideSkipModes = 0; g_seqPicWideOut = NULL; g_seqPicArt = NULL; }
static CtRaceIo raceIoFor(uint8_t* w) {
  CtRaceIo io; memset(&io, 0, sizeof io);
  long rl = 0; const uint8_t* rb = CtBattleRom(&rl);
  io.ctx = w; io.post = raceSndPost; io.sfx = raceSndSfx; io.apu = raceSndApu; io.rom = rb; io.romLen = rl;
  io.field = fieldPpuField;
  if (g_fieldAudio) io.port = raceSndPort;                        // a script's `F5` waits on the song's marker
  if (g_fieldAudio) io.postFrames = raceSndPostFrames;            // a song's post holds `$0388` for its frames
  return io;
}
// The sound driver still busy on its port 1 ($2141 != 0) -- what screen $07's song task polls before each post (C2/CBC1,
// C2/CC28). Read only where the SPC keeps the console's clock (lockstep, paced, the rule's audio); elsewhere it never waits.
static int menuExchBusy(void) {
  static int ls = -1; if (ls < 0) ls = getenv("CT_AUDIO_LOCKSTEP") ? 1 : 0;
  if (!g_fieldAudio || !(ls || g_sndPaced || g_ruleAudio) || hostSoundInstant()) return 0;
  uint8_t po[4] = { 0, 0, 0, 0 };
  CtAudioPorts(g_fieldAudio, NULL, po);
  return po[1] != 0;
}
// One `JSL $C7:0004` of the battle's two field-side sound routines, C0/1BAB (enter) and C0/1BE6 (exit); CT_SNDTRACE=1
// prints it like the VM's own posts.
// C0/A415-A456 (the map build): $0BD7 / $0BD8 from byte 4 of the map image at $7E:B500, `AND #13` when $01BB is set.
// The field's VRAM image: what C0/0960 / 6D2F / 6DCF upload and C0/09DD's assembly at $7E:B000, kept for the stages
// that inherit the PPU (entry 3). sequence_table.md 11.11 and "Source notes".
static int g_fieldVramFillPending = 0;
// The CGRAM the field shows: what C0/712E last DMA'd from the live page $7E:2200 ($200 bytes, BG rows then OBJ rows).
// The field NMI runs it on every frame but one a style tilemap takes (ct_vm.c CtFieldNmiTilemapArm: `EAD1 LDA $46 /
// BNE` -> `BRL EC15`), so the picture reads this image, not the page: during C0/179A's hold FD/E39C keeps stepping the
// page (C0/00DE's FD:FFF7) while the screen keeps the colours of the frame before the first upload.
uint8_t g_fieldCgram[0x200];
// The palette pages: C0/7084 puts the location's BG palette (`$F6:24C0 + rec[3] * $D2`) at $7E:2022.., C0/70E9 the
// text palette `$FF:B210 + ($2991 & 7) * 16 + 2` at $2002, the fixed words $0C63 / $18C6 / $739C at $2012.., and
// copies the base page $2000 onto the live page $2200.
// C0/7084 and C0/70E9 are two steps with the location's scripts between them: C0/7084 is the load's C0/00F4 leg (0100
// JSR; the menu reload's 01C9), C0/70E9 is C0/286C's (2887 JSR), so what the scripts write into the base page reaches
// the screen through C0/70E9's copy (textbox.md, "Source notes").
// A byte of the location's ROM tables: the container's named table when one covers it (CT_ASSET_TABLE, romview.h),
// else the ROM's. (Each user has `rom` / `rl` from CtBattleRom.)
#define FR(o) CtRomByte(rom, rl, (long)(o))
static void fieldPaletteRows(uint8_t* s, int loc) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s || !rom || loc < 0 || loc > 511) return;
  const size_t REC = 0x360000u + (size_t)loc * 14;
  size_t src = 0x3624C0u + (size_t)FR(REC + 3) * 0xD2;                         // 7084-709E
  for (int r = 0; r < 7; r++, src += 0x1E) {                                   // (the scene palettes: CT_ASSET_TABLE)
    const uint8_t* p = CtRomPtr(rom, rl, (long)src, 0x1E);
    if (p) memcpy(s + 0x2022 + r * 0x20, p, 0x1E); }
}
static void fieldPaletteText(uint8_t* s) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s) return;
  { long t = 0x3FB210L + (long)(s[0x2991] & 7) * 16 + 2;                       // 70E9-7107
    const uint8_t* src = CtRomPtr(rom, rl, t, 0x1E);
    if (!src) return;
    memcpy(s + 0x2002, src, 0x1E); }
  fieldWindowFromRom(s);                                                       // (C0/6E5C / C0/29F7, same load)
  s[0x2012] = 0x63; s[0x2013] = 0x0C; s[0x2014] = 0xC6; s[0x2015] = 0x18; s[0x2016] = 0x9C; s[0x2017] = 0x73;   // 7108-7119
  memcpy(s + 0x2200, s + 0x2000, 0x200);                                       // 711D-712A: `LDA #01FF / MVN $7E,$7E`, the whole page (the OBJ rows carry C2/834D's weapon colours)
}
// C0/0112 / C0/0116, the location load's last two legs (C0/0100-0119, after C0/56D4 and before C0/008E's object init):
// FD/DE98 lays the animated tiles' records and tables, FD/E292 the colour animation's records 0-5. A load runs them
// (fieldLoad); the menu's reload does not, so the animations run on from the same values after a menu.
// disasm/notes/field_bg_anim.md.
void fieldBgAnimLoad(uint8_t* s, int loc) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s || !rom) return;
  CtTileAnimLoad(s, rom, rl, loc);
  CtObjSlotLoad(s, rom, rl, loc);
  if (getenv("CT_TILEANIMTRACE")) {
    printf("tileanim load f%d loc %03X 051D=%02X 0153=%02X 05B0=", g_sndTraceFrame, loc, s[0x051D], s[0x0153]);
    for (int k = 0; k < 15; k++) printf("%02X", s[0x05B0 + k]);
    printf(" 7F0400=");
    for (int k = 0; k < 16; k++) printf("%02X", s[0x10400 + k]);
    printf("\n");
  }
}
// C0/28E1 at one of its sites: C0/286C's first JSR (a load's C0/2848; the menus' reload through C0/2824) and C0/18C4
// after a battle, each after a fresh map in WRAM. CT_DOORLIST=1 prints a line per call (field_door_list.md).
static void fieldDoorListPrint(void) {
  const uint8_t* w = CtWramSys(fieldWram()) + 0x11CC8;     // $7F:1CC8 in the flat image
  printf(" list");
  if (w[1] & 0x80) printf(" -");
  for (int k = 0; k < 16 && !(w[k * 2 + 1] & 0x80); k++) printf(" %02X%02X", w[k * 2 + 1], w[k * 2]);
}
void fieldDoorListApply(const char* site, int frameNo) {
  int n = CtWramDoorListApply(fieldWram());
  if (getenv("CT_DOORLIST")) {
    printf("doorlist: f%d C0/28E1 %s", frameNo, site);
    fieldDoorListPrint();
    printf(" reopened %d\n", n);
  }
}
// C0/2872 `JSR C0/6F79`: C0/286C frees the 30 OBJ slots $0B88-$0BA5 again (0x80 through the $2180 port) after every
// script's fn0 has run. The location load did it once already (C0/56B3, before them); the PC loaders' `STX $0B89` /
// `$0B8A` / `$0B8B` (C0/42C4, 4339, 43EC) and the monster loaders' claims (C0/47AC) land in between.
static void fieldPassObjSlots(void) {
  uint8_t* s = CtWramSys(fieldWram());
  if (s) memset(s + 0x0B88, 0x80, 0x1E);                    // 6F8D LDX #1E / 6F8F LDA #80 / STA $2180 / DEX / BNE
}
// C2/AFED's panel loop, `B02B LDA $0D5D / BEQ / LDA #12 / B032 STA $1811,Y` (Y = C2/F626's block of the member,
// C2/8820's `LDA $0D5F,X`): the weak pose 12 when C2/A1EF set $0D5D (`LDA $0D38,X / CMP $9A93 / BCC`), else 00. Run
// by the Item overlay's build and C2/B34F's rebuild. menu2_item_rest.md.
void menuItemPanelPoses(const uint8_t* s7) {
  for (int k = 0; k < 3; k++) {
    const uint8_t v = s7[0x0D5F + k];
    if (v & 0x80) break;
    const int pid = v & 7;
    const int hp = s7[0x2603 + pid * 0x50] | (s7[0x2604 + pid * 0x50] << 8);
    const int sc = s7[0x0D38 + pid * 2] | (s7[0x0D39 + pid * 2] << 8);
    CtMenuSprRequest(pid, sc >= hp ? 0x12 : 0);
  }
}
// C2/BEDC's panel loop (the Tech screen's target overlay), `BF11 LDA $0D38,X / CMP $9A93 / SEP #20 / LDA #00 / STA
// $1818,Y / BCC / LDA #12 / BF22 STA $1811,Y`: as C2/AFED's, except that X is still BEFE's `LDA $71 / ASL A / TAX` --
// the PANEL's index, not the member's. menu2_item_rest.md, "Source notes".
void menuTechPanelPoses(const uint8_t* s7) {
  for (int k = 0; k < 3; k++) {
    const uint8_t v = s7[0x0D5F + k];
    if (v & 0x80) break;
    const int pid = v & 7;
    const int hp = s7[0x2603 + pid * 0x50] | (s7[0x2604 + pid * 0x50] << 8);
    const int sc = s7[0x0D38 + k * 2] | (s7[0x0D39 + k * 2] << 8);
    CtMenuSprRequest(pid, sc >= hp ? 0x12 : 0);
  }
}
// (fieldExitPlaneWram, C0/A66B: field_load.c)
// C0/0960's six character packets in WRAM: C0/099E-09D5 call C0/6D2F for the tileset's list bytes 0-5 (`$F6:1C00` +
// 8 x the record's byte +1; FF = empty), each decompressed (`JSL C3/0002`, packet `$F6:2220` + 3 x the byte) to
// $7E:3000 over the one before. C0/A33B then writes the map's own cells only, so the cells past each layer's width
// keep the packets' bytes (move.c bgRec). field_bg_tilemap.md, "Source notes".
static void fieldTilePacketsWram(const uint8_t* rimg, long rl, int loc, uint8_t* s) {
  int ts = CtRomByte(rimg, rl, 0x360000L + (long)loc * 14 + 1);
  if (ts == 0xFF) return;                                                      // C0/0966 `CMP #FF / BNE / RTS`
  for (int i = 0; i < 6; i++) {
    int idx = CtRomByte(rimg, rl, 0x361C00L + (long)ts * 8 + i);
    if (idx == 0xFF) continue;
    long pe = 0x362220L + (long)idx * 3;
    unsigned a = (unsigned)CtRomByte(rimg, rl, pe) | ((unsigned)CtRomByte(rimg, rl, pe + 1) << 8) | ((unsigned)CtRomByte(rimg, rl, pe + 2) << 16);
    size_t n = ct_lz_decompress_bounded(rimg, (size_t)rl, s + 0x3000, 0x10000 - 0x3000, ct_lz_hirom_offset(a));
    for (size_t k = 0; k < n && k < sizeof g_ctMapVouch; k++) g_ctMapVouch[k] = 1;
    CtVmBgWramMark(0x3000, 0x3000 + (int)n, 1);                              // (and its bytes past $7E:C800, if any)
  }
}
void fieldMapHeaderStage(uint8_t* s, int loc) {
  long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);
  fieldPaletteRows(s, loc);                                                    // C0/7084 (C0/70E9 is C0/286C's)
  if (rimg) {
    ct_lz_load_tiles(rimg, (size_t)rl, loc, (uint8_t*)g_fieldVram);          // C0/0960 / C0/6D2F / C0/6DCF -> C0/2DC8
    // C0/6DCF's FF arm: `LDX $FE / LDA $F60002,X / CMP #FF / BEQ 6E22` -> 6E22 `LDA #01 / STA $BB`: a location with no
    // BG3 tileset (record byte +2 = FF) sets $01BB, which C0/0BE8 cleared at the load's init (ct_vm.c memLoadInit0B86).
    // Readers: C0/A429 / A44C below (`AND #13` on $0BD7/$0BD8, copied to $2C66/$2C67 by C0/0691 for CD/0453's bit-2
    // test), C0/0A14 and the BG3 tilemap gate.
    if (s && CtRomByte(rimg, rl, 0x360000L + (long)loc * 14 + 2) == 0xFF) s[0x01BB] = 1;   // (the record: romview.h)
    if (s) fieldTilePacketsWram(rimg, rl, loc, s);                             // C0/6D2F's scratch, $7E:3000
    if (s) ct_lz_load_anim_tiles(rimg, (size_t)rl, loc, s);                    // C0/6D65 / 6D97: packets 6-7 -> $7F:6000 / 7000
    g_ctLzMapVouch = g_ctMapVouch; g_ctLzMapImageHook = s ? fieldLzImageKnown : NULL;
    if (s) ct_lz_map_to_wram(rimg, (size_t)rl, loc, s);                         // C0/A521-A66B: the cells at $7E:3000..30C0/7000
    g_ctLzMapVouch = NULL; g_ctLzMapImageHook = NULL;
    if (s) ct_lz_load_assembly(rimg, (size_t)rl, loc, s + 0xB000);              // C0/09DD -> $7E:B000, kept when FF: after
    if (s) ct_lz_load_assembly3(rimg, (size_t)rl, loc, s + 0xC000);             // C0/0A14 -> $7E:C000 (the BG3 assembly)
                                                                                 //   the race 1B1's fill reads the credits'
                                                                                 //   text the race program left there
    g_fieldVramFillPending = 1;
  }
  // C0/A36A stages the map header ($7E:B500..) into the layer-size bytes, and C0/7399 (JSR at C0/A4FD) turns each size
  // into its tile mask in the DP page $1D00, which C0/ACFD's cell (`AND $1D1E`), C0/9AA1 and C0/9D35 index the property
  // planes with. (C0/A385-A3B5's $0BCA / $0BC9 / $1D36 and A459-A4FB's scroll speeds are CtSceneLayerScrollLoad;
  // C0/7477-74A0's $1D1A-$1D1D the camera's.)
  { int h0 = rimg ? ct_lz_map_header_byte(rimg, (size_t)rl, loc, 0) : -1;
    int h1 = rimg ? ct_lz_map_header_byte(rimg, (size_t)rl, loc, 1) : -1;
    if (s && h0 >= 0 && h1 >= 0) {
      s[0x0BCC] = s[0x0BCE] = s[0x0BD0] = s[0x0BD2] = s[0x0BD4] = s[0x0BD6] = 0;   // A373-A382
      s[0x0BD3] = (uint8_t)(((h1 & 0x03) + 1) << 4);                               // A3C1-A3CA
      s[0x0BD5] = (uint8_t)(((h1 & 0x0C) + 4) << 2);                               // A3CD-A3D6
      s[0x0BCB] = (uint8_t)(((h0 & 0x03) + 1) << 4);                               // A3D9-A3E6
      s[0x0BCD] = (uint8_t)(((h0 & 0x0C) + 4) << 2);                               // A3E9-A3F2
      s[0x0BCF] = (uint8_t)((h0 & 0x30) + 0x10);                                   // A3F5-A3FC
      s[0x0BD1] = (uint8_t)(((h0 & 0xC0) >> 2) + 0x10);                            // A3FF-A408
      { int h5 = ct_lz_map_header_byte(rimg, (size_t)rl, loc, 5);                  // A40B-A412 `LDA $7EB505 / STA $0BDF /
        if (h5 >= 0) s[0x0BDF] = s[0x0BE0] = (uint8_t)h5; }                        //   STA $0BE0`: the colour math (CGADSUB)
      static const int src[6] = { 0x0BCB, 0x0BCD, 0x0BCF, 0x0BD1, 0x0BD3, 0x0BD5 };
      for (int k = 0; k < 6; k++) {                                                // C0/7399-7475: $1E..$23
        int v = s[src[k]];
        s[0x1D1E + k] = (uint8_t)((v == 0x40 || v == 0x30) ? 0x3F : (v == 0x20) ? 0x1F : 0x0F);
      }
      fieldExitPlaneWram(s, loc);                                                  // C0/A503 JSR C0/A66B (after C0/7399)
    } }
  int b = rimg ? ct_lz_map_header_byte(rimg, (size_t)rl, loc, 4) : -1;
  if (!s || b < 0) return;
  uint8_t d7 = (uint8_t)((b & 0x07) | ((b & 0x08) << 1));           // A41B-A426
  uint8_t d8 = (uint8_t)(((b & 0x70) >> 4) | ((b & 0x80) >> 3));    // A436-A449
  if (s[0x01BB]) { d7 &= 0x13; d8 &= 0x13; }                        // A429-A433 / A44C-A456
  s[0x0BD7] = d7; s[0x0BD8] = d8;
}
// The entry's tilemap fill, C0/0A50-0AC0 (after the object pass C0/5709-58AA and the camera entry C0/74A6): $1D7C /
// $1D7E / $1D80 = $6000 / $6800 / $7000, each layer's 32x32 tilemap built in $7E:C800 and DMA'd, before the main
// loop's first tick.
// FD/C124's tail, `STZ $27 / JSR FD/D52D` (D = $0100, B = $7F): the window's gradient records (CGADSUB, COLDATA) HDMA
// channel 6 reads; 90 records at $7F:1538..$15EB, then `MVN $7F,$7F` of $1538..$1637 onto $1600..$16FF. textbox.md.
static void fieldWindowGradientD52D(uint8_t* w7) {
  uint8_t* dp = w7 + 0x0100;
  uint8_t* b7f = w7 + 0x10000;
  dp[0x27] = 0;                                                    // C1E7 STZ $27
  uint8_t q = 0x28 / 8, r = 0x28 % 8, x = 0, a;                    // D52D-D545: $4214 / $4216
  dp[0xDB] = dp[0xDD] = (uint8_t)(q << 1);                         // D54A-D551
  dp[0xDF] = (uint8_t)(r << 1);                                    // D553-D558
  a = 0xE8;                                                        // D55A
  for (;;) {
    dp[0xE1] = a;                                                  // D55C
    while (x != dp[0xDB]) { b7f[0x1539 + x] = dp[0xE1]; b7f[0x1538 + x] = 0x01; x += 2; }   // D55E-D56E
    dp[0xDB] = (uint8_t)(dp[0xDB] + dp[0xDD]);                     // D570-D575
    a = (uint8_t)(dp[0xE1] - 1);                                   // D577-D57E
    if (a == 0xE0) break;
  }
  dp[0xDB] = (uint8_t)(dp[0xDB] + dp[0xDF]);                       // D580-D585
  while (x != dp[0xDB]) { b7f[0x1539 + x] = 0xE0; b7f[0x1538 + x] = 0x81; x += 2; }         // D587-D597
  dp[0xE1] = 0xE0;                                                 // D599-D59D
  for (;;) {
    dp[0xDB] = (uint8_t)(dp[0xDB] + dp[0xDD]);                     // D5B3-D5B8
    a = dp[0xE1];                                                  // D5BA-D5C1
    if (a == 0xE9) break;
    dp[0xE1] = ++a;                                                // D59F
    while (x != dp[0xDB]) { b7f[0x1539 + x] = dp[0xE1]; b7f[0x1538 + x] = 0x81; x += 2; }   // D5A1-D5B1
  }
  for (int i = 0; i < 0x100; i++) b7f[0x1600 + i] = b7f[0x1538 + i];                         // D5C3-D5CE MVN
}
static void fieldEntryTilemapFill(Field* f, int scene) {
  if (!g_fieldVramFillPending || !f->sd || !f->vm) return;
  { const uint8_t* s7 = CtSceneMem7E(f->vm);
    uint8_t* w7 = (uint8_t*)s7;
    // The tilemaps are built from the WRAM map as it stands, so the copies the load's obj0 slot 1 made (C0/56C8, C0/0206)
    // show at once and nothing the VRAM held before is held any more.
    fieldTileCopyDrain(f, s7, -1, 0);
    for (int L = 0; L < 3; L++) CtFieldScenePicRelease(f->sd, L, NULL, 0, 0);
    CtFieldSceneMapFromWram(f->sd, s7);
    // C0/0A73-0A93 (D = $1D00): the tilemaps' VRAM words and the BGnSC size bytes the HDMA records OR in (FD/C129-C147).
    w7[0x1D7C] = 0x00; w7[0x1D7D] = 0x60;                  // 0A73 LDX #6000 / STX $1D7C   BG1
    w7[0x1D7E] = 0x00; w7[0x1D7F] = 0x68;                  // 0A79 LDX #6800 / STX $1D7E   BG2
    w7[0x1D80] = 0x00; w7[0x1D81] = 0x70;                  // 0A7F LDX #7000 / STX $1D80   BG3
    w7[0x1D82] = 0x00; w7[0x1D83] = 0x78;                  // 0A85 LDX #7800 / STX $1D82   the back buffer (style 3)
    w7[0x1D84] = w7[0x1D85] = w7[0x1D86] = 0x01;           // 0A8B-0A93 LDA #01: 64x32 each
    // C0/0A96-0AF3, the ROM's own fill from the WRAM map (move.c CtVmBgEntryFill): each layer's 32x32 window at the
    // camera (both halves for a layer built from the map) through fieldVramSink, then C0/87F1's right columns.
    // C0/74C7-74D1, the tail of C0/74A6: `STZ $99 / STZ $9B / STZ $9D / BRL 7F9A` -- each tilemap's origin back at 0, 0.
    w7[0x1D99] = w7[0x1D9A] = w7[0x1D9B] = w7[0x1D9C] = w7[0x1D9D] = w7[0x1D9E] = 0;
    if (g_ringForeign) fieldRingForget(); g_ringForeign = 0;   // (whatever ran since the last fill -- the overworld, a stage, a
    CtVmBgEntryFill(w7);                                   //  fight's effects -- left its own words past this fill's halves)
    CtVmBgEdgeNmi(w7);                                     // the first NMI after it: C0/87F1's right columns ($1D7A), the flags spent
    if ((s7[0x0BCA] & 1) && !s7[0x01BB]) g_bg3Plane = 0;    // C0/0AD8-0AF0: BG3's tilemap is the map's again (7F62 rewrites
                                                            //   only $7000 when $1D35 bit 2 is clear; the plane is one flag)
    if (s7[0x0BE9]) w7[0x1D86] = s7[0x0BE9];                // 0AF6 LDA $0BE9 / BEQ / STA $1D86: op 0x29's 1 (64x32) or 2 (32x64)
    // C0/286C's tail (no script between): C0/28A1 JSR C0/0B28 -> JSL FD/C124, the HDMA tables' records. `$7F:14F2 =
    // $1D81 | $1D86` (BG3SC, FD/C13F-C147), `$7F:1520 / 1521 = $0BD7 / $0BD8` (TM / TS, FD/C1AD-C1B8), channel 4's window
    // blocks `$1524` = 05 00 00 00 and `$1528` = 01 00 00 00, and the tail FD/D52D (fieldWindowGradientD52D).
    // textbox.md, "Source notes".
    w7[0x114F0]= (uint8_t)(s7[0x1D7D] | s7[0x1D84]);            // C129-C131 BG1SC
    w7[0x114F1] = (uint8_t)(s7[0x1D7F] | s7[0x1D85]);            // C134-C13C BG2SC
    w7[0x114F2] = (uint8_t)(s7[0x1D81] | s7[0x1D86]);            // C13F-C147 BG3SC
    w7[0x114F3] = 0x00; w7[0x114F4] = 0x1C;                      // C14A-C151
    w7[0x114F5] = (uint8_t)(s7[0x1D7F] | 0x01); w7[0x114F6] = 0x1C; w7[0x114F7] = 0x00;   // C154-C164
    { static const uint16_t W16[][2] = { { 0x14F8, 0x0000 }, { 0x14FA, 0x0037 }, { 0x14FC, 0x0000 }, { 0x14FE, 0xFFF1 },
                                         { 0x1500, 0x0000 }, { 0x1502, 0xFFBC }, { 0x1504, 0x0000 }, { 0x1506, 0xFF76 },
                                         { 0x1534, 0xFF00 }, { 0x1536, 0xFF00 } };          // C168-C1A0 (REP #20)
      for (size_t k = 0; k < sizeof W16 / sizeof W16[0]; k++) {
        w7[0x10000 + W16[k][0]] = (uint8_t)W16[k][1]; w7[0x10000 + W16[k][0] + 1] = (uint8_t)(W16[k][1] >> 8); } }
    w7[0x11531] = 0xE0; w7[0x11533] = 0xE0;                      // C1A5-C1AA
    w7[0x11520] = s7[0x0BD7]; w7[0x11521] = s7[0x0BD8];          // C1AD-C1B8 TM / TS
    w7[0x11522] = w7[0x11523] = 0x00;                            // C1BB-C1C0 TMW / TSW
    w7[0x11524] = 0x05; w7[0x11525] = w7[0x11526] = w7[0x11527] = 0x00;   // C1C3-C1D2 the text's lines
    w7[0x11528] = 0x01; w7[0x11529] = w7[0x1152A] = w7[0x1152B] = 0x00;  // C1D5-C1E4 the band's edges
    fieldWindowGradientD52D(w7); }                               // C1E7-C1E9 `STZ $27 / JSR FD/D52D`
  g_fieldVramFillPending = 0;
  if (getenv("CT_LOCTRACE")) { const uint8_t* a = CtSceneMem7E(f->vm) + 0xB000;
    printf("vram-fill: loc %03X tilemaps filled TM %02X TS %02X asm %02X%02X %02X%02X %02X%02X %02X%02X\n", scene,
           CtSceneMem7E(f->vm)[0x11520], CtSceneMem7E(f->vm)[0x11521],
           a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]); }
}
// A seeded start (--loadwram / --loadstate) has the location's tiles in the VRAM image (fieldMapHeaderStage) but skips the
// entry fill: the seed's WRAM already holds what C0/0A73-0AC0 writes there. The three tilemaps are built here from the
// seed's map the way that fill builds them -- the VRAM image only -- so a stage that reads the field's VRAM (entry 3:
// BG1's rows from $6140, BG2's maps $6800 / $6A00) finds what the location load left on the console.
static void fieldSeedVramTilemaps(Field* f) {
  if (!g_fieldVramFillPending || !f->sd || !f->vm) return;
  if (g_seedVramKnown) { g_fieldVramFillPending = 0; return; }   // (CT_SEED_VRAM_KNOWN: the console's own tilemaps stay)
  const uint8_t* s7 = CtSceneMem7E(f->vm);
  CtFieldSceneVramTilemaps(f->sd, g_fieldVram, s7 + 0xB000, s7 + 0xC000, s7[0x1D35], (s7[0x0BCA] & 1) && !s7[0x01BB]);
  fieldRingForget();                                     // (the seed carries no VRAM: what the tilemaps hold is not known)
  g_fieldVramFillPending = 0;
}
static long g_battleSndFrames = 0;   // NMIs the chain's JSLs crossed, summed by the caller's bracket (the boot's / the return's price)
static void fieldBattleSndPost(CtAudio* a, uint8_t* bs, const char* site, int entry) {
  int tr = getenv("CT_SNDTRACE") != NULL;
  if (tr)
    fprintf(stderr, "[snd] field f%d %s cmd=%02X p1=%02X p2=%02X p3=%02X sink=%d\n", g_sndTraceFrame, site, bs[0x1E00], bs[0x1E01], bs[0x1E02], bs[0x1E03], a ? 1 : 0);
  if (!a) return;
  // CT_BATTLESND_LINE=<vPos> (debug): the raster line the JSL starts on, for pricing it against a line the
  // oracle measured (--hookpc on the JSL); without it the clock starts on its default line.
  { const char* e = getenv("CT_BATTLESND_LINE"); if (e && *e) CtAudioSetPostLine(a, atoi(e)); }
  // Under the rule (CtAudioRuleOn, the infinitely fast CPU): the entry's C0/1BAB runs from the field's main loop (C0/1770
  // -> C1/0000's prologue), right after the field NMI's pad latch; the exit's C0/1BE6 from the battle's exit tail
  // (CD/043E), after an NMI that latches nothing; and the NMIs such an upload spans wait for nothing (the boot's `$7E` = 0
  // service CD/09F1, the tail's D1/F4C0). Every frame it spans meets the fight's V-IRQ at line 211 (FIGHT_IRQ_LINE).
  if (g_ruleAudio) { CtAudioSetRulePost(a, entry ? CtAudioRulePadWait() : 0, 0); CtAudioSetRuleIrq(a, FIGHT_IRQ_LINE); }
  CtAudioService(a, bs);
  if (g_ruleAudio) { CtAudioSetRulePost(a, CtAudioRulePadWait(), CtAudioRulePadWait());   // back to the field's own
                     CtAudioSetRuleIrq(a, -1); }
  // The price is the driver's answer to this post, and the driver's state at the post is the console's only when the SPC
  // advances with the engine's frames: under CT_AUDIO_LOCKSTEP, on a paced real-time host (hostPace) or under the rule's
  // audio. An unpaced headless run off the rule's audio (CT_NOPACE, --selftest) also steps one SPC frame per engine
  // frame, but its driver is a cold one seeded from nothing, so the price stays uncharged there.
  { static int ls = -1; if (ls < 0) ls = getenv("CT_AUDIO_LOCKSTEP") ? 1 : 0;
    int fr = 0; CtAudioLastPostRaster(a, &fr, NULL, NULL);
    if ((ls || g_sndPaced || g_ruleAudio) && !hostSoundInstant()) g_battleSndFrames += fr; }   // (instant: the uploads cost nothing)
  if (tr) { int fr = 0, el = 0; long long mc = CtAudioLastPostRaster(a, &fr, &el, NULL);
            fprintf(stderr, "[snd] field %s priced: %lld master cycles, %d NMI(s) crossed, returns on line %d\n", site, mc, fr, el); }
}
// C0/1BAB's post, the battle's sample set or song (C0/1BCE `14` / C0/1BDF `70`) -- the boot's first wait; returns the NMIs
// its JSL crossed (bootApuFrames).
static int fieldBattleBootPost(CtAudio* audio, CtScene* vm) {
  g_battleSndFrames = 0;
  // The line the boot's JSL starts on: C1/0000's prologue runs from the frame's start (the consumer C0/1770 is the main
  // loop's first leg, C0/18D9) to C0/1BAB's `JSL $C7:0004`, measured at vPos 142 on the cartridge's demo battles
  // (`--hookpc 1BAB`). The loader's price is counted from there.
  if (audio) CtAudioSetPostLine(audio, 142);
  // ...and its background is the battle's: C1/0000 has set the battle's NMI up before the JSL, so the frames the upload
  // spans carry the battle NMI, its DMA and the battle's eight HDMA channels, not the field's (LD_BG[1]).
  // CT_ORACLE_NMION_HOLD=0 (measurement only) leaves the engine mode alone (battle.c battleBootBandArm).
  { const char* e = getenv("CT_ORACLE_NMION_HOLD"); if (audio && !(e && *e == '0')) CtAudioSetEngineMode(audio, 1); }
  { uint8_t* bs = CtSceneMem7E(vm);
    if (!(bs[0x2A1F] & 0x40)) {                  // C0/1BB7 LDA $7E2A1F / BIT #40 / BNE
      bs[0x1E10] = 0xFF;                         // C0/1BBF -- the driver normalises FF -> 1
      bs[0x1E01] = bs[0x01FA];                   //   at C7/04D0 (measured); $01FA = the battle
      bs[0x1E00] = 0x14;                         //   song id, seeded $45 by C0/0C58
      fieldBattleSndPost(audio, bs, "C0/1BCE", 1);      // C0/1BCE JSL $C7:0004
    } else {
      bs[0x1E01] = 0x01; bs[0x1E00] = 0x70;      // C0/1BD5-1BDC
      fieldBattleSndPost(audio, bs, "C0/1BDF", 1);      // C0/1BDF JSL $C7:0004
    } }
  return (int)g_battleSndFrames;
}
// ---- Title sequence mailbox ($7E:34AB / $7E:34C2, title_intro.md sec. 6.6) ----
// The overlay stages into the same $7E:1E00 mailbox the field and the battle use. $1E03 is persistent RAM
// (audio_commands.md sec. 10.4): $34AB writes only $1E01/$1E02 and $34D5 only $1E00, so whatever the previous command
// left in $1E03 goes out to $2143. Modelling the mailbox as the WRAM page keeps that.
static uint8_t* g_titleMail = NULL;
static void titleSoundMail(void* ctx, int off, uint8_t v) {
  (void)ctx;
  if (g_titleMail && off >= 0 && off < 4) g_titleMail[0x1E00 + off] = v;
}
// $7E:5AAA: the setup's wait for the driver. It costs the ROM's CPU just over six frames, which the engine loses the
// same way the field VM loses a song upload's (song_load_freeze.md sec. 6).
static int g_titleSpinFrames = 0;
static long long g_titleWall = 0;          // the title opening's sound JSLs and spin: their master cycles (the hold's W)
static void titleSoundWait(void* ctx) {
  int fr = 0;
  if (ctx) {
    int ok = CtAudioWaitReplyNibble((CtAudio*)ctx, &fr);
    g_titleWall += CtAudioLastPostRaster((CtAudio*)ctx, NULL, NULL, NULL);
    { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
      if (mt) fprintf(stderr, "mailtrace   TITLE $2143 wait -> %s after %d frame(s)\n",
                      ok ? "driver answered" : "GAVE UP", fr); }
  }
  g_titleSpinFrames = fr;
}
static int g_titlePosts = 0;               // how many `JSL $C7:0004` the sequence has issued
static int g_titlePostFrames = 0;          // the NMIs the last post's JSL crossed on the loader clock (the song's, at the open)
static void titleSoundPost(void* ctx) {
  uint8_t* m = g_titleMail;
  if (!m) return;
  g_titlePosts++;
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) fprintf(stderr, "mailtrace   TITLE staged $1E00=%02X %02X %02X %02X\n",
                    m[0x1E00], m[0x1E01], m[0x1E02], m[0x1E03]); }
  if (ctx) CtAudioService((CtAudio*)ctx, m);
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    int fr = 0, el = 0; long long mc = ctx ? CtAudioLastPostRaster((CtAudio*)ctx, &fr, &el, NULL) : 0;
    g_titlePostFrames = fr; g_titleWall += mc;
    if (mt) fprintf(stderr, "mailtrace   TITLE posted -> $1E00=%02X (00 = the driver consumed it) priced %lld cycles, %d NMI(s)\n",
                    m[0x1E00], mc, fr); }
}
static int fieldSoundVoices(void* ctx) { return CtAudioVoicesSounding((CtAudio*)ctx); }
static uint8_t fieldSoundPort(void* ctx, int k) {
  uint8_t in[4], out[4];
  CtAudioPorts((CtAudio*)ctx, in, out);
  return out[k & 3];
}
int fieldLocationSong(int loc) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  long rec = 0x360000L + (long)loc * 14;              // HiROM: bank $F6 -> file (0xF6-0xC0)<<16
  if (!rom || rec >= rl) return -1;                   // no ROM -> same as "declined": leave $29AE alone
  uint8_t song = FR(rec);
  return (song & 0x80) ? -1 : song;                   // C0/1B7D BMI
}


// The show/hide timeline, so the draw-list gate is checked and not only its shown end (an idling drive draws a gated
// placard and an always-on one alike on the last frame).
static int g_placardFlipN = 0, g_placardFirstShown = -1, g_placardPrevShown = -1;
// What the show is worth in the ROM's own number: $7E:1BF7 on the frame the placard comes back. The script's gate is
// `4C F7 1B 78 0A`, so it must be $78. (The frame count between step and show is 119 or 120, depending on the object's
// phase in its 2-frame op-38 cycle; the counter value is the constant.)
static int g_placardShowAt = -1;
static int g_placardFlipF[8]; static uint8_t g_placardFlipTo[8];
static int g_placardEra = -1, g_placardX, g_placardW, g_placardPx;   // the era placard this OW compose drew
                                                                     // (-1 = none: not on this frame's draw list)


// ---- X-menu resume snapshot (--menutest): everything the menu must not perturb ----
// menu_entry.md sec. 4: the field is frozen across the menu (the fades C0/193E and C0/2824 are synchronous EC60
// loops), so the state at the press must equal the state at the resume: player, camera, every actor's
// position/facing, every VM IP, party.
// (MtSnap: field_main.h)
static void mtSnapshot(CtScene* vm, double px, double py, int pz, int pfac, MtSnap* o) {
  memset(o, 0, sizeof *o);
  o->px = px; o->py = py; o->pz = pz; o->pfac = pfac;
  if (!vm) return;
  CtSceneCameraPx(vm, &o->camX, NULL);              // the camera lives in mem.s -- read it (menu-frozen => pre==post)
  CtSceneGetParty(vm, &o->party[0], &o->party[1], &o->party[2]);
  o->n = CtSceneActorCount(vm); if (o->n > 64) o->n = 64;
  for (int i = 0; i < o->n; i++) {
    int pl, sp;
    CtSceneActor(vm, i, &pl, &sp, &o->ax[i], &o->ay[i], &o->afc[i]);
    o->ip[i] = CtSceneObjIp(vm, i, &o->pr[i]);
  }
}

// The CtMenuHost the load screen (menu mode 0 / screen $0E) renders through: the X-menu host's hooks (the chrome plane
// and the engine's menu font) plus the cart's 8 KB, so the slot rows read back through the ROM's own FF/F9C4 gate.
// See boot_loader.md.
void fieldLoaderHost(CtMenuHost* o) {
  memset(o, 0, sizeof *o);
  o->mem = CtWramSys(fieldWram()); o->glb = o->mem + 0x10000;
  o->drawGlyph = drawMenuGlyph; o->drawGlyphDim = drawMenuGlyphDim;
  o->drawGlyphDim2 = drawMenuGlyphDim2; o->drawGlyphYellow = drawMenuGlyphYellow; o->drawGlyphCyan = drawMenuGlyphCyan;
  o->drawGlyphSave = drawMenuGlyphSave;
  o->handCursor = nsHand; o->arrowTri = nsTri;
  { long rl = 0; o->rom = CtBattleRom(&rl); o->romLen = rl; }
  o->vwfWidth = mVwfWidth; o->vwfDraw = mVwfDraw;   // the dialogue VWF the slot rows use
  o->sram = fieldSram(); o->sramLen = CT_SRAM_BYTES;
}

// ---- the window wipe's per-line window 2 (field_window_wipe.md sec. 5) ----
// The edge HDMA channel 7 hands line `line` (1..224) while a wipe's shadows are armed: FD/C477's table `E4 <T> F0
// <T+64> 00` with T = $7F:17C8 or $7F:18A8, the data C3/01E4 wrote. Returns the window's [l, r] and 1, or 0 when
// nothing is masked: TMW ($7F:1522) clear, or no wipe ($0350 = 0).
int fieldWipeWindow(const uint8_t* wram, const uint8_t* tab, int setA, int line, int* l, int* r) {
  // The mask outlives the wipe: TMW ($7F:1522) decides whether the layers are windowed. The opening wipes clear it
  // (C0/406C, C0/40FE, C0/2307); the closing ones (94/95) leave TMW at $17 with the edge closed, so the screen stays
  // black. field_window_wipe.md.
  if (!wram || !(CtVmHdmaAhead(wram, 0x1522) & 0x17)) return 0;   // (TMW as this picture's lines read it: ct_vm.c CtVmHdmaAhead)
  // ...and only window 2's. The wipe hands window 2 to every layer (C0/22D8: $0BD9/$0BDA/$0BDB = $88); the iris (C0/2214)
  // arms TMW = $17 too, but with W12SEL = $22 (window 1 on BG1/BG2) and tables of (left, right) pairs.
  if (!(wram[0x0BD9] & 0x88)) return 0;
  // Which table the channel reads this frame: read after this frame's C0/00C7, $0153 bit 0 set -> set A ($7F:11E1,
  // data $18A8), clear -> set B ($7F:1499, data $17C8); the calls write $17C8 on an odd $0351 and $18A8 on an even
  // one, so the channel shows each call's table one frame later. field_window_wipe.md.
  const uint8_t* t = tab + 0x10000 + (setA ? 0x18A8 : 0x17C8);
  int i = line - 1; if (i < 0) i = 0; if (i > 211) i = 211;                          // E4 (100) + F0 (112) lines, then held
  int v = t[i];
  if (wram[0x013C] & 1) { *l = wram[0x0BDC]; *r = v; }                                // FD/C233 BIT #01 -> $2129 (WH3, right)
  else                  { *l = v; *r = wram[0x0BDD]; }                                //                 -> $2128 (WH2, left)
  return 1;
}
// What the frame after this one's NMI shows (the field's logic frame P is the cartridge's picture P+2): that NMI
// programs channel 7 with the set $0153 names now, and the data is the buffer after the next C0/22D8 call (C0/00B1,
// before the lines are drawn). The shadows the gates read are this frame's. field_window_wipe.md;
// gate_warp_fd_family.md sec. 10.
static uint8_t g_wipeNext[0x20000];
// The wipe's window on each row (in the view's columns, before the clip) and its colour: the widescreen draws it across the
// whole width (fieldWideAssemble).
static void fieldWipeMask(uint8_t* fb, int w, int h, const uint8_t* wram) {
  memset(g_wipeOn, 0, sizeof g_wipeOn);
  int l, r;
  const uint8_t* tab = wram;
  if (wram && wram[0x0139] == 3 && wram[0x0350]) {             // the next C0/22D8 steps C3/01E4 (22D8's first arm)
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    memcpy(g_wipeNext, wram, sizeof g_wipeNext);
    if (CtWipePeek(rom, rl, g_wipeNext, CT_WIPE_FIELD_X, CT_WIPE_FIELD_DB) == 0) tab = g_wipeNext;
  }
  int setA = wram && !(wram[0x0153] & 1);
  { static int tr = -1; if (tr < 0) tr = getenv("CT_WIPETRACE") ? 1 : 0;      // why a frame is (not) masked
    if (tr && wram && (wram[0x0350] || (wram[0x11522] & 0x17)))   // a wipe runs, or its window still stands
      { int on = fieldWipeWindow(wram, tab, setA, 1, &l, &r);
        printf("wipemask: $0350=%02X $0139=%02X $7F1522=%02X $013C=%02X $0119=%02X $0351=%02X $0153=%02X $0386=%02X "
               "17C8=%02X,%02X,%02X 18A8=%02X,%02X,%02X -> %s l=%d r=%d\n",
               wram[0x0350], wram[0x0139], wram[0x11522], wram[0x013C], wram[0x0119], wram[0x0351], wram[0x0153], wram[0x0386],
               wram[0x117C8], wram[0x117C8 + 60], wram[0x117C8 + 120],
               wram[0x118A8], wram[0x118A8 + 60], wram[0x118A8 + 120],
               on ? "masked" : "NOT masked", on ? l : -1, on ? r : -1); } }
  if (!fieldWipeWindow(wram, tab, setA, 1, &l, &r)) return;
  uint16_t c0 = (uint16_t)(g_fieldCgram[0] | (g_fieldCgram[1] << 8));               // CGRAM 0, the backdrop
  int cr = c0 & 0x1F, cg = (c0 >> 5) & 0x1F, cb = (c0 >> 10) & 0x1F;
  uint8_t bd[3] = { (uint8_t)((cr << 3) | (cr >> 2)), (uint8_t)((cg << 3) | (cg >> 2)), (uint8_t)((cb << 3) | (cb >> 2)) };
  for (int y = 0; y < h; y++) {
    if (!fieldWipeWindow(wram, tab, setA, y + 1, &l, &r) || l > r) continue;
    if (y < CAMH) { g_wipeOn[y] = 1; g_wipeL[y] = (int16_t)l; g_wipeR[y] = (int16_t)r; memcpy(g_wipeBd, bd, 3); }
    if (r >= w) r = w - 1;
    { CtMotFrame* m = &g_motBuf[g_motIdx];           // (the curtain is screen-fixed; a wide record is the assembly's)
      if (m->w == w) for (int x = l < 0 ? 0 : l; x <= r; x++) m->own[y * w + x] = CT_MOT_FIXED; }
    for (int x = l; x <= r; x++) memcpy(fb + ((size_t)y * w + x) * 3, bd, 3);
  }
}

// The widescreen frame: the wide picture's sides under the frame's brightness (and its blank lines) around the finished
// 256-wide view. The wipe spans the whole width: its window's edges are the view's scaled to the picture (an edge at the
// view's column 0 at the picture's 0, at 255 at its last), so the curtain crosses the wide screen in the same frames; where
// the view's own mask no longer falls, the picture before the overlays shows (it was masked in the view).
static int wideWipeEdge(int e, int w) { return e <= 0 ? (e < 0 ? -1 : 0) : e >= CAMW - 1 ? (e >= CAMW ? w : w - 1) : (e * (w - 1) + (CAMW - 1) / 2) / (CAMW - 1); }
// x0 = where the 256 view stands in the picture; xc = the picture's middle. When the camera stopped at a room's edge they
// differ: the view's screen-fixed pixels (what the overlays drew over the composed picture: the box, a menu's strip) go
// to the middle, as a screen's UI does, and the world (the composed picture) stays where the camera put it.
static void fieldWideAssemble(uint8_t* out, const uint8_t* wpic, const uint8_t* view, int w, int x0, int xc, int bright,
                              int blank, CtMotFrame* m) {
  for (int y = 0; y < CAMH; y++) {
    uint8_t* o = out + (size_t)y * w * 3; const uint8_t* s = wpic + (size_t)y * w * 3;
    if (bright <= 0 || (blank && y >= 211)) memset(o, 0, (size_t)w * 3);
    else if (bright >= 15) memcpy(o, s, (size_t)w * 3);
    else for (int i = 0; i < w * 3; i++) o[i] = (uint8_t)(s[i] * bright / 15);
    if (g_wipeOn[y] && !(blank && y >= 211) && bright > 0) {
      int l = g_wipeL[y], r = g_wipeR[y], L = wideWipeEdge(l, w), R = wideWipeEdge(r, w);
      uint8_t bdd[3]; for (int c = 0; c < 3; c++) bdd[c] = (uint8_t)(bright >= 15 ? g_wipeBd[c] : g_wipeBd[c] * bright / 15);
      for (int x = 0; x < w; x++) {
        int masked = x >= L && x <= R, vx = x - x0;
        if (masked) { memcpy(o + x * 3, bdd, 3); if (m && m->w == w) m->own[y * w + x] = CT_MOT_FIXED; }
        else if (vx >= 0 && vx < CAMW && !(vx >= l && vx <= r)) memcpy(o + x * 3, view + ((size_t)y * CAMW + vx) * 3, 3);
        // (else: the picture's own pixel, already in o -- a side, or a view pixel the view had masked)
      }
      continue;
    }
    if (xc == x0) { memcpy(o + (size_t)x0 * 3, view + (size_t)y * CAMW * 3, (size_t)CAMW * 3); continue; }
    const uint8_t* v = view + (size_t)y * CAMW * 3; const uint8_t* p = wpic + ((size_t)y * w + x0) * 3;
    // A view pixel is screen-fixed when an overlay recorded it so (the box: drawCtWindow's CT_MOT_FIXED at the view's
    // place) or, for the overlays that record nothing, when it differs from the world's pixel there. (By colour alone,
    // a box pixel equal to the world under it would stay with the world.)
    uint8_t foRow[CAMW]; const uint8_t* fo = NULL;  // (a copy: the middle's marks are written into the same row below)
    if (m && m->w == w) { memcpy(foRow, m->own + (size_t)y * w + x0, CAMW); fo = foRow; }
    for (int vx = 0; vx < CAMW; vx++) {              // (the world's pixels at the camera's place first...)
      int same = !(fo && fo[vx] == CT_MOT_FIXED);
      for (int c = 0; c < 3 && same; c++) { int e = bright >= 15 ? p[vx * 3 + c] : bright <= 0 ? 0 : p[vx * 3 + c] * bright / 15;
                                            if (e != v[vx * 3 + c]) same = 0; }
      if (same) memcpy(o + ((size_t)x0 + vx) * 3, v + vx * 3, 3);
    }
    for (int vx = 0; vx < CAMW; vx++) {              // (...then the screen-fixed ones at the middle)
      int same = !(fo && fo[vx] == CT_MOT_FIXED);
      for (int c = 0; c < 3 && same; c++) { int e = bright >= 15 ? p[vx * 3 + c] : bright <= 0 ? 0 : p[vx * 3 + c] * bright / 15;
                                            if (e != v[vx * 3 + c]) same = 0; }
      if (!same) { memcpy(o + ((size_t)xc + vx) * 3, v + vx * 3, 3);
                   if (m && m->w == w) m->own[y * w + xc + vx] = CT_MOT_FIXED; }
    }
  }
}
extern int g_ctLogicalHoldApu;                   // snes/snes.c: the APU through a logical-frame hold
// The F1 overlay, modal: draws the paused picture and the options until the player closes them; 1 = leave the game.
static int fieldOptionsModal(CtPresenter* pr, SDL_AudioDeviceID dev) {
  if (dev) SDL_PauseAudioDevice(dev, 1);
  int open = 1, quit = 0;
  g_hostInOptions = 1; CtTouchPadReset();            // the overlay takes the fingers (no button stays held)
  SDL_ShowCursor(SDL_ENABLE);                        // the overlay is clicked
  while (open) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) { quit = 1; open = 0; }
      else if (e.type == SDL_CONTROLLERDEVICEADDED) fieldPadOpen();
      if (CtOverlayProcessEvent(&e)) continue;       // a binding being captured, a widget typing
      if (e.type == SDL_KEYDOWN && !e.key.repeat && (e.key.keysym.sym == SDLK_F1 || e.key.keysym.sym == SDLK_ESCAPE)) open = 0;
#ifdef __ANDROID__
      if (e.type == SDL_KEYDOWN && !e.key.repeat && e.key.keysym.sym == SDLK_AC_BACK) open = 0;   // the Back button
#endif
      if (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE) open = 0;
    }
    int ch = CtOverlayFrame();
    if (ch & CT_OVL_VIDEO) hostApplyVideo(pr);
    if (ch & CT_OVL_CLOSE) open = 0;
    if (ch & CT_OVL_QUIT) { quit = 1; open = 0; }
    hostDrawPicture(pr);
    CtOverlayRender();
    CtPresentSwap(pr);
    if (!CtSettingsGet()->vsync) SDL_Delay(16);
  }
#ifdef __APPLE__
  CtMacTakeSettingsRequest(); // Already-open Settings commands must not reopen it on close.
#endif
  CtSettingsSave();
  g_hostInOptions = 0; CtTouchPadReset();
  g_hostCursorMoveMs = SDL_GetTicks();               // the cursor's idle time starts at the close
  g_hostT0 = -1.0; g_hostFrames = 0;                 // the pause is not a stall to catch up on
  if (dev) { SDL_ClearQueuedAudio(dev); SDL_PauseAudioDevice(dev, 0); }
  return quit;
}

// (FieldMain, main()'s state: field_main.h)
static FieldMain g_fieldMain;

// main()'s C0/011B save block and the overworld stash's six blocks, at file scope so the frame loop's blocks
// (fieldWorldFrame) reach them; main() still clears mSave at its start, as before.
static struct {                         // the C0/011B save block, mirrored on the live values:
  int valid;                     //   $0102-4 lead tile/facing (written into the $7E image),
  double px, py;                 //   the player's own position ($7F1D09/0F/15, the three slots' position words
  int pz, pfac;                  //   and $0C00 pairs, are kept in the WRAM image itself). The camera is not saved
  //                                  here: it lives in the VM mem.s ($1D0A/$1D0E/$1D93/$1D96), which the menu freeze
  //                                  holds untouched (field_camera_unification.md G.2).
  uint8_t party[3];              //   ...and $0194-0196, the party shadow C0/1A1B compares on the way out.
} mSave;
static const struct { uint16_t at, len; } kOwStash[6] = {
  { 0x0000, 0x00F0 }, { 0x0700, 0x1700 }, { 0xB000, 0x0508 }, { 0x4000, 0x3000 }, { 0x7200, 0x0C00 }, { 0x7E00, 0x0800 } };
static int16_t arenaD[CAMH * 4]; static uint8_t arenaRow[CAMH];   // main() frame loop: the fight's per-row scroll records (D8)
static const int FADE_STEP = 1;   // main(): brightness levels per frame of the fade (see fadeBri there)
static CtTitleIntro titleIntro;   // main(): the title's intro stage (file scope since the loop's blocks moved out, D8)
static int g_bDriftAdj[4];   // a fight's drifting layers: the records' counter less the live one
CtMenuShop menuShop;   // the shop (screen $0C), menu.c
CtMenuHost menuExchMh;   // the exchange's last host (its close's fade redraws with it)
static void fieldWorldFrame(FieldMain* fm, uint8_t* fb, CtPresenter* pr, uint8_t* s7);   // the frame loop's world branch (after main())
static void fieldWorldPassFrame(FieldMain* fm, int owLoading, int owResumeFrame);
static void fieldLockOracleFrame(FieldMain* fm);
static void fieldTalkFrame(FieldMain* fm);
static void fieldArenaApartFrame(FieldMain* fm);
static void fieldAnimTickFrame(FieldMain* fm);
static void fieldFrameLegsFrame(FieldMain* fm);
static void fieldStageTitleFrame(FieldMain* fm);
static void fieldStateRoundTrip(FieldMain* fm);
static void fieldColdResetFrame(FieldMain* fm);
static void fieldArenaScrollFrame(FieldMain* fm);
static void fieldBgWindowFrame(FieldMain* fm);
static void fieldBg3WindowFrame(FieldMain* fm);
static void fieldLoadPostsWalked(FieldMain* fm);
static void fieldLoadPostsFrame(FieldMain* fm);
static void fieldLoaderFrame(FieldMain* fm);
static void fieldBg3PlaneFrame(FieldMain* fm);
static void fieldChoiceBoxDraw(FieldMain* fm);
static void fieldBattleHudFrame(FieldMain* fm);
static void fieldBattleTestShot(FieldMain* fm);
static void fieldStageEndReboot(FieldMain* fm);
static void fieldMenuOpenInput(FieldMain* fm);
static void fieldTextboxOpenFrame(FieldMain* fm);
static void fieldWideLatchFrame(FieldMain* fm);
static void fieldResumeEnd(FieldMain* fm);
static void fieldDoorFrame(FieldMain* fm);
static void fieldMoveFrame(FieldMain* fm);
static void fieldTransferConsumer(FieldMain* fm);
static void fieldBattleTestEnd(FieldMain* fm, uint8_t* s, uint8_t* g, int locW, int ackedBack);
void fieldMenuTestFrame(FieldMain* fm, CtMenuHost* mhp, int* closeReqp);
static int fieldModeSprTest(FieldMain* fm);
static int fieldModeRenderWram(FieldMain* fm, const char* rw);
static int fieldModeOwBootstrap(FieldMain* fm);
static void fieldSpriteOrder(FieldMain* fm);
static void fieldLocChangeFrame(FieldMain* fm, int lc, int lx, int ly, int lf, int lst);
static void fieldSpriteGather(FieldMain* fm);
static void fieldPollEvents(FieldMain* fm);
static void fieldMenuSfxCount(FieldMain* fm);
static void fieldWalkScriptFrame(FieldMain* fm);
static void fieldMenuOpenFrame(FieldMain* fm);
static void fieldPendingFrame(FieldMain* fm);
static void fieldMenuCloseFrame(FieldMain* fm);
static void fieldMenuFrame(FieldMain* fm);
static void fieldDecisionFrame(FieldMain* fm);
static void fieldWalkPipeFrame(FieldMain* fm);
static void fieldBattleNmiFrame(FieldMain* fm);
static void fieldNmiFrame(FieldMain* fm);
static void fieldBattleFrame(FieldMain* fm);
static void fieldTextRevealFrame(FieldMain* fm);
static void fieldPictureFrame(FieldMain* fm);
static void fieldBattleDriftFrame(FieldMain* fm);
static void fieldDebugMenuKeys(FieldMain* fm);
static void fieldGateWarpFrame(FieldMain* fm);
static void fieldPlayScriptFrame(FieldMain* fm);
static void fieldDebugSaveKeys(FieldMain* fm);
static void fieldWideSides(FieldMain* fm);
static int fieldTallOn(const FieldMain* fm);
static int fieldTallViewY(const Field* f, int H, int camy);
static int fieldTallRows(FieldMain* fm, const uint8_t* shown, int w);
static int fieldTallShown(const FieldMain* fm);
static int fieldTallBattle(const FieldMain* fm);
static int fieldTallPresented(const FieldMain* fm);
static int fieldTallViewYOf(const FieldMain* fm, int H);
static int fieldTallBright(const FieldMain* fm);
static int fieldTallWorldRows(FieldMain* fm, const uint8_t* shown, int w, int X0, int bright);
static int fieldTallStageRows(const uint8_t* shown, int w);
static int fieldTallWorldOn(const FieldMain* fm);
static void fieldTallBoxPlace(FieldMain* fm, uint8_t* shown, int w, int band);
static int tallNoBox(void);
static void fieldTallSprites(FieldMain* fm, int w, int vy, int top, int rows);
static void fieldSelftestEnd(FieldMain* fm);
static void fieldSeqFrame(FieldMain* fm, Field* fq, uint8_t* fb);
static void fieldAudioFrame(FieldMain* fm, Field* fq);
static void fieldBattleCompose(FieldMain* fm, Field* fq, uint8_t* fb, int cw, int ch);

#define FIELD_ARGS_GO (-0x7FFF)                 // fieldParseArgs: no mode ran, go on into the game
static int fieldParseArgs(FieldMain* fm, int argc, char** argv);
static int fieldBattleTestSetup(FieldMain* fm);
static void fieldStoryFlagsSetup(FieldMain* fm, uint8_t* gmem);
static void fieldLoadUiAssets(FieldMain* fm);
static int fieldModeDescTest(FieldMain* fm);
static void fieldLoadNamingAssets(FieldMain* fm);
static void fieldLoadRomTables(FieldMain* fm);
static int fieldModeSpriteProbe(FieldMain* fm);
static int fieldModeDumpMap(FieldMain* fm);
static void fieldSeedFromLoadWram(FieldMain* fm);
static void fieldSeedFromBattleWram(FieldMain* fm);
static void fieldRestoreLoadState(FieldMain* fm);
static int fieldModeOwBoatShot(FieldMain* fm);
static int fieldModeOwRideTest(FieldMain* fm);
static void fieldFreshEntry(FieldMain* fm);
static int fieldModeWalkTest(FieldMain* fm);
static void fieldAudioOpen(FieldMain* fm);
static int fieldWindowOpen(FieldMain* fm);
static void fieldStateInit(FieldMain* fm);
static void fieldPowerOnAudio(FieldMain* fm);
static void fieldWorldCaptureStart(FieldMain* fm);
static void fieldMenuPhaseFrame(FieldMain* fm);
static void fieldFadeFrame(FieldMain* fm);
static void fieldSequenceFrame(FieldMain* fm);
// main()'s frame loop's own statics, at file scope so the loop's blocks can move into functions (D8).
static int wsEv = -1;
static int pkAt = -1;
static int arenaApartOk = 0;
static uint8_t fillArena[CAMH];                    // (...and the lines a lowered box of the fight's leaves: the arena's)
static uint8_t colObjPal[FIELD_WMAX * CAMH];

// The crash report's snapshot (crash_report.h): the live scene, written the way F5 writes ct_debug.state.
static int fieldCrashSave(void* ctx, const char* path) {
  FieldMain* fm = (FieldMain*)ctx;
  if (!fm->f.vm) return 0;
  double plr[4] = { fm->px, fm->py, (double)fm->pz, (double)fm->pfac };
  return fieldStateSave(fm->f.vm, path, plr);
}

// Each frame: what the crash report says the game was doing (CT_CRASH_SELFTEST=<frame> faults on that frame, so the
// suite can check the report).
static void fieldCrashContext(FieldMain* fm) {
  static int selftest = -2;
  if (selftest == -2) { const char* e = getenv("CT_CRASH_SELFTEST"); selftest = e ? atoi(e) : -1; }
  const uint8_t* w = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
  CtCrashSetContext(fm->frameNo, w ? (w[0x0100] | (w[0x0101] << 8)) : -1,
                    fm->inWorld ? "world" : fm->battlePhase ? "battle" : fm->menuPhase ? "menu" : "field");
  if (selftest >= 0 && fm->frameNo == selftest) { volatile int* volatile nowhere = NULL; *nowhere = 0; }
}

int main(int argc, char** argv) {
  FieldMain* const fm = &g_fieldMain;   // main()'s state (D8): the loop's blocks become functions over it
#ifdef _OPENMP
  // Let the picture threads sleep between pictures (issue #6). The option pictures (frames between, the internal
  // resolution) use `omp parallel for`; MSVC's runtime keeps its workers spinning after each region, and at one region
  // per present they never stop. PASSIVE parks them instead. Android's libomp (-static-openmp) reads it too. A value
  // already in the environment wins.
  if (!getenv("OMP_WAIT_POLICY")) {
#ifdef _WIN32
    _putenv("OMP_WAIT_POLICY=PASSIVE");
#else
    setenv("OMP_WAIT_POLICY", "PASSIVE", 0);
#endif
  }
#endif
#ifdef __APPLE__
  int macStatus = CtMacConfigure(&argc, &argv);
  if (macStatus) return macStatus == 2 ? 0 : macStatus;
#endif
#ifdef __ANDROID__
  int androidStatus = CtAndroidConfigure(&argc, &argv);
  if (androidStatus) return androidStatus;
#endif
#if !defined(__APPLE__) && !defined(__ANDROID__)
  // The player's start (launcher.h): with no arguments (or a dropped file) the game runs from the player's data
  // folder, and the ROM screen first makes that folder's data from their dump. Any '-' argument skips it.
  { int launcherStatus = CtLauncherConfigure(&argc, &argv);
    if (launcherStatus) return launcherStatus == 2 ? 0 : launcherStatus; }
#endif
  dbgInit();                                     // cache the debug env flags (hot loops read dbg.*)
#ifdef CT_DATAFREE
  // A data-free build holds the generated tables as zeroed storage: fill them from the pack made from the player's
  // ROM before anything reads one (src/datapack.h, docs/ROM.md). A pack that does not match this build is refused.
  { char err[512];
    if (!CtDataPackLoadForArgs(argc, argv, err, sizeof err)) {
      printf("FAIL: tables: %s\n", err);
#ifdef __ANDROID__
      char msg[700];                             // (no console on a phone: say it, as android.c does for a missing file)
      snprintf(msg, sizeof msg, "The game's tables could not be read: %s.\n\nMake ct_assets.dat again with the "
               "Belthasar of this version (docs/ANDROID.md).", err);
      SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Belthasar", msg, NULL);
#endif
      return 2;
    } }
#endif
  // A player runs one frame of SPC per displayed frame, so a stage's holds do not run the APU (snes.c).
  // CT_XLAT_HOLDAPU=1 keeps the oracle's way.
  g_ctLogicalHoldApu = getenv("CT_XLAT_HOLDAPU") ? 1 : 0;
  if (getenv("CT_ANIMENG_SELFCHECK")) return ctAnimengSelfcheck();   // pose-engine gather vs the retired bake
  if (getenv("CT_ENEMY_STAGE_SELFCHECK")) return ctEnemyStageSelfcheck();   // ROM-driven pose staging vs oracle (O6)
  fm->datpath = NULL; fm->shot = NULL; fm->flagsPath = NULL;
  fm->sprTest = 0;   // --sprtest: dump every character's menu standing sprite + its placement
  fm->descTest = 0;  // --desctest: dump the ROM's stored item/equip DESCRIPTION for a set of ids
  fm->walkScript = NULL;
  fm->walkPipe = 0;   // --walkpipe: each frame's key asked for on stdout (`wk <frame>`), read from stdin (`<hex mask> <first>`)
  fm->playScript = NULL;         // --play: the goal-directed driver (see the runner below)
  fm->scene = 1; fm->selftest = 0; fm->talkObj = -1; fm->gotoExit = 0; fm->tframes = 0; fm->targetPage = 0;
  fm->chooseSel = 0; fm->doSelect = 0; fm->atX = -1; fm->atY = -1; fm->showPrio = 0; fm->worldTest = 0; fm->walkDir = 0;
  fm->reenterDest = -1;                                // --reentertest N: drive a real door transition into
                                                       // scene N (pins the scroll-camera re-seed on scene entry)
  fm->newGame = 0; fm->sceneSet = 0; fm->bootNatural = 0; fm->loadWramPath = NULL; fm->loadStatePath = NULL;
  fm->battleTest = 0; fm->menuTest = 0; fm->btWramPath = "saves/battle_re/gato_t0.raw.wram";
  { int rc = fieldParseArgs(fm, argc, argv); if (rc != FIELD_ARGS_GO) return rc; }   // the options (D8: fieldParseArgs)
  if (!fieldBattleTestSetup(fm)) return 2;      // --battletest/--menutest: the capture (D8: fieldBattleTestSetup)
  uint8_t gmem[0x200] = {0}; fm->haveFlags = 0;
  fieldStoryFlagsSetup(fm, gmem);                 // the story flags and the start (D8: fieldStoryFlagsSetup)
  if (!fm->datpath || !CtAssetsOpen(&fm->assets, fm->datpath)) { printf("FAIL: cannot open assets '%s'\n", fm->datpath ? fm->datpath : "(none)"); return 2; }
  fieldLoadUiAssets(fm);                          // the font, windows, naming and menu sprites (D8: fieldLoadUiAssets)
  if (fm->sprTest) {
    return fieldModeSprTest(fm);   // the --sprtest headless mode (moved out of main() unchanged, D8)
  }
  if (fm->descTest) return fieldModeDescTest(fm);   // the --desctest headless mode (D8)
  fieldLoadNamingAssets(fm);                      // the naming cursor, window, message box and menu font (D8)

  fieldLoadRomTables(fm);                         // the ROM (or the ROM-free container) and its tables (D8)

  // ---- CT_BATTLE_RENDERWRAM=<128KB wram>: render the three-PC battle surface (idle stances, active-PC bracket, HUD
  // strip) from a mid-battle WRAM seed through the interactive compose's own renderers, print a signature line and
  // dump the frame. Env: CT_BATTLEHUD_PHASE, CT_BATTLE_RENDER_SETACT=<seat>, CT_BATTLE_RENDEROUT=<raw>.
  // battle_3pc_lucca_frog.md sec. 7 and "Source notes".
  { const char* rw = getenv("CT_BATTLE_RENDERWRAM");
    if (rw) {
      return fieldModeRenderWram(fm, rw);   // the CT_BATTLE_RENDERWRAM headless mode (moved out of main() unchanged, D8)
    }
  }

  { const char* cp = getenv("CT_CARRYPARTY");          // test hook, not persistence: force the active party
    if (cp) { int a = 0, b = 0x80, c = 0x80; sscanf(cp, "%d,%d,%d", &a, &b, &c);   // straight into the host image,
      uint8_t* w = CtWramSys(fieldWram());                                          // where the party lives
      w[0x2980] = (uint8_t)a; w[0x2981] = (uint8_t)b; w[0x2982] = (uint8_t)c; } }
  // A cold `--scene N` start has no previous location to have written the arrival bytes, and the lead's
  // load op runs the C0/42B8 arm on $0104 during the init pass below. Convention (shared with the --vm
  // resolver): the facing the loader tail leaves, 1 -- a real transition overwrites all five bytes at
  // its commit and the arm then reads the real ones (measured: an upward door arrives facing 0).
  { uint8_t* w0 = CtWramSys(fieldWram()); if (w0) w0[0x0104] = 1; g_arrivalFromSpawn = 1; }
  if (!fieldLoad(&fm->assets, &fm->f, fm->scene, fm->haveFlags ? gmem : NULL)) { printf("FAIL: render scene %d\n", fm->scene); return 3; }
  if (getenv("CT_DUMPWRAM") && fm->f.vm) {                 // probe: dump the live 128 KB WRAM image (--menutest/--loadwram
    const char* dp = getenv("CT_DUMPWRAM");            // seed format). The image is flat -- $7E at [0,0x10000), bank $7F
    FILE* wf = fopen(dp, "wb");                        // at [0x10000,0x20000), ct_wram_layout_assert -- so the whole of
    if (wf) {                                          // $7F goes out
      fwrite(CtSceneMem7E(fm->f.vm), 1, 0x20000, wf); fclose(wf);
      fprintf(stderr, "[dumpwram] wrote %s\n", dp); } }
  if (getenv("CT_SPRITEPROBE")) return fieldModeSpriteProbe(fm);   // probe: compose one sprite frame raw (D8)
  if (getenv("CT_DUMPMAP")) return fieldModeDumpMap(fm);   // probe: write the full baked map (D8)
  fm->pfacInit = 1;
  if (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1) {           // PC1's scripted placement = the
    int pl, sp, ax, ay, fa;                            // spawn (scene 2: in bed, facing up)
    CtSceneActor(fm->f.vm, 1, &pl, &sp, &ax, &ay, &fa);
    if (pl) { fm->f.spawnX = ax; fm->f.spawnY = ay; fm->pfacInit = fa; }
  }
  fm->px = fm->f.spawnX; fm->py = fm->f.spawnY; fm->pz = 1; fm->pfac = fm->pfacInit;   // (pz: the load's default, C0/0C4C `LDA #01 / STA $55`)
  // Seed $0100..$0104 for a debug entry: what the location-change commit C0/0C9D-0CBE (CtWramCommitLocation) would write,
  // the location asked for and the lead's spawn tile. A cold `--scene N` (or --battletest/--menutest) start skips the
  // commit, and these bytes are record 3 of a save (boot_loader.md S6).
  { uint8_t* w0 = CtWramSys(fieldWram());
    w0[0x0100] = (uint8_t)(fm->scene & 0xFF); w0[0x0101] = (uint8_t)((fm->scene >> 8) & 0xFF);
    w0[0x0102] = (uint8_t)(((int)fm->px / 16) & 0xFF);         // C0/0CB8's arrival tile pair, from the
    w0[0x0103] = (uint8_t)(((int)fm->py / 16) & 0xFF);         //   spawn this load actually used
    w0[0x0104] = (uint8_t)(fm->pfac & 3); }                     // C0/0CBC's arrival byte: bits 0-1 = facing
  fm->prevF5 = 0; fm->prevF9 = 0;                            // debug save/load (F5/F9) edge detection
  fm->camSeeded = 0;                                     // the camera lives in the VM ($1D0A/$1D0E coarse + $1D93/$1D96
                                                          //   phase, field_camera_unification.md); the render reads it
                                                          //   every frame (camPx = $1D0A*8 + phase&7). camSeeded=1
                                                          //   (WRAM/state): the seed carries the live camera; else
                                                          //   the C0/7506 entry law runs.
  if (fm->atX >= 0) { fm->px = fm->atX; fm->py = fm->atY; }                 // --at override (testing: stand behind a foreground tile; = the words / 16)
  memset(g_collRam + 0x1D00, 0, 0x100);                   // C0/7F7E -> C0/7F95: the load's DMA clear of $7E:1D00-1DFF
  { int z = fieldArrivalTileMode(&fm->f.C, fm->px, fm->py, fm->f.vm);     // C0/9DC3: the arrival tile's $1D34, $0155, the PCs' pairs
    // pz mirrors $0155 (disasm/notes/field_plane_0155.md): C0/9DC3 just stored the arrival tile's plane, or 1 for a
    // plane-0 tile. A scene with no VM has no $0155 to mirror: the value C0/9DFE would have stored, the same rule.
    if (fm->f.vm) fm->pz = CtSceneMem7E(fm->f.vm)[0x0155] & 3;
    else if (z >= 0) fm->pz = z & 3; }
  fieldSeedFromLoadWram(fm);                      // --loadwram: the VM + player from a lake state's WRAM (D8)
  fieldSeedFromBattleWram(fm);                    // --battletest: the VM + player from the raw capture (D8)
  fm->stateRestored = 0;                                 // (a restored snapshot already carries C0/B0E6's bytes)
  fieldRestoreLoadState(fm);                      // --loadstate: a debug F5 snapshot (D8)
  if (fm->camSeeded) fieldSeedVramTilemaps(&fm->f);             // the seed's tilemaps into the VRAM image (no fill ran)
  if (!fm->camSeeded && fm->f.vm) fieldFreshEntry(fm);   // fresh scene entry, no WRAM/state seed (D8: fieldFreshEntry)
  { const char* fl = getenv("CT_FIELDLOCK");            // the oracle lockstep, off unless asked
    if (fl && fm->f.vm) { fieldLockInit(fl); CtVmWmaskResetW(fieldWram(), g_lockOracle ? g_lockOracle->ram : NULL); }
  }

  // CT_DUMPOBJROW: the object row for the oracle's fresh-load comparison, sampled after the location entry (the palette
  // slots are claimed at C0/2881, not by the scene load C0/56B0: objpal_allocator.md). CT_DUMPOBJROW_AT=<frame>: the row
  // at that field frame instead, for ops that run later (op 0x84, C0/4867 `STA $1B01,X`).
  if (getenv("CT_DUMPOBJROW") && fm->f.vm && !getenv("CT_DUMPOBJROW_AT")) fieldDumpObjRow(fm->f.vm, atoi(getenv("CT_DUMPOBJROW")), -1);

                                               // the overworld engine (cross-engine mode)
  CtWorldSetLeadSlot(owLeadSlotVisit, &g_owLead);       // the lead's visit, called in its slot of the object pass
  memset(&fm->wd, 0, sizeof fm->wd);
  // Note: the world is not loaded here. Its tables share the $7E the field and the battle use (a world load
  // overwrites $7E:3000-7E00 and the object array $0B30-1B30), so it loads only on a world entry. Availability is
  // a question about the asset.
  fm->worldBlobLen = 0;
  fm->haveWorld = CtAssetGet(&fm->assets, CT_ASSET_WORLD, 0, &fm->worldBlobLen) != NULL && fm->worldBlobLen >= 6;
  // CT_OWBOAT_SHOT=<out.raw>: enter the overworld next to the coastal boat, run the ambient VM a couple of seconds and
  // write the composed 256x224 view. CT_OWBOOTSTRAP=<world>: run the entry's bootstrap (one object of class $0F63, script
  // $7F:0400, installed by C2/04F7; its op $09s spawn the rest) on the port's VM and compare what it builds with the
  // capture. sequence_table.md 9.4.
  if (getenv("CT_OWBOOTSTRAP") && fm->haveWorld) {
    return fieldModeOwBootstrap(fm);   // the CT_OWBOOTSTRAP headless mode (moved out of main() unchanged, D8)
  }
  if (getenv("CT_OWBOAT_SHOT") && fm->haveWorld && (g_owObjFromCapture = 1) && worldInit(&fm->assets, &fm->wd, 0)) return fieldModeOwBoatShot(fm);   // (moved out of main() unchanged, D8)
  // headless check of the boat-ride VM: CT_OWRIDE_TEST=<wram> loads an oracle overworld WRAM
  // (e.g. the ferry .001 state) into the world engine and runs the ambient VM, printing the boat
  // object ($0C30) pc+pos whenever pc advances -- so its scripted sail path can be checked pc-for-pc
  // against the oracle's captured checkpoints. Pure VM test (no camera/render).
  if (getenv("CT_OWRIDE_TEST") && fm->haveWorld && worldInit(&fm->assets, &fm->wd, 0)) return fieldModeOwRideTest(fm);   // (moved out of main() unchanged, D8)
  fm->inWorld = 0; fm->worldTick = 0; fm->wtStage = 0;
   fm->haveFlagsBuf = fm->haveFlags;
  if (fm->haveFlags) memcpy(fm->flagsBuf, gmem, 0x200);
  if (fm->worldTest) { fm->px = 176; fm->py = 216; }                // start on scene 1's world exit (the front door)

  // optional: drop the player on the first scene exit (headless door test)
  if (fm->gotoExit)
    for (int i = 0; i < fm->f.nexits; i++) {
      const uint8_t* p = fm->f.exits + 1 + (size_t)i * 16;
      if (!p[8]) continue;
      fm->px = (p[0] | (p[1] << 8)) + ((p[4] | (p[5] << 8)) / 2);
      fm->py = (p[2] | (p[3] << 8)) + ((p[6] | (p[7] << 8)) / 2);
      break;
    }

  // headless walk test: walk via the engine 8-way feeler collision (fieldPlayerCollide) until blocked
  if (fm->walkDir) return fieldModeWalkTest(fm);   // the headless walk test (moved out of main() unchanged, D8)
  if (fm->selftest) SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
  SDL_SetMainReady();
  // Audio is optional at every level: SDL_INIT_AUDIO may fail (headless CI runs with
  // SDL_VIDEODRIVER=dummy and often no audio device at all), the ROM may be absent, and the $C7
  // upload may not complete. Any of those degrades to a silent-but-correct run -- audio must never
  // be able to fail a regression check or block the engine.
  if (SDL_Init(SDL_INIT_VIDEO) != 0) { printf("FAIL: SDL_Init: %s\n", SDL_GetError()); return 4; }
  // The player's options (settings.h): read only by an interactive run -- a headless one (--selftest, CT_NOPACE, the
  // dummy video driver) keeps the defaults, so nothing a player saved can move a regression check.
  { const char* vd = SDL_GetCurrentVideoDriver();
    g_hostInteractive = !fm->selftest && !g_noPace && !(vd && !strcmp(vd, "dummy"));
    if (getenv("CT_OVERLAY_SHOT")) g_hostInteractive = 1; }   // (the probe below: the overlay without a visible window)
  CtSettingsLoad(g_hostInteractive);
#ifdef __ANDROID__
  { CtSettings* st = CtSettingsGet(); st->fullscreen = 1; st->backend = CT_BACKEND_SDL; }   // the screen; OpenGL ES
#endif
  if (g_hostInteractive && SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0) fieldPadOpen();
  fm->audioOn = (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0);
  fm->audioDev = 0;
  fm->audioHz = 48000; fm->audioSamplesPerFrame = 0;
  fm->audioBuf = NULL;
  fm->audio = NULL;
  // CT_AUDIO_FORCE=1 brings audio up even under --selftest (headless checks are silent by default). Under the rule
  // (CtAudioRuleOn) the SPC is part of the game's timing, so it runs headless too (`ruleSpc` below). A run that starts
  // from a WRAM image carries no SPC: it brings one up only when the lockstep oracle hands it the state's
  // (CtAudioSeedFromApu) or the harness names the state the image came from (CT_AUDIO_SEEDSTATE); otherwise it stays
  // silent. oracle_logical_frames.md.
  fm->wramSeeded = (fm->loadWramPath || fm->btWram || fm->loadStatePath) ? 1 : 0;
  fm->seedSpc = g_lockOracle;
  if (!fm->seedSpc && fm->wramSeeded && CtAudioRuleOn()) { const char* sp = getenv("CT_AUDIO_SEEDSTATE"); if (sp && *sp) fm->seedSpc = fieldSeedStateLoad(sp); }
  // TEST SURFACE, the OAM renderer's (CT_OAMRENDER=1, stage 2): a WRAM seed carries no VRAM, and the OAM pass draws its
  // sprites' tiles from it. The state the harness names for the SPC holds the PPU's: its VRAM into the field's image,
  // unless the harness gave one itself (CT_SEED_VRAM). No word is marked known (the BG's picture is unchanged).
  if (fm->seedSpc && fm->wramSeeded && fieldOamRenderOn() && !getenv("CT_SEED_VRAM") && fm->seedSpc->ppu) {
    memcpy(g_fieldVram, fm->seedSpc->ppu->vram, sizeof g_fieldVram); fieldLowKnown(0x1000, 0x1000, 1);
    fprintf(stderr, "[seedstate] VRAM from the state (the OAM renderer)\n");
  }
  fm->ruleSpc = CtAudioRuleOn() && !getenv("CT_NOAUDIO") && (!fm->wramSeeded || fm->seedSpc);
  fm->ruleSeeded = fm->ruleSpc && fm->wramSeeded && fm->seedSpc;           // the SPC is the lockstep oracle's / the state's
  // The power-on (--boot from cold, under the rule): the machine starts at the reset, not at scene 0 lit. The SPC
  // powers on in its boot ROM and the reset's C0/0053 uploads the driver on the loader clock: the cartridge's 33 black
  // frames before loc 0's first NMI (below, before the frame loop).
  fm->powerOn = fm->bootNatural && !fm->wramSeeded && fm->ruleSpc;
  g_ruleAudio = CtAudioRuleOn() && (!fm->wramSeeded || fm->seedSpc);    // ...and a WRAM run with a device keeps the non-rule clock
  CtSceneSetRuleIfast(g_ruleAudio);                             //   (the VM's tail rule with it)
  if (fm->f.vm) CtSceneLoadOpsPriced(1);   // the loads are walked (ct_field_load_cycles): their ops are CPU time, SPC or not
  fieldAudioOpen(fm);                             // the audio device and the SPC under the rule (D8: fieldAudioOpen)
  g_sndPaced = !fm->selftest && !g_noPace;                 // (the same test that picks the vsync'd renderer below)
  // The window and its backend (present.h). A headless run uses SDL's software renderer with the
  // picture under the logical size. An interactive one takes the player's window, backend, driver and vsync.
  if (!fieldWindowOpen(fm)) return 4;             // the window and its backend (D8: fieldWindowOpen)

  // The open's path, from the five flags above (the port keeps no C2/8040 `LDA $0A00` mode byte): MENU_VIA_C8 = a parked
  // op C8's screen (C0/0CC7's fade: the shop, the save point, the naming, the loader, `C8 00`'s exchange); MENU_RIBBON =
  // the X path's mode 1, the ribbon (neither that nor the Y path's exchange).
#define MENU_VIA_C8() (fm->menuShopOn || fm->menuNameOn || fm->menuLoaderOn || fm->menuSavePtOn || fm->menuExchOn == 2)
#define MENU_RIBBON() (!MENU_VIA_C8() && !fm->menuExchOn)
#define CT_LOAD_FRAME_CYCLES 346888
  fieldStateInit(fm);                             // the frame loop's state, before the first frame (D8: fieldStateInit)
  CtCrashInstall();                               // the player's crash report (ct_crash.txt): host only
  CtCrashSetSaver(fieldCrashSave, fm);
  while (fm->running && !g_shotsExit) {
    fieldCrashContext(fm);
    fm->fieldIrqPreFlip = 0;                             // set by this frame's return-chain wait, if any (the battle's ack)
    fm->fieldIrqCommit = 0;
    // C0/000E, the cold init, reached from a running game this frame (the demo battle's CF/E702, the defeat's C0/02CA):
    // requested where the ROM jumps, performed once below the battle block.
    fm->coldResetReq = 0; fm->coldResetWhy = "";
    fm->loadAtTop = (fm->fade == 3);                     // the frame began inside a load (the NMI off: C2/851B's reset gate)
    fm->talkPressed = 0; fm->upPressed = 0; fm->downPressed = 0; fm->leftPressed = 0; fm->rightPressed = 0;
    fm->owEnterReq = 0;                              // C2/3577 -> C2/35E5 this frame: the lead's input frame read A held
    fm->nmType = 0; fm->nmDel = 0; fm->nmOk = 0;             // name-entry edges: type char / backspace / confirm
    fm->battleEndReq = 0;                            // F8 this frame = the C1/8357 controller-2 debug instant-end
    fm->loadFadeEntry = 0;                           // this frame is C0/2848's `JSR C0/286C` entry frame (a
                                                     // pipeline frame with no C0/00BF in it -> no VM tick)
    fm->optionsReq = 0;                              // F1 (or the controller's Guide): the options overlay, this pass
    g_touchOn = g_hostInteractive && CtTouchPadEnabled(g_padUsed);
    CtTouchPadNewFrame();
    fieldPollEvents(fm);   // the window's events (moved out of main() unchanged, D8)
    hostCursorUpdate(fm->pr);
    // The stick's d-pad has no events: its edges are the transitions of the level it reads.
    { static uint16_t stickPrev = 0; uint16_t sp = fieldStickPad(), se = (uint16_t)(sp & ~stickPrev); stickPrev = sp;
      if (se && !g_padUsed) { g_padUsed = 1; CtTouchPadReset(); }
      if (se & PAD_UP) fm->upPressed = 1;
      if (se & PAD_DOWN) fm->downPressed = 1;
      if (se & PAD_LEFT) fm->leftPressed = 1;
      if (se & PAD_RIGHT) fm->rightPressed = 1; }
    // ...and the virtual gamepad's: the edges a controller button's press gives (above).
    { static uint16_t touchPrev = 0; uint16_t tp = fieldTouchPad(), te = (uint16_t)(tp & ~touchPrev); touchPrev = tp;
      if (te & PAD_A) { fm->talkPressed = 1; fm->nmType = 1; }
      if (te & PAD_UP) fm->upPressed = 1;
      if (te & PAD_DOWN) fm->downPressed = 1;
      if (te & PAD_LEFT) fm->leftPressed = 1;
      if (te & PAD_RIGHT) fm->rightPressed = 1;
      if (te & PAD_ST) fm->nmOk = 1;
      if (te & PAD_B) fm->nmDel = 1; }
    // The options overlay (F1): the game stands still -- no tick, no sound -- while the player edits settings.h's options
    // over the last picture; they are saved on close, and the host clock re-anchors so the pause costs no catch-up.
#ifdef __APPLE__
    if (CtMacTakeSettingsRequest() && CtOverlayAvailable()) fm->optionsReq = 1;
#endif
    if (fm->optionsReq && fieldOptionsModal(fm->pr, fm->audioDev)) fm->running = 0;
    // CT_OVERLAY_SHOT=<out.bmp>[@frame][:tab] (probe): at that frame (default 60) draw the overlay over the picture on
    // tab 0..3, save the window as a BMP and leave -- how the overlay is checked headless (SDL_VIDEODRIVER=dummy).
    { const char* os = getenv("CT_OVERLAY_SHOT");
      if (os && CtOverlayAvailable()) {
        char path[512]; snprintf(path, sizeof path, "%s", os);
        int at = 60, tab = 0; char* q = strrchr(path, ':'); if (q && q > path + 1) { tab = atoi(q + 1); *q = 0; }
        q = strrchr(path, '@'); if (q) { at = atoi(q + 1); *q = 0; }
        if (fm->frameNo == at) {
          if (g_lastShown) hostUploadPictureAt(fm->pr, g_lastShown, g_lastShownW, 256, 0); else hostUploadPicture(fm->pr, fm->fb);
          if (tab == 9) hostDrawPicture(fm->pr);             // (:9 -- the picture alone, no overlay)
          else for (int i = 0; i < 3; i++) { CtOverlaySelectTab(tab); CtOverlayFrame(); hostDrawPicture(fm->pr); CtOverlayRender(); }
          int ow, oh; CtPresentOutputSize(fm->pr, &ow, &oh);
          CtPresentSaveBMP(fm->pr, path);
          printf("overlay-shot: f%d tab %d -> %s (%dx%d)\n", fm->frameNo, tab, path, ow, oh);
          fm->running = 0; } } }

    // (the title's own picture belongs to the frame that drew it: the probe above has had it; a frame that does not draw
    //  the title breaks the chain of latches the frames between interpolate along)
    g_hostTiChain = g_hostTi != NULL; g_hostTi = NULL;
    // ---- Sound: one frame of the SPC700, then hand the DSP's samples to SDL ----
    // The SPC700 runs on its own clock (32040*32 cycles/s): advance it one video frame's worth and drain what it
    // produced. Queue-depth gated like the LakeSnes reference loop, so a slow frame does not pile up latency.
    if (fm->audio) {
      fieldAudioFrame(fm, &fm->f);   // the frame's sound (moved out of main() unchanged, D8)
    }


    // --reentertest N: at frame 3 drive a door transition (pendKind=1 -- the same at-black block + camera re-seed as
    // an overworld entry pendKind=3) into scene N, whose own spawn is the arrival (pendX/Y = -1 sentinel). The initial
    // scene is single-screen (camX pinned near 0); after the transition into a multi-screen scene the scroll camera
    // must re-centre (px-128).
    if (fm->reenterDest >= 0 && fm->frameNo == 3 && !fm->fade && fm->pendKind == 0) {
      fm->pendKind = 1; fm->pendDest = fm->reenterDest; fm->pendX = -1; fm->pendY = -1; fm->pendTileX = fm->pendTileY = -1; fm->pendFac = 0; fm->pendHasFlags = 0; fm->fade = 1; g_arrivalFromSpawn = 1;   // a debug re-entry: the dest's own spawn
      // The facing it asks for reaches the lead as a committed change's does: C0/0CBC copies the staged $0116 into
      // $0104, and the location loader's lead arm (C0/42B8) takes the facing from $0104's bits 0-1. The lead is drawn
      // from the VM, so $0104 must carry it.
      { uint8_t* dw = CtWramSys(fieldWram()); if (dw) dw[0x0104] = (uint8_t)((dw[0x0104] & ~3) | (fm->pendFac & 3)); }
    }
    // ---- Scene-transition fade machine (runs in both field and overworld modes) ----
    // A door/entry captures its destination (pendKind) and sets fade=1; the transition runs at black; fadeBri is MIN'd with
    // the scene brightness at render; input is frozen while fade != 0. While a change is latched the host reads the ROM's
    // clock instead of its own: $0119, the INIDISP shadow (C0/EC55 `LDA $0119 / BNE +2 / LDA #$80 / STA $2100`), which the
    // pending-change drain (C0/0C91-0C9A, in CtSceneTick) fades one step a frame and commits at 0. Gated !inWorld: the
    // latch is never cleared and CtSceneTick does not run on the overworld.
    fm->romFade = 0;
    { uint8_t* rw = CtWramSys(fieldWram());
      // ...but not while a gate warp owns the screen: C0/3FAF ramps $0119 itself (3FBB) and leaves the field main
      // loop for good, so the drain never drives this fade or commits; the warp's own reboot delivers the location.
      if (rw && (rw[0x0117] & 0x80) && !fm->inWorld && fm->f.vm && !fm->gwPhase) { fm->romFade = 1; fm->fade = 1; fm->fadeBri = rw[0x0119]; } }
    fieldFadeFrame(fm);                             // the location change's fade out, load and fade in (D8: fieldFadeFrame)
    // This frame belongs to C0/2848, not to C0/0097: no joypad (C0/881E with $011F forced to 0), no box machine, no menu
    // check, no C0/0C76; the entry frame runs no C0/00BF either. The entry frame flips the table-set bit once: its `JSR
    // C0/286C` ends in C0/0B28 (`JSL FD/C124 / JSL FD/C2C1 / JSL FD/C1EE` and a vblank wait), and FD/C2C1 flips $0153 bit 0
    // (C2CE TSB / C2DA TRB); every later flip is the main loop's C0/00C7. field_window_wipe.md.
    if (fm->loadFadeEntry && !fm->inWorld && fm->f.vm) { uint8_t* rw = CtWramSys(fieldWram()); if (rw) CtHdmaTableBuild(rw); }
    // The load's last JSLs (its init runner's and obj0's slot 1's sound commands, ct_vm.c gLoadPost) reach the SPC where
    // the cartridge's CPU reaches them: as many frames before the load's last one as the object pass's work after each
    // takes. On a walked field load each lands inside its frame, at the cycle the CPU reaches the JSL (LOAD_NMIOFF_AT, then
    // the walk's work before it), since the driver answers by the state it is in (field_load_cost.md sec. 17).
    fieldLoadPostsWalked(fm);   // the load's sound posts inside a walked load (field_load_cost.md sec. 17).
    fieldLoadPostsFrame(fm);   // the load's sound posts outside a walked load.
    fm->inLoadFade = ((fm->fade == 3 || (fm->fade == 2 && fm->loadRamp)) && !fm->inWorld && fm->f.vm != NULL);
    // C0/2824, the field's fade-in after a menu, is drawn from the reloaded field (C0/01A5 the map, C0/7506/7553 the camera
    // from $0102/$0103, C0/286C the objects), not the frame the menu froze: each iteration is `INC $19 / JSR C0/881E / JSR
    // C0/00DE / JSR C0/EC60`, so these frames run the field's own frame with no scheduler, no C0/59D9, no movement and no
    // input, and the ramp as the brightness.
    fm->fieldResume = (fm->menuPhase == 3 && !fm->inWorld && fm->f.vm != NULL);
    // ...and the entry fade into a menu the same way (C0/0CCE's `DEC $19 / JSR C0/881E / JSL FD/FFF7 / JSR C0/EC60` for op
    // C8; C0/1949's `DEC $19 / JSL FD/C2C1 / JSR C0/EC60` for X and Y): the main loop halts, but the field's NMI goes on
    // shipping the live page `$7E:2200` to CGRAM and its IRQ steps the tiles on `$0153`. The edge frame (menuT's first)
    // joins them after the arms below. Measured on playthrough legs 156 and 144: menu_shell_timing.md.
    fm->fieldEntry = (fm->menuPhase == 1 && fm->menuT < 15 && !fm->inWorld && fm->f.vm != NULL);
    fm->fieldHeld = fm->fieldResume || fm->fieldEntry;
    fm->fieldHeldPre = fm->fieldHeld;                    // ...before the edge frame joins: the loop's later iterations
    if (dbg.fadeTrace && (fm->fade || fm->fadeBri < 15))
      fprintf(stderr, "fade=%d bri=%2d inWorld=%d kind=%d f%d\n", fm->fade, fm->fadeBri, fm->inWorld, fm->pendKind, fm->frameNo);

    // ---- The headless drive, parsed before the mode split ----
    // One direction per frame feeds the field mover, the world mover and the oracle alike. It is parsed here because
    // the overworld path never reaches the field-only half of the loop (it ends in `continue`).
    fm->wsDx = 0; fm->wsDy = 0;
    // Button edges beyond 'a' (A, talkPressed): the name-entry screen also needs B (backspace, ROM C2/E2F9) and Start
    // (accept, ROM C2/E224 `LDA $00F0 / AND #01`). They feed the same variables the SDL keys feed and add no
    // behaviour of their own.
    fm->wsB = 0; fm->wsStart = 0; fm->wsMenu = 0;   // wsMenu = the X key, i.e. open the menu
    fm->wsAHeld = 0;                        // 'A' = A held for the token's span (its first frame is the edge)
    // 'H<hex>:N' = the raw pad for N frames, in the oracle's --btnscript order (B=1 Y=2 Sel=4 Start=8 Up=10 Down=20
    // Left=40 Right=80 A=100 X=200 L=400 R=800): the controller word holds exactly that mask, so a route written for the
    // cartridge (tools/playthrough.py) drives the port with the same bytes -- combinations, Y/L/R/Select included. The
    // host's own edges and levels are fed from it as the letters feed them (an edge on the token's first frame).
    fm->wsMask = 0;
    // ---- --play: the goal-directed driver ----
    // --walkscript is a flat per-frame direction list that reports nothing. This runner takes goals and reports every
    // step; a step that cannot make progress fails by name instead of idling.
    //
    //   --play "goto:19,47; a; wait:30; a:3; goto:20,10"
    //     goto:TX,TY   walk to tile (TX,TY). Greedy: close the dominant axis, switch axis when a step
    //                  is refused. Gives up after `stall` frames without progress and prints FAIL.
    //     a[:N]        press A N times (default 1), one press per 8 frames so a textbox can advance
    //     wait:N       idle N frames
    //     u|d|l|r:N    hold a direction N frames (the --walkscript primitive, for when a goal is wrong)
    //   Steps run in order; the script ends silently when the last one completes.
    //   CT_DRIVEDBG=1 explains any refusal (the movement gate + the collision extent).
    // Where the driver thinks it is: the field measures in 16 px map tiles; the overworld player is an 8 px quantized
    // stepper ($0D84/$0D88, C2/3404 -> the CtWorldMover port), so `goto` counts 8 px cells there.
    fm->drvCx = fm->inWorld ? (fm->wd.mv.posX >> 3) : ((int)fm->px / 16);
    fm->drvCy = fm->inWorld ? (fm->wd.mv.posY >> 3) : ((int)fm->py / 16);
    if (fm->playScript) {
      fieldPlayScriptFrame(fm);   // the --play script's frame (moved out of main() unchanged, D8)
    }
    // Scripted per-frame input (--walkscript): u/d/l/r walk, a = talk; not gated on --selftest. An event-anchored script
    // (tools/playthrough_events.py): `W<addr>=<val>` / `W<addr>!<val>` (hex; a $7F byte as 1xxxx) holds the script until
    // the byte reads (or no longer reads) the value, and the tokens after it run from that frame. A script with no `W`
    // keeps the absolute frames below.
    if (fm->walkScript && wsEv < 0) wsEv = strchr(fm->walkScript, 'W') != NULL;
    if (fm->walkScript && wsEv) {
      static const char* wp; static int wleft, wfirst, wlast = -1; static char wc; static unsigned whm;
      if (!wp) wp = fm->walkScript;
      if (fm->frameNo != wlast) {
        wlast = fm->frameNo;
        for (int guard = 0; guard < 64 && wleft == 0 && *wp; guard++) {
          char c = *wp++;
          if (c == 'W') {
            const char* q = wp;
            unsigned a = (unsigned)strtoul(q, (char**)&q, 16); char op = *q++; unsigned v = (unsigned)strtoul(q, (char**)&q, 16);
            const uint8_t* m = fm->battlePhase && fm->liveHost.mem ? fm->liveHost.mem : (fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL);
            int ok = a == 0xFFFFF ? ((fm->battlePhase != 0) == (v != 0)) == (op == '=')       // FFFFF: in a fight
                   : m && a < (fm->battlePhase && fm->liveHost.mem ? 0x10000u : 0x20000u) && ((m[a] == (uint8_t)v) == (op == '='));
            { static int dbg = -1; if (dbg < 0) dbg = getenv("CT_WSDBG") ? 1 : 0;
              if (dbg && ok) printf("wsdbg f%d met W%05X%c%02X (fight %d)" CT_NL, fm->frameNo, a, op, v, fm->battlePhase); }
            if (!ok) { wp--; break; }                     // not yet: hold here, no keys this frame
            wp = q; if (*wp == ',') wp++;
            continue;
          }
          whm = 0;
          if (c == 'H') whm = (unsigned)strtoul(wp, (char**)&wp, 16);
          if (*wp == ':') wp++;
          wleft = (int)strtol(wp, (char**)&wp, 10); wc = c; wfirst = 1;
          if (*wp == ',') wp++;
        }
        if (!*wp && wleft == 0 && g_wsEndAt < 0) {          // the script is spent: CT_DUMPWRAM_AT=end dumps here
          g_wsEndAt = fm->frameNo; printf("walkscript-end f%d" CT_NL, fm->frameNo); }
        // A held key's edge is a key the frame before did not hold, as the cartridge's pad reads it: two `H` tokens
        // back to back with the same key are one press (the route's `100:2,100:2` is A held four frames).
        static unsigned wPrevMask = 0;
        unsigned wNow = 0;
        if (wleft > 0) {
          if (wc == 'H') {
            unsigned nb = wfirst ? (whm & ~wPrevMask) : 0;           // (the keys this frame newly holds)
            fm->wsMask = (uint16_t)whm; wNow = whm;
            if (whm & 0x080) fm->wsDx = 1; else if (whm & 0x040) fm->wsDx = -1;
            if (whm & 0x020) fm->wsDy = 1; else if (whm & 0x010) fm->wsDy = -1;
            if (nb & 0x010) fm->upPressed = 1;   if (nb & 0x020) fm->downPressed = 1;
            if (nb & 0x040) fm->leftPressed = 1; if (nb & 0x080) fm->rightPressed = 1;
            if (whm & 0x100) { fm->wsAHeld = 1; if (nb & 0x100) fm->talkPressed = 1; }
            if (nb & 0x001) fm->wsB = 1;
            if (nb & 0x008) fm->wsStart = 1;
            if (nb & 0x200) fm->wsMenu = 1;
          }
          wfirst = 0; wleft--;
        }
        wPrevMask = wNow;
      }
    } else
    if (fm->walkPipe) {
      fieldWalkPipeFrame(fm);   // the --walkpipe drive's frame (moved out of main() unchanged, D8)
    } else
    if (fm->walkScript) {
      fieldWalkScriptFrame(fm);   // the --walk script's frame (moved out of main() unchanged, D8)
    }
    // C0/284F/2858: the ramp calls the player controller as `LDA $1F / PHA / STZ $1F / JSR C0/881E / PLA / STA $1F`, so
    // C0/8838's d-pad gate (`LDA $011F / BEQ`) fails and C0/88EE never runs; the main loop's A/B/Start/X consumers
    // (C0/0097's latch, C0/18D9's menu poll, C0/1F87's box) get no frame either. This zeroes the host's input, not the
    // scene's $011F: the restore lands before C0/00BF, so a script's op 0xE3 in the ramp's scheduler still takes effect.
    if (fm->inLoadFade || fm->fieldHeld) {
      fm->wsDx = fm->wsDy = 0; fm->wsB = fm->wsStart = fm->wsMenu = 0;
      fm->talkPressed = fm->upPressed = fm->downPressed = fm->leftPressed = fm->rightPressed = 0;
      fm->nmType = fm->nmDel = fm->nmOk = 0;
    }
    // The frame's controller word -- the one the oracle is handed below, on either side of the hop -- and the
    // NMI's pad latch made from it (fieldPadNmi: C2/84D2, one frame behind, as on the console).
    fm->padSerial = (uint16_t)(fieldLockInputBits(fm->walkScript || fm->playScript, fm->wsDx, fm->wsDy, fm->talkPressed, fm->wsB, fm->wsStart, fm->wsMenu, fm->frameNo)
                                          | fm->wsMask);

    // ---- X-button menu entry: two polls, one menu program (`JSL $C2:8000` with A = 1; C2/808F[mode] picks the opening
    // screen) ----
    // Field (disasm/notes/menu_entry.md): C0/1920 `LDA $00F6 BIT #40`, the X edge -> C0/192F-193D's gates ($011F != 0,
    // $0162 == 0, $0110 == 0) -> C0/1946 $0407=FF -> C0/1949 fade; C0/00A1 is the only `JSR C0/18D9`, so the poll runs only
    // inside the main loop (CtSceneOffMainLoop).
    // Overworld (disasm/notes/menu2_overworld_entry.md): C2/3567, gated on `$027C == 1`, reads the held word $00F8 (`BIT
    // #$0040`) -> C2/35F3 `STA $027C` = 5 -> C2/251E's `JSL C2/8000`; held, so a held X re-opens the menu one frame after
    // the close.
    // The $7E image is the host's on both sides, so s7/glb below serve the overworld too (f.vm is NULL out there).
    fm->s7 = CtWramSys(fieldWram());
    fm->glb = CtWramGlb(fieldWram());
    fieldMenuOpenInput(fm);   // the X press that opens the menu (C2/3567, C0/2783).
    // ---- The Y button: the party exchange (C0/18D9's C0/1916 `LDA $00F6 / BIT #01` -> C0/1985) ----
    // With a message window up C0/1985 only moves it to the other side; with none, C0/198E-19A5's gates (the storyline
    // $7F0000 >= 0x49, $011F != 0, $0162 == 0, $0110 == 0), the X path's own fade (C0/19A7-19BF), C0/0B4E, C0/011B and
    // C0/19C7-19CE `LDA #05 / JSL C2/8000`: mode 5, screen $07. On the overworld the lead's poll writes `$027C = 9`
    // (C2/3605-3614) and the dispatch C2/23DB sends 9 to C2/251E, whose C2/2545-2552 picks mode 5 for it: the overworld's
    // fade and stash, no C0/011B and no $0407 (menuExchOn 3). menu2_form_screen.md.
    if (fm->inWorld && fm->s7[0x027C] == 9 && fm->menuPhase == 0 && !fm->battlePhase && !fm->gameOver && fm->menuFb && !fm->fade && !fm->pendKind) {
      fm->menuPhase = 1; fm->menuT = fieldMenuFadeT0(NULL, fm->inWorld); fm->menuScreen = 0x07; fm->menuExchOn = 3; fm->menuExch68 = 0;
      if (getenv("CT_SHOPTRACE")) printf("exchange: f%d overworld Y ($027C = 9) -> mode 5, screen $07\n", fm->frameNo);
    }
    {
      int yHeld = (fm->padSerial & 0x002) ? 1 : 0;
      int yEdge = yHeld && !fm->prevYBtn;
      fm->prevYBtn = yHeld;
      if (yEdge && fm->menuPhase == 0 && !fm->battlePhase && !fm->inWorld && !fm->gameOver && fm->menuFb && fm->f.vm && !fm->fade && !fm->pendKind
          && fm->s7[0x0126] == 0                                 // C0/1985 `LDA $26 / BEQ ->198E` (else the flip)
          && fm->glb[0x0000] >= 0x49                             // C0/198E-1995
          && CtSceneExplore(fm->f.vm) && fm->s7[0x162] == 0 && fm->s7[0x110] == 0   // C0/1998-19A5
          && !CtSceneOffMainLoop(fm->f.vm)) {                    // C0/18D9 runs only inside C0/0097's loop
        fm->menuPhase = 1; fm->menuT = fieldMenuFadeT0(fm->menuTest ? NULL : fm->f.vm, fm->inWorld); fm->menuScreen = 0x07; fm->menuExchOn = 1; fm->menuExch68 = 0;
        if (!fm->coldResetHold && fm->seqOpen <= 0 && fm->gwPhase != 3 && !fm->loadFadeEntry)
          CtMenuClockTick(fm->s7);                               // the frame's head tick first (the X path's note)
        fm->s7[0x407] = 0xFF;                                    // C0/19A7-19A9
        memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);         // the field is halted under the synchronous fade
        if (getenv("CT_SHOPTRACE")) printf("exchange: f%d Y -> mode 5, screen $07\n", fm->frameNo);
      }
    }
    // ---- The shop (op 0xC8 $80-$BF, parked by the VM: C0/3757 armed $0117 bit 6) ----
    // The main loop's C0/0CC7 arm fades (C0/0CCE: DEC $19 per frame with only C0/881E ($1F = 0), FD/E39C and the NMI wait;
    // the field picture is frozen, as under the X menu's C0/193E), C0/0CEA saves the field state (C0/011B) and C0/0D18 `JSL
    // $C2:8000` with A = 2 (mode 2 -> screen $0C, C2/808F) and X = operand & $3F; no $0407 = FF write. Both C8 arms are
    // C0/0C76's (the main loop's C0/00A4), so an op parked inside a C0/2848 fade-in waits for its end.
    if (fm->menuPhase == 0 && !fm->battlePhase && !fm->inWorld && !fm->gameOver && fm->menuFb && fm->f.vm && CtSceneShop(fm->f.vm) >= 0
        && (CtSceneShop(fm->f.vm) & 0x80) && !fm->inLoadFade) {
      // The fade's first DEC is this frame's: the op parks in the event pass of frame N (C0/00C4), this host sees it at
      // the head of N+1, and C0/0C76 -> C0/0CCE runs at that same head (C0/00A4): `DEC $19` on N+1. The same C0/0CCE
      // serves the C8 screens below.
      fm->menuPhase = 1; fm->menuT = fieldMenuFadeT0(fm->menuTest ? NULL : fm->f.vm, fm->inWorld); fm->menuOpt = 0; fm->menuScreen = 0x0C; fm->menuShopOn = 1;   // (C0/0CCE is the next frame's)
      memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);
      if (getenv("CT_SHOPTRACE")) printf("shop: f%d op C8 %02X -> shop %02X (mode 2, screen $0C)\n",
                                         fm->frameNo, CtSceneShop(fm->f.vm), CtSceneShop(fm->f.vm) & 0x3F);
    }
    // ---- The save point's save (op 0xC8, an even operand: C0/0CFC `LDA #06` -> mode 6 -> screen $0B, C2/808F) ----
    // The shop's launcher (C0/0CC7, 0CEA, 0D18, 0D1C, 0D33). Screen $0B (C2/D4F0) is the Save screen without the ribbon:
    // substate 0 C2/D4F8 (no C2/CEDC gate), substate 1 C2/D506 with B -> C2/82B2 (the menu closes) where screen 6's goes to
    // the ribbon (C2/9A98), substates 2/3 the Save screen's own C2/CF61 / C2/CF92. menu2_save_rest.md.
    if (fm->menuPhase == 0 && !fm->battlePhase && !fm->inWorld && !fm->gameOver && fm->menuFb && fm->f.vm && CtSceneSavePoint(fm->f.vm) >= 0
        && !fm->inLoadFade) {
      fm->menuPhase = 1; fm->menuT = fieldMenuFadeT0(fm->menuTest ? NULL : fm->f.vm, fm->inWorld); fm->menuOpt = 5; fm->menuScreen = 0x0B; fm->menuSavePtOn = 1;   // (C0/0CCE is the next frame's)
      fm->menuSaveCur = 0; fm->menuSavePrompt = 0; fm->menuSaveDoWrite = 0;                      // C2/D0E5: the cursor on slot 1
      memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);
      if (getenv("CT_SHOPTRACE")) printf("savepoint: f%d op C8 %02X -> mode 6, screen $0B\n", fm->frameNo, CtSceneSavePoint(fm->f.vm));
    }
    // ---- The party exchange from a script (op 0xC8 00): the shop's launcher (C0/0CC7's fade, C0/0CEA's save) to C0/0CF4
    // `BEQ ->0D04`, `LDA #05 / BRL C0/19C7` -- the Y path's own JSL and its return C0/19D2, whose `$0117 bit6 -> $0118
    // bit6` (C0/19EB-19F7) is the op's handshake. No `$0407 = FF` on this path (the Y path's is C0/19A7, before 19C7).
    if (fm->menuPhase == 0 && !fm->battlePhase && !fm->inWorld && !fm->gameOver && fm->menuFb && fm->f.vm && CtSceneExchange(fm->f.vm)
        && !fm->inLoadFade) {
      fm->menuPhase = 1; fm->menuT = fieldMenuFadeT0(fm->menuTest ? NULL : fm->f.vm, fm->inWorld); fm->menuScreen = 0x07; fm->menuExchOn = 2; fm->menuExch68 = 0;   // (C0/0CCE is the next frame's)
      memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);
      if (getenv("CT_SHOPTRACE")) printf("exchange: f%d op C8 00 -> mode 5, screen $07 (bright %d, $0119 %02X)\n", fm->frameNo,
                                         CtSceneBright(fm->f.vm), fm->s7[0x0119]);
    }
    // ---- The load shell (op 0xC8, operand odd): C0/0CF8 `BIT #01 / BNE` -> C0/0D00 `LDA #00` -> C0/0D18 `JSL C2:8000`
    // with A = 0: the same C0/0C76 -> C0/0CC7 fade and C0/0CEA save as the shop and the naming. (From power-on `C8 41`
    // parks inside loc 0's C0/2848 ramp, and its fade starts when the ramp ends.)
    if (fm->menuPhase == 0 && !fm->battlePhase && !fm->inWorld && !fm->gameOver && fm->menuFb && fm->f.vm && CtSceneLoader(fm->f.vm) >= 0
        && !fm->ldrDone && fm->ldrRebootPend == -2 && !fm->inLoadFade) {
      fm->menuPhase = 1; fm->menuT = fieldMenuFadeT0(fm->menuTest ? NULL : fm->f.vm, fm->inWorld); fm->menuOpt = 0; fm->menuScreen = 0x0E; fm->menuLoaderOn = 1; fm->ldrShot = -1;   // (C0/0CCE: next frame)
      memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);
      if (getenv("CT_NAMETRACE")) printf("loader: f%d op C8 %02X -> mode 0, screen $0E\n", fm->frameNo, CtSceneLoader(fm->f.vm));
    }
    { static int parkSeen = 0;                            // CT_NAMETRACE: the op parked in the last frame's VM tick (seen
      int nm = fm->f.vm ? CtSceneNaming(fm->f.vm) : -1;           //   here, at this frame's head, before C0/0C76's arms)
      if (nm >= 0 && !parkSeen && getenv("CT_NAMETRACE")) printf("naming: f%d op C8 parked\n", fm->frameNo - 1);
      parkSeen = nm >= 0; }
    { static int ldrParkSeen = 0;
      int ld = fm->f.vm ? CtSceneLoader(fm->f.vm) : -1;
      if (ld >= 0 && !ldrParkSeen && getenv("CT_NAMETRACE")) printf("loader: f%d op C8 parked\n", fm->frameNo - 1);
      ldrParkSeen = ld >= 0; }
    // ---- The naming screen (op 0xC8 $C0-$FF): the shop's launcher (C0/0CC7's fade, C0/0CEA's save), C0/0D09 `X = operand
    // & $3F` and `A = (operand ROL x3) & 3` = 3 -> mode 3 -> screen $0D (C2/808F), C0/0D1C's reload and C0/0D33's
    // handshake on the way back. (CT_NAMEAS under --selftest is the harness's bypass, further down.)
    if (fm->menuPhase == 0 && !fm->battlePhase && !fm->inWorld && !fm->gameOver && fm->menuFb && fm->f.vm && CtSceneNaming(fm->f.vm) >= 0
        && !fm->inLoadFade && !(fm->selftest && dbg.nameAs && *dbg.nameAs)) {
      fm->menuPhase = 1; fm->menuT = fieldMenuFadeT0(fm->menuTest ? NULL : fm->f.vm, fm->inWorld); fm->menuOpt = 0; fm->menuScreen = 0x0D; fm->menuNameOn = 1;   // (C0/0CCE is the next frame's)
      fm->menuNameId = CtSceneNaming(fm->f.vm) & 0x3F; fm->menuName68 = 0; fm->menuNameOut = 0;
      memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);
      if (getenv("CT_NAMETRACE")) printf("naming: f%d op C8 %02X -> mode 3, screen $0D, $0A01 = %02X\n",
                                         fm->frameNo, 0xC0 | CtSceneNaming(fm->f.vm), fm->menuNameId);
    }
    // ...and the arm's own frame is the fade's first iteration: C0/0C76 -> C0/0CCE (op C8) and C0/1946 -> C0/1949 (X, Y)
    // run their first `DEC $19` and FD/FFF7 / FD/C2C1 at this frame's head, and the field's NMI ships the live page
    // $7E:2200 at its end, so its picture is the field's own frame (fieldEntry), not the frame the open froze. Measured on
    // playthrough leg 138: playthrough_leg_ledger.md.
    if (!fm->fieldHeld && fm->menuPhase == 1 && fm->menuT < 15 && !fm->inWorld && fm->f.vm != NULL) { fm->fieldEntry = 1; fm->fieldHeld = 1; }
    // Debug save/load (F5 = snapshot the whole live scene, F9 = restore it). Edge-detected. Lets you
    // capture a settled moment (e.g. scene 439 once Marle has paced into bump range) and replay it.
    if (!fm->selftest && fm->f.vm) {
      fieldDebugSaveKeys(fm);   // the debug save/load keys (moved out of main() unchanged, D8)
    }
    // ...and the same keys with no scene (on the overworld `f.vm` is NULL, no CtScene to serialize): F5 writes the 128 KB
    // WRAM image in the format --menutest / --loadwram read, plus the 8 KB SRAM the save screen's slot rows are drawn from
    // (`--menutest ct_debug.wram` with CT_MENUSCREEN=6 and CT_SRAM=ct_debug.srm reproduces a captured save screen).
    if (!fm->selftest && !fm->f.vm) {
      fieldDebugMenuKeys(fm);   // the debug WRAM dump keys (moved out of main() unchanged, D8)
    }
    // ---- Overworld mode: the M3 engine drives until a location entry ----
    // On the overworld only the menu screen itself (phase 2) takes the frame away from the world: its fades are `LDX #0011
    // / JSR C2/0454` at C2/252F (entry) and C2/257F (exit) = 17 frames with the NMI and the object array C2/0333 running,
    // so phases 1 and 3 run the world live under a brightness ramp. Phase 5 (C2/2E72's restore, C2/2C93's rebuild) is
    // NMI-off work with the world stopped: the menu block below keeps it black and counts it.
    if (fm->inWorld && fm->menuPhase != 2 && fm->menuPhase != 4 && fm->menuPhase != 5) {
      fieldWorldFrame(fm, fm->fb, fm->pr, fm->s7);   // the world branch of the frame (D8: its body moved out of the loop, unchanged)
      continue;
    }
    fm->pObj = fm->f.vm ? CtScenePlayerObj(fm->f.vm) : 1;     // the lead-PC object = the player (varies per scene:
    { const char* po = dbg.playerObj; if (po) fm->pObj = atoi(po); }   // debug override
    if (fm->f.vm && dbg.saveStateAt && fm->frameNo == atoi(dbg.saveStateAt)) {                       // headless capture:
      const char* sp = dbg.saveState; if (!sp) sp = "ct_debug.state";                        // save the live scene at
      double plr[4] = { fm->px, fm->py, (double)fm->pz, (double)fm->pfac };                                  // frame N (lets you settle
      fprintf(stderr, "[savestate] frame %d -> %s: %s\n", fm->frameNo, sp,                       // a scene then snapshot it)
              fieldStateSave(fm->f.vm, sp, plr) ? "ok" : "FAIL");
    }

    // CT_STATEROUNDTRIP=<frame>: save, poison the live image, load it back, and report whether the 128 KB came back,
    // all in one process. `poisoned=yes` asserts the poison changed the fnv, so `image=MATCH` means the load undid it
    // rather than nothing having happened.
    fieldStateRoundTrip(fm);   // the CT_STATEROUND save/load round trip.

    // ---- the menu phase machine (field frozen throughout - see the menuPhase state comment) ----
    // The load shell's exits are reboots: C2/832F (`$2100 = 80`, NMI off, `JML $C0:0000`) runs in the frame C2/8000 decides
    // (C on a blank cart: C2/803D / 8042 / 8048 .. 8061, after C0/0CCE's fifteenth DEC) or the frame after C2/83CA reached
    // 0 on the list (C2/8320; menu_shell_timing.md 3.1). The field path's consumer (ldrRebootPend) raises the reboot in
    // this same frame; nothing of the caller comes back.
    if (fm->menuLoaderOn && ((fm->menuPhase == 1 && fm->menuT == 15 && !fm->glb[0x61]) || (fm->menuPhase == 4 && fm->menuBri <= 0))) {
      fm->ldrRebootPend = fm->menuPhase == 1 ? -3 : fm->ldrPendSlot;   // -3: C2/8000's short circuit, its RAM work still to do
      if (fm->menuPhase == 4 && fm->selftest) printf("loader: fade-out %d frames (C2/83CA, -2 per frame) -> blank\n", fm->ldrFadeF);
      fm->ldrPendSlot = -1; fm->menuStashOw = -1;
      fm->menuPhase = 0; fm->menuLoaderOn = 0; fm->menuScreen = 0; fm->ldrCur = -1; mbClose();
    }
    if (fm->fieldResume) {                                       // C0/2824's iteration (see fieldResume): C0/2829
      fm->menuT++;                                               // `INC $19`, and C0/00DE = `JSL FD/C2C1` ($0153 flips) /
      fm->s7[0x0119] = (uint8_t)(fm->menuT > 15 ? 15 : fm->menuT);      // (the byte: measured 01 .. 0F over the resume, C0:282B)
      // The byte is the scene's brightness from here (sc->bright, which the next menu's entry fade starts from:
      // fieldMenuFadeT0). Measured on playthrough leg 130: menu2_form_screen.md.
      CtSceneSyncBright(fm->f.vm);                               // (C0/2829's byte is the scene's brightness)
      if (fm->menuT >= 1 && fm->menuT <= 15) {                       // `JSL FD/FFF7` (the colour records); the IRQ's tiles
        // C0/2830 JSR C0/881E (with $1F = 0: no d-pad) before C0/00DE: its camera tail C0/99DE / 91AC / 93E1 runs every
        // iteration, and with it the layers' own drift ($1D37-$1D3A into $1D3D-$1D40 and the counters $1D8B-$1D92).
        // With no d-pad, 88EE + 8A6D make a zero request ($1D2E/$1D30): the camera stands and only the layers drift,
        // so the host's leftover request from the last walk is cleared.
        CtSceneCameraRequestClear(fm->f.vm);
        CtSceneCameraTick(fm->f.vm);
        CtHdmaTableBuild(fm->s7);                                // step in the field's own render below
        fieldColourRecords(fm->s7);
        fieldWaitEC60(fm->s7);                                   // C0/2839 JSR C0/EC60: the idle counter $0158 counts on
      }
    }
    if (fm->fieldEntry) {                                        // the entry fade's iteration (see fieldEntry), drawn below
      // menuT = k on the frame of the k-th `DEC $19` ($0119 = 15 - k; the menu block's phase-1 note). The X and Y paths'
      // iteration is `DEC $19 / JSL FD/C2C1 / JSR C0/EC60` (C0/1949-1953, $0153 flips); op C8's is `DEC $19 / JSR C0/881E
      // (with $1F = 0, as the resume's: the camera's tail, no d-pad) / JSL FD/FFF7 / JSR C0/EC60` (C0/0CD4-0CE5).
      fm->menuT++;
      if (!MENU_VIA_C8()) CtHdmaTableBuild(fm->s7);
      else {
        CtSceneCameraRequestClear(fm->f.vm);
        CtSceneCameraTick(fm->f.vm);
        fieldColourRecords(fm->s7);
      }
      fieldWaitEC60(fm->s7);                                     // C0/1953 / C0/0CE5 JSR C0/EC60: $0158 counts the fade
      int bri = 15 - fm->menuT; if (bri > 15) bri = 15; if (bri < 0) bri = 0;
      fm->s7[0x0119] = (uint8_t)bri; CtSceneSyncBright(fm->f.vm);    // C0/1949 / C0/0CD4 DEC $19
    }
    if (fm->menuPhase && !fm->fieldHeld) { fieldMenuPhaseFrame(fm); continue; }   // no f.vm: on the overworld there is no scene (D8: fieldMenuPhaseFrame)
                                                      // Telepod = obj3, most scenes = obj1). Render/sync the
                                                      // player as this object so a script that moves it (the
                                                      // Telepod demo) doesn't leave a second Crono behind.
    if (fm->selftest && fm->talkObj >= 0 && fm->f.vm) {            // CT_TALKAT=N: activate at frame N (talk-mid-anim test)
      const char* ta = dbg.talkAt; int taf = ta ? atoi(ta) : 0;
      if (fm->frameNo == taf) CtSceneActivate(fm->f.vm, fm->talkObj);
    }
    // CT_POKEWRAM="ADDR=HH,...": WRAM bytes written once, on the first frame of a run (ct.exe's PEEK_POKE grammar: flat
    // offsets, a 7E/7F bank folded), e.g. $7F01EC, the lost-battle byte scene 0AC reads before its op FF 96.
    // CT_POKEWRAM_AT=<frame> picks the frame; CT_POKEWRAM_LIST="N:ADDR=HH,...[;M:ADDR=HH,...]" pokes on several frames
    // (PEEK_POKE_AT's grammar). docs/DEBUG_SURFACE.md.
    { static const char* pl; static int plRead; if (!plRead) { plRead = 1; pl = getenv("CT_POKEWRAM_LIST"); }
      for (const char* q = pl; q && *q; ) {
        char* e; long at = strtol(q, &e, 10); const char* seg = e;
        q = strchr(q, ';'); if (q) q++;
        if (*seg != ':' || at != fm->frameNo) continue;
        uint8_t* pw = CtWramSys(fieldWram());
        for (seg++; *seg && *seg != ';'; ) {
          long adr = strtol(seg, &e, 16); if (e == seg) break;
          if (adr >= 0x7E0000 && adr <= 0x7FFFFF) adr -= 0x7E0000;
          if (*e == '=') { long v = strtol(e + 1, &e, 16); if (adr >= 0 && adr < 0x20000) pw[adr] = (uint8_t)v; }
          seg = e; if (*seg == ',') seg++;
        }
      } }
    if (pkAt < 0) { const char* pa = getenv("CT_POKEWRAM_AT"); pkAt = pa ? atoi(pa) : 1; }
    if (fm->frameNo == pkAt) {
      static const char* pk; static int pkRead;
      if (!pkRead) { pkRead = 1; pk = getenv("CT_POKEWRAM"); }
      uint8_t* pw = pk ? CtWramSys(fieldWram()) : NULL;
      for (const char* q = pk; pw && q && *q; ) {
        char* e; long adr = strtol(q, &e, 16);
        if (e == q) break;
        if (adr >= 0x7E0000 && adr <= 0x7FFFFF) adr -= 0x7E0000;
        if (*e == '=') { long v = strtol(e + 1, &e, 16);
          if (adr >= 0 && adr < 0x20000) { pw[adr] = (uint8_t)v; printf("pokewram: %05lX = %02lX\n", adr, v & 0xFF); } }
        while (*e && *e != ',') e++;
        q = (*e == ',') ? e + 1 : e;
      }
    }
    if (fm->selftest && fm->f.vm) {                             // CT_TOUCHAT="obj,frame": force the touch (slot 2), bump test
      const char* tc = dbg.touchAt;
      if (tc) { int to = 0, tf = 1; sscanf(tc, "%d,%d", &to, &tf);
                if (fm->frameNo == tf) CtSceneTouch(fm->f.vm, to); }
      const char* ca = dbg.activate;                   // "obj:frame,obj:frame,..": force activate(obj) at each frame
      for (const char* p = ca; p && *p; ) { int ao = -1, af = -1;
        if (sscanf(p, "%d:%d", &ao, &af) == 2 && fm->frameNo == af) CtSceneActivate(fm->f.vm, ao);
        const char* c = strchr(p, ','); p = c ? c + 1 : NULL; }
      // CT_CALLFN="obj:slot:prio:frame,...": issue the request ops 0x02..0x07 issue. Slots 3..15 hold most
      // of a scene's script and no other headless driver enters them (CT_ACTIVATE = slot 1, CT_TOUCHAT = slot 2).
      for (const char* p = dbg.callFn; p && *p; ) { int co = -1, cs = -1, cp = 1, cf = -1;
        if (sscanf(p, "%d:%d:%d:%d", &co, &cs, &cp, &cf) == 4 && fm->frameNo == cf)
          CtSceneRequestFn(fm->f.vm, co, cs, cp);
        const char* c = strchr(p, ','); p = c ? c + 1 : NULL; }
    }
    if (fm->selftest && fm->f.vm && fm->frameNo == 1) {             // CT_TESTFOLLOW="obj,member,charid": force a follower (no dialogue)
      const char* tf = dbg.testFollow;
      if (tf) { int o = 0, m = 1, cid = 1; sscanf(tf, "%d,%d,%d", &o, &m, &cid);
                CtSceneDebugMakeFollower(fm->f.vm, o, m, cid); }
    }

    fieldLockOracleFrame(fm);   // the lockstep oracle's frame.
    // C0/EC15's pad latch (the field's NMI): after the compare, before the field's tick. A native $C3 stage has its own
    // (C3/08D0: the pad into `$02` alone, C3/0A99), so while one is open the field's latch does not run and
    // `$00F0-$00FF` are the stage's scratch (entry 5's RNG C3/02DD folds `$F0` / `$F2` / `$F4` in). sequence_table.md
    // sec. 17.
    if (!(fm->seqOpen > 0 && (fm->raceOn || fm->endOn)))
      fieldPadNmi(fm->padSerial);
    // The $0117 bit-5 service (ct_vm.c, CtSceneXferFrame): while C0/1770 holds the main loop (ENTER, ALIGN, STYLE) the
    // legs C0/00A7-00B4 do not run: no player controller (881E), no A handler (1AAC), no box machine (1F87).
    // C0/0097-00A4 run on the dispatch's own frame but not on the one the branch returns into (RESUME). The ROM
    // dispatches $0117 at C0/00A4, ahead of 881E. field_tile_copy_e5.md.
    fm->xferKind = fm->f.vm ? CtSceneXferFrame(fm->f.vm) : CT_XF_NORMAL;
    fm->mlHead = (fm->xferKind == CT_XF_NORMAL || fm->xferKind == CT_XF_ENTER);
    fm->mlBody = (fm->xferKind == CT_XF_NORMAL || fm->xferKind == CT_XF_RESUME);
    // ...and while a script's sound upload holds it (ct_vm.c CtSceneMainLoopParked): the CPU is inside `JSL C7/0004` in
    // the VM's visit, so none of the loop's legs run: the lead stands, the d-pad and A are not read (otherwise the lead
    // would walk with a frozen animation while the tick and its drain, C0/CA76, stand still).
    if (fm->f.vm && CtSceneMainLoopParked(fm->f.vm)) { fm->mlHead = 0; fm->mlBody = 0; }
    // ...and on the frame a location loads (its black hold begins, fade 3): C0/000E's load is all the CPU does there, so
    // neither the player controller nor its door test runs in the new scene (leg 134: the pad's down step on 0F5's arrival
    // tile, its exit 0, sent the port straight back to 0F4).
    if (fm->fade == 3) { fm->mlHead = 0; fm->mlBody = 0; }
    // ...and on the waits of a battle's return (C0/0304's chain, battleReturnHold below): each is `JSR C0/00EB` --
    // C0/881E, C0/00DE, the NMI wait -- inside C0/0283, so none of the loop's legs C0/0097-00B4 runs and no event pass
    // either: the lead's B0 (C0/3040 -> 9E29 -> 9E84) waits for the iteration after the last. playthrough_leg_ledger.md.
    if (fm->battleReturnHold > 0) { fm->mlHead = 0; fm->mlBody = 0; }
    // ...and on the frames a fade into or out of a menu holds the loop (fieldHeld: C0/0CCE for op C8's screens, C0/1949
    // for X and Y, C0/2824's resume): the box machine's typewriter (C0/1F87 state 6) types nothing. Of the body only
    // C0/881E is in two of the loops, with `$1F` zeroed (C0/0CDB, C0/2830): its head's `LDA #80 / STA $01EB` and its
    // momentum controller (held881E). The head C0/0097-00A4 ran once, on the iteration that entered the loop.
    // menu_shell_timing.md.
    fm->held881E = fm->fieldResume || (fm->fieldEntry && MENU_VIA_C8());
    if (fm->fieldHeld) fm->mlBody = 0;
    if (fm->fieldHeldPre) fm->mlHead = 0;

    // ---- The defeat sequence, C0/02A0 (disasm/notes/battle_gameover_reboot.md) ----
    // (a) C0/02A0-02AD spins on any button edge ($00F6 / $00F0; not the d-pad), one game frame a pass (JSR C0/00EB); (b)
    // C0/02AF-02C1 steps the brightness $19 down a frame at a time, the controller still running; (c) C0/02C3-02CA:
    // C0/0B4E, `LDX #$06FF / TXS / BRL ->000E`, the cold init. It runs after the pad latch: (a) reads the bytes this
    // frame's NMI wrote.
    if (fm->gameOver) {
      uint8_t* gw = CtWramSys(fieldWram());
      if (fm->goPhase == 0) { fm->goPhase = 1; fm->goBri = fm->fadeBri; }        // armed the frame the battle resolved
      if (fm->goPhase == 1 && gw && (gw[0x00F6] | gw[0x00F0])) fm->goPhase = 2;   // (a) 02A0-02A8
      if (fm->goPhase == 2) {
        if (fm->goBri > 0) { fm->goBri--; fm->fadeBri = fm->goBri; if (gw) gw[0x0119] = (uint8_t)fm->goBri; }   // (b) 02B5 DEC $19
        else {                                                  // (b) 02B1 BEQ ->02C3
          printf("battle: GAME OVER -- screen faded (C0/02A0 (a)+(b)), C0/02C3 quiesce, BRL ->000E\n");
          fm->coldResetReq = 1; fm->coldResetWhy = "C0/02CA BRL ->000E";
        }
      }
    }

    fm->tbTable = 0; fm->tbIndex = 0;
    fm->tbActive = fm->f.vm ? CtSceneTextbox(fm->f.vm, &fm->tbTable, &fm->tbIndex) : 0;
    // A dismissed box still parks the VM for its close ramp (CtSceneAdvance), but it is closing from the
    // press frame (the ROM's C0/2032 ramp runs while $0129 = 0x0D). Treat it as inactive here so the 1->0
    // edge arms the window's close on that frame; the script resumes 12 frames later, as in the ROM.
    if (fm->tbActive && CtSceneTextboxUnparking(fm->f.vm)) fm->tbActive = 0;
    // The treasure box uses the same window. It is not an event box (no script runs; the ROM's is C0/1F87 +
    // C2/0003, its own machine), so the host owns its string and its dismiss; the window bitmap, position,
    // reveal and ramps are the field textbox's. An event box takes precedence: the ROM's probe cannot run
    // while $0129 is set, so the two are never up together.
    fm->chestBox = 0;
    if (g_chestMsgLen > 0 && g_chestUp && fm->f.vm) {              // the machine ran the close ramp to its end
      const uint8_t* c7 = CtSceneMem7E(fm->f.vm);                  // (204D STZ $29): the host's message goes with it
      if (c7 && c7[0x0129] == 0) { g_chestMsgLen = 0; g_chestUp = 0; }
    }
    if (!fm->tbActive && g_chestMsgLen > 0) {
      fm->chestBox = 1; fm->tbActive = 1; fm->tbTable = -1; fm->tbIndex = -1000 - g_chestMsgSeq;   // != any real (table,index)
    }

    fm->isChoice = (fm->tbActive && !fm->chestBox) ? CtSceneTextboxChoice(fm->f.vm) : 0;
    // a newly-opened box: fetch its string + lay it out, reset the typewriter, position the
    // window per the opening opcode (0xC1/C3 top, 0xC2/C4 bottom, 0xBB/C0 auto by the
    // player's screen half)
    fieldTextboxOpenFrame(fm);   // a newly opened box: its string, layout and window position.

    // The reboot both of this frame's exits end in: C2/8320 (the menu shell) and $7E:303B (a $C3 sequence)
    // both finish `LDX #06FF / TXS / JML $C0:0000`, and C0/0000 -> C0/005D -> C0/0066 reads $0100.
    fm->rebootReq = 0; fm->rebootLoaded = -1;
    fm->stageExit = 0;                     // this frame's reboot is a $C3 stage's / a gate warp's exit (the play clock)
    // ---- The load / new-game shell, menu mode 0 (disasm/notes/boot_loader.md) ----
    // Scene 0's `C8 41` opens menu mode 0 (C0/0CF8 -> C0/0D00); C2/8000's prologue runs the load list (screen $0E) or,
    // on a blank cart, the new-game wipe C2/956E and the reboot C2/832F. What reaches here is the shell's exit,
    // C2/832F's `JML $C0:0000` (ldrRebootPend); the loader request is never cleared, so the VM stays parked until the
    // transition frees the scene.
    fm->ldrArg = fm->f.vm ? CtSceneLoader(fm->f.vm) : -1;
    fieldLoaderFrame(fm);   // the loader's C8 arm (reboot / load).

    // ---- The $C3 special sequences (event op 0xFF, operand < $90; disasm/notes/sequence_table.md) ----
    // C0/3FBB fades to black, C0/3FD6 resets the stack, C0/3FE0 `JML $C3:0000`: $C3:0038 stores the operand at $0384,
    // the overlay runs at $7E:3000 and dispatches `$0384 & 1F` ($7E:3043); every sequence ends with $7E:303B's `JML
    // $C0:0000`.
    // ---- op 0xFF operand $80-$8F: the gate warp (bank $FD; disasm/notes/gate_warp_fd_family.md) ----
    // 3FE8/3FF0/3FF8/3FFC JML into FD/DA00 / DA5F / DABE / DB1D: FD/DB97's setup, the loop on counter $1B, FD/EAC8,
    // FD/EAB7, `JML $C0:0000`. Native in src/seq_gwarp.c; CT_GWARP_FLOWONLY=1 keeps the flow-only machine here.
    // ---- The DF/E1 reboot (event op 0xDF = C0/3B98, 0xE1 = C0/3B4B; disasm/notes/oracle_rdnmi_rule.md) ----
    // The op staged $0112/$0114/$0116 and spun on `LDA $4210 / BPL`; under the rule $0100 is stored one frame after the
    // visit: this block, at the head of the next iteration. Then C0/0B4E, $0105..$0109, $0100..$0104 and the reboot.
    if (fm->f.vm && CtSceneReboot(fm->f.vm) && !fm->rebootReq) {
      uint8_t* w = CtWramSys(fieldWram());
      w[0x0105] = w[0x0100]; w[0x0106] = w[0x0101];       // 3B79 LDX $00 / 3B7B STX $05
      w[0x0107] = w[0x0102]; w[0x0108] = w[0x0103];       // 3B7D LDX $02 / 3B7F STX $07
      w[0x0109] = w[0x0104];                              // 3B81 LDA $04 / 3B83 STA $09
      w[0x0100] = w[0x0112]; w[0x0101] = w[0x0113];       // 3B85 LDX $12 / 3B87 STX $00
      w[0x0102] = w[0x0114]; w[0x0103] = w[0x0115];       // 3B89 LDX $14 / 3B8B STX $02
      w[0x0104] = w[0x0116];                              // 3B8D LDA $16 / 3B8F STA $04
      CtSceneRebootDone(fm->f.vm); fm->rebootReq = 1; g_dfRebootLoad = 1;   // (its load's posts lead by REBOOT_SPC_LEAD)
      printf("reboot: op 0xDF/0xE1 at the vblank -> $0100=%03X, $0105=%03X\n",
             w[0x0100] | (w[0x0101] << 8), w[0x0105] | (w[0x0106] << 8));
    }
    // op FF 96 (C0/4181) spins on the same flag, then `JSR C0/0B4E / LDX #06FF / TXS / JML FD/C000`: the reset entry,
    // the path CF/E702's `JML C0:FF00` takes too. Its spin ends at this vblank as the DF/E1 one does (the rule's poll),
    // and the cold init below runs in this frame.
    if (fm->f.vm && CtSceneColdReset(fm->f.vm) && !fm->rebootReq && !fm->coldResetReq) {
      CtSceneRebootDone(fm->f.vm);
      fm->coldResetReq = 1; fm->coldResetWhy = "C0/4181 op FF 96 JML FD:C000";
    }
    // ---- op 0xFF < $90's own fade, ahead of either target (C0/3FBB-3FD1; disasm/notes/attract_leg_clock.md sec. 6).
    // The loop runs at the head of each frame: `3FC1 DEC $19 / JSR C0/881E / JSL FD/FFF7 / JSR C0/EC60`, `3FCD LDA $19 /
    // CMP #01 / BPL ->3FC1` (no script, drain or camera). The frame whose head finds $19 = 0 is the jump's own (3FD3
    // `JSR C0/0B4E`); the target opens on the frame after it.
    fm->ffGo = 1;
    { int ffOp = fm->f.vm && !fm->rebootReq && ((CtSceneSequence(fm->f.vm) >= 0 && !fm->seqOpen) || (CtSceneGateWarp(fm->f.vm) >= 0 && fm->gwPhase <= 1));
      if (!ffOp) fm->ffPro = 0;
      else {
        if (!fm->ffPro) fm->ffPro = CtSceneFfFading(fm->f.vm) ? 1 : 3;   // first sight: 3 = it jumped inside its own frame
        if (fm->ffPro == 1) {
          uint8_t* fw = CtWramSys(fieldWram());
          int b = fw ? fw[0x0119] : 0;
          if (b >= 1 && b < 0x80) {                          // 3FCD BPL taken -> 3FC1
            fw[0x0119] = (uint8_t)(b - 1); CtSceneSyncBright(fm->f.vm);   // DEC $19
            fieldColourRecords(fw);                          // JSL FD/FFF7 (FD/E39C)
            fm->fadeBri = b - 1;
          } else { fm->ffPro = 2; fm->fadeBri = 0; }                 // 3FD3: the jump's frame (C0/0B4E, black)
          fm->fade = 0; fm->ffGo = 0;
          // ...and the $FD warp's first frame: C0/3FD3 `JSR C0/0B4E`, `LDX #06FF / TXS`, C0/3FE8.. `JML $FD:FFF1` and
          // FD/DB97's setup all run in the frame whose head found `$19` at 0 -- the warp's program opens on the jump's
          // frame, not on the one after. MEASURED, the rule's cartridge: playthrough legs 105 (f1333) and 37 (f3106).
          if (fm->ffPro == 2 && CtSceneGateWarp(fm->f.vm) >= 0) fm->ffGo = 1;
        } else if (fm->ffPro == 2) fm->ffPro = 3;                    // the frame after the jump: the target starts
      }
    }
    fm->gwId = fm->f.vm ? CtSceneGateWarp(fm->f.vm) : -1;
    if (fm->gwId >= 0 && !fm->gwPhase) {
      uint8_t* gw0 = CtWramSys(fieldWram());
      fm->gwOp = fm->gwId; fm->gwPhase = 1; fm->gwCtr = 0;
      fm->gwLoop = (fm->gwId == 0x81) ? 0x00FF : (fm->gwId == 0x82) ? 0x009F : 0x02FF;
      printf("gatewarp: op-0xFF %02X -> FD/%s, $0119=%02X + %d setup + %d loop, then reboot into loc %03X\n",
             fm->gwOp, fm->gwId == 0x80 ? "DA00" : fm->gwId == 0x81 ? "DA5F" : fm->gwId == 0x82 ? "DABE" : "DB1D",
             gw0 ? gw0[0x0119] : 0, fm->GW_SETUP, fm->gwLoop,
             gw0 ? (gw0[0x0100] | (gw0[0x0101] << 8)) : -1);
    }
    if (fm->gwPhase && !fm->rebootReq) {
      fieldGateWarpFrame(fm);   // the gate warp's frame (moved out of main() unchanged, D8)
    }
    fm->seqId = fm->f.vm ? CtSceneSequence(fm->f.vm) : -1;
    if (fm->seqId >= 0 && !fm->rebootReq && (fm->seqOpen || fm->ffGo)) fieldSequenceFrame(fm);   // (not before the op's own fade is over: ffPro) (D8)
    // ---- The shared reboot: C0/0000 -> C0/005D -> C0/0066 `LDX $0100`. The location word, its arrival tile
    // $0102/$0103 and arrival bits $0104 (record 3 of a save covers $0100..$010F) are where the game resumes.
    // The port expresses it with the at-black transition machinery, which lands there through the same loader.
    // (FIELD_REBOOT_PEND: the reboot's at-black pend from $0100-$0104, here and in a native stage's end frame, below)
#define FIELD_REBOOT_PEND(w) do { \
      /* The reboot is at forced blank and does not ramp: C2/832F (the menu shell's last step before */ \
      /* `JML $C0:0000`) is `LDA #80 / STA $2100`, and C0/005D's first call (C0/0B4E) writes INIDISP */ \
      /* $80 again, so nothing is on screen until the destination fades itself in. */ \
      fm->fadeBri = 0; \
      int rl = w[0x0100] | (w[0x0101] << 8), rtx = w[0x0102], rty = w[0x0103], rb = w[0x0104]; \
      if (fm->rebootLoaded >= 0) { fm->newGame = 0; fm->ngIntroDone = 1; } /* a loaded game is not */ \
      else if (fm->ldrDone)      { fm->newGame = 1; } /* the new-game cinematic; a wiped one is */ \
      if (rl >= 0x1F0) { /* C0/006B `CPX #01F0 / BMI` -> the overworld */ \
        fm->haveWorld = worldInit(&fm->assets, &fm->wd, rl - 0x1F0); \
        if (fm->haveWorld) { fm->pendKind = 2; fm->pendWX = rtx * 8; fm->pendWY = rty * 8; fm->ngIntro = 0; \
                         memcpy(fm->flagsBuf, w + 0x10000, 0x200); fm->haveFlagsBuf = 1; fm->fade = 1; } \
      } else { /* a field location: C0/42B8's arrival rule */ \
        fm->pendKind = 1; fm->pendDest = rl; \
        fm->pendX = (rtx * 256 + ((rb & 0x04) ? 0x00 : 0x80)) / 16.0; \
        fm->pendY = (rty * 256 + ((rb & 0x08) ? 0x7F : 0xFF)) / 16.0; \
        fm->pendTileX = rtx; fm->pendTileY = rty; \
        fm->pendFac = rb & 3; \
        fm->pendHasFlags = 1; memcpy(fm->pendFlags, w + 0x10000, 0x200); \
        fm->fade = 1; \
      } \
      printf("reboot: JML C0:0000 -> loc %03X tile(%d,%d) bits%02X%s\n", rl, rtx, rty, rb, \
             fm->rebootLoaded >= 0 ? " [from a save]" : ""); \
    } while (0)
    if (fm->rebootReq) {
      uint8_t* w = CtWramSys(fieldWram());
      FIELD_REBOOT_PEND(w);
    }

    // ---- The naming screen is the shell's: op 0xC8 $C0-$FF opens screen $0D through C0/0CC7, like the shop (the menu
    // block). CT_NAMEAS under --selftest is a test-harness bypass: it commits the name at the park and steps over the
    // screen with the RAM it would have left; nothing is drawn and no time passes (tools/naming_cmp.py grades the
    // screen).
    fm->nameId = -1; fm->atbGate = 0;                      // (the field's own gates: the screen never shares their frame)
    { int nameIdRaw = fm->f.vm ? CtSceneNaming(fm->f.vm) : -1;
      if (nameIdRaw >= 0 && fm->selftest && dbg.nameAs && *dbg.nameAs) {
        uint8_t* n7 = CtSceneMem7E(fm->f.vm);
        int id = nameIdRaw & 0x3F;
        n7[0x299F] |= (uint8_t)id;                       // C2/E1ED
        if (!n7[0x299F]) {                               // C2/E24C with the row CT_ATBSEL names
          int row = (dbg.atbSel && *dbg.atbSel && atoi(dbg.atbSel)) ? 1 : 0;
          CtSceneSetAtbMode(fm->f.vm, row == 0);
          printf("atbselcfg: row=%d 2990=%02X bit6=%s\n", row, n7[0x2990], (n7[0x2990] & 0x40) ? "SET" : "CLEAR");
          n7[0x299F] = 0x7F;                             // C2/E534 (the prompt's $0D13)
        } else n7[0x299F] = 0x1D;
        const char* forced = dbg.nameAs;
        char nm[6]; int e = 0;
        for (int i = 0; forced[i] && i < 5; i++) nm[e++] = forced[i];
        while (e > 0 && nm[e - 1] == ' ') e--;
        nm[e] = 0;
        if (e > 0) { CtSetName(id, nm); battleHudSeedName7E(n7, id, nm); }
        CtSceneNameDone(fm->f.vm);
      } }
    fm->tbPageEnd = (fm->tbPage + 1 < fm->tbN) ? fm->tbPageStart[fm->tbPage + 1] : fm->tbStrLen;
    fm->tbPageLen = (fm->tbStr) ? pageChars(fm->tbStr, fm->tbPageStart[fm->tbPage], fm->tbPageEnd) : 0;
    // the line window: last visible line (stops at hard breaks), reveal limit, more-text flag
    fm->tbLast = fm->tbLine;
    if (!fm->isChoice) for (int k = fm->tbLine + 1; k <= fm->tbLine + TB_LINES - 1 && k < fm->tbNL && !fm->tbLB[k]; k++) fm->tbLast = k;
    fm->tbWinEnd = (fm->tbLast + 1 < fm->tbNL) ? fm->tbLS[fm->tbLast + 1] : fm->tbStrLen;
    fm->tbLimit = (fm->tbStr) ? pageChars(fm->tbStr, fm->tbLS[fm->tbLine], fm->tbWinEnd) : 0;
    fm->tbMore = (fm->tbLast + 1 < fm->tbNL);
    if (fm->isChoice) { fm->tbLimit = fm->tbPageLen; fm->tbMore = (fm->tbPage + 1 < fm->tbN); }

    // options on the current page: the decision op's operand2 gives the option-line range ($64..$65) on the
    // last (\f) page. The prompt's continuation lines and the option lines are both indented with spaces, so
    // indentation cannot tell them apart; use operand2, and only on the option page (the last page).
    fm->optFirst = -1; fm->optLast = -1; fm->nopt = 0;
    if (fm->isChoice && fm->f.vm && fm->tbPage == fm->tbN - 1 && CtSceneTextboxOptLines(fm->f.vm, &fm->optFirst, &fm->optLast))
      fm->nopt = fm->optLast - fm->optFirst + 1;
    // The decision cursor is the ROM's $0163, moved by C0/1ADF (CtSceneDecisionInput) in C0/1927's slot
    // (`LDA $62 / BEQ ->192E / JSR C0/1ADF / RTS`). While $0162 != 0 that arm is the input frame: the
    // ordinary handler bails on the same byte (C0/1934), so the A press is never the box's $0134 latch and
    // the d-pad never reaches the player. choiceSel is a view of $0163 for the renderer (below).
    fm->dbx = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;   // ($0162 is read before `bx` exists below)
    fm->decSt = fm->dbx ? fm->dbx[0x0162] : 0;
    // ---- C0/0C76, the main loop's request consumer (C0/00A4): its door and chest arms. It runs at the head of an
    // iteration, before C0/881E (whose commit raises the door request, C0/9D35) and C0/1AAC (the chest request,
    // C0/1E4C), so a request is consumed by the next iteration. Guards: `0C8A LDA $17 / BNE / RTS`, `0C8F BPL ->0CC7`
    // (bit 7 the exit arm, bit 6 the shop's fade). Not run while C0/1770 holds the loop (mlHead), except on the ENTER
    // frame. field_doors_occluders_decisionbox.md.
    if (fm->f.vm) CtSceneHeadLatch(fm->f.vm);                // the same head's $0117 for the tick's exit drain (C0/0C8A)
    g_fieldExitDue = fm->f.vm && fm->mlHead && CtSceneExitDrainDue(fm->f.vm);   // C0/0C8A commits this frame: the loop is left at C0/00A4, before C0/881E
    fm->c0d3eDirty = 0;
    fieldDoorFrame(fm);   // the door machine C0/0D3E ($0117 bit 4 / $015B).
    // ---- The A press is the box's only in its wait state ($0129 == 7 / $0134 == $FFFF) ----
    // disasm/notes/field_textbox_a_press.md. C0/1AAC (C0/00AA, before the box machine C0/1F87 at 00AD) has one box gate:
    // 1AB4 `LDX $34 / BEQ ->1AC1`, 1AB8 `CPX #FFFF / BNE ->1AC1`, 1ABD `INX / STX $34 / RTS` (the press spent). $0134's
    // only reader is state 7 (C0/20A5); state 6, the typewriter, ignores the buttons.
    fm->bx = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
    fm->tbWaiting = fm->tbActive && fm->bx && fm->bx[0x0129] == 7 && fm->bx[0x0134] == 0xFF && fm->bx[0x0135] == 0xFF;
    // The machine turned the page itself (C0/20A5 `LDX $34 / BEQ ->2058` with no press): a self-turning page code
    // (0x09/0x0A) left $0134 at 0 (tbMachineTick). The window follows the machine into its page ramp (8..C) as
    // it does a pressed page below; a pressed page sets tbPageFollowed itself, so it is not moved twice.
    if (fm->tbActive && !fm->isChoice && fm->bx) {
      int st = fm->bx[0x0129];
      if (st >= 8 && st <= 0x0C) {
        if (!fm->tbPageFollowed && fm->tbMore) { fm->tbLine = fm->tbLast + 1; fm->tbReveal = 0; fm->tbLineStepDue = 0; fm->tbBreakAt = -1; fm->tbBufPos = -1; fm->tbBufN = 0; }
        fm->tbPageFollowed = 1;
      } else fm->tbPageFollowed = 0;
    }
    // talk: pick (options) / advance (turn the page) / dismiss
    if (fm->talkPressed && dbg.actDbg)
      fprintf(stderr, "[act f%d] A pressed: vm=%d tb=%d nopt=%d choice=%d name=%d atb=%d over=%d | waiting=%d anim=%d reveal=%d limit=%d strlen=%d more=%d tbl=%d idx=%d ctl=%02X lock=%02X tbObj=%d\n",
              fm->frameNo, fm->f.vm ? 1 : 0, fm->tbActive, fm->nopt, fm->isChoice, fm->nameId, fm->atbGate, fm->gameOver, fm->tbWaiting, fm->tbAnim, fm->tbReveal, fm->tbLimit, fm->tbStrLen, fm->tbMore, fm->tbTable, fm->tbIndex, fm->bx ? fm->bx[0x011F] : -1, fm->bx ? fm->bx[0x0162] : -1, fm->f.vm ? CtSceneTextboxObj(fm->f.vm) : -1);
    fieldTalkFrame(fm);   // the A press's talk scan (C0/1AAC).
    // C0/1916's slot (`LDA $00F6 / BIT #01 / BEQ ->1923 / JSR C0/1985`): the config-remapped Y press moves an open window
    // to the other side (1989 `EOR #03 / STA $26`). The no-window arm 198E (the exchange screen) is not ported here.
    // C0/1927's slot follows (`LDA $62 / BEQ ->192E / JSR C0/1ADF`): the decision's cursor arm, every frame while $0162
    // != 0; it runs after the press block (its 1B0C leg spends $0134). field_textbox_y_flip.md.
    if (fm->f.vm && fm->nameId < 0 && !fm->atbGate && !fm->gameOver && fm->mlHead) {
      uint8_t* yx = CtSceneMem7E(fm->f.vm);
      if ((yx[0x00F6] & 0x01) && yx[0x0126]) yx[0x0126] ^= 0x03;
    }
    if (fm->f.vm && fm->decSt && fm->nameId < 0 && !fm->atbGate && !fm->gameOver && fm->mlHead)
      CtSceneDecisionInput(fm->f.vm, fm->talkPressed, fm->upPressed, fm->downPressed);
    // choiceSel is a view of the ROM's cursor line $0163 ($0164 = the first option line), for the
    // renderer, which wants a 0-based option index.
    if (fm->decSt && fm->f.vm) { const uint8_t* dz = CtSceneMem7E(fm->f.vm);
                         int ln = dz[0x0163], first = dz[0x0164];
                         if (ln != 4 && !(ln & 0x80) && ln >= first) fm->choiceSel = ln - first; }
    if (fm->selftest && fm->doSelect && !fm->didSelect && fm->tbActive && fm->nopt > 0 && fm->bx && fm->bx[0x0129] == 7) { CtSceneChoose(fm->f.vm, fm->choiceSel); fm->didSelect = 1; }  // headless pick (once), on the wait state
    // recompute the reveal limit (page/line may have changed above)
    fm->tbPageEnd = (fm->tbPage + 1 < fm->tbN) ? fm->tbPageStart[fm->tbPage + 1] : fm->tbStrLen;
    fm->tbPageLen = (fm->tbStr) ? pageChars(fm->tbStr, fm->tbPageStart[fm->tbPage], fm->tbPageEnd) : 0;
    fm->tbLast = fm->tbLine;
    if (!fm->isChoice) for (int k = fm->tbLine + 1; k <= fm->tbLine + TB_LINES - 1 && k < fm->tbNL && !fm->tbLB[k]; k++) fm->tbLast = k;
    fm->tbWinEnd = (fm->tbLast + 1 < fm->tbNL) ? fm->tbLS[fm->tbLast + 1] : fm->tbStrLen;
    fm->tbLimit = (fm->tbStr) ? (fm->isChoice ? fm->tbPageLen : pageChars(fm->tbStr, fm->tbLS[fm->tbLine], fm->tbWinEnd)) : 0;
    fm->tbMore = fm->isChoice ? (fm->tbPage + 1 < fm->tbN) : (fm->tbLast + 1 < fm->tbNL);
    // The window ramp (C0/1FF8 open, C0/2032 close): the machine's own counter $0127 (tbMachineTick, ct_vm.c), four steps
    // a frame to 0x28. $0129 = 0D is the close in flight (set by the A press, C0/2085); C0/204D clears $0129/$0126 when
    // $0127 reaches 0. textbox.md.
    fm->tbAnim = fm->bx ? fm->bx[0x0127] : 40;
    fm->tbClose = fm->bx && fm->bx[0x0129] == 0x0D;
    fm->tbWasActive = fm->tbActive;
    // ...and whether the box that is closing was a decision box. `isChoice` is forced to 0 whenever
    // tbActive is 0, and tbActive drops the moment the close ramp starts, so without a latch the
    // renderer forgets one frame too early -- see the draw below.
    if (fm->tbActive) fm->tbWasChoice = fm->isChoice;
    else if (!fm->tbClose) fm->tbWasChoice = 0;
    if (dbg.tbTrace && fm->f.vm) {                       // CT_TBTRACE: the box machine's own bytes vs what we draw
      const uint8_t* tm = CtSceneMem7E(fm->f.vm);
      int rawTb = CtSceneTextbox(fm->f.vm, NULL, NULL);
      static int pAct = -1, pRaw = -1, p29 = -1, pAnim = -1, pVm = 0, pOn = 0;
      int c29 = tm ? tm[0x0129] : -1, c27 = tm ? tm[0x0127] : -1;
      if (rawTb && !pVm) g_tbBoxes++;                // the script opened a box (op 0xBB/0xC0-0xC4)
      if (fm->tbActive && !pOn) { g_tbWindows++;         // the host put a window on screen...
        if (pVm && rawTb) g_tbReopen++; }            // ...for a box already up = something the ROM cannot do
      pVm = rawTb; pOn = fm->tbActive;
      if (rawTb != pRaw || fm->tbActive != pAct || c29 != p29 || fm->tbAnim != pAnim) {
        printf("tbtrace: f%-4d vmTb=%d $0129=%02X $0127=%02X | tbActive=%d tbAnim=%d tbClose=%d\n",
               fm->frameNo, rawTb, c29, c27, fm->tbActive, fm->tbAnim, fm->tbClose);
        pAct = fm->tbActive; pRaw = rawTb; p29 = c29; pAnim = fm->tbAnim;
      }
    }
    // (the capture helpers act on the machine's wait state, state 7 -- the typewriter's count reaches its limit one
    //  iteration earlier, the end iteration being the one that leaves for 7)
    if (fm->selftest && fm->tbActive && fm->bx && fm->bx[0x0129] == 7 && fm->tbMore &&
        (fm->tbAdv < fm->targetPage || (dbg.tbAutoAdv && fm->frameNo % 24 == 23))) {   // auto-advance for capture (window-sized jumps)
      if (fm->isChoice) { fm->tbPage++; fm->tbReveal = 0; }
      else { fm->tbLine = fm->tbLast + 1; fm->tbReveal = 0; }
      fm->tbAdv++;
      if (fm->f.vm) { CtSceneTextboxPage(fm->f.vm); fm->tbLineStepDue = 0; fm->tbBreakAt = -1; fm->tbBufPos = -1; fm->tbBufN = 0; fm->tbPageFollowed = 1; }   // 2086
    }
    if (fm->selftest && dbg.tbAutoAdv && fm->tbActive && fm->f.vm && fm->bx && fm->bx[0x0129] == 7 && !fm->tbMore && fm->tbAnim >= 40 && fm->frameNo % 24 == 23) {
      uint8_t* ax = CtSceneMem7E(fm->f.vm); if (ax) { ax[0x0134] = 0; ax[0x0135] = 0; }   // the press latch, spent
      CtSceneAdvance(fm->f.vm);                         // capture aid: dismiss -> the script's next box
    }
    if (fm->tbPage >= fm->tbN) fm->tbPage = fm->tbN - 1; if (fm->tbPage < 0) fm->tbPage = 0;

    // movement (frozen while a textbox is up). Not frozen during a scene-transition fade: the field loop
    // keeps running while the screen fades (the door trigger C0/9CA1 only sets door side-state; it does not
    // lock the controller $0162/$0138), so the player keeps walking as it fades.
    fm->dx = 0; fm->dy = 0; fm->moved = 0; fm->prun = 0;   // prun = the latched Dash bit ($00F8 bit 1) this frame
    // Field movement gate (player controller C0/8833): the d-pad moves the lead iff $0162 == 0 && $011F != 0 (op 0xE3,
    // C0/3C05; CtSceneExplore mirrors it); a box alone does not lock the player. The controller runs inside the lead's
    // control loop, so a lead running its own event function ignores input. field_sprite_prio_and_player_gate.md.
    fm->leadBusy = fm->f.vm && CtSceneActorScripted(fm->f.vm, fm->pObj);
    fm->ctlLocked = fm->f.vm && (!CtSceneExplore(fm->f.vm) || fm->leadBusy);
    if (fm->f.vm) CtSceneLeadHostLive(fm->f.vm, !CtSceneExplore(fm->f.vm) || CtSceneMem7E(fm->f.vm)[0x0162] != 0);   // (the B0's 9E84, ct_vm.c)
    // Camera d-pad (C0/88EE): read on the camera flag (explore $011F, not a choice/naming box), not
    // leadBusy, so the camera pans during a knockdown while the lead's own event fn holds it; the lead's
    // movement below stays gated on !ctlLocked.
    fm->cdx = 0; fm->cdy = 0; fm->crun = 0;
    if (!fm->battlePhase && fm->f.vm && CtSceneExplore(fm->f.vm) && !fm->inLoadFade && !fm->fieldHeld &&                          // frozen in battle
        !(fm->tbActive && fm->isChoice) && fm->nameId < 0 && !fm->atbGate) {   // ...and while C0/2848 holds $011F at 0
      // The direction is the latched pad's high byte: C0/88EE `LDA $00F9 / AND #0F / ASL A / TAX / JSR ($8902,X)`, a
      // 16-entry table (1 right, 2 left, 4 down, 8 up, 5/6/9/A the diagonals). Every nibble that holds an opposed
      // pair (3, 7, B, C-F) points at C0/8924, an RTS: no step at all. fieldPadNmi wrote the byte this frame.
      static const int8_t k8902[16][2] = { {0,0}, {1,0}, {-1,0}, {0,0}, {0,1}, {1,1}, {-1,1}, {0,0},
                                           {0,-1}, {1,-1}, {-1,-1}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0} };
      { const uint8_t* pd = CtSceneMem7E(fm->f.vm); const int n = pd ? pd[0x00F9] & 0x0F : 0; fm->cdx = k8902[n][0]; fm->cdy = k8902[n][1]; }
      // The run is the Dash row of the button map: C0/8925 `LDA $00F8 / BIT #02`, the held byte C2/8545 decodes from $00F2
      // through the map (bit 1 = C2/8555's `AND $2996 / CMP $2996 / ROR`). fieldPadNmi wrote it this frame.
      // field_dash_run.md.
      { const uint8_t* pl = CtSceneMem7E(fm->f.vm); fm->crun = pl && (pl[0x00F8] & 0x02) != 0; }
    }
    // field_camera_unification.md G.1.2: the lead's start-of-frame foot and this frame's post-collision scroll request go
    // to the VM camera tick (CtSceneCameraInput) before CtSceneTick. The request flows even while the lead is
    // script-locked; the move stays gated on !ctlLocked.
    fm->camReqX = 0; fm->camReqY = 0; fm->leadStartX = (int)fm->px; fm->leadStartY = (int)fm->py;
    fm->doorFromX = fm->px; fm->doorFromY = fm->py;            // the step this frame, for the door test (C0/9C5C -> 9CA1, below)
    // CT_DRIVEDBG=1: why the player is (not) moving this frame: every term of the movement gate below,
    // plus the direction the driver asked for, so a refused drive can be told from an idle one.
    { static int dd = -1; if (dd < 0) { const char* e = getenv("CT_DRIVEDBG"); dd = (e && *e) ? 1 : 0; }
      static int lastGate = -1;
      if (dd) {
        int gate = !fm->battlePhase && !fm->ctlLocked && !(fm->tbActive && fm->isChoice) && fm->nameId < 0 && !fm->atbGate && !fm->gameOver;
        if (gate != lastGate || (fm->cdx || fm->cdy)) {
          lastGate = gate;
          fprintf(stderr, "drivedbg f%d gate=%d ask=(%d,%d) pObj=%d pos=(%.0f,%.0f) z=%d | battlePhase=%d "
                          "ctlLocked=%d explore=%d leadBusy=%d tb=%d choice=%d name=%d atb=%d over=%d "
                          "| coll shp=%d cw=%d ch=%d\n",
                  fm->frameNo, gate, fm->cdx, fm->cdy, fm->pObj, fm->px, fm->py, fm->pz, fm->battlePhase, fm->ctlLocked,
                  fm->f.vm ? CtSceneExplore(fm->f.vm) : -1, fm->leadBusy, fm->tbActive, fm->isChoice, fm->nameId, fm->atbGate, fm->gameOver,
                  fm->f.C.shp ? 1 : 0, fm->f.C.cw, fm->f.C.ch);   // shp=0 -> fieldPlayerCollide always returns 0
          // ...and which tile refused: the foot tile and the one being stepped into, with their raw shape/z
          // bytes (a wrong map, plane or z-test each look different here).
          if (fm->f.C.shp && (fm->cdx || fm->cdy)) {
            int ftx = (int)fm->px >> 4, fty = (int)fm->py >> 4;
            int ttx = ftx + (fm->cdx > 0 ? 1 : fm->cdx < 0 ? -1 : 0), tty = fty + (fm->cdy > 0 ? 1 : fm->cdy < 0 ? -1 : 0);
            #define DDT(tx, ty) (((tx) >= 0 && (ty) >= 0 && (tx) < fm->f.C.cw && (ty) < fm->f.C.ch) \
                                  ? fm->f.C.shp[(ty) * fm->f.C.cw + (tx)] : 0xFF)
            #define DDZ(tx, ty) (((tx) >= 0 && (ty) >= 0 && (tx) < fm->f.C.cw && (ty) < fm->f.C.ch) \
                                  ? fm->f.C.zb[(ty) * fm->f.C.cw + (tx)] : 0xFF)
            fprintf(stderr, "drivedbg      foot(%d,%d) shp=%02X zb=%02X -> step(%d,%d) shp=%02X zb=%02X"
                            " mv=%02X walkable=%d\n",
                    ftx, fty, DDT(ftx, fty), DDZ(ftx, fty), ttx, tty, DDT(ttx, tty), DDZ(ttx, tty),
                    fm->f.C.mv ? DDT(ttx, tty) : 0xFF, fieldTileWalkable(&fm->f.C, ttx, tty, fm->pz));
            #undef DDT
            #undef DDZ
          }
        }
      } }
    // The party ring's input (party_follower_ring.md): C0/9E3F pushes the lead's velocity $1D32/$1D33 and C0/A26B tests
    // them. Only C0/881E writes them, so a frame without it shows zero -- except while a script's `JSL C7/0004` parks the
    // loop (CtSceneMainLoopParked), where the bytes keep what C0/881E last wrote.
    if (fm->f.vm && !CtSceneMainLoopParked(fm->f.vm)) { uint8_t* lw0 = CtSceneMem7E(fm->f.vm); lw0[0x1D32] = lw0[0x1D33] = 0; }
    fieldMoveFrame(fm);   // the player's movement chain (C0/881E's mover and its frozen / explore arms).
    // The touch latch `$01EB`: C0/881E's head writes 80 on every iteration that runs it (C0/00A7), whether or not a scan
    // follows, so a frame of the main loop's body on which this host ran no scan leaves no hit; a frame that is not the
    // body's (the camera's align loop C0/1781, a transfer, a parked loop) leaves the latch as it stood (ct_vm.c, the
    // lead's op 0xB0).
    if (fm->f.vm && (fm->mlBody || fm->held881E) && g_touchLatchSeq == fm->touchSeq0) CtSceneSetTouchHit(fm->f.vm, -1);
    if (fm->f.vm) CtSceneCameraInput(fm->f.vm, fm->camReqX, fm->camReqY, fm->leadStartX, fm->leadStartY, 1);   // hand the request + lead foot to the VM camera
    if (!fm->battlePhase && fm->f.vm && fm->ctlLocked && CtSceneActorCount(fm->f.vm) > 1) {   // the script drives Crono: follow
      int pl, sp, ax, ay, fa;                                 // PC1's position/facing while a
      CtSceneActor(fm->f.vm, fm->pObj, &pl, &sp, &ax, &ay, &fa);     // cutscene runs (get-out-of-bed)
      if (pl) {
        // (px, py) is the lead's word / 16 (fieldPlayerCollide's note on C0/8AB5), and a script can leave it mid-pixel
        // (loc 00C's wake-up vectors `92 80 38 / 92 40 4A` end on 39F8/08A6), so read the words, not CtSceneActor's pixel.
        const uint8_t* lw = CtSceneMem7E(fm->f.vm);
        fm->px = (lw[0x1800 + fm->pObj * 2] | (lw[0x1801 + fm->pObj * 2] << 8)) / 16.0;
        fm->py = (lw[0x1880 + fm->pObj * 2] | (lw[0x1881 + fm->pObj * 2] << 8)) / 16.0; fm->pfac = fa;
        // The plane is not re-derived here. A scripted move (op 0x96 -> C0/A810, op 0xD9's programs) never
        // writes $0155 (only the step commit C0/9D5A and the load, C0/0C4C / C0/9DFE, do), so the lead leaves a
        // cutscene on the plane it entered it with. disasm/notes/field_plane_0155.md.
        fm->pz = lw[0x0155] & 3;
      }
    }

    // Field idle-blink timer (C0/A1F7): the idle counter ($58) climbs while the player stands still; from 0x2FF on it
    // re-rolls at every 0x80-frame boundary (C0/A232 reads $FE00[$F8++]: < 8 arms the blink anim 0x21 at C0/A246, >= 8
    // stops it at C0/A211). Any input (or a cutscene/textbox/fade) resets it.
    fm->pRng = fm->pRng * 1103515245u + 12345u;
    if (fm->battlePhase || fm->ctlLocked || fm->tbActive || fm->dx || fm->dy || fm->nameId >= 0 || fm->atbGate || fm->fade) { fm->pIdleCtr = 0; fm->pBlink = 0; }  // battle interrupts the idle timer
    else {
      if (fm->pIdleCtr < 0x7FFF) fm->pIdleCtr++;
      if (fm->pIdleCtr >= 0x2FF && (fm->pIdleCtr & 0x7F) == 0x7F)      // a roll boundary -> re-roll the RNG
        fm->pBlink = (((fm->pRng >> 16) & 0xFF) < 8) ? 1 : 0;          // < 8 keep/arm blink, else stop it
    }

    // Doors: an exit stages its destination (a scene, or the overworld for a kind-0 exit). C0/9CA1's one guard is the
    // pending-transfer latch `LDA $0117 / BIT #80` (field_exit_scan_guard.md). The port tests the foot tile on a frame the
    // player's own step moved the lead (C0/8A6D reaches 9C5C only on an accepted step). Not ported: the test against the
    // step's destination cell rather than the foot's.
    { const uint8_t* w17 = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
    // A textbox does not block the door (C0/9CA1 tests only the latch). `battlePhase` stands in for "the field main loop
    // is not running", `ctlLocked` for "the player controller is not running" (C0/881E -> 8A6D -> 9C5C), and no $C3
    // stage: a stage runs instead of the field's main loop. field_exit_scan_guard.md.
    if (!fm->battlePhase && !fm->ctlLocked && fm->seqOpen <= 0 && !(w17 && (w17[0x0117] & 0x80)) && fm->mlBody && (fm->dx || fm->dy) && (fm->px != fm->doorFromX || fm->py != fm->doorFromY)) {
      // 9CAB-9CE3: the step's cell in the exit plane C0/A66B built ($7E:7080, indexed through the map's masks $1D1E/$1D1F),
      // bit 7 = no exit; the record ($E5, seven bytes) is taken when its x is the cell's x and its y within 3F (9CE5-9CF3),
      // or else its y is the cell's y (9CDB-9CE1). The compares are against the UNMASKED cell. field_exit_scan_guard.md.
      { uint8_t* s7x = CtWramSys(fieldWram()); long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
        int ftx = ((int)fm->px) >> 4, fty = ((int)fm->py) >> 4;         // the cell = the high bytes $1801/$1881 ($67 / $69)
        int msk = s7x ? (s7x[0x1D1E] | (s7x[0x1D1F] << 8)) : 0;
        int k = s7x ? s7x[0x7080 + ((((fty & 0xFF) << 8) | (ftx & 0xFF)) & msk & 0xFFFF)] : 0x80;   // 9CB7 LDA $7E7080,X
        if (!(k & 0x80) && rom && fm->scene >= 0 && fm->scene <= 511) {                                     // 9CBB BMI ->9D35
          const long BASE = 0x250000L;
          long rec = BASE + (FR(BASE + fm->scene * 2) | (FR(BASE + fm->scene * 2 + 1) << 8)) + (long)k * 7;
          int rx = FR(rec), ry = FR(rec + 1), take = 0;
          if (rx == (ftx & 0xFF)) {                                                                 // 9CD3 CMP $67
            int d = ry - (fty & 0xFF); if (d < 0) d = -d;                                           // 9CE5-9CF0
            take = d < 0x3F;                                                                        // 9CF1 CMP #3F / BCS
          } else take = (ry == (fty & 0xFF));                                                       // 9CDB CMP $69
          // An exit only stages: C0/9CF5-9D29 writes the destination into $0112/$0114/$0116 and raises the $0117 latch.
          // The drain commits at black and the one handler below (CtScenePollLocChange) reads $0100/$0102/$0104 and
          // decides field vs overworld for every trigger alike ($0100 >= 0x1F0, C0/0066 LDX $0100 / CPX #01F0).
          if (take) fieldStageExit(fm->scene, k);
        } }
    } }

    if (getenv("CT_LOCALDBG") && fm->f.vm) {                 // the intra-frame order probe: the script local
      // obj0 mirrors the lead tile into with `22 00 06 07`. The ROM reads $1801 before committing the
      // position (C0/00C4 VM, then C0/00D3 -> AAFD -> AB25), so this local trails the lead by one
      // frame. Compare against the oracle: build/ct.exe --monitor "7F020C:1,7E1802:2" --from
      // saves/battle_re/party3_field.state --input 40:N --frames N --writer --diff
      uint8_t* L = CtSceneMemLoc(fm->f.vm);
      int pl2, sp2, ax2, ay2, fa2, po2 = CtScenePlayerObj(fm->f.vm);
      CtSceneActor(fm->f.vm, po2, &pl2, &sp2, &ax2, &ay2, &fa2);
      fprintf(stderr, "[local] f%-4d $7F020C=%02X leadTile=%02X\n", fm->frameNo, L[0x0C], (ax2 >> 4) & 0xFF);
    }
    if (!fm->f.base) break;                                 // a door load failed -> stop safely
    // The play clock, C2/85AE: the pad latch C2/84D2's third routine, run by every NMI that reaches `JSL C2/8002` (the
    // field's C0/EC15, the world's C2/031B, the fight's CD/091A / CD/09C6). No tick at the head of C0/2848's entry frame
    // (C0/286C's C0/0B28, the NMI still off) nor of the reboot out of a $C3 stage or a gate warp (C0/0B4E); the warp's
    // opening frame and C0/260E's waits before entry 5's JML do tick. field_f8_cursor_play_clock.md.
    fm->e5Tick = fm->e5FieldWaits > 0 && fm->seqOpen > 0;
    if (fm->e5Tick) fm->e5TickFrame = fm->frameNo;
    if (fm->e5FieldWaits > 0 && --fm->e5FieldWaits == 0 && fm->f.vm) {         // the last wait over: C0/263D and the JML's C3/0038
      uint8_t* ew = CtSceneMem7E(fm->f.vm); ew[0x010F] = 0x80; ew[0x0384] = (uint8_t)fm->e5Seq; }
    if (!fm->battlePhase && fm->f.vm && fm->fade != 3 && !fm->coldResetHold && (fm->seqOpen <= 0 || fm->e5Tick) && (fm->gwPhase != 3 || fm->gwOpenF == fm->frameNo) && !fm->loadFadeEntry && !fm->stageExit)
      CtMenuClockTick(fm->gwPhase == 3 ? g_gwWram : CtSceneMem7E(fm->f.vm));   // (the warp's own image from its hand-off on)
    // The field's legs do not run on the overworld: the world owns $7E:0B30..$1B2F (its 64 object blocks), which holds
    // the field's $0E00..$0EFF draw list, so the VM tick below is gated rather than the world relocated. (worldInit writes
    // the blocks at worldEnterAt, one frame after the location flip.)
    if (fm->audio) CtAudioSetEngineMode(fm->audio, fm->battlePhase ? 1 : 0);   // the loader clock's per-frame background: field or battle NMI/HDMA
    // Under the rule (g_ruleAudio): the V-IRQ a field script's JSL meets (fieldSoundPost / fieldSoundPostVm) is the field's
    // C0/ECCC at line 211 (VTIME $D3, C0/0B44), re-armed by every field NMI (C0/EA70), whose H-blank wait is the beam's;
    // none while $010F bit 7 is set (C0/ECD5 `BMI ->ED0C`), in the world or in a fight. The battle's posts and the C2
    // program's never reach line 211 (oracle_logical_frames.md 7).
    { const uint8_t* irqW = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
      g_fieldIrqLine = (!fm->battlePhase && !fm->inWorld && irqW && !(irqW[0x010F] & 0x80)) ? 211 : -1; }
    // C0/2848's ramp calls C0/00BF every iteration but not on its entry frame (2848 `JSR C0/286C`, the draw
    // pipeline alone), so the new location's objects run their scripts and animate while it fades up; only the
    // main loop's own legs are missing (CtSceneSetLoadFadeIn).
    if (fm->f.vm) CtSceneSetLoadFadeIn(fm->f.vm, fm->inLoadFade);
    // ...and frozen while an op-0xFF sequence is parked and on the frame its reboot is taken. C0/3FD3-3FE0 is `JSR C0/0B4E
    // / LDX #06FF / TXS / JML $C3:0000`: the field main loop is left for good, and nothing of it (no script, no mover,
    // no pending change's drain) runs again until C0/0000 loads whatever $0100 says.
    fieldResumeRebuildRun(fm->f.vm);                       // a tail run at once: its WRAM half (fieldBattleResume)
    if (fm->battleReturnHold > 0) {                        // C0/000B + C0/0304 after a battle: the VM waits it out
      fm->battleReturnHold--;
      // (under the rule each of these frames is one of the chain's C0/00EB waits: CtSceneReturnWaitFrame, see the ack)
      // A segment whose sound post waits on the SPC (C0/0330's C0/595C, C7/0A5A's counted poll) holds the chain there: the
      // poll is inside the segment, before its C0/00EB, so no leg advances and no wait's work runs. battle_end.md.
      if (fieldRuleNmiOnHold() && fm->f.vm && fm->battleReturnWait >= 0) {
        if (fm->battleReturnStall > 0) {                     // in C7's poll: no C0/00EB ends this frame...
          if (--fm->battleReturnStall == 0) CtSceneReturnWaitFrame(fm->f.vm);   // ...but the poll's last, where the segment's wait is
        } else {
          fm->battleReturnWait++;
          int stall = fieldBattleResume(fm->f.vm, &fm->liveHost, fm->battleReturnWait);   // C0/0304's leg after this C0/00EB (fieldBattleResume)
          fm->fieldIrqPreFlip = !fieldRuleIfast() && fm->battleReturnWait <= 2;   // C0/0327's and C0/0340's segments: the IRQ first (see the ack)
          if (stall > 0) { fm->battleReturnStall = stall; fm->battleReturnHold += stall; }   // its wait comes after the poll
          else CtSceneReturnWaitFrame(fm->f.vm);
        }
        if (!fm->battleReturnHold) fm->battleReturnWait = -1;
      }
    }
    // ...and frozen through the defeat sequence C0/02A0: its passes are `JSR C0/00EB` (C0/881E, C0/00DE, the NMI wait) and
    // then C0/881E + FD/FFF7, with no C0/00BF, so no script, no mover, no drain: the fallen party lies where the fight left
    // it until the press and the fade (a parked op D8 does not complete).
    else if (!fm->battlePhase && !fm->inWorld && fm->f.vm && !fm->loadFadeEntry && fm->fade != 3 && !fm->coldResetHold && !fm->fieldHeld &&
        !fm->gameOver && CtSceneSequence(fm->f.vm) < 0 && !fm->rebootReq && fm->ffPro != 1 && fm->ffPro != 2) {   // (op 0xFF's own fade: the
      if (g_fieldAudio) CtAudioPorts(g_fieldAudio, NULL, g_ctApuOut);   // what a script's pointer read of $2140-3 finds
        CtSceneTick(fm->f.vm); g_vmTickedFrame = 1; }   // the event VM: frozen in battle and on the overworld      //  scheduler is inside its visit)
    else if (fm->gameOver && !fm->battlePhase && fm->f.vm) {      // ...what the defeat's passes DO run: C0/02A0's `JSR C0/00EB` (the camera,
      if (fm->goPhase == 2) CtSceneDefeatFadeFrame(fm->f.vm);  //   FD/C2C1, FD/E39C -- the room's colour animation goes on) and the fade's
      else CtSceneReturnWaitFrame(fm->f.vm);               //   C0/881E + FD/FFF7
    }
    // C0/EC60, the field frame's wait, opens with `LDA $0158 / INC A / AND #83FF / STA $0158`: $0158 counts the field's
    // frames (zeroed by C0/0C1A at a load and by the walk / run arms C0/A171 / A18C; read by the idle chain C0/A1FD). A
    // frame parked in a sound upload never reaches the wait; one inside entry 0C's C0/264F loops does (ctEntry0CFrame).
    if (fm->f.vm && !fm->battlePhase && !fm->inWorld && !fm->menuPhase && (!CtSceneMainLoopParked(fm->f.vm) || CtSceneEntry0CHold(fm->f.vm)) && fm->fade != 3) {   // (the load's NMI-off frames: no wait)
      uint8_t* iw = CtSceneMem7E(fm->f.vm);
      int c = ((iw[0x0158] | (iw[0x0159] << 8)) + 1) & 0x83FF;
      iw[0x0158] = (uint8_t)c; iw[0x0159] = (uint8_t)(c >> 8);
    }
    // The lead's step as C0/A810 took it. The host moved him above (C0/881E's step), but A810 integrates it only on the
    // ticket his op B0 armed this pass (C0/3044) -- not when he sat on another op (B2) or was not queued, nor when an
    // invoke later in the pass dropped it (C0/6199 `STZ $1A01,X`): the tick put his words back (ct_vm.c vmLeadStepAtA810),
    // and the host's copy follows them.
    if (fm->f.vm && !fm->battlePhase && CtSceneLeadStepDropped(fm->f.vm)) {
      const uint8_t* lw = CtSceneMem7E(fm->f.vm);
      fm->px = (lw[0x1800 + fm->pObj * 2] | (lw[0x1801 + fm->pObj * 2] << 8)) / 16.0;
      fm->py = (lw[0x1880 + fm->pObj * 2] | (lw[0x1881 + fm->pObj * 2] << 8)) / 16.0;
    }
    // The scripted lead is drawn where this frame's C0/A810 put him. The follow above read the VM before its tick (the
    // previous frame's commit), and the lead is drawn from px/py, while every other object's sprite is built after A810
    // in the same frame (C0/00D3 A810, C0/00D6 CA76). Re-read after the tick; the camera already had the start-of-frame
    // foot (leadStart).
    if (!fm->battlePhase && fm->f.vm && fm->ctlLocked && CtSceneActorCount(fm->f.vm) > 1) {
      int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, fm->pObj, &pl, &sp, &ax, &ay, &fa);
      if (pl) { const uint8_t* lw = CtSceneMem7E(fm->f.vm);       // the word / 16, as the follow above
                fm->px = (lw[0x1800 + fm->pObj * 2] | (lw[0x1801 + fm->pObj * 2] << 8)) / 16.0;
                fm->py = (lw[0x1880 + fm->pObj * 2] | (lw[0x1881 + fm->pObj * 2] << 8)) / 16.0; fm->pfac = fa; }
    }
    // The typewriter, C0/2126 (textbox.md): one iteration per frame in state 6 (C0/2018), the first on the frame the open
    // ramp (2045) or a page ramp (1FC5) completes. A break costs its own iteration (the next one's head, 215B, steps
    // $0131), and so does the end of a window (21C2-21D8 leave for state 7).
    if (fm->tbActive && fm->f.vm && fm->tbStr && fm->tbReveal <= fm->tbLimit && fm->mlBody) {
      fieldTextRevealFrame(fm);   // the text's reveal (moved out of main() unchanged, D8)
    }
    // C0/EB79, the field NMI's text upload: `LDA $36 / BEQ` skip, bit 7 (21D8's $81) -> STZ $36 first; C0/6ECB DMAs $400
    // bytes of the line buffer $7E:F000 to VRAM $5800 + $31 * $200. It is the NMI that ends this frame, so it runs here,
    // after the box machine and the typewriter. textbox.md.
    if (fm->f.vm) {                                       // (the NMI does it whatever the frame holds -- unless a style tilemap
      uint8_t* nb = CtSceneMem7E(fm->f.vm);               //  took it: `EAD1 LDA $46 / BNE` BRLs past EB79, CtFieldNmiTilemapArm)
      if (nb && nb[0x0136] && !CtFieldNmiTilemapArm(nb[0x0146])) {
        if (nb[0x0136] & 0x80) nb[0x0136] = 0;
        int k = nb[0x0131] & 3;
        fm->tbSlotPos[k] = fm->tbBufPos; fm->tbSlotN[k] = fm->tbBufN;
      }
    }
    // (needs CT_DUMPWRAM=<path> too: the flat 128 KB image, $7E then the whole of bank $7F. fopen(NULL) aborts the
    //  MSVC CRT with no output, so the path is required.)
    // probe: CT_DUMPLIST=<prefix> with CT_DUMPLIST_AT=<n,n,a-b,...> -- on each listed frame, the scene's 128 KB WRAM and the
    // field's VRAM image (<prefix>_f<n>.wram / .vram), in one run: tools/field_objdata_cmp.py reads them beside the oracle's
    // PEEK_SHOTS_SIDECARS dumps (the OAM mirror $0700-$091F and the OBJ tiles, frame by frame).
    if (fm->f.vm && getenv("CT_DUMPLIST") && getenv("CT_DUMPLIST_AT")) {
      static int dlN = -1; static int dlA[512], dlB[512];
      if (dlN < 0) { dlN = 0; const char* s = getenv("CT_DUMPLIST_AT");
        while (*s && dlN < 512) { char* e; long x = strtol(s, &e, 10), y = x; if (e == s) break;
          if (*e == '-') { const char* s2 = e + 1; y = strtol(s2, &e, 10); }
          dlA[dlN] = (int)x; dlB[dlN] = (int)y; dlN++; s = (*e == ',') ? e + 1 : e; if (!*e) break; } }
      for (int k = 0; k < dlN; k++)
        if (fm->frameNo >= dlA[k] && fm->frameNo <= dlB[k]) {
          char pth[600]; snprintf(pth, sizeof pth, "%s_f%d.wram", getenv("CT_DUMPLIST"), fm->frameNo);
          FILE* df = fopen(pth, "wb"); if (df) { fwrite(CtSceneMem7E(fm->f.vm), 1, 0x20000, df); fclose(df); }
          snprintf(pth, sizeof pth, "%s_f%d.vram", getenv("CT_DUMPLIST"), fm->frameNo);
          df = fopen(pth, "wb"); if (df) { fwrite(g_fieldVram, 2, 0x8000, df); fclose(df); }
          break;
        } }
    // probe: CT_DUMPVRAM=<path> with CT_DUMPWRAM_AT -- the field's VRAM image (64 KB, word-ordered as the PPU's) that frame
    if (getenv("CT_DUMPVRAM") && getenv("CT_DUMPWRAM_AT") && fm->frameNo == fieldDumpAt(fm->frameNo)) {
      FILE* vf = fopen(getenv("CT_DUMPVRAM"), "wb"); if (vf) { fwrite(g_fieldVram, 2, 0x8000, vf); fclose(vf); } }
    if (fm->f.vm && getenv("CT_DUMPWRAM") && getenv("CT_DUMPWRAM_AT") && fm->frameNo==fieldDumpAt(fm->frameNo)) {  // probe: dump 128KB WRAM at frame N
      FILE* wf=fopen(getenv("CT_DUMPWRAM"),"wb"); if(wf){
        fwrite(CtSceneMem7E(fm->f.vm),1,0x20000,wf); fclose(wf);
        fprintf(stderr,"[dumpwram@f%d scene %d] wrote\n",fm->frameNo,fm->scene); }
      { char xp[600]; snprintf(xp, sizeof xp, "%s.fxobj", getenv("CT_DUMPWRAM"));   // the battle's effect OBJ sheets
        FILE* xf = fopen(xp, "wb"); if (xf) { fwrite(fm->liveHost.fxObjChr, 1, sizeof fm->liveHost.fxObjChr, xf); fclose(xf); } } }
    if (fm->f.vm && getenv("CT_DUMPOBJROW") && getenv("CT_DUMPOBJROW_AT") && fm->frameNo == atoi(getenv("CT_DUMPOBJROW_AT")))
      fieldDumpObjRow(fm->f.vm, atoi(getenv("CT_DUMPOBJROW")), fm->frameNo);
    // (the party trail, CtSceneUpdateFollowers, runs inside CtSceneTick, in the runner's slot where the ROM's
    //  op 0xB0 runs it; the song-upload / copy freezes gate it there as they gate the runner)
    fieldTransferConsumer(fm);   // the $0117 transfer consumer (C0/1770-18D6).
    // The cold init (C0/000E) a running game jumped into this frame -- see the demo battle's CF/E702 and the defeat's
    // C0/02CA above. Here, below both, so each reaches it in the frame it jumps.
    if (g_padSoftReset) {                              // C2/851B, from this frame's pad latch (fieldPadNmi)
      g_padSoftReset = 0;
      // (no latch while the NMI is off: the reset's own C0/000E and a location's load, to the load's last frame)
      if (!fm->coldResetReq && !fm->coldResetHold && fm->fade != 3 && !fm->loadAtTop) {
        // (in a fight the battle NMI's latch, CD/091A -> C2/84D2, jumps out of the module as CF/E702 does)
        fm->battlePhase = 0; fm->coldResetReq = 1; fm->coldResetWhy = "C2/851B L+R+Select+Start JML C0:FF00";
      }
    }
    fieldColdResetFrame(fm);   // the cold reset (C0/000E).
    if (fm->battleTest && fm->f.vm) {                            // --battletest: verify the pinned oracle bytes once the
      uint8_t* s = CtSceneMem7E(fm->f.vm);                   // post-battle script persisted the Silver Points
      uint8_t* g = CtSceneMemGlb(fm->f.vm);
      int locW = s[0x100] | (s[0x101] << 8);             // enemy-agnostic scenario dispatch: which staged fight
                                                          //   is this WRAM seed? (6=GATO, 19=FOREST/3x Hetake)
      int ackedBack = !(s[0x117] & 0x01) && (s[0x118] & 0x01);   // C0/18B9 ack: battle handed control back
                                                                   // to the field (bit0 cleared/set resp.)
      int btDone = (fm->btBattleFrame && g[0x52] == 0x0F)            // GATO: Silver Points persisted
                 || (fm->btBattleFrame && locW == 19 && ackedBack);  //   (this branch never affects the GATO path)
                                                                   // FOREST: this wild ambush has no reward-persist op
                                                                   // (the glb $7F page is unchanged after it, unlike
                                                                   // GATO's op-0x5B/0x58 Silver Points write), so the
                                                                   // check pins the clean ack instead.
      if (btDone || fm->frameNo >= fm->selftestFrames - 1) {
        fieldBattleTestEnd(fm, s, g, locW, ackedBack);   // the --battletest end (moved out of main() unchanged, D8; s / g / locW / ackedBack by value: never assigned there)
      }
    }
    // Reachable at black as well as when idle: a deferred change commits when the screen reaches 0. Not while an op-0xC8
    // menu request or an op-0xFF sequence is parked: both leave the field main loop (C0/0CEA before `JSL $C2:8000`,
    // C0/3FD3-3FE0 before `JML $C3:0000`), so the drain never runs again and the C0/0000 reboot reads $0100.
    if (fm->f.vm && (!fm->fade || fm->fadeBri <= 0) &&
        CtSceneLoader(fm->f.vm) < 0 && CtSceneSequence(fm->f.vm) < 0 &&
        CtSceneGateWarp(fm->f.vm) < 0) {                       // ...and a parked gate warp is the third:
                                                           // C0/3FD6 leaves the loop, so no drain
                                                           // commits -- the warp's own C0/0000
                                                           // reboot reads $0100 at the far end instead.
      // the pending change's commit (C0/0C9A: op 0xE0 or a positional exit)
      int lc, lx, ly, lf, lst;
      if (CtScenePollLocChange(fm->f.vm, &lc, &lx, &ly, &lf, &lst)) {
        fieldLocChangeFrame(fm, lc, lx, ly, lf, lst);   // the location change's commit (moved out of main() unchanged, D8; lc..lst by value: read after it nowhere)
      }
    }
    if (fm->f.vm && dbg.trigDbg && fm->frameNo == 1) {           // test: dump each object's trigger-ability
      { const uint8_t* w7 = CtSceneMem7E(fm->f.vm);        // the C0/A88D + C0/A947 camera-window cells
        fprintf(stderr, "camcells $1D0A=%02X $1D0C=%02X $1D0E=%02X $1D10=%02X\n",
                w7[0x1D0A], w7[0x1D0C], w7[0x1D0E], w7[0x1D10]); }
      fprintf(stderr, "playerObj(lead PC) = obj%d\n", fm->pObj);
      for (int i = 0; i < CtSceneActorCount(fm->f.vm); i++) {
        int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, i, &pl, &sp, &ax, &ay, &fa);
        fprintf(stderr, "obj%-2d at(%3d,%3d) placed=%d touchable=%d activatable=%d solid=%d\n",
                i, ax, ay, pl, CtSceneActorTouchable(fm->f.vm, i), CtSceneActorActivatable(fm->f.vm, i), CtSceneActorSolid(fm->f.vm, i));
      }
    }
    { const char* tc = dbg.changeLoc;                    // test hook: force an event ChangeLocation
      if (tc && fm->f.vm && fm->frameNo == 3 && !fm->fade) {          // (verifies the op-0xDD transition path in
        int l = 113, tx = 8, ty = 7, fc = 1;              // isolation from obj11's long cutscene):
        sscanf(tc, "%d,%d,%d,%d", &l, &tx, &ty, &fc);     // CT_CHANGELOC="loc,tileX,tileY,facing"
        fm->pendKind = 1; fm->pendDest = l; fm->pendX = tx * 16 + 8; fm->pendY = (ty * 256 + 0xFF) / 16.0; fm->pendTileX = tx; fm->pendTileY = ty; fm->pendFac = fc;
        fm->pendHasFlags = 1; CtSceneGetFlags(fm->f.vm, fm->pendFlags); fm->fade = 1;
        if (fm->selftest) printf("CT_CHANGELOC: -> loc %d tile(%d,%d) fac%d\n", l, tx, ty, fc);
        { uint8_t* dw = CtWramSys(fieldWram()); if (dw) dw[0x0104] = (uint8_t)((dw[0x0104] & ~3) | (fc & 3)); }   // (as --reentertest's)
      } }
    if (fm->f.vm && dbg.catTrace) {                          // debug: trace obj vs player each frame
      int tobj = atoi(dbg.catTrace); int pl,sp,cx,cy,fa; CtSceneActor(fm->f.vm, tobj, &pl,&sp,&cx,&cy,&fa);
      int solid = fm->f.C.shp ? !fieldTileWalkable(&fm->f.C, cx>>4, cy>>4, 0) : -1;
      fprintf(stderr, "f%3d obj%d(%3d,%3d) t(%2d,%2d) onSolid=%d face=%d(%c)  player(%3d,%3d)\n",
              fm->frameNo, tobj, cx, cy, cx>>4, cy>>4, solid, fa, "UDLR?????"[fa&7], (int)fm->px, (int)fm->py);
    }
    if (fm->f.vm && dbg.storyDbg) {                          // debug: print storyline ($7F0000)/explore/obj-IP on change
      static int prevStory = -1, prevExp = -1, prevIp = -2, prev54 = -1; uint8_t gf[0x200]; CtSceneGetFlags(fm->f.vm, gf);
      int exp = CtSceneExplore(fm->f.vm), pr = 0, ip = -1;
      const char* io = dbg.storyObj; if (io) ip = CtSceneObjIp(fm->f.vm, atoi(io), &pr);
      if (gf[0] != prevStory || exp != prevExp || ip != prevIp || gf[0x54] != prev54) { prev54 = gf[0x54];
        fprintf(stderr, "f%-3d storyline=%d $54=%02X explore=%d%s", fm->frameNo, gf[0], gf[0x54], exp, io ? "" : "\n");
        if (io) fprintf(stderr, " obj%s ip=%04X prio=%d\n", io, ip & 0xFFFF, pr);
        prevStory = gf[0]; prevExp = exp; prevIp = ip;
      }
    }
    if (fm->f.vm && dbg.dumpAll && fm->frameNo % 20 == 0) {                // debug: all placed objects' positions
      int nn = CtSceneActorCount(fm->f.vm); fprintf(stderr, "f%-3d", fm->frameNo);
      for (int i = 0; i < nn && i < 24; i++) { int pl,sp,cx,cy,fa; CtSceneActor(fm->f.vm,i,&pl,&sp,&cx,&cy,&fa);
        if (pl) fprintf(stderr, " %d:(%d,%d)", i, cx, cy); }
      fprintf(stderr, "\n");
    }
    if (fm->f.vm && fm->f.sd) {                              // scripted map tile copies (0xE4/0xE5)
      int dirty = fm->c0d3eDirty;
      const uint8_t* pg = CtSceneMem7E(fm->f.vm);        // the field page: under a fight, the copy C0/0918 left at $7F:2000
      if (fm->battlePhase && g_battleObjSaved) pg = pg + 0x12000 - 0x0920;
      if (fieldPicStream(fm->f.sd, pg)) dirty = 1;       // the camera tick's edges, then the VM pass's copies
      if (fieldTileCopyDrain(&fm->f, pg, fm->frameNo, 1)) dirty = 1;
      if (dirty) {
        int nw = 0, nh = 0; uint8_t* nprio = NULL;
        uint8_t* nb = CtFieldSceneBake(fm->f.sd, &nw, &nh, &nprio);
        if (nb) { free(fm->f.base); free(fm->f.prio); fm->f.base = nb; fm->f.prio = nprio; fm->f.W = nw; fm->f.H = nh; }
      }
    }
    { const char* da = dbg.dumpMapAt;                  // probe: live post-copy base dump
      if (da && fm->frameNo == atoi(da)) {
        FILE* mf = fopen("build/livebase.raw", "wb");
        if (mf) { uint32_t dm[2] = {(uint32_t)fm->f.W, (uint32_t)fm->f.H};
                  fwrite(dm, 8, 1, mf); fwrite(fm->f.base, (size_t)fm->f.W * fm->f.H * 3, 1, mf);
                  if (fm->f.prio) fwrite(fm->f.prio, (size_t)fm->f.W * fm->f.H, 1, mf); fclose(mf); }
        if (fm->f.sd) CtFieldSceneDumpTiles(fm->f.sd, 23, 5, 27, 11);
      }
    }

    // ---- The BG animation, the ROM's machines in WRAM (field_bg_anim.md). Tiles: the field's IRQ (C0/ECCC), on a frame
    // the main loop left $0153 bit 0 set, calls FD/E022 (C0/ED08 `JSL FD/FFFD`), unless $010F bit 7. Colours: FD/E39C
    // wrote the live page $7E:2200 in the VM pass. Re-bake only on a change. CT_NOANIM stops the tiles (debug). ----
    // ---- BG2/BG3 own scroll (C0/9252/928E, the map header's md[1..3]): a layer that has moved away from BG1 is re-baked
    // sampled at its offset (e.g. the Blackbird's parallax clouds, loc 16E; Zeal's starfield, 0AD).
    fm->layerMoved = 0;
    // The shared indirect HDMA bytes this picture's lines read ($7F:1520-1523, $7F:14F0-14F3): the next pass, run on a
    // copy of this WRAM and scene (ct_vm.c CtSceneHdmaAheadFrame), on the field's frames whose main loop ran
    // (g_vmTickedFrame). The copy takes the NEXT frame's C0/2848 test (the ramp's 2860 `CMP #0F`). field_hdma_tables.md.
    if (fm->f.vm && fm->inLoadFade && fm->fade == 2 && fm->loadRamp) {
      const uint8_t* rwn = CtWramSys(fieldWram());
      int nextLF = !(CtSceneSequence(fm->f.vm) >= 0 || CtSceneGateWarp(fm->f.vm) >= 0 || fm->loadRampSkip || (rwn && rwn[0x0119] >= 0x0F));
      CtSceneSetLoadFadeIn(fm->f.vm, nextLF);
    }
    CtSceneHdmaAheadFrame((fm->f.sd && fm->f.vm && !fm->battlePhase && !fm->inWorld && (!fm->menuPhase || fm->fieldHeld) && g_vmTickedFrame) ? fm->f.vm : NULL);
    if (fm->f.vm) CtSceneSetLoadFadeIn(fm->f.vm, fm->inLoadFade);  // (the live scene keeps this frame's until the next tick sets it)
    g_vmTickedFrame = 0;
    // (g_bDriftAdj: at file scope since the loop's blocks moved out of main(), D8)
    if (fm->f.sd && fm->f.vm) {
      fieldBattleDriftFrame(fm);   // the field page's drift under a fight (moved out of main() unchanged, D8)
    }
    fm->bgDirty = fm->layerMoved;
    // The field's frames only: the battle's page is its own (battle.c draws its fades and flashes from it through its
    // own factors), and the menu and the overworld are other programs.
    // ...the resume after a menu included (C0/2824 runs under the field's own NMI and IRQ: its frames step the animated
    // tiles as the main loop's do, through C0/ECDB's `$0153` gate, which the loop's C0/00DE flips).
    fm->fieldNmi = fm->f.sd && fm->f.vm && !fm->battlePhase && !fm->inWorld && (!fm->menuPhase || fm->fieldHeld);
    fm->fieldIrqLoadWas = fm->fieldIrqLoadPrev;   // (kept for this frame's IRQ below; the latch moves on every frame)
    // The commit's frame (C0/0C9A `LDX #06FF / TXS / BRL C0/0000`: the load, from this iteration): the fade machine at black
    // with its transition's kind set -- the drain's commit, or a change the VM committed in this frame's tick with the screen
    // already black, which the host learns from the poll after the machine ran.
    if (fm->fade == 1 && fm->fadeBri <= 0 && fm->pendKind) fm->fieldIrqCommit = 1;
    fm->fieldIrqLoadPrev = (fm->fade == 3) || fm->fieldIrqCommit;
    // C0/712E, the NMI that ends this frame: the page goes to CGRAM (g_fieldCgram) unless a style tilemap takes that NMI
    // (CtFieldNmiTilemapArm on the $46 this frame left). The other programs' NMIs upload their page every frame.
    if (fm->f.vm) {
      const uint8_t* cw = CtSceneMem7E(fm->f.vm);
      static uint8_t cgBefore[sizeof g_fieldCgram];          // (what the NMI that ended the frame before shipped)
      memcpy(cgBefore, g_fieldCgram, sizeof cgBefore);
      if (!(fm->fieldNmi && CtFieldNmiTilemapArm(cw[0x0146]))) memcpy(g_fieldCgram, cw + 0x2200, sizeof g_fieldCgram);
      else if (getenv("CT_XFERTRACE")) printf("nmi: f%d $46=%02X tilemap -- no CGRAM\n", fm->frameNo, cw[0x0146]);
      // ...and the frames of a fight's entry before the module's own NMI is installed (battle.c battleFightNmiOn) end in
      // the field's NMI, C0/EA63 -> EB86 `JSR C0/712E`. The frame op D8 ran in takes this frame's page; the two after it
      // are drawn a frame nearer the cartridge's, so they take the page the NMI before this frame shipped.
      // battle_picture_lags.md.
      if (fm->battlePhase && !CtBattleFightNmiOn(&fm->liveHost)) memcpy(fm->liveHost.fxCgram, fm->liveHost.frames ? cgBefore : g_fieldCgram, sizeof fm->liveHost.fxCgram);
    }
    if (fm->fieldNmi) {
      fieldNmiFrame(fm);   // the field NMI's frame work (moved out of main() unchanged, D8)
    } else if (fm->battlePhase && fm->f.sd) {
      fieldBattleNmiFrame(fm);   // the fight's NMI-side frame work (moved out of main() unchanged, D8)
    }
    if (fm->fieldNmi && fm->f.sd) fm->bgDirty |= CtFieldSceneSetScreen(fm->f.sd, 0, 0, 0, 0, 0);   // the field's frames: the map header's
    if (fm->fieldNmi && fm->f.sd && fm->f.vm) { uint8_t fx3[3];               // ...math: $0BE0 as channel 6 ships it (fieldShippedMath)
      fm->bgDirty |= CtFieldSceneSetEffect(fm->f.sd, fieldShippedMath(CtSceneMem7E(fm->f.vm), fx3)); }
    // ...and screens: TM / TS as channel 4 ships them every frame, `$7F:1520` / `$7F:1521` -- FD/C1AD copies $0BD7 / $0BD8
    // there only inside FD/C124 (the load's C0/28A1), so a later write of the shadows alone is not on the screen.
    // field_hdma_tables.md.
    if (fm->fieldNmi && fm->f.sd && fm->f.vm)
      fm->bgDirty |= CtFieldSceneSetScreenLive(fm->f.sd, CtVmHdmaAhead(CtSceneMem7E(fm->f.vm), 0x1520), CtVmHdmaAhead(CtSceneMem7E(fm->f.vm), 0x1521));
    // The caption plane (fieldVramSink): op 0xE5's style 4 rebuilds BG3 from the map and this NMI uploads it to $1D80
    // (C0/EB2F `CMP #04` -> C0/7F62), so BG3's tilemap is the map's again; while the plane holds, the bake leaves BG3 out.
    if (fm->fieldNmi && fm->f.vm && CtSceneMem7E(fm->f.vm)[0x0146] == 4) g_bg3Plane = 0;
    if (fm->f.sd) fm->bgDirty |= CtFieldSceneSetVramLayers(fm->f.sd, (g_bg3Plane && !fm->battlePhase) ? 0x04 : 0);

    // ---- compose: camera crop + Y-sorted live NPCs (animated) + the player ----
    // field_camera_unification.md part G.2: the render camera is a read of the one VM camera, every frame: camPx =
    // $1D0A*8 + ($1D93&7), camPy = $1D0E*8 + ($1D96&7) (CtSceneCameraTick, fed by CtSceneCameraInput). In a fight the
    // field VM is frozen and the camera holds at the D8 origin. The ROM camera never follows a scripted lead move.
    fm->camx = 0; fm->camy = 0;
    // In a fight the field's page is the copy C0/0918 made at $7F:2000 (the layer offsets above read it there too): the live
    // $1D0A-$1D10 are the battle's from the entry to C0/0905 -- $1D0C-$1D16 its feet X ($1D0E/$1D0F, the camera's Y word,
    // are combatants 2 and 3) -- and the arena's scroll is the field camera the fight began on.
    if (fm->f.vm) { const uint8_t* cp = CtSceneMem7E(fm->f.vm);
      if (fm->battlePhase && g_battleObjSaved && cp) CtSceneCameraPxOf(cp + 0x12000 - 0x0920, &fm->camx, &fm->camy);
      else CtSceneCameraPx(fm->f.vm, &fm->camx, &fm->camy); }
    fm->romCamX = fm->camx; fm->romCamY = fm->camy;        // (the ROM's camera, whole: the frames between's rate, CtMotEngine)
    // (No clamp to the canvas: the location record's scroll mask may run past the map -- loc 1B0's says 64 rows on a
    // 32-row map -- and fieldBaseAt wraps every canvas read below.)
    // The picture's scroll is the HDMA table's word, not the live camera: FD/C2C1's tail (C5A7 / C6F7) copies $1D87 /
    // $1D89 into the set it builds ($7F:1508 / 150A, set B +4; `$0153` bit 0 set after it = set B built last). A frame
    // whose main loop never reaches C0/00C7 keeps the last set on screen. field_hdma_tables.md.
    fm->sprDX = 0; fm->sprDY = 0;
    if (fm->f.vm && !fm->battlePhase) { const uint8_t* cp = CtSceneMem7E(fm->f.vm);
      if (cp && !(cp[0x0153] & 0x80)) {
        unsigned t = (cp[0x0153] & 0x01) ? 4 : 0;
        int hx = cp[0x11508 + t] | (cp[0x11509 + t] << 8), hy = cp[0x1150A + t] | (cp[0x1150B + t] << 8);
        int lx = cp[0x1D87] | (cp[0x1D88] << 8), ly = cp[0x1D89] | (cp[0x1D8A] << 8);
        fm->sprDX = (int16_t)(lx - hx); fm->sprDY = (int16_t)(ly - hy);
        fm->camx -= fm->sprDX; fm->camy -= fm->sprDY;
      } }
    fm->lastCamY = fm->camy;                                 // the ROM's raw $1D0E, for the speaker rule below
    // The SNES shows BG line `vScroll + 1` on the first visible scanline: the PPU fetches row `y + VOFS` for
    // scanline y counting from 1, so screen row 0 shows source row VOFS + 1. The map and the sprites share
    // this origin.
    fm->camy += 1;                                       // ...so the composite's vertical origin is camy + 1
    // The bottom lines drawn (a mod, settings.h fillBottomLines): at a room's bottom the picture's origin is held, so the
    // room's last row stays on the last line instead of the map row past it (the SNES's V-IRQ blanks 211-223) and the
    // objects move on the screen instead -- only when that row would be one of the mod's lines, never above the room's
    // top. A fight draws over its arena raised by the same lines and lowers it back (bRaise, below).
    fm->fillHold = 0;                                 // (the lines the picture's origin moved up)
    if (((g_hostInteractive && CtSettingsGet()->fillBottomLines) || fieldTallOn(fm) || fieldTallBattle(fm)) && fm->f.vm && !fm->gameOver) {
      int last = fm->f.my1 - 1 - fm->camy;                    // the screen line of the room's last row
      if (last >= 210 && last < CAMH - 1 && fm->camy - (CAMH - 1 - last) >= fm->f.my0) { fm->fillHold = CAMH - 1 - last; fm->camy -= fm->fillHold; }
    }
    fm->bRaise = fm->battlePhase ? fm->fillHold : 0;
    if (dbg.camInfo) {
      fprintf(stderr, "CAMINFO W=%d H=%d mask[%d,%d]x[%d,%d] camx=%d camy=%d\n",
                      fm->f.W, fm->f.H, fm->f.mx0, fm->f.mx1, fm->f.my0, fm->f.my1, fm->camx, fm->camy);
      const uint8_t* cs = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;   // the ROM's own camera words, in the oracle's --monitor units
      if (cs) fprintf(stderr, "CAMINFO f%d $1D0A=%04X $1D0E=%04X $1D93=%02X $1D96=%02X $1D87=%04X $1D89=%04X $1D8B=%04X $1D8D=%04X "
                              "$1D8F=%04X $1D91=%04X $1D35=%02X $1D36=%02X\n", fm->frameNo,
                      cs[0x1D0A] | (cs[0x1D0B] << 8), cs[0x1D0E] | (cs[0x1D0F] << 8), cs[0x1D93], cs[0x1D96],
                      cs[0x1D87] | (cs[0x1D88] << 8), cs[0x1D89] | (cs[0x1D8A] << 8), cs[0x1D8B] | (cs[0x1D8C] << 8),
                      cs[0x1D8D] | (cs[0x1D8E] << 8), cs[0x1D8F] | (cs[0x1D90] << 8), cs[0x1D91] | (cs[0x1D92] << 8),
                      cs[0x1D35], cs[0x1D36]);
    }
    // The widescreen field (settings.h widescreen; g_fw): the same passes draw a wider picture with the camera wideX
    // pixels further left, so the 256 columns in its middle are the view as always; the view goes back to `fb` for the
    // box and the rest below. The battle's picture is its own (the arena's scroll, its layers): pillarboxed.
    fm->wideW = (!fm->battlePhase && !fm->battleTest) ? hostWideW() : CAMW; fm->wideX = (fm->wideW - CAMW) / 2;
    fm->wideXc = fm->wideX;                        // (the screen's middle: where the screen-fixed overlays go)
    if (fm->wideW > CAMW && fm->f.vm) fm->wideX = fieldWideViewX(&fm->f, fm->wideW, fm->camx);   // (the widescreen's camera)
    // (the bake waits for the widescreen's camera: the still backdrop is held to the picture, fieldWideStill -- the field's,
    //  or in a fight the arena's, as wide as the host's)
    g_wideStill = 0; g_wideBg = 0;
    if (fm->f.sd && fm->f.vm && hostWideW() > CAMW) {
      const uint8_t* pg = CtSceneMem7E(fm->f.vm);
      if (fm->battlePhase && g_battleObjSaved) pg = pg + 0x12000 - 0x0920;
      g_wideBg = (pg[0x1D35] | pg[0x1D36]) & 0x06;
      if (!fm->battlePhase) g_wideBg &= ~fieldHiddenBg(&fm->f, g_wideBg);   // (one the room covers everywhere: no sky)
      int pw = hostWideW(), vx = fm->battlePhase ? fieldWideViewX(&fm->f, pw, fm->camx) : fm->wideX;
      g_wideStill = fieldWideStillBits(pg); g_wideStillVx = fm->camx; g_wideStillVw = fm->camx - vx + (pw - CAMW) / 2;
    }
    if (fm->f.sd) fm->bgDirty |= CtFieldSceneSetStill(fm->f.sd, g_wideStill, g_wideStillVx, g_wideStillVw);
    // The tilemaps' own cells (scene.c RingOv): each layer's scroll is its counter ($1D87.. / $1D8B.. / $1D8F..) as the
    // picture shows it -- the camera's lag behind the HDMA set and the +1 line above, the same for the three -- and the
    // canvas pixel under the screen's first is the camera. The field's picture only, 256 wide (the widescreen, a mod,
    // draws the map past the tilemap's 256 columns and keeps the map in the middle too).
    if (fm->f.sd) {
      fieldPictureFrame(fm);   // the field picture's frame (moved out of main() unchanged, D8)
    }
    if (g_irqMapDirty) { fm->bgDirty = 1; g_irqMapDirty = 0; }       // (a door's block or a lid the IRQ wrote this frame)
    if (fm->f.sd && fm->bgDirty) {
      int nw = 0, nh = 0; uint8_t* nprio = NULL;
      uint8_t* nb = CtFieldSceneBake(fm->f.sd, &nw, &nh, &nprio);
      if (nb) { free(fm->f.base); free(fm->f.prio); fm->f.base = nb; fm->f.prio = nprio; fm->f.W = nw; fm->f.H = nh; }
      else free(nprio);
    }
    g_bwW = 0;
    fm->fbView = fm->fb;
    if (fm->wideW > CAMW) { fm->fb = g_wfb; fm->camx -= fm->wideX; }
    g_fw = fm->wideW; g_fx = fm->wideX;
    fm->cw = fm->wideW; fm->ch = CAMH;
    fm->mot = &g_motBuf[g_motIdx];           // the picture's owners, recorded as it is drawn (motion.h)
    CtMotBegin(fm->mot, fm->wideW); g_mot = fm->mot; g_motOwn = CT_MOT_FIXED; g_motViewX = fm->wideX;
    fm->mot->scene = CtWramSys(fieldWram())[0x100] | (CtWramSys(fieldWram())[0x101] << 8);
    fm->mot->camX = fm->camx; fm->mot->camY = fm->camy; fm->mot->canvas = fm->f.base; fm->mot->cW = fm->f.W; fm->mot->cH = fm->f.H;
    fm->mot->canvasX0 = fm->camx; fm->mot->canvasY0 = fm->camy;
    if (fm->f.vm && !fm->battlePhase) CtMotEngine(fm->mot, CtSceneMem7E(fm->f.vm), fm->romCamX, fm->romCamY);   // (the engine's fractions)
    // (the offsets the canvas was baked at -- the picture's -- not the VM's of this moment: a self-scrolling layer moved since)
    if (fm->f.sd) CtFieldSceneLayerOffsetsBaked(fm->f.sd, &fm->mot->o2x, &fm->mot->o2y, &fm->mot->o3x, &fm->mot->o3y);
    else if (fm->f.vm) CtSceneLayerOffsets(fm->f.vm, &fm->mot->o2x, &fm->mot->o2y, &fm->mot->o3x, &fm->mot->o3y);
    // the layer each canvas pixel comes from (the bake's): the map's owners below
    fm->motCov = fm->f.sd ? CtFieldSceneMotionCoverage(fm->f.sd) : NULL;
    { int mw = 0, mh = 0; if (fm->f.sd) CtFieldSceneCoverage(fm->f.sd, &mw, &mh); if (mw != fm->f.W || mh != fm->f.H) fm->motCov = NULL; }
    memset(fm->fb, 0, (size_t)g_fw * CAMH * 3);
    memset(fm->front, 0, (size_t)g_fw * CAMH);
    memset(fm->pmask, 0, (size_t)g_fw * CAMH);
    if (fm->battlePhase) CtBattlePictureTables(&fm->liveHost, 1);   // (a side installed this frame: the picture's tables, to the HUD)
    // In battle the arena's BG1/BG2 scroll is the battle HDMA's (channels 1/2, CtBattleArenaScrollDelta): the shake and any
    // line wave move each row of the field picture by that row's (dx, dy). The field picture is one canvas of both layers,
    // so a row whose two layers move apart cannot be drawn from it: such a row keeps the staged view and is reported once.
    // (arenaD / arenaRow: the rows' scroll records, at file scope since the battle compose moved out of main(), D8)
    // (the bottom lines drawn, a mod: the screen-fixed boxes keep their place in the taller picture -- fillBoxBegin. Where
    //  the V-IRQ blank would have run: the field and the fights, $010F bit 7 clear.)
    { const uint8_t* ib = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
      g_fillBoxOn = g_hostInteractive && CtSettingsGet()->fillBottomLines && !fm->inWorld && !(ib && (ib[0x010F] & 0x80));
      g_tallBoxOn = g_hostInteractive && fieldTallPresented(fm) && !tallNoBox();   // (the taller picture: the box at its own
      tallBoxReset();                                                            //  place there, fieldTallBoxPlace -- R5)
      if (g_tallBoxOn) g_fillBoxOn = 0; }
    fillBoxArenaRows(fm->f.vm && fm->battlePhase ? CtSceneMem7E(fm->f.vm) : NULL, fillArena);
    memcpy(gBattleFxArenaRows, fillArena, CAMH);
    // Only while the battle module runs (the interactive battlePhase): the scroll records and the channels are the battle
    // NMI's. The headless --battletest shot is composed after the synchronous run has ended, when they are not.
    fm->arenaShift = fm->f.vm && fm->battlePhase;
    fieldArenaScrollFrame(fm);   // the battle arena's scroll records.
    if (fm->bRaise) {                                    // (the picture held a line lower, a mod: its row y is the SNES's line
      memmove(arenaD + fm->bRaise * 4, arenaD, sizeof arenaD - sizeof arenaD[0] * 4 * (size_t)fm->bRaise);   //  y - bRaise, and
      memmove(arenaRow + fm->bRaise, arenaRow, (size_t)(CAMH - fm->bRaise));                                   //  takes its records)
      for (int y = 1; y < fm->bRaise; y++) { memcpy(arenaD + y * 4, arenaD, sizeof arenaD[0] * 4); arenaRow[y] = arenaRow[0]; }
    }
    for (int y = 0; y < fm->ch; y++)
      for (int x = 0; x < fm->cw; x++)
        memcpy(fm->fb + ((size_t)y * g_fw + x) * 3, fm->f.base + fieldBaseAt(&fm->f, fm->camx + x + arenaD[y * 4], fm->camy + y + arenaD[y * 4 + 1]) * 3, 3);
    fieldArenaApartFrame(fm);   // the arena rows whose two layers move apart.
    { int be = 0, so = 0, hf = 0, mw = 0, mh = 0, both = 0;     // a sprite that is the sub pixel (g_objSubOn, drawSprite)
      const uint8_t* mainPre = fm->f.sd ? CtFieldSceneMainScreen(fm->f.sd, &be, &so, &hf, &both) : NULL;
      const uint8_t* mcov = fm->f.sd ? CtFieldSceneCoverage(fm->f.sd, &mw, &mh) : NULL;
      const uint8_t* mlvl = NULL; const uint8_t* slvl = NULL;   // OBJ on both screens: under the BG pixels that beat it
      if (mainPre && both && !CtFieldSceneObjLevels(fm->f.sd, &mlvl, &slvl)) mainPre = NULL;
      g_objSubOn = mainPre && mcov && mw == fm->f.W && mh == fm->f.H;
      g_objNoScreen = 0;
      if (fm->fieldNmi && !fm->battlePhase) {
        // (per line: TM / TS from channel 4 of the set the picture draws, CGADSUB from channel 6, read as the PPU's HDMA reads
        //  them while the picture is drawn -- as the next pass leaves them, CtVmHdmaAheadBank; an empty table or a channel
        //  off: the one value channel 4's $1520 / fieldShippedMath give the whole picture)
        const uint8_t* ow = CtSceneMem7E(fm->f.vm); uint8_t ofx[3];
        const uint8_t* a7f = CtVmHdmaAheadBank(ow);
        static HdmaHeld o4[CAMH], o6[CAMH];
        const int sb = (ow[0x0153] & 0x0F) != 0;                    // (the set: fieldHdmaTmRows / fieldShippedMath's test)
        const int on4 = (ow[0x0128] & 0x10) != 0, on6 = (ow[0x0128] & 0x40) != 0;
        if (on4) fieldHdmaWalk(a7f, sb ? 0x1394 : 0x10DC, 4, o4, CAMH);
        if (on6) fieldHdmaWalk(a7f, sb ? 0x1442 : 0x118A, 2, o6, CAMH);
        const uint8_t tm0 = (uint8_t)CtVmHdmaAhead(ow, 0x1520), ts0 = (uint8_t)CtVmHdmaAhead(ow, 0x1521);
        const uint8_t cg0 = fieldShippedMath(ow, ofx);
        for (int y = 0; y < CAMH; y++) {
          const int u4 = on4 && o4[0].live, u6 = on6 && o6[0].live;
          const uint8_t tm = u4 ? o4[y].b[0] : tm0, ts = u4 ? o4[y].b[1] : ts0, cg = u6 ? o6[y].b[0] : cg0;
          g_objNoScreenRow[y] = (uint8_t)(!(tm & 0x10) && !((ts & 0x10) && (ow[0x0BDE] & 0x02) && (cg & 0x27)));
          g_objNoScreen |= g_objNoScreenRow[y];
        }
        // (The bottom lines drawn, a mod: a text box's lines are the ones channel 4 takes OBJ off, and a lowered box
        //  (fillBoxBegin) stands fillBoxDyOf lines lower than those. The rows move down with it; the lines it uncovers
        //  take the line above the box's, the picture's -- as fieldCh5Rows does for the window.)
        const int boxDy = g_fillBoxOn ? fillBoxDyOf(fm->tbTop, TB_H) : 0;
        if (boxDy > 0 && fm->tbTop > 0 && fm->tbTop + boxDy < CAMH) {
          memmove(g_objNoScreenRow + fm->tbTop + boxDy, g_objNoScreenRow + fm->tbTop, (size_t)(CAMH - fm->tbTop - boxDy));
          memset(g_objNoScreenRow + fm->tbTop, g_objNoScreenRow[fm->tbTop - 1], (size_t)boxDy);
        }
        // (...and in "the display's" taller picture, a mod (R5), the box leaves the view for its own place: every line of
        //  its band takes the picture's line next to it.)
        if (g_tallBoxOn && (fm->tbActive || fm->tbClose) && fm->tbTop >= 0 && fm->tbTop + TB_H <= CAMH) {
          const int nb = fm->tbTop > 0 ? fm->tbTop - 1 : fm->tbTop + TB_H < CAMH ? fm->tbTop + TB_H : -1;
          if (nb >= 0) memset(g_objNoScreenRow + fm->tbTop, g_objNoScreenRow[nb], (size_t)TB_H);
        }
      }
      g_objSubBoth = (uint8_t)(g_objSubOn && both);
      g_objSubMixed = 0;
      if (g_objSubOn) {
        g_objSubSub = (uint8_t)so; g_objSubHalf = (uint8_t)hf;
        memset(g_objSubMask, 0, (size_t)g_fw * CAMH);
        memset(g_objSubTop, 0, (size_t)g_fw * CAMH);
        memset(g_objSubDone, 0, (size_t)g_fw * CAMH);
        for (int y = 0; y < fm->ch; y++)
          for (int x = 0; x < fm->cw; x++) {
            size_t bi = fieldBaseAt(&fm->f, fm->camx + x + arenaD[y * 4], fm->camy + y + arenaD[y * 4 + 1]), i = (size_t)y * g_fw + x;
            if (!(mcov[bi] & be)) continue;
            // (OBJ on both screens: the priority-1 pixels -- BG3's, above every OBJ, and BG1's / BG2's, above an OBJ of
            // priority 2 or less. A priority-0 pixel over an OBJ of priority 0 / 1 stays the stencil's, drawSprite -- on
            // the field. A fight's sprites are plot()'s, each with its cells' own priority (`$99B5 + cmb`), and every BG
            // pixel that beats one is in the mask. battle_sprite_zorder.md.)
            if (both) { if (mlvl[bi] < (fm->battlePhase ? 1 : 3)) continue; g_objSubMask[i] = mlvl[bi]; g_objSubTop[i] = slvl[bi]; }
            else g_objSubMask[i] = 4;
            memcpy(g_objSubRgb + i * 3, mainPre + bi * 3, 3);
          }
      } }
    for (int y = 0; y < fm->ch; y++)                     // the map, behind everything that follows: each pixel its layer
      for (int x = 0; x < fm->cw; x++)
        fm->mot->own[y * g_fw + x] = (uint8_t)CtMotMapOwner(fm->motCov ? fm->motCov[fieldBaseAt(&fm->f, fm->camx + x, fm->camy + y)] : 1, 0);
    // The caption plane (fieldVramSink, fieldBg3PlaneRow): BG3 from the VRAM image while its tilemap is the WRAM the NMI
    // uploaded, at the scroll the bake samples BG3 at (HOFS = camx + o3x). The field runs mode 1 with BG3's priority bit
    // ($2105 = 09): priority-0 cells are drawn here, priority-1 cells after the sprites below. field_caption_plane.md.
    fm->bg3Plane = 0; fm->bg3H = 0; fm->bg3V = 0;
    fieldBg3PlaneFrame(fm);   // the BG3 caption plane (field_caption_plane.md).

    // The iris window (fieldBgWindowRows): where window 1 takes BG1/BG2 off the screen the pixel is the scene composed
    // without them: the location's own BG3 (at its own scroll, C0/9252/928E) and the backdrop (disasm/notes/field_iris_window.md).
    fieldBgWindowRows(fm->f.vm ? CtWramSys(fieldWram()) : NULL);
    if (g_bgWinOn && !fm->battlePhase) fillWinRowsHold(g_bgWinL, g_bgWinR, fm->fillHold);   // (the mod's held origin: the rows move with the map)
    fieldHdmaTmRows((fm->f.vm && !fm->battlePhase) ? CtWramSys(fieldWram()) : NULL);   // the box text's BG3 lines (drawTbSlots)
    g_bgWinLayOn = 0;
    free(g_bgWinPic); free(g_bgWinPrio); g_bgWinPic = g_bgWinPrio = NULL;
    free(g_tallWinOwn); g_tallWinOwn = NULL; g_tallWinPic = NULL;
    free(g_bg3WinPicCov); g_bg3WinPicCov = NULL;
    fieldBgWindowFrame(fm);   // the BG1/BG2 window's picture.
    // ...and window 1 on BG3 (fieldBg3WindowRows): the masked pixels are the compose without BG3, kept for the sprites'
    // passes as the partial iris's (bgWinPart), and their layer for the colour math.
    fieldBg3WindowRows((fm->f.vm && !fm->battlePhase) ? CtWramSys(fieldWram()) : NULL, fm->cw, fm->ch);
    fieldBg3WindowFrame(fm);   // the BG3 window's picture.
    // The colour window (fieldColWindowRows): its math needs each pixel's main layer, so while it is up the sprites stamp
    // their OBJ palette (plot's g_bObjPalMask) and the foreground pass below unstamps what it paints back.
    fieldColWindowRows(fm->f.vm ? CtWramSys(fieldWram()) : NULL);
    if (g_colWinOn && !fm->battlePhase) fillWinRowsHold(g_colWinL, g_colWinR, fm->fillHold);
    if (fm->battlePhase) g_colObjMath = 0;                 // (a fight's sprites are the battle compositor's)
    fm->colKeepMask = g_bObjPalMask;
    if (fieldColPassOn()) { memset(colObjPal, 0xFF, sizeof colObjPal); g_bObjPalMask = colObjPal; }

    fm->n = 0;    // lay = OAM priority-group draw layer
    fm->nSten = 0;                                      // 0x8E prio-0/1 occluder sprites (sten[k])
    fm->occlCut = 0; fm->occlWin = 0; fm->occlDrawn = 0;        // the occluder census (CT_ACTDBG's iris line):
    // pixels stencilled back to the map, pixels the iris window took BG1/BG2 away from, and the pixels
    // the occluder therefore put on screen. cut+win is its opaque area; drawn is what the window half paid.
    fm->nact = fm->f.vm ? CtSceneActorCount(fm->f.vm) : 0;
    if (fm->nact > 64) fm->nact = 64;                           // keeps animPlay[64]/order[80] in bounds

    memset(fm->actorAf, 0, sizeof fm->actorAf);   // (a frame's actors: cleared every frame, as the loop-local it was)
    fieldAnimTickFrame(fm);   // the anim tick for all actors.
    fieldSpriteOrder(fm);   // the actors' OAM order pass (moved out of main() unchanged, D8)
    // The player (lead PC) is drawn unless a script hides him (op 0x91; CtSceneActorHidden, not placed: scene 1's sleeping
    // Crono is drawn at px/py while its VM proxy obj2 is unplaced). A scene with no PC loaded ($0197 = 0x80: the LOADMON
    // cutscene maps 92 and 240, scenes 0, 11, 82) draws no player. The gate carries no object-count term: scene 0, the
    // boot script, has a single object.
    if (fm->f.vm && !CtScenePlayerLoaded(fm->f.vm)) { /* $0197 == 0x80: none */ }
    else if (!(fm->f.vm && CtSceneActorCount(fm->f.vm) > 1 && CtSceneActorHidden(fm->f.vm, fm->pObj))) {
      fm->order[fm->n] = -1; fm->oy[fm->n] = (int)fm->py;                    // the player
      fm->lay[fm->n] = (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1) ? fieldPrioLayer(CtSceneActorPrio(fm->f.vm, fm->pObj)) : 1; fm->sten[fm->n] = 0; fm->n++;
    }
    // The depth is the ROM's draw list, not a Y sort (field_draw_list_order.md): C0/B2A5-B2C0 walks the bucket heads
    // $0E00,Y from $7E down and each chain through $0E81,X; the first object walked is in front. The VM keeps the list
    // while the frame legs run (ct_vm.c, C0/A810's legs). A port-side guard, not the ROM: a malformed chain keeps the
    // frame on the Y sort (CT_DRAWLISTDBG names both).
    fieldFrameLegsFrame(fm);   // the frame legs' check.
    // primary key = OAM priority group (gC sprites draw over the default layer, e.g. the save
    // sparkle over the NPC on it); secondary = the draw list's walk (above), else Y. insertion sort, stable for ties.
    for (int i = 1; i < fm->n; i++) { int ki = fm->order[i], ky = fm->oy[i], kl = fm->lay[i], ks = fm->sten[i], j = i - 1;
      for (; j >= 0 && (fm->lay[j] > kl || (fm->lay[j] == kl && fm->oy[j] > ky)); j--) { fm->order[j + 1] = fm->order[j]; fm->oy[j + 1] = fm->oy[j]; fm->lay[j + 1] = fm->lay[j]; fm->sten[j + 1] = fm->sten[j]; }
      fm->order[j + 1] = ki; fm->oy[j + 1] = ky; fm->lay[j + 1] = kl; fm->sten[j + 1] = ks; }
    // the iris window (fieldBgWindowRows) -- a priority-0/1 sprite shows only where it takes BG1/BG2 away.
    fm->winOn = g_bgWinOn;
    // Battle compose: the module wipes the field object arrays at boot (C1:CE04; battle_stance.md addendum (1)), so the
    // field sprite draw and the occluder stencil pass are skipped and the stance is drawn instead -- in battlePhase and on
    // the headless --battletest CT_BATTLESHOT frame. The defeat sequence C0/02A0 draws nothing of the field's either: the
    // OAM is the battle's last, less the four entries C0/18C1's C0/B262 hides, over the field C0/0905 restored.
    fm->defeatHold = fm->gameOver && !fm->battlePhase && fm->f.vm;
    fm->defeatBr = 15;                               // the field's brightness, applied after the fight's sprites
    fm->battleCompose = fm->battlePhase || (fm->battleTest && fm->btBattleFrame && fm->btBattleFrame == fm->frameNo) || fm->defeatHold;
    // The widescreen's own objects (a mod). The ROM latches an object ($0F00, C0/A88D) only inside the camera's window
    // plus two tiles each side. A live one ($1100 bit 7 clear, $1A81 shown: A88D's two gates) standing only in the extra
    // columns is drawn here, behind the ROM's own, in the sprite's own colours, animated by animTickActor on a play state
    // of its own. Picture only: nothing is written. Gated on the wide picture, not on the view's place in it.
    // An object the sides drew last frame stays theirs past the latch while the ROM's list does not draw it yet and its foot
    // is still outside the view: the latch writes $0F01,X = FF (C0/A902) and clears $1B00,X, so a latched object has no
    // frame until the anim drain commits one -- a frame later (Zombor's torso at 087), or many when the drain's deadline
    // defers it (his legs, 14 frames). Off the 256 view that gap is unseen; in the sides it blinked.
    fieldWideLatchFrame(fm);   // the widescreen's off-view anim latch (C0/A902).
    // CT_WIDEPOP=1 (probe, the widescreen's census): an object the wide picture shows in its sides only (no part of it in
    // the 256 view) that appears there, vanishes there or jumps (more than 16 px in a frame) while the screen is at full
    // brightness two frames running in one location. One line each: `widepop: f<N> loc=<L> obj<o> appear|vanish|jump
    // L|R at (x,y) from (x,y) spr=<s> ip=<$1180> | ...` (its screen place, the view's, who draws it, $0F00 / $1A81 /
    // $1100); `2` adds a `side-only` line per such object every 60 frames. Picture only.
    { static int wp = -1, pv[64], pax[64], pay[64], pso[64], pLoc = -1, pFr = -100, pBr = 0;
      if (wp < 0) wp = getenv("CT_WIDEPOP") ? atoi(getenv("CT_WIDEPOP")) : 0;
      if (wp && fm->f.vm && fm->wideW > CAMW) {
        const uint8_t* w7 = CtSceneMem7E(fm->f.vm);
        int loc = w7[0x0100] | (w7[0x0101] << 8), vb = CtSceneBright(fm->f.vm), br = vb < fm->fadeBri ? vb : fm->fadeBri;
        int live = !fm->battleCompose && br >= 15 && pBr >= 15 && loc == pLoc && fm->frameNo == pFr + 1, romDrawn[64] = {0};
        for (int k = 0; k < fm->n; k++) { int o = fm->order[k] < 0 ? fm->pObj : fm->order[k]; if (o >= 0 && o < 64) romDrawn[o] = 1; }
        for (int o = 0; o < fm->nact && o < 64; o++) {
          int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);
          // (drawn: the ROM's list or the sides' own, which draw 48 px past the frame and 16 / 64 lines above / below it --
          //  one that crosses the frame's edge is drawn before it shows and is no pop; on the frame: its foot within 4 px
          //  of it across, and between the top line and 24 lines below the bottom, where its head still shows)
          int sx = ax - fm->camx, sy = ay - fm->camy, v = romDrawn[o] || fm->sideShown[o];
          int onf = sx > -4 && sx < fm->wideW + 4 && sy > 4 && sy < CAMH + 24;
          int so = v && onf && !(sx + 12 > fm->wideX && sx - 12 < fm->wideX + CAMW), side = sx < fm->wideX ? 'L' : 'R';
          const char* ev = NULL;
          if (live && v && !pv[o] && so) ev = "appear";
          else if (live && !v && pv[o] && pso[o]) ev = "vanish";
          else if (live && v && pv[o] && (so || pso[o]) && abs(ax - pax[o]) + abs(ay - pay[o]) > 16) ev = "jump";
          if (ev) {
            if (!so) side = pax[o] - fm->camx < fm->wideX ? 'L' : 'R';
            printf("widepop: f%d loc=%03X obj%d %s %c at (%d,%d) from (%d,%d) spr=%02X ip=%04X | scr (%d,%d) view %d "
                   "rom %d side %d latch %02X $1A81 %02X $1100 %02X\n", fm->frameNo, loc, o, ev, side,
                   ax, ay, pax[o], pay[o], sp & 0xFF, CtSceneObjIp(fm->f.vm, o, NULL) & 0xFFFF, sx, sy, fm->wideX,
                   romDrawn[o], fm->sideShown[o], w7[0x0F00 + o * 2], w7[0x1A81 + o * 2], w7[0x1100 + o * 2]);
          }
          if (wp == 2 && so && fm->frameNo % 60 == 0) printf("widepop: f%d loc=%03X obj%d side-only %c at (%d,%d) live=%d\n", fm->frameNo, loc, o, side, ax, ay, live);
          pv[o] = v; pso[o] = so; pax[o] = ax; pay[o] = ay;
        }
        pLoc = loc; pFr = fm->frameNo; pBr = br;
      } }
    // (stage 2: with CT_OAMRENDER=1 the loop below keeps every side effect -- the lead's animation, the "finished"
    //  reports -- and plots nothing; fieldOamDraw draws the OAM mirror after it.)
    fm->oamPass = fieldOamRenderOn() && fm->f.vm && !fm->battleCompose && CtSceneFrameLegsOn();
    g_drawSpriteOff = fm->oamPass;
    fieldSpriteGather(fm);   // the frame's sprite gather (moved out of main() unchanged, D8)
    g_drawSpriteOff = 0;
    if (fm->oamPass) {                                       // (stage 2) the OAM mirror, over the same BG and masks
      CtStencilSrc oStenSrc = { fm->f.base, fm->f.W, fm->f.H, fm->camx, fm->camy, fm->cw, fm->ch, NULL };
      { const uint8_t* cv = NULL; int vw = 0, vh = 0; const uint8_t* ml = NULL; const uint8_t* sl = NULL;
        cv = fm->f.sd ? CtFieldSceneCoverage(fm->f.sd, &vw, &vh) : NULL;         // (the bake's own size: the level map is the base's)
        if (cv && vw == fm->f.W && vh == fm->f.H && CtFieldSceneObjLevels(fm->f.sd, &ml, &sl)) oStenSrc.lvl = (g_objSubOn && !g_objSubBoth) ? sl : ml; }
      fieldOamDraw(fm->f.vm, fm->fb, fm->front, fm->wideW > CAMW ? fm->wideX : 0, fm->fillHold - 1, fm->winOn, &oStenSrc, fm->mot);
    }

    // foreground: BG1/BG2 priority-1 tiles draw over the sprites (the player walks behind
    // counters, doorway arches, treetops...) -- re-draw those pixels from the base.
    // Except inside the open Telepod iris disc: the iris window clips BG1/BG2 there (W12SEL=0x22),
    // so the portal (its swirl OBJ + the BG3 contour) draws OVER the pod machine's foreground tiles.
    if (dbg.actDbg && g_bgWinOn && (fm->frameNo < 3 || fm->frameNo % 30 == 0)) {   // CT_ACTDBG: the iris window the host clips with
      int t = -1, b = -1, wl = 256, wr = -1;
      for (int y = 0; y < fm->ch; y++) if (g_bgWinL[y] <= g_bgWinR[y]) { if (t < 0) t = y; b = y;
        if (g_bgWinR[y] - g_bgWinL[y] > wr - wl) { wl = g_bgWinL[y]; wr = g_bgWinR[y]; } }
      fprintf(stderr, "[iris f%d] window rows %d..%d widest %d..%d $0139=%02X $013C=%02X occl cut=%d win=%d drawn=%d\n",
              fm->frameNo, t, b, wl, wr, CtSceneMem7E(fm->f.vm)[0x0139], CtSceneMem7E(fm->f.vm)[0x013C], fm->occlCut, fm->occlWin, fm->occlDrawn);
    }
    // (In a fight the pixel under a screen position is the map's at that row's scroll records -- arenaD, the shake: the
    //  map above is drawn through it, and the priority tiles are the same layers' on the same lines.
    //  battle_fx_streamer.md.)
    fm->fgSkipped = 0;
    if (fm->f.prio && !dbg.noFg)
      for (int y = 0; y < fm->ch; y++)
        for (int x = 0; x < fm->cw; x++) {
          size_t bo = fieldBaseAt(&fm->f, fm->camx + x + arenaD[y * 4], fm->camy + y + arenaD[y * 4 + 1]);
          // (inside a window that leaves one of BG1 / BG2, bgWinPart: that layer's priority tiles, from its compose)
          const int part = g_bgWinPrio && bgWinPart(x, y, fm->f.W, fm->f.H);
          if (!(part ? g_bgWinPrio[bo] : fm->f.prio[bo])) continue;
          if (fm->front[(size_t)y * g_fw + x]) { fm->fgSkipped++; continue; }  // a prio-3 sprite half is in front here
          if (bgWinAt(x, y)) continue;                     // inside the iris -> BG1/BG2 windowed off
          if (g_objSubBoth && g_objSubDone[(size_t)y * g_fw + x]) continue;   // the sprite under it is its sub pixel: mixed
          uint8_t* d = fm->fb + ((size_t)y * g_fw + x) * 3;
          if (fm->showPrio) { d[0] = 255; d[1] = 0; d[2] = 0; } else memcpy(d, (part ? g_bgWinPic : fm->f.base) + bo * 3, 3);
          fm->mot->own[(size_t)y * g_fw + x] = (uint8_t)CtMotMapOwner(fm->motCov ? fm->motCov[bo] : 1, 1);   // the map's foreground
          if (fieldColPassOn()) colObjPal[(size_t)y * g_fw + x] = 0xFF;   // a BG pixel again (the colour math)
        }
    // BG3's priority-1 pixels are above EVERY sprite: the field's BGMODE is 09 on every frame (the NMI's C0/EA7D `LDA #09
    // / STA $2105`, the only BGMODE write in bank C0), so BG3.1 > OBJ3. They are re-drawn from the base over the sprites
    // -- but for a pixel a sprite was mixed into as its sub pixel (g_objSubDone): OBJ on both screens, or on the sub
    // screen alone (TM 04 / TS 13 / CGADSUB 44). field_bg3_wave_and_obj_under_bg.md.
    { int lw = 0, lh = 0; const uint8_t* ml = NULL; const uint8_t* sl = NULL;
      const uint8_t* lc = (fm->f.sd && !dbg.noFg) ? CtFieldSceneCoverage(fm->f.sd, &lw, &lh) : NULL;
      if (lc && lw == fm->f.W && lh == fm->f.H && CtFieldSceneObjLevels(fm->f.sd, &ml, &sl))
        for (int y = 0; y < fm->ch; y++)
          for (int x = 0; x < fm->cw; x++) {
            size_t bo = fieldBaseAt(&fm->f, fm->camx + x + arenaD[y * 4], fm->camy + y + arenaD[y * 4 + 1]), i = (size_t)y * g_fw + x;
            if (ml[bo] != 4) continue;
            if (g_bg3WinOn && bgWinIn(x, y)) continue;   // (BG3 windowed off the main screen here: fieldBg3WindowRows)
            if (g_objSubOn && g_objSubDone[i]) continue;
            memcpy(fm->fb + i * 3, fm->f.base + bo * 3, 3);
            fm->mot->own[i] = (uint8_t)CtMotMapOwner(fm->motCov ? fm->motCov[bo] : 1, 1);   // the map's foreground
            if (fieldColPassOn()) colObjPal[i] = 0xFF;
          }
    }
    if (fm->bg3Plane)                                      // the caption plane's priority-1 cells: the front layer
      for (int y = 0; y < fm->ch; y++) fieldBg3PlaneRow(fm->fb, y, fm->bg3V + y, fm->bg3H, 1, CtSceneMem7E(fm->f.vm), NULL, 0, 0);
    // Where window 1 took BG3 off a main screen that has no OBJ, and no other main layer is left, the pixel is the
    // backdrop: with CGADSUB's bit 5 clear it takes no math, so no sprite of the sub screen shows through it (C0/2589's
    // disc: TM 04, TS 13, CGADSUB 04 -- CGRAM 0).
    if (g_bg3WinOn && g_bgWinPic && g_bg3WinPicCov && fm->f.vm) {
      const uint8_t* w128 = CtWramSys(fieldWram());
      if (!(CtVmHdmaAhead(w128, 0x1520) & 0x10) && !(g_colWinMath & 0x20))
        for (int y = 0; y < fm->ch && y < CAMH; y++)
          for (int x = 0; x < fm->cw && x < g_fw; x++) {
            if (!g_bg3WinM[(size_t)y * g_fw + x]) continue;
            const size_t bi = fieldBaseAt(&fm->f, fm->camx + x, fm->camy + y);
            if (g_bg3WinPicCov[bi]) continue;
            memcpy(fm->fb + ((size_t)y * g_fw + x) * 3, g_bgWinPic + bi * 3, 3);
            if (fieldColPassOn()) colObjPal[(size_t)y * g_fw + x] = 0xFF;
          }
    }
    if (fieldColPassOn()) {
      int cvW = 0, cvH = 0; const uint8_t* cvs = fm->f.sd ? CtFieldSceneCoverage(fm->f.sd, &cvW, &cvH) : NULL;
      if (cvs && cvW > 0 && cvH > 0) fieldColWindowApply(fm->fb, fm->cw, fm->ch, colObjPal, cvs, cvW, cvH, fm->camx, fm->camy, fm->f.sd);
    }
    g_bObjPalMask = fm->colKeepMask;
    // The widescreen's sides end at the room's scroll mask when the map holds more than the room (fieldWideMask).
    if (fm->wideW > CAMW) {
      fieldWideSides(fm);   // the widescreen's sides (a mod) (moved out of main() unchanged, D8)
    }
    g_fw = CAMW; g_fx = 0;
    // The picture is composed: its owners are recorded. What draws from here on (the box, the wipe, the battle's own
    // layers) is screen-fixed -- CtMotSettle finds it by colour before the frame is shown.
    g_mot = NULL; g_motOwn = CT_MOT_FIXED;
    fm->mot->valid = fm->f.sd && fm->f.base && !fm->battleCompose && !fm->arenaShift;
    // the frames between natively (fieldnative.c): the map's layers, when nothing the native drawer leaves out is up --
    // the caption plane, the iris window, the colour window. It knows neither BG3's scroll a line at a time (the window
    // wave, g_bg3RowOn) nor a sprite mixed in as a BG pixel's sub pixel (g_objSubMixed): such a frame's in-betweens
    // are the reprojection's (CtMotRaster), from the frame's own picture.
    { static CtSceneLayers motLayers[2]; static CtFieldNativeFx motFx[2];
      if (fm->mot->valid && !g_bg3RowOn && !g_objSubMixed && !g_colFixMap && !CtFieldSceneRingCells(fm->f.sd, NULL) &&
          (hostInterp(fm->pr) || getenv("CT_NATIVECHECK")) &&
          CtFieldSceneLayers(fm->f.sd, &motLayers[g_motIdx])) {
        fm->mot->native = &motLayers[g_motIdx];
        motLayers[g_motIdx].beyond = fm->wideW > CAMW ? g_wideBeyond : 0;
        motLayers[g_motIdx].cut = fm->wideW > CAMW ? g_wideCut : 0;
        motLayers[g_motIdx].cutL = g_wideCutL; motLayers[g_motIdx].cutR = g_wideCutR;
        motLayers[g_motIdx].still = fm->wideW > CAMW ? g_wideStill : 0; motLayers[g_motIdx].viewX = fm->wideX;
        if (fm->bg3Plane || g_bgWinOn || g_colWinOn) {     // ...and what is composed over them: the iris, the colour window, the captions
          CtFieldNativeFx* fx = &motFx[g_motIdx];
          fx->viewX = fm->wideX; fx->irisOn = g_bgWinOn; fx->colOn = g_colWinOn; fx->capOn = fm->bg3Plane;
          if (g_bgWinOn) for (int y = 0; y < 224; y++) { fx->irisL[y] = g_bgWinL[y]; fx->irisR[y] = g_bgWinR[y]; }
          if (g_colWinOn) { for (int y = 0; y < 224; y++) { fx->colL[y] = g_colWinL[y]; fx->colR[y] = g_colWinR[y]; }
                            fx->colMath = g_colWinMath; fx->colHalf = g_colWinHalf; memcpy(fx->colFix, g_colWinFix, 3); }
          if (fm->bg3Plane) fieldCaptionPlaneImage(CtSceneMem7E(fm->f.vm), fx);
          fm->mot->nativeFx = fx;
        } } }
    if (fm->mot->valid) memcpy(g_motPic, fm->wideW > CAMW ? g_wfb : fm->fb, (size_t)fm->wideW * CAMH * 3);
    fm->motBright = 15; fm->fieldBlank = 0;
    // ---- dialogue box overlay: decision box (cursor) or line-scrolled text (typewriter) ----
    // The band is this iteration's $0127: the window's HDMA tables are built by C0/00C7's `JSL FD/C2C1` (FD/CFCF or
    // FD/D27E, both `LDA $0127`) after C0/00A4's box machine stepped the ramp (C0/1FFF `INC $27`, C0/2036 `DEC $27`), so
    // tbAnim is read again here (textbox.md, "Window geometry").
    if (fm->f.vm) fm->tbAnim = CtSceneMem7E(fm->f.vm)[0x0127];
    // ...and the window's side is the machine's $0126 (1 = top, 2 = bottom), the byte C0/1FCD resolves and C0/1985 flips
    // on Y. The layout's own speaker rule above only places a window the machine has not created yet ($0126 = 0, while
    // $0127 is still 0 and nothing of it shows).
    if (fm->f.vm) { uint8_t sd = CtSceneMem7E(fm->f.vm)[0x0126];
                if (sd == 1) fm->tbTop = TB_TOPY; else if (sd == 2) fm->tbTop = TB_BOTY;
                static int sideDbg = -1, sidePrev = -1;                 // CT_TBSIDE: every change of the window's side
                if (sideDbg < 0) sideDbg = getenv("CT_TBSIDE") ? 1 : 0;
                if (sideDbg && sd != sidePrev) { printf("tbside: f%d $0126=%02X drawn top=%d\n", fm->frameNo, sd, fm->tbTop); sidePrev = sd; } }
    // A closing decision box keeps its own page: the ROM keeps the page it was showing and lets the shrinking
    // window clip it. `isChoice` is 0 whenever tbActive is 0, and tbActive drops on the first frame of the close
    // ramp, so the latch tbWasChoice keeps a closing choice box out of the plain-text arm below (which draws from
    // `tbLine`; a choice box pages with tbPage instead).
    fieldChoiceBoxDraw(fm);   // the choice box's page.

    // The "no PC loaded" check: non-black pixels counted on the composed field frame before the brightness fade,
    // once per scene load (the reboot re-enters the same scene 0). The oracle has none at location 0. The visit
    // number matters: the first scene-0 visit reads 0 either way.
    if (fm->selftest && fm->f.vm && !CtScenePlayerLoaded(fm->f.vm) && fm->noPcShot != fm->scene) {
      fm->noPcShot = fm->scene;
      long nb = 0;
      for (size_t k = 0; k < (size_t)CAMW * CAMH * 3; k += 3)
        if (fm->fb[k] | fm->fb[k + 1] | fm->fb[k + 2]) nb++;
      printf("nopc: visit %d scene %d ($0197 = 80 sentinel) draws no player, %ld non-black px\n",
             ++fm->noPcVisit, fm->scene, nb);
    }

    // The window wipe's mask (field_window_wipe.md sec. 5): while C0/22D8 keeps the shadows armed, the field's HDMA
    // channel 7 (FD/C1EE: DMAP $40 = indirect, one byte a line, B-bus $2128 or $2129 by `$013C` bit 0) drives one edge of
    // WINDOW 2 from the table C3/01E4 wrote this frame, and W12SEL/W34SEL/WOBJSEL = $88 (C0/22E7) put every layer in
    // window 2 with TMW = TSW = $7F:1522/$1523 = $17 (C0/22DD): inside the window the main screen is the backdrop, CGRAM 0.
    fieldWipeMask(fm->fb, CAMW, CAMH, CtWramSys(fieldWram()));
    // Final brightness = min of the VM brightness (op 0xF0 / the destination scene's own startup fade)
    // and the transition fade (fadeBri). Min, not multiply, so the two never compound: when a door fades
    // out the old scene is at vmBright 15 so min = fadeBri; when fading in, the destination runs its own
    // startup fade (vmBright 0->15), which min tracks 1:1. SNES INIDISP model (0..15).
    {
      int vmb = fm->f.vm ? CtSceneBright(fm->f.vm) : 15;
      int br = vmb < fm->fadeBri ? vmb : fm->fadeBri;
      if (fm->fieldResume) br = fm->menuT > 15 ? 15 : fm->menuT;                          // C0/2824's $0119, this frame's own
      if (fm->fieldEntry) br = 15 - fm->menuT < 0 ? 0 : 15 - fm->menuT;                   // C0/1949 / C0/0CD4's, as the menu block's
      fm->motBright = br;
      fm->defeatBr = br;                                   // (the defeat wait's sprites come after: applied below, on all)
      if (fm->defeatHold) {}
      else if (br <= 0) memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
      else if (br < 15)
        for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->fb[i] * br / 15);
    }
    // ...and C0/2824's end on the frame $0119 reaches 0F: C0/2842 `STZ $1E`, C0/2844 `STZ $0407`, the RTS back into
    // the main loop -- the same completion the menu block runs for the overworld's return (its phase-3 branch).
    fieldResumeEnd(fm);   // C0/2824's end of the field's return from the menu (C0/2842-2844).

    // ---- Battle combatant stance: the combatant OBJs over the frozen field BG, replacing the suppressed field sprite
    // layer (battle_stance.md part 2), drawn after the brightness fade; the HUD strip (below) draws over its bottom
    // region. liveHost carries the action-feedback state (battle_actionfx.md). After the ack the page is the field's: the
    // composition reads the fight's last feet (g_battleEndFeet) for its span.
    uint8_t endFeetField[sizeof g_battleEndFeet];
    fm->endFeetSwap = fm->battleCompose && !fm->battlePhase && g_battleEndFeetOn && fm->f.vm;
    if (fm->endFeetSwap) { uint8_t* ew = CtSceneMem7E(fm->f.vm);
      memcpy(endFeetField, ew + 0x1D0C, sizeof endFeetField); memcpy(ew + 0x1D0C, g_battleEndFeet, sizeof g_battleEndFeet); }
    if (fm->battleCompose) {
      fieldBattleCompose(fm, &fm->f, fm->fb, fm->cw, fm->ch);   // the fight's picture (moved out of main() unchanged, D8)
    }
    if (fm->endFeetSwap) memcpy(CtSceneMem7E(fm->f.vm) + 0x1D0C, endFeetField, sizeof endFeetField);

    // ---- Battle HUD strip overlay (interactive): drawn over the composed (frozen) field from the frame the strip's
    // iris arms (battle_hud_band_anim.md); CtBattleHudRender clips to the band $CA1E/$CA1F describe, which irises about
    // its centre. Phase 1 (command) is state-driven below; CT_BATTLEHUD_PHASE overrides. Never drawn outside battlePhase.
    fieldBattleHudFrame(fm);   // the battle HUD's strip and band.
    if (fm->battlePhase) CtBattlePictureTables(&fm->liveHost, 0);   // (the page as the tick left it again)
    // ...and the defeat wait's fade (C0/02B5 `DEC $19`) dims the whole picture, the fight's last sprites with the field.
    if (fm->defeatHold) {
      if (fm->defeatBr <= 0) memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
      else if (fm->defeatBr < 15) for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->fb[i] * fm->defeatBr / 15);
    }
    // The battle's screen brightness: $2100 as its NMI wrote it this frame (battleInidisp, latched at the tick),
    // over everything the battle composes: the PPU scales the whole output (ppu.c: channel * brightness / 15; bit 7
    // blanks). $BB00 sits at $0F for a whole fight (CD:0D27 at entry, nothing else writes it on the attract's demo
    // battle); CF/E6F4's reset countdown is what walks it down.
    if (fm->battlePhase) {
      int br = (fm->battleInidisp & 0x80) ? 0 : (fm->battleInidisp & 0x0F);
      if (fm->mot->valid) fm->motBright = br;                  // (the frames between dim what they redraw the same way)
      if (br <= 0) memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
      else if (br < 15) for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->fb[i] * br / 15);
      if (g_bwW) {                                     // (the widescreen's arena, the same)
        if (br <= 0) memset(g_bwFb, 0, (size_t)g_bwW * CAMH * 3);
        else if (br < 15) for (size_t i = 0; i < (size_t)g_bwW * CAMH * 3; i++) g_bwFb[i] = (uint8_t)(g_bwFb[i] * br / 15);
      }
    }
    // battle_entry_camera.md D.1 test surface (opt-in): CT_BATTLESHOT_FIELD=<path> [+ CT_BATTLESHOT_FIELD_AT=<frame>,
    // default: every armed frame, last write wins] dumps this composed frame (field bg at camx/camy, then the
    // combatants). Only an interactive entry reaches here: --battletest/--selftest resolve the fight synchronously
    // (CtBattleRun, battlePhase 0). Independent of the headless battleShotAtCb/CT_BATTLESHOT_AT hook.
    { const char* fp = getenv("CT_BATTLESHOT_FIELD");
      if (fp && fm->battlePhase) {
        const char* fat = getenv("CT_BATTLESHOT_FIELD_AT");
        if (!fat || atoi(fat) == fm->liveHost.frames) {
          FILE* of = fopen(fp, "wb");
          if (of) { uint32_t wh[2] = { (uint32_t)CAMW, (uint32_t)CAMH };
                    fwrite(wh, 4, 2, of); fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, of); fclose(of); }
          uint32_t ffnv = 2166136261u;
          for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) ffnv = (ffnv ^ fm->fb[i]) * 16777619u;
          printf("battleshotfield: f%d fnv=%08X%s\n", fm->liveHost.frames, ffnv, g_bhudShotBand);
          // a specific target frame (CT_BATTLESHOT_FIELD_AT set) is the regression-check use: exit once fired
          // so a headless run terminates (there is no --frames cap outside --selftest, which this mode must not
          // set: selftest forces the synchronous battle path, defeating battlePhase).
          if (fat) fm->running = 0;
        }
      }
    }
    // ---- CT_FIELDSHOT=<path> [+ CT_FIELDSHOT_AT=<frameNo>]: dump the composed field frame (terrain +
    // sprites at the live render camera) at any field frameNo, pre-battle included (unlike
    // CT_BATTLESHOT_FIELD, which is battlePhase-only), e.g. the op-0xE7 pre-battle camera glide
    // (battle_entry_camera.md A.2). Exits once the AT frame fires.
    { const char* fsp = getenv("CT_FIELDSHOT");
      if (fsp) {
        const char* fsat = getenv("CT_FIELDSHOT_AT");
        if (!fsat || atoi(fsat) == fm->frameNo) {
          uint32_t sfnv = 2166136261u;
          for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) sfnv = (sfnv ^ fm->fb[i]) * 16777619u;
          FILE* of = fopen(fsp, "wb");
          if (of) { uint32_t wh[2] = { (uint32_t)CAMW, (uint32_t)CAMH };
                    fwrite(wh, 4, 2, of); fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, of); fclose(of); }
          printf("fieldshot: f%d camx=%d camy=%d fnv=%08X\n", fm->frameNo, fm->camx, fm->lastCamY, sfnv);   /* the ROM camera, not camy+1 */
          if (fsat) fm->running = 0;
        }
      }
    }
    // ---- Post-victory return probe (battle_forest_return.md AD.5 step 6): CT_RETURN_PROBE_AT frames after an interactive
    // battle resolves (the field resumed, the follower regroup run), snapshot the return state -- control restored
    // (CtSceneExplore = $011F), enemies gone (placed actors counted) -- and exit. --battletest does not see this resume.
    { const char* rp = getenv("CT_RETURN_PROBE_AT");   // frames after the battle resolves (robust to fight length)
      if (rp && fm->battleResolved && fm->frameNo - fm->battleResolveFrame >= atoi(rp)) {
        int nn = CtSceneActorCount(fm->f.vm), placed = 0, placedEnemies = 0;
        for (int i = 0; i < nn; i++) {
          int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, i, &pl, &sp, &ax, &ay, &fa);
          if (!pl) continue;
          placed++;
          int md = CtSceneActorMode(fm->f.vm, i);
          if (md >= 3 && md <= 6) placedEnemies++;   // a still-drawn battle enemy (Hetake) = not removed
        }
        uint32_t rfnv = 2166136261u;
        for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) rfnv = (rfnv ^ fm->fb[i]) * 16777619u;
        printf("returnprobe: f%d explore=%d placed=%d placed_enemies=%d fieldfnv=%08X\n",
               fm->frameNo, CtSceneExplore(fm->f.vm), placed, placedEnemies, rfnv);
        fm->running = 0;
      }
    }
    // ---- --battletest: CT_BATTLESHOT=<out.raw> dumps the composed battle-mode frame (CT_MENUSHOT's [u32 w][u32 h][RGB]
    // format) on the frame the battle resolves (the staged WRAM at $29BF/$2980/$5E2D+ is still valid after the module).
    // Phase from CT_BATTLEHUD_PHASE (default 0). Fires once; frame 0 is excluded (btBattleFrame's "not yet" is 0).
    fieldBattleTestShot(fm);   // the --battletest shot on the frame the battle resolves.

    // ...and so is the load screen (menu mode 0 / screen $0E): the shell blanks the field and runs its own program
    // (C2/8000 forces INIDISP $80 first). A parked $C3 sequence is a full-screen modal too (C0/3FBB, C0/3FD6).
    // ---- The field's V-IRQ force blank: scanlines 211..223 are black on hardware ----
    // C0/0B44 sets VTIME = 211 and every NMI re-arms the V-IRQ (C0/EA78); the handler C0/ECCC writes INIDISP := $80 in
    // that line's H-blank (ECF2-ECF4) unless $010F bit 7 is set (ECD5); the battle's IRQ D1/FE97 does the same. The
    // overworld and the C2 program's screens show all 224 lines. Applied after the composition and before the overlays
    // that replace the buffer; op 0xFF's ramp (C0/3FC1) is still under the blank. The mod fillBottomLines (interactive
    // runs only) draws those lines. field_irq_blank.md.
    if (!fm->inWorld && (fm->seqId < 0 || !fm->seqOpen) && fm->ldrCur < 0 && fm->nameId < 0 && !fm->atbGate &&
        !(g_hostInteractive && CtSettingsGet()->fillBottomLines) && !fieldTallOn(fm) && !fieldTallBattle(fm)) {
      const uint8_t* ib = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
      if (!(ib && (ib[0x010F] & 0x80))) { memset(fm->fb + (size_t)211 * CAMW * 3, 0, (size_t)13 * CAMW * 3); fm->fieldBlank = 1;
        for (int y = 211; y < CAMH; y++) CtMotFixRow(fm->mot, y); }
    }
    if (fm->gwN) {
      // The gate warp, native (the warp machine above opened it): one frame of its program -- vblank to vblank, as the
      // cartridge's under the rule -- then its picture. The frame it reaches `JML $C0:0000` inside the vblank draws nothing:
      // the screen keeps the last picture (g_gwPic). The SPC runs its frame with the field's (CtAudioFrame: it is not a
      // translated stage's bus).
      if (fm->gwNState == 0) {
        stageWideBegin(0, 0, NULL);                    // (the widescreen's sides and the taller picture's lines: a mod)
        g_seqPicWideSubTexture = 1;                    // (the tunnel: sprites on the sub screen alone, a texture over it)
        fm->gwNState = CtGwarpFrame(fm->gwN, g_gwWram, &g_stagePic, g_gwPic);
        stageWideEnd(); g_seqPicWideSubTexture = 0;
      }
      memcpy(fm->fb, g_gwPic, sizeof g_gwPic);
    }
    g_memmonStage = fm->gwN ? g_gwWram : NULL;
    // ...but only once the sequence is open. Op 0xFF < $90 first runs its own fade inside the field's program (C0/3FBB-3FD1,
    // `DEC $19` a frame, then C0/0B4E's black on the jump's frame -- ffPro above) and only then jumps to C3:0000; until then
    // the picture is the field's, fading.
    if (fm->seqId >= 0 && fm->seqOpen != 0) {
      fieldSeqFrame(fm, &fm->f, fm->fb);   // the sequence stage's frame (moved out of main() unchanged, D8)
    }

    presentShot(fm->fb, CAMW, CAMH, fm->frameNo, (CtWramSys(fieldWram())[0x100] | (CtWramSys(fieldWram())[0x101] << 8)), "field");
    if (fm->gwN || (fm->seqId >= 0 && fm->seqOpen != 0)) fm->mot->valid = 0;   // a stage's own picture replaced the field's
    { const uint8_t* shown = fm->fb; int shownW = CAMW;
      if (fm->wideW > CAMW && !fm->gwN && !(fm->seqId >= 0 && fm->seqOpen != 0)) {   // the widescreen: its sides around the finished view
        fieldWideAssemble(g_wide, g_wfb, fm->fb, fm->wideW, fm->wideX, fm->wideXc, fm->motBright, fm->fieldBlank, fm->mot);
        shown = g_wide; shownW = fm->wideW;
      } else if (g_seqWideW > CAMW && (fm->gwN || (fm->seqId >= 0 && fm->seqOpen > 0 && (fm->raceOn || fm->endOn)))) {   // a stage, wide: its side columns
        const int sx0 = (g_seqWideW - CAMW) / 2;
        for (int y = 0; y < CAMH; y++) {
          memcpy(g_wide + (size_t)y * g_seqWideW * 3, g_seqWide + (size_t)y * g_seqWideW * 3, (size_t)g_seqWideW * 3);
          memcpy(g_wide + ((size_t)y * g_seqWideW + sx0) * 3, fm->fb + (size_t)y * CAMW * 3, (size_t)CAMW * 3);
        }
        shown = g_wide; shownW = g_seqWideW;
      } else if (g_bwW > CAMW && fm->battlePhase && !fm->gwN && !(fm->seqId >= 0 && fm->seqOpen != 0)) {   // the widescreen battle: the
        const int bbr = (fm->battleInidisp & 0x80) ? 0 : (fm->battleInidisp & 0x0F);                     //   arena's sides round the view
        for (int y = 0; y < CAMH; y++) {
          memcpy(g_wide + (size_t)y * g_bwW * 3, g_bwFb + (size_t)y * g_bwW * 3, (size_t)g_bwW * 3);
          if (bbr < 15)                                  // (the screen's brightness, $2100, as the view takes it: a fight's
            for (int i = 0; i < g_bwW * 3; i++) {        //  fade left the arena's sides at full light)
              uint8_t* q = g_wide + (size_t)y * g_bwW * 3 + i; *q = (uint8_t)(bbr <= 0 ? 0 : *q * bbr / 15); }
          if (g_bwX == g_bwXc) { memcpy(g_wide + ((size_t)y * g_bwW + g_bwX) * 3, fm->fb + (size_t)y * CAMW * 3, (size_t)CAMW * 3); continue; }
          // (the camera stopped at the room's edge: the world -- the arena, the fighters -- where it stands, the boxes and
          //  the HUD at the middle; under a box the world is the view before the boxes. On the HUD band's rows, where
          //  nothing was drawn over the view's unmoved arena, the world is the wide arena's, which moves with the shake:
          //  g_bwBand)
          const uint8_t* v = fm->fb + (size_t)y * CAMW * 3; const uint8_t* wv = g_bWorld + (size_t)y * CAMW * 3;
          const uint8_t* cv = g_bMotCanvas + (size_t)y * CAMW * 3; const uint8_t* av = g_bwPre + ((size_t)y * g_bwW + g_bwX) * 3;
          for (int vx = 0; vx < CAMW; vx++) {
            const uint8_t* wp = (g_bwBand[y] && !memcmp(wv + vx * 3, cv + vx * 3, 3)) ? av + vx * 3 : wv + vx * 3;
            uint8_t e[3]; for (int c = 0; c < 3; c++) e[c] = (uint8_t)(bbr >= 15 ? wp[c] : bbr <= 0 ? 0 : wp[c] * bbr / 15);
            memcpy(g_wide + ((size_t)y * g_bwW + g_bwX + vx) * 3, e, 3);
          }
          // (the view's pixel that is its world's stays the world's above -- but not in a row a box drew: by colour alone, a
          //  box pixel equal to the arena under it would show the world there, moved to the camera's place)
          for (int vx = 0; vx < CAMW; vx++) {
            const uint8_t* wp = wv + vx * 3; int same = !g_bBoxRow[y];
            for (int c = 0; c < 3; c++) { int e = bbr >= 15 ? wp[c] : bbr <= 0 ? 0 : wp[c] * bbr / 15; if (e != v[vx * 3 + c]) same = 0; }
            if (!same) memcpy(g_wide + ((size_t)y * g_bwW + g_bwXc + vx) * 3, v + vx * 3, 3);
          }
        }
        shown = g_wide; shownW = g_bwW;
        if (fm->fieldBlank) memset(g_wide + (size_t)211 * g_bwW * 3, 0, (size_t)(CAMH - 211) * g_bwW * 3);   // (the IRQ's blank lines)
        if (fm->mot->valid && fm->mot->w == CAMW && g_bwW <= CT_MOT_W) {   // ...and its owners, as wide: the sides are the arena
          static uint8_t bwCanvas[FIELD_WMAX * CAMH * 3], ownV[CAMW * CAMH];
          memcpy(ownV, fm->mot->own, sizeof ownV);
          for (int y = 0; y < CAMH; y++) {
            memcpy(bwCanvas + (size_t)y * g_bwW * 3, g_bwPre + (size_t)y * g_bwW * 3, (size_t)g_bwW * 3);
            if (!(g_bwBand[y] && g_bwX != g_bwXc))         // (the HUD band beside a stopped camera: the wide arena's, as shown)
              memcpy(bwCanvas + ((size_t)y * g_bwW + g_bwX) * 3, g_bMotCanvas + (size_t)y * CAMW * 3, (size_t)CAMW * 3);
          }
          static uint8_t picV[CAMW * CAMH * 3]; memcpy(picV, g_motPic, sizeof picV);
          for (int y = 0; y < CAMH; y++) {
            memcpy(g_motPic + (size_t)y * g_bwW * 3, g_bwPre + (size_t)y * g_bwW * 3, (size_t)g_bwW * 3);
            const int band = g_bwBand[y] && g_bwX != g_bwXc;
            for (int vx = 0; vx < CAMW; vx++) {
              const uint8_t* p = picV + ((size_t)y * CAMW + vx) * 3;
              if (band && !memcmp(p, g_bMotCanvas + ((size_t)y * CAMW + vx) * 3, 3)) continue;
              memcpy(g_motPic + ((size_t)y * g_bwW + g_bwX + vx) * 3, p, 3);
            }
          }
          fm->mot->w = g_bwW;
          for (int y = 0; y < CAMH; y++)
            for (int x = 0; x < g_bwW; x++) {
              int xv = x - g_bwX;
              fm->mot->own[y * g_bwW + x] = (xv >= 0 && xv < CAMW) ? ownV[y * CAMW + xv] : (uint8_t)CT_MOT_BG1;
            }
          for (int i = 0; i < fm->mot->nspx; i++) fm->mot->spx[i].x = (int16_t)(fm->mot->spx[i].x + g_bwX);
          fm->mot->canvas = bwCanvas; fm->mot->cW = g_bwW; fm->mot->cH = CAMH;
        }
      }
      fieldTallBoxPlace(fm, (uint8_t*)shown, shownW, 0);   // (a box taken out of the view: its place, R5 -- before the settle)
      if (fm->mot->valid) CtMotSettle(fm->mot, g_motPic, shown, fm->motBright);
      if (fieldTallPresented(fm) && shownW == hostWideW())   // (the field's own picture: its extra lines, a mod -- R2; a fight's, R6)
        g_tallNext = fieldTallRows(fm, shown, shownW);
      else if (g_seqTallW && g_seqTallW == shownW && (fm->gwN || (fm->seqId >= 0 && fm->seqOpen > 0 && (fm->raceOn || fm->endOn))))
        g_tallNext = fieldTallStageRows(shown, shownW);    // (a stage's: its layers past the screen's top and bottom, R6)
      hostPresentMot(fm->pr, shown, shownW, fm->mot->valid); }
    // The overlay machine's end, in its own frame. The title's exit fade $7E:34C2 and every other entry's plain fade
    // $7E:34E3 end the same way: `INC $00` in the NMI that took the brightness to 0, and the main loop at $7E:3026
    // (free under the rule's CPU, the same loop as the native stages' below) leaves for $302A (the driver reset $3177)
    // and `JML $C0:0000` before its next wait, so the location load follows in the next frame.
    fieldStageTitleFrame(fm);   // a stage's title intro.
    // The native stage's end, in its own frame: the NMI that ended (the race's page A `FF` after the finish; `FF 2B`'s fade
    // $7E:34E3; entries 3 / 4 / 6's) set $7E:0000 = 1, and the main loop at $7E:3026 (free under the rule's CPU) leaves
    // for $302A (NMI off, the driver reset $3177 unless $0384 bit 5) and `JML $C0:0000` before its next wait, so C0/0066
    // reads $0100 in the same frame. A soft reset, L+R+Select+Start, is C3/0AB5's `JML $00FF00`: the same reboot here.
    fieldStageEndReboot(fm);   // a stage that ended (race / ending): the reboot through C0/0066.
    // The gate warp's exit, in its own frame too: FD's tail (FD/EAB7's restore, FD/EAC8's blank) ends in `JML $C0:0000`
    // inside the frame its program reached it (CtGwarpFrame above), and C0/0066 reads $0100 straight after.
    if (fm->gwN && fm->gwNState != 0) {
      uint8_t* w = CtWramSys(fieldWram());
      memcpy(w, g_gwWram, 0x20000);                                  // the program's WRAM: the flags FD/EAB7 restored, $0100 staged
      memcpy(g_fieldVram, g_stagePic.p.vram, sizeof g_fieldVram); fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget();
      fieldLowKnown(0x1000, 0x1000, 1);
      printf("gatewarp: op-0xFF %02X ran %d frames -> JML C0:0000\n", fm->gwOp, fm->gwN->frames);
      fm->gwN = NULL; fm->gwNState = 0;
      CtSceneGateWarpDone(fm->f.vm); fm->gwPhase = 0;
      g_stageRebootLoad = 3;                                         // (its load's posts lead by GATE_WARP_SPC_LEAD)
      FIELD_REBOOT_PEND(w);
    }
    if (!fm->selftest && !g_noPace) hostPace();         // the engine logic (VM delays, anim ticks, the validated px/frame
                                                    //   velocities) is all 60 Hz-based; the SPC is run by the same frames
    fieldLockGrade(fm->frameNo);                          // close the window and grade this frame
    fieldByteWatch(fm->frameNo); fm->frameNo++; g_sndTraceFrame = g_ctAudioTraceFrame = fm->frameNo;
    if (fm->selftest && !fm->worldTest && fm->frameNo >= fm->selftestFrames) {
      fieldSelftestEnd(fm);   // the self-test's end (moved out of main() unchanged, D8)
    }
  }
  free(fm->fb); free(fm->sidx); free(fm->front); free(fm->pmask); free(fm->btWram); free(fm->menuFb);
  fieldFree(&fm->f);
  if (fm->audioDev) { SDL_PauseAudioDevice(fm->audioDev, 1); SDL_CloseAudioDevice(fm->audioDev); }
  CtAudioFree(fm->audio); free(fm->audioBuf);
  CtOverlayShutdown(); CtPresentDestroy(fm->pr); (void)fm->win; SDL_Quit();
  // The run's effect-program coverage, so a check can grade "no opcode of the battles' programs was missing"
  // (CD/1680 kills a slot on an opcode this port has not derived; the count is cumulative over the process).
  if (getenv("CT_BATTLE_TRACE")) printf("fleeprog: run total stops=%d\n", CtBattleFxProgStops());
  CtAssetsClose(&fm->assets);
  return 0;
}

// main()'s frame loop: the lockstep oracle's frame. Moved out unchanged (D8).
static void fieldLockOracleFrame(FieldMain* fm) {
  if (g_lockOracle && fm->f.vm) {                       // one oracle frame per engine frame
    fieldLockFrame(fm->padSerial,
                   fm->frameNo, fm->tframes, 0, -1, -1);
    const uint8_t* w = g_lockOracle->ram;
    int L = CtScenePlayerObj(fm->f.vm);
    if (L >= 0) {                                   // lead sync at the ROM's own phase
      int lx = L * 2;
      int ox = g_lockPrevX, oy = g_lockPrevY;
      g_lockPrevX = w[0x1800 + lx] | (w[0x1801 + lx] << 8);
      g_lockPrevY = w[0x1880 + lx] | (w[0x1881 + lx] << 8);
      if (ox < 0) { ox = g_lockPrevX; oy = g_lockPrevY; }
      fm->px = ox / 16.0; fm->py = oy / 16.0;
      CtSceneSetActorPosF(fm->f.vm, L, fm->px, fm->py);
      CtVmWmaskExclude(0x7E1800 + (uint32_t)lx, 2);  // injected -> equal by construction
      CtVmWmaskExclude(0x7E1880 + (uint32_t)lx, 2);
    }
    { uint8_t* ms = CtSceneMem7E(fm->f.vm);              // the camera cells, same argument as --vmdiff
      if (ms) { ms[0x1D0A] = w[0x1D0A]; ms[0x1D0C] = w[0x1D0C];
                ms[0x1D0E] = w[0x1D0E]; ms[0x1D10] = w[0x1D10]; } }
    CtVmWmaskExclude(0x7E1D0A, 1); CtVmWmaskExclude(0x7E1D0C, 1);
    CtVmWmaskExclude(0x7E1D0E, 1); CtVmWmaskExclude(0x7E1D10, 1);
    CtVmWmaskFramePreW(fieldWram());                // after every injection
  }
}

// main()'s frame loop: the A press's talk scan (C0/1AAC). Moved out unchanged (D8).
static void fieldTalkFrame(FieldMain* fm) {
  if (fm->talkPressed && fm->f.vm && fm->nameId < 0 && !fm->atbGate && !fm->gameOver && fm->mlBody) {  // (talk suppressed while naming / the ATB selector / game-over)
    // 1ABD `INX / STX $34`: spent, and not gated on $0162 (C0/1AAC is not the cursor arm's caller C0/1927). 1AB4 tests
    // $0134 alone, so a latch a box left at FFFF swallows the next A wherever it falls (1AC0 RTS) -- only from the
    // field's main loop: a fight runs bank CD and the latch stands. field_textbox_a_press.md.
    int pressSpent = !fm->battlePhase && fm->bx && fm->bx[0x0134] == 0xFF && fm->bx[0x0135] == 0xFF;
    if (pressSpent) { uint8_t* wx = CtSceneMem7E(fm->f.vm); wx[0x0134] = 0; wx[0x0135] = 0; }
    if (fm->decSt == 2) {
      fieldDecisionFrame(fm);   // the decision box's state 2 (moved out of main() unchanged, D8)
    } else if (fm->tbWaiting && fm->isChoice) {                        // a choice's prompt page
      if (fm->tbPage + 1 < fm->tbN) { fm->tbPage++; fm->tbReveal = 0; fm->choiceSel = 0; fm->tbLineStepDue = 0; fm->tbBreakAt = -1; fm->tbBufPos = -1; fm->tbBufN = 0;
                              CtSceneTextboxPage(fm->f.vm); }
      else CtSceneAdvance(fm->f.vm);
    } else if (fm->tbWaiting) {                                    // plain text
      if (fm->tbMore) {
        CtSceneTextboxPage(fm->f.vm);                                      // 2086: state 8 -- the page ramp
        fm->tbLineStepDue = 0; fm->tbBreakAt = -1;
        fm->tbLine = fm->tbLast + 1; fm->tbReveal = 0; fm->tbPageFollowed = 1;         // 1FB4 JSR C0/20B2: the line buffer clears
        fm->tbBufPos = -1; fm->tbBufN = 0;
      } else if (fm->chestBox) {                                   // the host box: no script to advance, but
        CtSceneTextboxCloseArm(fm->f.vm);                          // the same machine: 2081 `LDA #0D / STA $29`, the
                                                               // ramp (tbMachineTick) from its next frame
      } else CtSceneAdvance(fm->f.vm);                             // $0129/$0126/$0154.5 at the end (204D)
    } else if (fm->bx && fm->bx[0x011F] != 0 && !pressSpent) {
      // C0/1AC1 `LDA $1F / BNE ->1AC6 / RTS`: with $011F == 0 (op 0xE3 00) the handler returns before the probes. With
      // $0134 == 0 it probes even with a box on screen; C0/5AC5's `LDA $1C00,X / CMP #02 / BCC ->5B1E` declines the
      // invoke. The action probe is C0/1CFC (CtSceneActionProbe): 28 px along the faced axis, 12 px to either side
      // (#01C0 / #00C0 in 12.4), first hit from the highest index down. field_textbox_a_press.md,
      // field_action_probe.md.
      int nact = CtSceneActorCount(fm->f.vm);
      int hit = CtSceneActionProbe(fm->f.vm, fm->pObj, fm->pfac);
      // The probe is geometry + the ROM's liveness gates ($0F00, $1100 bit 7, self). Whether the object has a
      // runnable fn1 is the invoke's business (C0/5AC5, CtSceneActivate declines), so an in-range object with
      // an empty fn1 absorbs the press, as on hardware.
      if (dbg.actDbg) {
        fprintf(stderr, "[act f%d] player(%d,%d) face=%d -> hit=%d. candidates:\n", fm->frameNo, (int)fm->px, (int)fm->py, fm->pfac, hit);
        for (int i = 0; i < nact; i++) {
          if (i == fm->pObj || !CtSceneActorActivatable(fm->f.vm, i)) continue;
          int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, i, &pl, &sp, &ax, &ay, &fa);
          fprintf(stderr, "   obj%d at(%d,%d) spr=%d\n", i, ax, ay, sp);
        }
      }
      if (hit >= 0) {
        // Note: the NPC is not turned toward the player here. An NPC faces the player on talk only through
        // its script (op 0xA9/0xA8 in the activate response), in step with the animation it sets.
        CtSceneActorSetFacing(fm->f.vm, fm->pObj, fm->pfac);    // sync the player's facing so the activate's op
                                                 // 0x24 (GetPcFacing) reads it -- the bell minigame
                                                 // gates on facing==0 (north); stale facing = no start
        CtSceneActivate(fm->f.vm, hit);
      }
      // C0/1ADC BRL ->C0/1DF4, the treasure probe: the A handler's fall-through. The object probe's result
      // does not gate it (1AD3 BCC ->1ADC skips only the invoke), so it runs on every A press.
      fieldTreasureProbe(&fm->f, fm->scene, fm->px, fm->py, fm->pfac);
    }
  }
}

// main()'s frame loop: the arena rows whose two layers move apart. Moved out unchanged (D8).
static void fieldArenaApartFrame(FieldMain* fm) {
  if (fm->arenaShift && arenaApartOk) {                  // the rows whose two layers moved apart (above): mixed from each
    int any = 0;
    for (int y = 0; y < fm->ch && !any; y++)
      any = arenaRow[y] >= 3 && (arenaD[y * 4] != arenaD[y * 4 + 2] || arenaD[y * 4 + 1] != arenaD[y * 4 + 3]);
    if (any) {
      int be = 0, so = 0, hf = 0, both = 0, mw = 0, mh = 0, bw = 0, bh = 0;
      const uint8_t* mainPre = CtFieldSceneMainPre(fm->f.sd, &be, &so, &hf);
      const uint8_t* mcov = CtFieldSceneCoverage(fm->f.sd, &mw, &mh);
      int apartTm = 0, apartTs = 0, apartMe = 0;
      CtFieldSceneScreenLayers(fm->f.sd, &apartTm, &apartTs, &apartMe);
      const int apartBk = CtFieldSceneMathByte(fm->f.sd) & 0x20;           // CGADSUB bit 5: the backdrop's math
      uint8_t* b2 = (apartTm & 0x02) ? CtFieldSceneBakeLayersOff(fm->f.sd, 0x05, &bw, &bh)   // BG2 alone: on the main screen,
                                     : CtFieldSceneBakeLayerAlone(fm->f.sd, 0x02, &bw, &bh, NULL, NULL);   //   or the sub's only
      if (mainPre && mcov && b2 && mw == fm->f.W && mh == fm->f.H && bw == fm->f.W && bh == fm->f.H)
        for (int y = 0; y < fm->ch; y++) {
          if (arenaRow[y] < 3 || (arenaD[y * 4] == arenaD[y * 4 + 2] && arenaD[y * 4 + 1] == arenaD[y * 4 + 3])) continue;
          for (int x = 0; x < fm->cw; x++) {
            size_t p1 = fieldBaseAt(&fm->f, fm->camx + x + arenaD[y * 4], fm->camy + y + arenaD[y * 4 + 1]);
            size_t p2 = fieldBaseAt(&fm->f, fm->camx + x + arenaD[y * 4 + 2], fm->camy + y + arenaD[y * 4 + 3]);
            uint8_t* d = fm->fb + ((size_t)y * g_fw + x) * 3;
            const uint8_t* c2 = b2 + p2 * 3;
            const uint8_t* c1 = mainPre + p1 * 3;
            int mb = 0x01;                                                     // the main pixel's layer: BG1's
            if (!(mcov[p1] & 1)) {                                             // BG1 clear here: the main screen's
              if (apartTm & 0x02) { memcpy(d, c2, 3); continue; }              //   next layer, BG2 at its own place
              mb = 0x20;                                                       //   (no math on it), or the backdrop
            }
            if (!((be | apartBk) & mb)) { memcpy(d, c1, 3); continue; }        // no math on that layer
            for (int k = 0; k < 3; k++) {
              int m5 = c1[k] >> 3, s5 = c2[k] >> 3, o5 = so ? m5 - s5 : m5 + s5;
              if (hf) o5 >>= 1;
              o5 = o5 < 0 ? 0 : o5 > 31 ? 31 : o5;
              d[k] = (uint8_t)((o5 << 3) | (o5 >> 2));
            }
          }
        }
      free(b2);
    }
  }
}

// main()'s frame loop: the anim tick for all actors. Moved out unchanged (D8).
static void fieldAnimTickFrame(FieldMain* fm) {
  for (int i = 0; i < fm->nact; i++) {                     // anim tick for all actors (blocking
    int pl, sp, ax, ay, fa;                            // anime-once must finish even when the
    CtSceneActor(fm->f.vm, i, &pl, &sp, &ax, &ay, &fa);    // actor is culled off-screen)
    int mv = CtSceneActorMoving(fm->f.vm, i);
    if (dbg.posAll) { int _mp = 0; int _ip = CtSceneObjIp(fm->f.vm, i, &_mp);
      int _am=0,_ai=0,_il=0,_lp=0,_sf=0; CtSceneActorAnim(fm->f.vm, i, &_am, &_ai, &_il, &_lp, &_sf);
      fprintf(stderr, "POS f%d obj%d at(%d,%d) tile(%d,%d) mode=%02X moving=%d ip=%04X anim=%d/%d\n", fm->frameNo, i, ax, ay, ax/16, ay/16, CtSceneActorMode(fm->f.vm, i) & 0xFF, mv, _ip & 0xFFFF, _am, _ai); }
    // Render from $0F01,X: the anim drain (C0/CA76 -> C0/CAD9) writes each object's current OAM assembly frame there
    // every tick ($FF = "no frame yet"); the host ticker (animTickActor, a model of C0/C98A/CA0F) is the fallback without
    // the ROM image. Class 3 ($1201,X & 3 = 3) never goes through the drain: it shows frame 0, which C0/E12A staged when
    // op 0x83 loaded it (C0/47DC), also under the $FF the latch C0/A88D writes later (A902). anim_drain_cad9.md.
    if (CtSceneFrameLegsOn() && i != fm->pObj && (CtSceneMem7E(fm->f.vm)[0x1201 + i * 2] & 3) == 3) { fm->actorAf[i] = 0; continue; }
    // THE DRAW GATE: the draw pass draws an object on C0/B701's carry alone (C0/B309 `JSR C0/B701 / BCC -> draw / RTS`).
    // After the tick's draw pass (move.c CtAnimDrawPass) `$1B00,X` bit 7 is "on the screen": the latch C0/A88D zeroes the
    // counter (A8FD) and every drawing arm leaves bit 7 set. `$0F01,X` is the drain's own byte: the host writes nothing
    // there. anim_drain_cad9.md.
    if (CtSceneFrameLegsOn() && i != fm->pObj && !(CtSceneMem7E(fm->f.vm)[0x1B00 + i * 2] & 0x80)) { fm->actorAf[i] = -1; continue; }   // (THE DRAW GATE)
    if (CtSceneFrameLegsOn() && i != fm->pObj) {
      uint8_t f01 = CtSceneMem7E(fm->f.vm)[0x0F01 + i * 2];
      if (f01 == 0xFF && CtAnimShownFrame(i) != 0xFF) { fm->actorAf[i] = CtAnimShownFrame(i); continue; }   // the template on the screen
      if (f01 != 0xFF) {
        // A sprite staged over several drain visits shows its new frame when the LAST one writes the template and
        // queues the tiles, not at the commit: class 1 commits `$0F01,X` in pass 1 (C0/D28A, `$1B00,X` -> 1) and
        // finishes in pass 2 (C0/D30D); class 2 commits in p0 and finishes in p2 (`$1B00,X` 1, 2 on the way). Until
        // then the picture is the template's frame (move.c CtAnimShownFrame). `$1780,X` = 3 is class 1's one-visit arm.
        const uint8_t* am7 = CtSceneMem7E(fm->f.vm);
        int acls = am7[0x1201 + i * 2] & 3, apass = am7[0x1B00 + i * 2] & 0x7F;
        uint8_t ashown = CtAnimShownFrame(i);
        if (ashown != 0xFF && am7[0x1780 + i * 2] != 3 &&
            ((acls == 1 && apass == 1) || (acls == 2 && (apass == 1 || apass == 2)))) f01 = ashown;   // (THE TEMPLATE'S FRAME)
        fm->actorAf[i] = f01; continue;
      }
    }
    int am, ai, ail, alp, ast;
    int agen = CtSceneActorAnim(fm->f.vm, i, &am, &ai, &ail, &alp, &ast);
    uint32_t al = 0; const uint8_t* an = CtAssetGet(&fm->assets, CT_ASSET_SPRITEANIM, (uint32_t)sp, &al);
    int done = 0;
    fm->actorAf[i] = animTickActor(&fm->animPlay[i], an, al, am, ai, ail, alp, ast, agen, mv,
                               0, CtSceneActorMoveAnim(fm->f.vm, i), fa, &done);   // NPCs never run
    if (done) CtSceneAnimFinished(fm->f.vm, i);
    // $0F01,X mirror: the ROM's render pipeline writes each object's current OAM assembly frame
    // to $0F01,X every frame; the battle staging (C0/0557 +4 'prio') reads it. Maintain it in the
    // $7E image so the consumer reads the live pose as the ROM does.
    if (i != fm->pObj && !CtSceneFrameLegsOn()) CtSceneMem7E(fm->f.vm)[0x0F01 + i * 2] = (uint8_t)fm->actorAf[i];   // (NOT UNDER THE LEGS)
  }
}

// main()'s frame loop: the frame legs' check. Moved out unchanged (D8).
static void fieldFrameLegsFrame(FieldMain* fm) {
  if (CtSceneFrameLegsOn() && fm->f.vm && fm->n > 1 && !(dbg.drawListOff && *dbg.drawListOff == '0')) {   // CT_DRAWLIST=0: the Y sort (A/B)
    const uint8_t* m7 = CtSceneMem7E(fm->f.vm);
    int dkey[64], ok = 1, pos = 0;
    for (int i = 0; i < 64; i++) dkey[i] = 1;          // 1 = not in the list (every list key is <= 0)
    for (int Y = 0x7E; Y >= 0 && ok; Y -= 2)           // B2A5 LDY #007E ... B2C0 DEY / DEY / BPL
      for (int o = m7[0x0E00 + Y], g = 0; !(o & 0x80); o = m7[0x0E81 + o]) {   // B2A8 / B2B4 LDA $0E81,X
        if ((o & 1) || o / 2 >= 64 || dkey[o / 2] != 1 || ++g > 64) { ok = 0; break; }
        dkey[o / 2] = -(pos++);                        // walked first = front = drawn last
      }
    // ...and what the list does not hold, the ROM does not draw: C0/B2A5 emits the walk and nothing else
    // (field_draw_list_order.md sec. 4), e.g. the host's lead with $0F00 clear (C0/A921 unlinked him) and class-7
    // triggers, whose latch C0/A947 stores without linking them (A86B; C0/B0E6 skips them, B0F8). The menu's reload
    // rebuilds the list as C0/286C does (CtSceneMenuReloadObjects).
    if (ok) {
      int w = 0;
      for (int k = 0; k < fm->n; k++) {
        int o = fm->order[k] < 0 ? fm->pObj : fm->order[k];
        if (o < 0 || o >= 64 || dkey[o] == 1) {
          if (dbg.drawListDbg)
            fprintf(stderr, "[drawlist] f%d loc=%03X obj%d (lead %d) is not in $0E00's list: not drawn ($0E01=%02X $0F00=%02X $1100=%02X)\n",
                    fm->frameNo, m7[0x0100] | (m7[0x0101] << 8), o, fm->pObj, o >= 0 && o < 64 ? m7[0x0E01 + o * 2] : 0,
                    o >= 0 && o < 64 ? m7[0x0F00 + o * 2] : 0, o >= 0 && o < 64 ? m7[0x1100 + o * 2] : 0);
          if (fm->sten[k]) fm->nSten--;
          continue;
        }
        fm->order[w] = fm->order[k]; fm->oy[w] = dkey[o]; fm->lay[w] = fm->lay[k]; fm->sten[w] = fm->sten[k]; w++;
      }
      fm->n = w;
    }
    if (!ok && dbg.drawListDbg)
      fprintf(stderr, "[drawlist] f%d loc=%03X the Y sort: $0E00's chain is malformed\n", fm->frameNo, m7[0x0100] | (m7[0x0101] << 8));
  }
}

// main()'s frame loop: a stage's title intro. Moved out unchanged (D8).
static void fieldStageTitleFrame(FieldMain* fm) {
  if (fm->seqOpen > 0 && !fm->raceOn && !fm->endOn && titleIntro.done) {   // (titleIntro keeps the last machine's done flag)
    uint8_t* w = CtWramSys(fieldWram());
    CtTitleIntroDriverReset(&titleIntro, (uint8_t)fm->seqId);     // 302A's teardown `JSR $3177` (skipped for $0384 bit 5)
    CtSceneSequenceDone(fm->f.vm);
    if (fm->seqId == 2) {
      printf("sequence: $7E:34C2 fade done ($038D %02X->00, %d frames) -> $7E:0000=1, reboot\n",
             fm->seqBri0, titleIntro.frame - fm->seqFadeAt);
      // Three posts only: the setup's song ($7E:5AA5), the exit's fade ($34AB) and the stop
      // ($34D5). A fourth would mean C3/09A4's watcher had fired, i.e. $0389 was never latched.
      printf("title-sound: %d post(s), $2143 wait %d frame(s)\n", g_titlePosts, g_titleSpinFrames);
    } else
      printf("sequence: entry %d done ($7E:34E3 -> $7E:0000=1) after %d frames -> reboot\n",
             fm->seqOpen - 1, titleIntro.frame + 1);
    // ...and the load is that same frame's: the reboot's NMI-off stretch runs straight from the end, so its sound posts
    // start STAGE_END_SPC_LEAD past the vblank (the NMI's work to `7E:302A`, 302A -> 303B's `JML C0:0000` with $3177
    // skipped by $0384 bit 5, and C0:0000 -> C0/0B86 -> C0/1B73's JSL). The deferral above (the load's posts before
    // the frame's slice) takes it. A teardown that runs $3177 posts its five resets first, in this frame, and the
    // load's follow them by STAGE_TEARDOWN_SPC_LEAD.
    g_stageRebootLoad = (fm->seqId & 0x20) ? 1 : 2;
    fm->seqOpen = 0;
    FIELD_REBOOT_PEND(w);                                          // 7E:303B JML $C0:0000, $0100 unchanged
  }
}

// main()'s frame loop: the CT_STATEROUND save/load round trip. Moved out unchanged (D8).
static void fieldStateRoundTrip(FieldMain* fm) {
  if (fm->f.vm && dbg.stateRound && fm->frameNo == atoi(dbg.stateRound)) {
    const char* sp = "ct_roundtrip.state";
    uint8_t* w7 = CtWramSys(fieldWram());
    double plr[4] = { fm->px, fm->py, (double)fm->pz, (double)fm->pfac }, plr2[4] = { 0, 0, 0, 0 };
    uint32_t f0 = ctFnv32(w7, 0x20000);
    int saved = fieldStateSave(fm->f.vm, sp, plr);
    for (int i = 0; i < 0x20000; i += 977) w7[i] ^= 0x5A;      // a coprime stride: every page poisoned
    uint32_t fp = ctFnv32(w7, 0x20000);
    int loaded = fieldStateLoad(fm->f.vm, sp, plr2);
    uint32_t f1 = ctFnv32(w7, 0x20000);
    printf("stateroundtrip: f%d save=%s poisoned=%s load=%d image=%s player=(%g,%g)\n",
           fm->frameNo, saved ? "ok" : "FAIL", fp != f0 ? "yes" : "NO", loaded,
           f1 == f0 ? "MATCH" : "DIFFER", plr2[0], plr2[1]);
    fflush(stdout);
    remove(sp);
    fm->running = 0;
  }
}

// main()'s frame loop: the cold reset (C0/000E). Moved out unchanged (D8).
static void fieldColdResetFrame(FieldMain* fm) {
  if (fm->coldResetReq) {
    uint8_t* cw = fieldColdInit(fm->audio, fm->coldResetWhy, fm->frameNo, &fm->coldResetCyc, &fm->coldResetWall);
    fm->coldResetHold = 1; fm->fadeBri = 0;
    // C0/0066 `LDX $0100` -- a field location, since the clear left it 0: the reboot handler's own field arm
    // (`if (rebootReq)`), taken here because that handler has already run this frame. The reset's CPU time is owed
    // as the load's black frames (coldResetCyc), so no host frame may sit between the JML and the load.
    { int rl = cw[0x0100] | (cw[0x0101] << 8), rtx = cw[0x0102], rty = cw[0x0103], rb = cw[0x0104];
      fm->pendKind = 1; fm->pendDest = rl;
      fm->pendX = (rtx * 256 + ((rb & 0x04) ? 0x00 : 0x80)) / 16.0;
      fm->pendY = (rty * 256 + ((rb & 0x08) ? 0x7F : 0xFF)) / 16.0;
      fm->pendTileX = rtx; fm->pendTileY = rty; fm->pendFac = rb & 3;
      fm->pendHasFlags = 1; memcpy(fm->pendFlags, cw + 0x10000, 0x200);
      fm->fade = 1;
      printf("reboot: JML C0:0000 -> loc %03X tile(%d,%d) bits%02X\n", rl, rtx, rty, rb); }
    fm->gameOver = 0; fm->goPhase = 0;
  }
}

// main()'s frame loop: the battle arena's scroll records. Moved out unchanged (D8).
static void fieldArenaScrollFrame(FieldMain* fm) {
  if (fm->arenaShift) {
    CtBattleArenaScrollDelta(CtSceneMem7E(fm->f.vm), CAMH, arenaD, arenaRow);
    static int apartSaid = 0;
    // ...unless the room is BG1 over BG2 with BG1's math against a sub screen of BG2 alone (the one setup measured): then
    // a row is BG2's pixel at BG2's place and BG1's own pixel (the main screen before its math) at BG1's, mixed in the
    // base draw below. BG2 on the sub screen alone (TM 11) is the same mix: a layer is scrolled by its own line records
    // whichever screen it is on. battle_fx_streamer.md.
    { int be = 0, so = 0, hf = 0, both = 0, mt = 0, st = 0, me = 0;
      arenaApartOk = 0;
      if (fm->f.sd && CtFieldSceneMainPre(fm->f.sd, &be, &so, &hf) && CtFieldSceneScreenLayers(fm->f.sd, &mt, &st, &me)
          && (mt & 0x01) && !(mt & 0x04) && (me & 0x07) == 0x01 && (st & 0x07) == 0x02 && !g_bMosOn)
        arenaApartOk = 1; }
    for (int y = 0; y < fm->ch; y++)
      if ((arenaRow[y] == 1 || arenaRow[y] == 2) && arenaApartOk   // one layer on the arena's records, the other on a program's table (the Core's
               && (arenaD[y * 4] != arenaD[y * 4 + 2] || arenaD[y * 4 + 1] != arenaD[y * 4 + 3])) arenaRow[y] = 4;   // waving halo: BG2's line records are the effect program's sines): apart too
      else if (arenaRow[y] != 3) arenaD[y * 4] = arenaD[y * 4 + 1] = 0;   // not the arena's records (the HUD band: drawn by the port itself)
      else if (arenaD[y * 4] != arenaD[y * 4 + 2] || arenaD[y * 4 + 1] != arenaD[y * 4 + 3]) {
        if (!apartSaid) { apartSaid = 1;
          fprintf(stderr, "arena: f%d row %d BG1 moves (%d,%d) and BG2 (%d,%d) -- the field canvas holds both layers in one picture; "
                          "rows like it keep the staged view\n", fm->frameNo, y, arenaD[y * 4], arenaD[y * 4 + 1], arenaD[y * 4 + 2], arenaD[y * 4 + 3]); }
        if (!arenaApartOk) arenaD[y * 4] = arenaD[y * 4 + 1] = 0;
      }
    for (int y = 0; y < fm->ch; y++) {                   // (the mod's lines: the nearest arena row's, towards the middle first)
      if (!fillArena[y] || arenaRow[y] == 3) continue;
      int dir = y < CAMH / 2 ? 1 : -1;
      for (int d = 1; d < CAMH; d++) {
        int a = y + dir * d, b = y - dir * d, s = (a >= 0 && a < CAMH && arenaRow[a] == 3) ? a
                                                  : (b >= 0 && b < CAMH && arenaRow[b] == 3) ? b : -1;
        if (s >= 0) { arenaD[y * 4] = arenaD[s * 4]; arenaD[y * 4 + 1] = arenaD[s * 4 + 1]; break; }
      }
    }
    if (getenv("CT_BATTLE_SHAKETRACE")) {               // the rows the battle scroll moves this frame
      int nz = 0, fy = -1;
      for (int y = 0; y < fm->ch; y++) if (arenaD[y * 4] | arenaD[y * 4 + 1]) { nz++; if (fy < 0) fy = y; }
      if (fm->frameNo % 60 == 0) { int mt = 0, st = 0, me = 0, ap = 0, r2 = 0, mn = 0, mx = 0;
        if (fm->f.sd) CtFieldSceneScreenLayers(fm->f.sd, &mt, &st, &me);
        for (int y = 0; y < fm->ch; y++) { ap += arenaRow[y] >= 3 && (arenaD[y * 4] != arenaD[y * 4 + 2] || arenaD[y * 4 + 1] != arenaD[y * 4 + 3]);
          r2 += arenaRow[y] == 2; if (arenaD[y * 4 + 2] < mn) mn = arenaD[y * 4 + 2]; if (arenaD[y * 4 + 2] > mx) mx = arenaD[y * 4 + 2]; }
        fprintf(stderr, "arenarow f%d row100=%d d=(%d,%d,%d,%d) ok=%d TM=%X TS=%X math=%X apart=%d rows2=%d bg2dx=%d..%d\n", fm->frameNo,
                arenaRow[100], arenaD[400], arenaD[401], arenaD[402], arenaD[403], arenaApartOk, mt, st, me, ap, r2, mn, mx);
        for (int y = 0; y < 5; y++)
          fprintf(stderr, "arenatop f%d row%d=%d d=(%d,%d,%d,%d)\n", fm->frameNo, y, arenaRow[y], arenaD[y * 4], arenaD[y * 4 + 1], arenaD[y * 4 + 2], arenaD[y * 4 + 3]); }
      if (nz) fprintf(stderr, "arenashift f%d rows=%d first=%d (%d,%d)\n", fm->frameNo, nz, fy, arenaD[fy * 4], arenaD[fy * 4 + 1]);
    }
  } else memset(arenaD, 0, sizeof arenaD);
}

// main()'s frame loop: the BG1/BG2 window's picture. Moved out unchanged (D8).
static void fieldBgWindowFrame(FieldMain* fm) {
  if (g_bgWinOn && fm->f.sd) {
    int bw = 0, bh = 0; uint8_t* c3 = NULL; uint8_t* p3 = NULL;
    const int part = g_bgWinMask != 0x03;              // (one of BG1 / BG2 stands inside the window: kept for the sprites' passes)
    uint8_t* b3 = part ? CtFieldSceneBakeLayersOffPrio(fm->f.sd, g_bgWinMask, &bw, &bh, &c3, &p3)
                       : CtFieldSceneBakeLayersOffCov(fm->f.sd, 0x03, &bw, &bh, &c3);
    if (b3 && bw == fm->f.W && bh == fm->f.H)
      for (int y = 0; y < fm->ch; y++)
        for (int x = g_bgWinL[y] + g_fx; x <= g_bgWinR[y] + g_fx && x < fm->cw; x++) {
          if (x < 0) continue;
          const size_t bi = fieldBaseAt(&fm->f, fm->camx + x, fm->camy + y);
          memcpy(fm->fb + ((size_t)y * g_fw + x) * 3, b3 + bi * 3, 3);
          if (c3 && y < CAMH && x < FIELD_WMAX) { g_bgWinLay[(size_t)y * g_fw + x] = c3[bi]; g_bgWinLayOn = 1; }
          CtMotTag(fm->mot, x, y, CT_MOT_BG3); }   // (BG1 and BG2 windowed off: BG3 or the backdrop)
    if (part && b3 && bw == fm->f.W && bh == fm->f.H) { g_bgWinPic = b3; g_bgWinPrio = p3; g_bgWinPicW = bw; g_bgWinPicH = bh; g_tallWinPic = b3; }
    else if (b3 && bw == fm->f.W && bh == fm->f.H && fieldTallOn(fm)) { g_tallWinOwn = b3; g_tallWinPic = b3; free(p3); }
    else { free(b3); free(p3); }
    free(c3);
  }
}

// main()'s frame loop: the BG3 window's picture. Moved out unchanged (D8).
static void fieldBg3WindowFrame(FieldMain* fm) {
  if (g_bg3WinOn && fm->f.sd) {
    int bw = 0, bh = 0; uint8_t* c3 = NULL; uint8_t* p3 = NULL;
    uint8_t* b3 = CtFieldSceneBakeLayersOffPrio(fm->f.sd, 0x04, &bw, &bh, &c3, &p3);
    if (b3 && bw == fm->f.W && bh == fm->f.H) {
      for (int y = 0; y < fm->ch && y < CAMH; y++)
        for (int x = 0; x < fm->cw && x < g_fw; x++) {
          if (!g_bg3WinM[(size_t)y * g_fw + x]) continue;
          const size_t bi = fieldBaseAt(&fm->f, fm->camx + x, fm->camy + y);
          memcpy(fm->fb + ((size_t)y * g_fw + x) * 3, b3 + bi * 3, 3);
          if (c3) { g_bgWinLay[(size_t)y * g_fw + x] = c3[bi]; g_bgWinLayOn = 1; }
        }
      g_bgWinPic = b3; g_bgWinPrio = p3; g_bgWinPicW = bw; g_bgWinPicH = bh; g_bg3WinPicCov = c3; c3 = NULL; g_tallWinPic = b3;
    } else { free(b3); free(p3); g_bg3WinOn = 0; }
    free(c3);
  }
}

// main()'s frame loop: the load's sound posts inside a walked load (field_load_cost.md sec. 17). Moved out unchanged (D8).
static void fieldLoadPostsWalked(FieldMain* fm) {
  if (fm->f.vm && CtSceneLoadPostsPending() && fm->fade == 3 && fm->loadW > 0 && g_loadSpcBaseOn && fm->audio) {
    long tail = fm->loadWalk.party + fm->loadWalk.pass + fm->load9dc3;
    double fapu = 17088.0, apm = 32040.0 * 32.0 / (1364.0 * 262.0 * 60.0);   // APU cycles a frame / a master cycle
    uint32_t gridNext = g_loadSpcBase + (uint32_t)((fm->frameNo - g_loadSpcBaseF + 2) * fapu);   // where the next slices end
    while (CtSceneLoadPostsPending()) {
      long T = fm->loadW - (fm->loadPostTotal - CtSceneLoadPostCycles(0) + tail);   // the CPU work before this JSL
      uint32_t at = g_loadSpcBase + (uint32_t)(((double)LOAD_NMIOFF_AT + (double)T * 357368.0 / CT_LOAD_FRAME_CYCLES) * apm);
      if ((int32_t)(at - gridNext) >= 0) break;          // a later frame's
      CtAudioAdvanceTo(fm->audio, at);
      // The load runs with the NMI off (C0/0B5D) and the screen blank: no NMI, no V-IRQ and no HDMA run steals from C7
      // -- the loader's quiet background, as C0/1B8B's JSL at the load's head is priced -- and the JSL begins on the
      // line the walk's work reached.
      g_loadPostLine = (int)((225L + ((long)LOAD_NMIOFF_AT + (long)((double)T * 357368.0 / CT_LOAD_FRAME_CYCLES)) / 1364L) % 262L);
      if (g_ruleAudio) CtAudioSetEngineMode(fm->audio, 2);
      int sp = CtSceneLoadPostsFlush(fm->f.vm, 1);
      if (g_ruleAudio) CtAudioSetEngineMode(fm->audio, 0);
      g_loadPostLine = -1;
      if (sp >= 0) {
        // The JSL's own wall time: it began where the SPC was advanced to (`at`, the rule's clock), not on the nominal
        // line 12 loadSinkWall counts from -- the driver answers on its tick, so the end is the same line either way and
        // (end - 12) charged the lines before the JSL a second time (leg 78's `10 38`: lines 139-210, not 12-210).
        fm->loadW += (long)((double)CtAudioLastPostCode(fm->audio) * (double)CT_LOAD_FRAME_CYCLES / 357368.0);
        int h = ct_nmi_wait_frames(fm->loadW) - 1;
        fm->loadHold += h - fm->loadW0; fm->loadW0 = h;
      }
      if (getenv("CT_LOADCOST")) printf("loadpost: f%d 1 JSL at APU %u (W %ld), %d frame(s) before the load's end, %d crossed\n",
                                        fm->frameNo, at, T, fm->loadHold, sp >= 0 ? sp >> 10 : 0);
    }
  }
}

// main()'s frame loop: the load's sound posts outside a walked load. Moved out unchanged (D8).
static void fieldLoadPostsFrame(FieldMain* fm) {
  if (fm->f.vm && CtSceneLoadPostsPending() && !(fm->fade == 3 && fm->loadW > 0 && g_loadSpcBaseOn && fm->audio)) {
    int np = CtSceneLoadPostsPending(), due = 0;
    if (fm->fade != 3) due = np;
    else {
      // ...and on a walked load, everything the ROM runs after the init runner: C0/9DC3's arm (C0/5926), slot 1 and C2/8004
      // (C0/56C8 / C0/56CF) and C0/2848's pass to C0/0B38 -- the frames the hold still counts after the object pass.
      long tail = fm->loadW > 0 ? fm->loadWalk.party + fm->loadWalk.pass + fm->load9dc3 : 0;
      while (due < np && (fm->loadPostTotal - CtSceneLoadPostCycles(due) + tail) / CT_LOAD_FRAME_CYCLES >= fm->loadHold) due++;
    }
    if (due) {
      const int quiet = fm->fade == 3 && g_ruleAudio && fm->audio;   // (inside the load's black: NMI off, as above)
      if (quiet) CtAudioSetEngineMode(fm->audio, 2);
      int sp = CtSceneLoadPostsFlush(fm->f.vm, due);
      if (quiet) CtAudioSetEngineMode(fm->audio, 0);
      // The frames those JSLs crossed are the load's too (an init script's song upload): the black holds for them, as
      // it holds for C0/1B8B's above, and the SPC time they ran ahead is what those frames stand still for (audio.c).
      // A walked load's W takes their time whole -- the fraction too: the hold is ct_nmi_wait_frames of the new W.
      if (sp >= 0 && fm->fade == 3 && fm->loadW > 0) {
        fm->loadW += (long)((double)loadSinkWall(sp) * (double)CT_LOAD_FRAME_CYCLES / 357368.0);
        int h = ct_nmi_wait_frames(fm->loadW) - 1;
        fm->loadHold += h - fm->loadW0; fm->loadW0 = h;
      }
      else if (sp >= 0 && fm->fade == 3) fm->loadHold += sp >> 10;
      if (getenv("CT_LOADCOST")) printf("loadpost: f%d %d JSL(s), %d frame(s) before the load's end, %d crossed\n", fm->frameNo,
                                        due, fm->fade == 3 ? fm->loadHold : 0, sp >= 0 ? sp >> 10 : 0);
    }
  }
}

// main()'s frame loop: the loader's C8 arm (reboot / load). Moved out unchanged (D8).
static void fieldLoaderFrame(FieldMain* fm) {
  if (fm->ldrRebootPend != -2 && fm->ldrArg >= 0 && !fm->ldrDone) {
    if (fm->ldrRebootPend == -3) {
      // C2/8000 with A = 0 on a blank cart (the arm above): the wipe, $7F0061 = 1, $30:7FE2/7FE1 = 0, then
      // C2/832F; the shell never opens.
      uint8_t* w = CtWramSys(fieldWram());
      { int ly = w[0x0197] | (w[0x0198] << 8);         // C0/0CED JSR C0/011B first, as on every C8 arm: the lead's
        if (ly & 0x80) { w[0x102] = w[(0x1801 + ly) & 0xFFFF]; w[0x103] = w[(0x1881 + ly) & 0xFFFF];   // tile and
                         w[0x104] = w[(0x1600 + ly) & 0xFFFF]; }                                     // facing,
        else { w[0x102] = (uint8_t)((int)fm->px >> 4); w[0x103] = (uint8_t)((int)fm->py >> 4); w[0x104] = (uint8_t)fm->pfac; } }
      CtMenuNewGameWipe(w, ctCharBase, (long)sizeof ctCharBase);
      w[0x10000 + 0x61] = 1;
      { uint8_t* sr = fieldSram(); sr[0x1FE2] = 0; sr[0x1FE1] = 0; }
      if (fm->selftest) printf("loader: blank cart -> C2/956E wipe, $7F0061=1, reboot (C2/832F)\n");
      fm->ldrRebootPend = -1;
    }
    fm->rebootReq = 1; fm->rebootLoaded = fm->ldrRebootPend; fm->ldrRebootPend = -2;
    fm->ldrDone = 1; fm->ldrCur = -1;
  } else if (fm->ldrArg < 0) fm->ldrDone = 0;                     // the shell closed -> re-arm for the next one
}

// main()'s frame loop: the BG3 caption plane (field_caption_plane.md). Moved out unchanged (D8).
static void fieldBg3PlaneFrame(FieldMain* fm) {
  if (g_bg3Plane && fm->f.sd && fm->f.vm && !fm->battlePhase) {
    int mt = 0, st = 0, me = 0;
    CtFieldSceneScreenLayers(fm->f.sd, &mt, &st, &me);
    const uint8_t* s7p = CtSceneMem7E(fm->f.vm);
    mt = CtVmHdmaAhead(s7p, 0x1520); st = CtVmHdmaAhead(s7p, 0x1521);   // TM / TS as channel 4 ships them (FD/C1AD), not the map's flags
    if (mt & 0x04) {
      int o2x, o2y, o3x, o3y; CtSceneLayerOffsets(fm->f.vm, &o2x, &o2y, &o3x, &o3y);
      fm->bg3Plane = 1; fm->bg3H = fm->camx + o3x; fm->bg3V = fm->camy + o3y;            // (camy already carries the +1 line)
      fm->mot->bg3X = fm->bg3H; fm->mot->bg3Y = fm->bg3V;
      if (getenv("CT_CAPTIONTRACE"))
        printf("caption: f%d plane BG3SC %02X TM %02X scroll (%d,%d) cam (%d,%d) word@7000+0E*32+0B %04X cgram13 %02X%02X\n",
               fm->frameNo, s7p[0x114F2], mt, fm->bg3H, fm->bg3V, fm->camx, fm->camy, g_fieldVram[0x7000 + 0x0E * 32 + 0x0B],
               g_fieldCgram[27], g_fieldCgram[26]);
      static int mathSaid = 0;
      if (((st | me) & 0x04) && !mathSaid) { mathSaid = 1;
        fprintf(stderr, "caption plane: BG3 is on the sub screen or under colour math here (TS %X, math %X) -- drawn "
                        "as a plain main-screen layer, the math is not modelled\n", st, me); }
      int cvW = 0, cvH = 0; const uint8_t* cvs = CtFieldSceneCoverage(fm->f.sd, &cvW, &cvH);
      for (int y = 0; y < fm->ch; y++) {
        const uint8_t* row = NULL;
        if (cvs && cvW == fm->f.W && cvH == fm->f.H) row = cvs + (fieldBaseAt(&fm->f, 0, fm->camy + y) / (size_t)fm->f.W) * (size_t)fm->f.W;
        fieldBg3PlaneRow(fm->fb, y, fm->bg3V + y, fm->bg3H, 0, CtSceneMem7E(fm->f.vm), row, cvW, fm->camx);
      }
    }
  }
}

// main()'s frame loop: the choice box's page. Moved out unchanged (D8).
static void fieldChoiceBoxDraw(FieldMain* fm) {
  if ((fm->tbActive && fm->isChoice) || (!fm->tbActive && fm->tbClose && fm->tbWasChoice)) {
    int ss = fm->tbPageStart[fm->tbPage], se = (fm->tbPage + 1 < fm->tbN) ? fm->tbPageStart[fm->tbPage + 1] : fm->tbStrLen;
    int pl = (fm->tbStr) ? pageChars(fm->tbStr, ss, se) : 0;
    int oF = -1, oL = -1;                            // cursor only on the option page (last \f-page), via operand2
    int onOpt = (fm->f.vm && fm->tbPage == fm->tbN - 1 && CtSceneTextboxOptLines(fm->f.vm, &oF, &oL));
    tbCream = 1; g_tbTextCgram = fm->f.vm ? g_fieldCgram : NULL;
    tbAnimBand = fm->tbAnim >= 40 ? (1 << 20) : fm->tbAnim;
    // ...and it keeps its text while it shrinks, clipped by the window band (tbAnimBand), as the oracle shows.
    // The hand is the one C0/F05E last put into BG3 from the field's IRQ (fieldIrqHand): at window line $0163 once
    // C0/2029-202F arm the cursor ($0163 = $0164, $0162 = 2, state 7's first tick), gone after C0/1AFE retires it.
    (void)pl; (void)fm->choiceSel;
    int fdy = fillBoxBegin(fm->fb, fm->tbTop, TB_H);
    drawChoiceBox(fm->fb, fm->font, fm->tbStr, fm->tbStrLen, fm->tbSlotPos, fm->tbSlotN, ss, se, onOpt ? g_dlgHandRow - oF : 0,
                  onOpt && g_dlgHandRow >= 0, fm->tbTop <= TB_TOPY, onOpt ? oF : -1);
    fillBoxEnd(fm->fb, fdy);
    tbCream = 0; g_tbTextCgram = NULL;
    tbAnimBand = 1 << 20;
  } else if (fm->tbActive || fm->tbClose) {          // tbClose: the window survives the VM's flag for the ramp.
    tbCream = 1; g_tbTextCgram = fm->f.vm ? g_fieldCgram : NULL;   // isChoice is 0 whenever tbActive is 0, so a closing choice
    tbAnimBand = fm->tbAnim >= 40 ? (1 << 20) : fm->tbAnim;   // box lands here too and shrinks as a plain window
    int fdy = fillBoxBegin(fm->fb, fm->tbTop, TB_H);
    drawCtWindow(fm->fb, fm->tbTop, TB_H);           // the text is what VRAM holds, clipped by the band (as a decision
    drawTbSlots(fm->fb, fm->font, fm->tbStr, fm->tbStrLen, fm->tbSlotPos, fm->tbSlotN, fm->tbTop);   // box's always was)
    fillBoxEnd(fm->fb, fdy);
    tbCream = 0; g_tbTextCgram = NULL;
    tbAnimBand = 1 << 20;
  }
}

// main()'s frame loop: the battle HUD's strip and band. Moved out unchanged (D8).
static void fieldBattleHudFrame(FieldMain* fm) {
  if (fm->battlePhase) {
    // The strip is drawn from its VRAM image (what the battle NMI uploaded, CtBattleStripVram); the band from the
    // live HDMA tables.
    uint8_t* bs2 = CtSceneMem7E(fm->f.vm);
    // With a field shot armed, measure the iris band on this compose the same way the --renderwram
    // path does -- snapshot, draw, report which rows changed -- so the shot's line names the band and
    // therefore the arm frame, instead of hiding both inside a whole-frame hash.
    uint8_t* bpre = getenv("CT_BATTLESHOT_FIELD") ? (uint8_t*)malloc((size_t)CAMW * CAMH * 3) : NULL;
    if (bpre) memcpy(bpre, fm->fb, (size_t)CAMW * CAMH * 3);
    int fdy = fillBoxBegin(fm->fb, CT_BHUD_Y0 + (battleWindowsBottom(bs2) ? 0 : (CT_BHUD_Y0_TOP - CT_BHUD_Y0)), CT_BHUD_H);
    CtBattleHudRender(fm->fb, bs2, g_bStripOn ? g_bStripShown : CtBattleStripVram(&fm->liveHost));   // (the image the NMI uploaded)
    fillBoxEnd(fm->fb, fdy);
    if (bpre) {
      int bt = -1, bb2 = -1;
      for (int y = 0; y < CAMH; y++)
        if (memcmp(bpre + (size_t)y * CAMW * 3, fm->fb + (size_t)y * CAMW * 3, (size_t)CAMW * 3)) {
          if (bt < 0) bt = y;
          bb2 = y;
        }
      if (bt < 0) snprintf(g_bhudShotBand, sizeof g_bhudShotBand, " hudband=none");
      else        snprintf(g_bhudShotBand, sizeof g_bhudShotBand, " hudband=%d..%d(%d)", bt, bb2, bb2 - bt + 1);
      free(bpre);
    }
  }
}

// main()'s frame loop: the --battletest shot on the frame the battle resolves. Moved out unchanged (D8).
static void fieldBattleTestShot(FieldMain* fm) {
  if (fm->battleTest && fm->btBattleFrame && fm->btBattleFrame == fm->frameNo) {
    const char* bsp = getenv("CT_BATTLESHOT");
    // CT_BATTLESHOT_AT or CT_BATTLESHOT_ON (fieldBattleConsumer/battleShotAtCb) already claimed this path for a
    // mid-fight frame; skip this post-resolve dump so it does not overwrite that capture.
    if (bsp && !getenv("CT_BATTLESHOT_AT") && !getenv("CT_BATTLESHOT_ON")) {
      // State-driven phase, keyed on $95D5 != 0xFF (battle_hud_render.md addendum 3 sec. D + addendum 4 sec. H: neither
      // gate references $A013), as the live-overlay site above: $95D5 = 0xFF (the DEBUGEND=60 resolve, a real HP-kill
      // victory) -> phase 0; a held no-input command leaves a PC there -> phase 1. CT_BATTLEHUD_PHASE overrides.
      uint8_t* bs3 = CtSceneMem7E(fm->f.vm);
      int bhPhase = (bs3[0x95D5] < 3) ? 1 : 0;
      { const char* bp = getenv("CT_BATTLEHUD_PHASE"); if (bp) bhPhase = atoi(bp); }
      // This post-resolve render is a test composition (the ROM draws no strip here): the strip as the battle's
      // last NMI upload left it in VRAM (CtBattleStripVram) -- C0/0905 has already put the field's object page,
      // $0B40 among it, back in WRAM (fieldBattleFinish), which VRAM does not see.
      CtBattleHudRender(fm->fb, bs3, CtBattleStripVram(&fm->liveHost));
      FILE* of = fopen(bsp, "wb");
      if (of) { uint32_t wh[2] = { (uint32_t)CAMW, (uint32_t)CAMH };
                fwrite(wh, 4, 2, of); fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, of); fclose(of); }
      uint32_t bfnv = 2166136261u;
      for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) bfnv = (bfnv ^ fm->fb[i]) * 16777619u;
      printf("battlehud: fnv=%08X phase=%d\n", bfnv, bhPhase);
    }
  }
}

// main()'s frame loop: a stage that ended (race / ending): the reboot through C0/0066. Moved out unchanged (D8).
static void fieldStageEndReboot(FieldMain* fm) {
  if (fm->seqOpen > 0 && ((fm->raceOn && fm->raceEnded) || (fm->endOn && fm->endOn != 4 && fm->endEnded))) {
    uint8_t* w = CtWramSys(fieldWram());
    CtRaceIo rio = raceIoFor(w);
    int st = fm->raceOn ? fm->raceEnded : fm->endEnded;
    if (fm->raceOn) CtRaceStageClose(w, &rio);
    else if (fm->endOn == 2) CtEntry3StageClose(w, &rio); else if (fm->endOn == 3) CtEntry4StageClose(w, &rio);
    else if (fm->endOn == 5) CtEntry6StageClose(w, &rio);
    else if (fm->endOn == 6) CtEntry5StageClose(w, &rio);
    else CtEndingStageClose(w, &rio);
    CtSceneSequenceDone(fm->f.vm);
    // One VRAM: what the stage left in the PPU is what the field's next load finds (sequence_table.md 11.11: the credits'
    // text tilemap under 06B's second BG1 half), so a stage that drew takes its image back to the field's.
    if (fm->raceOn || (fm->endOn >= 2 && fm->endOn <= 6) || (fm->endOn == 1 && CtEndingPicHas(w[0x0384])))
      { memcpy(g_fieldVram, g_stagePic.p.vram, sizeof g_fieldVram); fieldLowKnown(0x1000, 0x1000, 1); }
    fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget();                          // (a stage's VRAM is not the field's tilemaps)
    printf("sequence: entry %d (native) ended after %d frames from C3:0000\n", w[0x0384] & 0x1F, fm->frameNo - fm->seqOpenFrame + 1);
    printf("sequence: the %s ended (%s) -> reboot into loc %03X\n", fm->raceOn ? "race" : fm->endOn == 2 ? "panorama" : fm->endOn == 3 ? "fall"
           : fm->endOn == 5 ? "Epoch's dive" : "ending", st == 2 ? "soft reset" : "$7E:0000=1", w[0x0100] | (w[0x0101] << 8));
    fm->seqOpen = 0; fm->raceOn = 0; fm->raceEnded = 0; fm->endOn = 0; fm->endEnded = 0;
    FIELD_REBOOT_PEND(w);                                          // 7E:303F JML $C0:0000
  }
}

// main()'s frame loop: the X press that opens the menu (C2/3567, C0/2783). Moved out unchanged (D8).
static void fieldMenuOpenInput(FieldMain* fm) {
  {
    int xHeld = (fieldKeyPad() & PAD_X) ? 1 : 0;
    if (fm->wsMenu) xHeld = 1;                                 // drive-script 'm' = the X key
    if (fm->selftest && fm->menuTest && fm->frameNo == 0) xHeld = 1;   // --menutest: scripted X press at f0 - the seeded
                                                           // gato capture's script E3-locks explore on its
                                                           // first VM visit, and the ROM polls the buttons
                                                           // (C0/00A1) before the VM pass (C0/00BF), so f0
                                                           // is the oracle's own open window
    int xEdge = xHeld && !fm->prevXBtn;
    fm->prevXBtn = xHeld;
    int xFire = fm->inWorld ? xHeld : xEdge;                   // C2/3572 held vs C0/1920 edge
    int modGate = fm->inWorld
        ? (fm->s7[0x027C] == 1)                                // C2/356A CMP #01 -- free roam only. $027C is a
                                                           //   live state byte: the world
                                                           //   block writes 1 (the world-init script's op-0x13
                                                           //   poke, C2/12C8) in free roam and 0 (the C2/2C20
                                                           //   world-load value) in cutscene mode.
        : (fm->f.vm && CtSceneExplore(fm->f.vm)                    // C0/192F: $011F != 0
           && fm->s7[0x162] == 0                               // $0162 == 0
           && fm->s7[0x110] == 0                               // $0110 == 0
           && !CtSceneOffMainLoop(fm->f.vm));                  // C0/00A1 runs only inside C0/0097's loop
    if (xEdge && fm->menuPhase == 0 && getenv("CT_MENUGATE"))  // trace: every X press and the gate's inputs
      printf("menugate-x: f%d ow=%d offloop=%d (seq=%d shell=%d name=%d) explore=%d $0162=%02X $0110=%02X fade=%d"
             " battle=%d -> %s\n",
             fm->frameNo, fm->inWorld, fm->f.vm ? CtSceneOffMainLoop(fm->f.vm) : -1, fm->f.vm ? CtSceneSequence(fm->f.vm) : -1,
             fm->f.vm ? CtSceneLoader(fm->f.vm) : -1, fm->f.vm ? CtSceneNaming(fm->f.vm) : -1, fm->f.vm ? CtSceneExplore(fm->f.vm) : -1,
             fm->s7[0x162], fm->s7[0x110], fm->fade, fm->battlePhase,
             (!fm->battlePhase && xFire && !fm->gameOver && fm->menuFb && modGate && !fm->fade && !fm->pendKind) ? "OPEN" : "refused");
    // In the Epoch the lead's handler is not the poll (C2/3572 is module 0's): the Epoch's own C2/44B7 reads the pad and its
    // X (C2/45BD) writes the same `$027C = 5` -- so on the map the menu opens on the module-0 poll, or on that store.
    int owEpochMenu = fm->inWorld && fm->s7[0x027E] != 0 && fm->s7[0x027C] == 5;
    if (fm->inWorld && fm->s7[0x027E] != 0) xFire = 0;
    if (fm->menuPhase == 0 && !fm->battlePhase && (xFire || owEpochMenu) && !fm->gameOver && fm->menuFb
        && (modGate || owEpochMenu)
        && !fm->fade && !fm->pendKind) {                           // engine transfer boundary (see above)
      fm->menuPhase = 1; fm->menuT = fieldMenuFadeT0(fm->menuTest ? NULL : fm->f.vm, fm->inWorld);
      fm->menuSaveHoverPanel = -1;
      // C2/99D9 `LDA $0D88 / BNE`: the Config's cursor memory ($0D88, bit 5 of the packed $2990 as C2/9350 packs it;
      // C2/8133 unpacks it at C+15, but the ribbon's option already sets the builder's yields at the switch). Off,
      // $0411 / $0412 / $0413 / $041A are zeroed and the ribbon opens on Equip; on, they stand.
      int curMem = (fm->s7[0x2990] >> 5) & 1;
      if (!curMem) { fm->s7[0x0411] = fm->s7[0x0412] = fm->s7[0x0413] = fm->s7[0x041A] = 0; }
      fm->menuOpt = fm->s7[0x0411] < 6 ? fm->s7[0x0411] : 0;           // ribbon opens on $0411 (Equip/Status unless remembered)
      { const char* mo = getenv("CT_MENUOPT"); if (mo) fm->menuOpt = atoi(mo); }   // test only: force the initial option
      fm->menuScreen = 0;                                      // ...on the ribbon (C2/8076: mode-1 $0067=0)
      fm->menuStatSlot = 0;                                    // char-select cursor defaults to the lead (slot 0);
      for (int k = 0; k < 3; k++) if (!(fm->s7[0x2980 + k] & 0x80)) { fm->menuStatSlot = k; break; }  // it persists across
      if (curMem) fm->menuStatSlot = (fm->s7[0x0412] + fm->s7[0x0413]) % 3;   // (remembered: C2/99EA `LDA $0412 / ADC $0413`)
      fm->menuStat0412 = fm->menuStatDimSlot = fm->menuStatSlot;
                                                           //   enter/back-out and only resets on a ribbon tab change
      if (fm->inWorld) {
        fm->s7[0x027C] = 5;                                    // C2/35F3 `LDA #05 / STA $027C` -- the poll's only
                                                           // effect. The overworld never writes $0407, so the
                                                           // play clock keeps ticking across the whole menu
                                                           // (measured: $0407 stays 00 through the open).
      } else {
        // The frame's own tick first: C2/85AE runs in the NMI at this frame's head (the field's call below stands for
        // it), and C0/1946 is the main loop's, after it, so the play clock ($0400) ticks once more before $0407 stops it.
        if (!fm->battlePhase && fm->f.vm && !fm->coldResetHold && fm->seqOpen <= 0 && fm->gwPhase != 3 && !fm->loadFadeEntry)
          CtMenuClockTick(fm->s7);   // (a stage's exit frame has no X press)
        fm->s7[0x407] = 0xFF;                                  // C0/1946: pause mailbox (halts the play clock)
        memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);       // freeze the field frame: the entry fade C0/193E
                                                           // is a synchronous EC60 loop (the field is halted).
                                                           // The overworld fade is not synchronous: its 17 frames
                                                           // (C2/252F `LDX #0011 / JSR C2/0454`) run the object array
                                                           // live, so that path keeps rendering the world.
        if (fm->menuTest) mtSnapshot(fm->f.vm, fm->px, fm->py, fm->pz, fm->pfac, &fm->mtPre);
      }
    }
  }
}

// main()'s frame loop: a newly opened box: its string, layout and window position. Moved out unchanged (D8).
static void fieldTextboxOpenFrame(FieldMain* fm) {
  if (fm->tbActive) {
    if (fm->tbIndex != fm->tbLastIdx || fm->tbTable != fm->tbLastTbl) {
      fm->tbStrLen = 0;
      fm->tbStr = (fm->tbTable >= 0) ? CtAssetString(&fm->assets, CT_ASSET_DIALOGUE, (uint32_t)fm->tbTable, fm->tbIndex, &fm->tbStrLen) : NULL;
      if (fm->chestBox) { fm->tbStr = g_chestMsg; fm->tbStrLen = g_chestMsgLen; }   // $DE:FF00 entry, already decoded
      static char tbConvBuf[4096];
      if (fm->tbStr) { fm->tbStrLen = tbConvert(fm->tbStr, fm->tbStrLen, tbConvBuf, sizeof tbConvBuf); fm->tbStr = tbConvBuf; }
      // Substitute the character-name variables before layout: the dialogue carries name
      // markers ('\x01'+code, see assets/text.py) for the control codes 0x13-0x20; expand
      // them to the live names from the engine's name table (party codes 0x1B-0x1D read the
      // active party), as the ROM's text decoder does at render time.
      static char tbNameBuf[4096];
      if (fm->tbStr) { fm->tbStrLen = CtResolveNames(tbConvBuf, fm->tbStrLen, tbNameBuf, sizeof tbNameBuf, fm->f.vm); fm->tbStr = tbNameBuf; }
      fm->tbNPause = 0; fm->tbPauseNext = 0; fm->tbAutoEnd = 0;
      if (fm->tbStr) fm->tbStrLen = tbStripPauses(tbNameBuf, fm->tbStrLen, fm->tbPausePos, fm->tbPauseArg, &fm->tbNPause, &fm->tbAutoEnd);
      if (fm->tbStr && dbg.tbText) { fprintf(stderr, "[tbtext] '%.*s'\n", fm->tbStrLen, fm->tbStr); }  // probe: resolved box text
      // a decision box pages only at a page code (the prompt pages, then the options page with the
      // cursor); plain text lays out as lines, four to a window
      fm->tbNL = (fm->tbStr) ? layoutLines(fm->font, fm->tbStr, fm->tbStrLen, fm->tbLS, fm->tbLB, 160) : 1;  // always: the
      fm->tbLS[0] = 0; fm->tbLB[0] = 0;                     // choice may demote to plain text later
      fm->tbN = 1; fm->tbPageStart[0] = 0;            // page model: always seeded (plain text
                                              // reads tbPageStart[0] too)
      if (fm->isChoice && fm->tbStr && choiceOptions(fm->tbStr, 0, fm->tbStrLen) > 0) {
        for (int i = 0; i < fm->tbStrLen && fm->tbN < 40; i++) if (TB_PGBRK(fm->tbStr[i])) fm->tbPageStart[fm->tbN++] = i + 1;
      } else fm->isChoice = 0;
      // Every box ramps open, the first one included: $0127 is 0 after a location load and C0/1FF8 ramps
      // every box (headless runs too).
      fm->tbPage = 0; fm->tbLine = 0; fm->tbAdv = 0; fm->tbReveal = 0; fm->tbLineStepDue = 0; fm->tbBreakAt = -1;
      fm->tbPageFollowed = 0; fm->tbBufPos = -1; fm->tbBufN = 0;
      for (int k = 0; k < 4; k++) { fm->tbSlotPos[k] = -1; fm->tbSlotN[k] = 0; }   // the open ramp blanks all four (1FB4/1FC0)
      if (fm->f.vm && fm->tbStr) { const uint8_t* sx = CtSceneMem7E(fm->f.vm);
        if (sx && sx[0x0129] == 7) {                 // a seed taken while the box waits: its VRAM holds the whole window
          int pos = fm->isChoice ? fm->tbPageStart[0] : 0;
          for (int k = 0; k < 4 && pos <= fm->tbStrLen; k++) {
            int e = pos, nv = 0;
            while (e < fm->tbStrLen && fm->tbStr[e] != '\n' && !TB_PGBRK(fm->tbStr[e])) { if (fm->tbStr[e] != TB_IND) nv++; e++; }
            fm->tbSlotPos[k] = pos; fm->tbSlotN[k] = nv;
            if (e >= fm->tbStrLen || TB_PGBRK(fm->tbStr[e])) break;
            pos = e + 1;
          } } }
      // A box laid out while the machine is already in state 7 (a WRAM seed, an F5/F9 restore mid-box)
      // skipped the typewriter and so CtSceneTextboxRevealDone, the one writer of $0215 once the window
      // is open. A stale 00 there would arm a decision's cursor on page 0, so recompute it from the page
      // model as the reveal's end would: non-zero while a page still follows.
      if (fm->f.vm) { uint8_t* px = CtSceneMem7E(fm->f.vm);
                  if (px && px[0x0129] == 7) px[0x0215] = (uint8_t)((fm->tbN > 1) ? 0x0B : 0x00); }
      fm->choiceSel = fm->selftest ? fm->chooseSel : 0; fm->tbLastIdx = fm->tbIndex; fm->tbLastTbl = fm->tbTable;
      int tbOp = fm->chestBox ? 0xBB : CtSceneTextboxOp(fm->f.vm);   // a treasure box is always auto
      // Auto (0xBB/0xC0) keys on the speaker's screen Y, threshold 128 (C0/1FCD: bit 7 of
      // $0A80,speaker; >= 128 means the speaker is in the bottom half -> box at the top).
      int spkObj = fm->chestBox ? -1 : CtSceneTextboxObj(fm->f.vm);  // ...keyed on the player's own screen half
      int spkSy = (int)fm->py - fm->lastCamY;              // fallback: the player
      if (spkObj >= 0) {
        int pl, sp, ax, ay, fa;
        CtSceneActor(fm->f.vm, spkObj, &pl, &sp, &ax, &ay, &fa);
        if (pl) spkSy = ay - fm->lastCamY;
      }
      fm->tbTop = (tbOp == 0xC1 || tbOp == 0xC3) ? TB_TOPY
            : (tbOp == 0xC2 || tbOp == 0xC4) ? TB_BOTY
            : (((spkSy & 0xFF) >= 128) ? TB_TOPY : TB_BOTY);
    } else if (fm->isChoice && !(fm->tbStr && choiceOptions(fm->tbStr, 0, fm->tbStrLen) > 0)) fm->isChoice = 0;  // length-3 op but plain text
  } else fm->tbLastIdx = -1;
}

// main()'s frame loop: the widescreen's off-view anim latch (C0/A902). Moved out unchanged (D8).
static void fieldWideLatchFrame(FieldMain* fm) {
  if (fm->wideW > CAMW && fm->f.vm && !fm->battleCompose) {
    int romList[64] = {0};
    for (int k = 0; k < fm->n; k++) { int o = fm->order[k] < 0 ? fm->pObj : fm->order[k]; if (o >= 0 && o < 64 && !fm->sten[k]) romList[o] = 1; }
    for (int o = 0; o < fm->nact && o < 64; o++) {   // (the lead too: a scene walks it out of the window like any object --
      int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);   //  Crono in 0BA's attract, gone in the left side)
      int shown = fm->sideShown[o]; fm->sideShown[o] = 0;
      int sx = ax - fm->camx, sy = ay - fm->camy;
      int held = pl && shown && !romList[o] && (sx < fm->wideX || sx >= fm->wideX + CAMW);
      if (pl && !held) { memset(&fm->sidePlay[o], 0, sizeof fm->sidePlay[o]); continue; }   // latched: the ROM's, in the list below
      const uint8_t* w7 = CtSceneMem7E(fm->f.vm);
      int cls = w7[0x1100 + o * 2], vis = w7[0x1A81 + o * 2];
      if (cls == 7 || cls == 8 || (cls & 0x80) || !vis || (vis & 0x80)) continue;
      // The window's own band is the ROM's, by its latch (C0/B127 latches by tiles, a frame after the crossing): an
      // object the sides drew last frame stays theirs until the ROM latches it, and an unlatched one whose sprite cannot
      // reach the 256 view (24 px either side of its foot) is the sides' whatever the band says.
      if (sx > fm->wideX - 24 && sx < fm->wideX + CAMW + 24 && !shown) continue;
      if (sx < -48 || sx >= fm->wideW + 48 || sy < -16 || sy >= CAMH + 64) continue;
      int tf = (w7[0x0C00 + o * 2] & 0x30) == 0x30, bf = (w7[0x0C01 + o * 2] & 0x30) == 0x30;
      int am, ai, ail, alp, ast, agen = CtSceneActorAnim(fm->f.vm, o, &am, &ai, &ail, &alp, &ast);
      uint32_t al = 0; const uint8_t* an = CtAssetGet(&fm->assets, CT_ASSET_SPRITEANIM, (uint32_t)sp, &al);
      int af = an ? animTickActor(&fm->sidePlay[o], an, al, am, ai, ail, alp, ast, agen, CtSceneActorMoving(fm->f.vm, o), 0,
                                  CtSceneActorMoveAnim(fm->f.vm, o), fa, NULL) : (fm->actorAf[o] < 0 ? 0 : fm->actorAf[o]);        g_motOwn = CtMotSprite(fm->mot, o, ax, ay);
      drawSprite(&fm->assets, fm->fb, fm->sidx, fm->spal, sp, af, sx, sy, fm->front, tf, bf, 0, 0, 0, 0, 0, NULL, 0, NULL, NULL, NULL);
      fm->sideShown[o] = 1;
    }
  }
}

// main()'s frame loop: C0/2824's end of the field's return from the menu (C0/2842-2844). Moved out unchanged (D8).
static void fieldResumeEnd(FieldMain* fm) {
  if (fm->fieldResume && fm->menuT >= 15) {
    uint8_t* s7r = CtSceneMem7E(fm->f.vm);
    fm->menuPhase = 0; mbClose();
    s7r[0x407] = 0;                                        // C0/2844 STZ $0407 (resume complete)
    if (fm->menuShopOn || fm->menuSavePtOn) {                      // C0/0D33-0D39: $0117 bit6 off, $0118 bit6 on -> the
      const char* what = fm->menuSavePtOn ? "savepoint" : "shop";
      fm->menuShopOn = 0; fm->menuSavePtOn = 0; fm->menuScreen = 0;    //   op's next visit steps over it (C0/3774)
      CtSceneShopDone(fm->f.vm);
      if (getenv("CT_SHOPTRACE")) printf("%s: f%d closed, script resumes\n", what, fm->frameNo);
    }
    if (fm->menuNameOn) {                                      // the same C0/0D33-0D39 handshake: the op's next visit
      fm->menuNameOn = 0; fm->menuScreen = 0;                      //   steps over it and the script goes on
      CtSceneNameDone(fm->f.vm);
      if (getenv("CT_NAMETRACE")) printf("naming: f%d closed, script resumes\n", fm->frameNo);
    }
    if (fm->menuExchOn) {                                      // C0/19EB-19F7 (the Y path's return, `C8 00`'s too): $0117
      if (fm->menuExchOn == 2) CtSceneShopDone(fm->f.vm);          //   bit6 -> $0118 bit6, so a parked `C8 00` steps over
      if (getenv("CT_SHOPTRACE")) printf("exchange: f%d closed, party %02X %02X %02X\n", fm->frameNo,
                                         s7r[0x2980], s7r[0x2981], s7r[0x2982]);
      fm->menuExchOn = 0; fm->menuExchMhOk = 0; fm->menuExch68 = 0; fm->menuExchSong = 0; fm->menuExchHold = 0; fm->menuExchTail = 0; fm->menuExchWaveP = -1; CtMenuExchFigure(0); fm->menuScreen = 0;
    }
    if (fm->menuTest) {
      printf("menutest: %s (panels %d, hp %d/%d %d/%d, resume %s)\n",
             (fm->mtDataOk && fm->mtResumeOk && fm->mtItemOk && fm->mtStatusOk && fm->mtTechOk && fm->mtConfigOk && fm->mtFormOk && fm->mtSaveOk) ? "PASS" : "FAIL",
             fm->mtNp, fm->mtHp[0], fm->mtHp[1], fm->mtHp[2], fm->mtHp[3],
             fm->mtResumeOk ? "byte-identical" : "DIVERGED");
      fm->running = 0;
    }
  }
}

// main()'s frame loop: the door machine C0/0D3E ($0117 bit 4 / $015B). Moved out unchanged (D8).
static void fieldDoorFrame(FieldMain* fm) {
  if (fm->f.vm && fm->f.sd && !fm->battlePhase && !fm->inWorld && fm->menuPhase == 0 && !fm->inLoadFade && CtSceneShop(fm->f.vm) < 0 &&
      fm->mlHead && !(CtSceneMem7E(fm->f.vm)[0x0117] & 0x80)) {
    int dirty = 0;
    // The door machine, C0/0D3E. The collision commit raises $0117 bit 4 with the tile index in $015B when the tile
    // has prop1 bit 4 (C0/9D35, collision.c). The consumer clears the bit and bumps the door's block (CtWramDoorOpen =
    // the five C0/0D78..1454 handlers); `dirty` only when the metatile was a door (the ROM's 16DC fall-through).
    if (g_collRam[0x0117] & 0x10) {
      g_collRam[0x0117] &= (uint8_t)~0x10;            // 0D45 LDA #10 / TRB $17
      int di = g_collRam[0x015B] | (g_collRam[0x015C] << 8);
      // 0D49 JSR C0/28C0: the request's tile goes into the opened-door list at $7F:1CC8 -- for every request, before
      // the dispatch looks at the metatile -- which C0/28E1 walks after the next fresh map (the menu's or a battle's
      // reload) to open the door again. Then 0D4C: the handler bumps the map in WRAM, the $7E:3000 the ROM's own
      // readers see (C0/28E1 among them), and the render's copy takes the bumped cells from it.
      CtWramDoorListAppend(fieldWram(), di);
      if (getenv("CT_DOORLIST")) { printf("doorlist: f%d C0/28C0 tile %04X", fm->frameNo, di & 0xFFFF);
                                   fieldDoorListPrint(); printf("\n"); }
      // The handler reads the WRAM map (0D4C `LDX $5B / LDA $7E3000,X`), so the WRAM decides, and the render's copy takes
      // the bumped cells from it (rows r-2..r and columns c-1..c+1 cover all five handlers). This also covers a door a
      // script drew into the WRAM map (e.g. the Manoria cathedral's after the organ), which the render's copy lacks.
      int dv = CtSceneMem7E(fm->f.vm)[0x3000 + (di & 0xFFFF)];             // 0D4E LDA $7E3000,X: the kind
      int opened = CtWramDoorOpen(fieldWram(), di);                    // 0D4C LDX $5B
      // The block's words are the IRQ's to write (fieldIrqMapJobs): the handler leaves the kind in $0160 (0D90 `STZ $60`,
      // 0E8B / 1043 `LDA #01`, 1215 / 14A0 `LDA #02`) and asks -- `LDA #10 / TSB $5F`.
      if (opened) { uint8_t* dw = CtSceneMem7E(fm->f.vm);
        dw[0x0160] = (uint8_t)(dv == 0xE6 ? 0 : (dv == 0xEC || dv == 0xEE) ? 1 : 2);
        dw[0x015F] |= 0x10; g_irqDoorIdx = di; }
      // The door sound belongs to the handlers, not to the request: `JSR C0/1B90` sits inside each of the five
      // after the metatile bump (C0/0D92, 0E8F, 1040, 1212, 149D, its only callers in bank C0), so it fires when a
      // handler matched, which is what CtWramDoorOpen returns.
      if (opened) fieldSfxPost(CtSceneMem7E(fm->f.vm), 0x01FC, "door");
      if (dbg.trigDbg) fprintf(stderr, "[door] tile(%d,%d) opened=%d\n", di & 0xFF, (di >> 8) & 0xFF, opened ? 1 : 0);
    }
    // ...and the same routine's chest arm (C0/16DC gates on $0117 bit1, the treasure probe's own
    // request at C0/1E4C, with the tile in $015D). One metatile, id $FE->$FF or $E0->$E1.
    if (g_collRam[0x0117] & 0x02) {
      g_collRam[0x0117] &= (uint8_t)~0x02;            // 16E9 LDA #02 / TRB $17
      // The chest sound is unconditional, unlike the door's: `16EB JSR C0/1BA7` sits between the TRB and
      // `16EE LDX $5D`, before the $FE/$E0 metatile test, so it fires on the request whether or not the tile
      // is a chest lid.
      fieldSfxPost(CtSceneMem7E(fm->f.vm), 0x01FB, "chest");
      const uint8_t* cw7 = CtSceneMem7E(fm->f.vm);
      int ci = cw7 ? cw7[0x015D] | (cw7[0x015E] << 8) : 0;
      int bumped = cw7 && fieldChestBump((uint8_t*)cw7, ci) >= 0;              // 16EE LDX $5D .. 1701: the WRAM cell
      if (bumped) {
        ((uint8_t*)cw7)[0x015F] |= 0x02; g_irqChestIdx = ci;                   // 176C LDA #02 / TSB $5F: the lid's words are
      }                                                                        //   the IRQ's (fieldIrqMapJobs, C0/EFD6)
      if (getenv("CT_CHESTDBG")) fprintf(stderr, "chest: tile(%d,%d) bumped=%d\n", ci & 0xFF, (ci >> 8) & 0xFF, bumped);
    }
    fm->c0d3eDirty = dirty;
  }
}

// main()'s frame loop: the player's movement chain (C0/881E's mover and its frozen / explore arms). Moved out unchanged (D8).
static void fieldMoveFrame(FieldMain* fm) {
  fm->touchSeq0 = g_touchLatchSeq;          // (the touch latch: written below when this frame's C0/881E runs)
  if (!fm->battlePhase && !fm->ctlLocked && !(fm->tbActive && fm->isChoice) && fm->nameId < 0 && !fm->atbGate && !fm->gameOver && !fm->fieldHeld && fm->mlBody) {   // movement frozen while the naming
                                                  // screen / the ATB selector is up / after a game-over (input freeze)
    fm->dx = fm->cdx; fm->dy = fm->cdy; fm->prun = fm->crun;
    if (fm->worldTest && (fm->wtStage == 0 || fm->wtStage == 2)) { fm->dx = 0; fm->dy = 1; }   // scripted: step off the house's door / walk out the market's south exit
    // C0/881E -> C0/8A6D steps from the lead's own words $1800/$1880,X, so a script op that placed him since the last
    // step (8B / 8C / 8D, CtSceneLeadPlaceSeq) is where this step starts; (px, py) is their copy. (--at is the harness's
    // placement and keeps winning.) field_op8c_place_from_vars.md.
    { static int leadSeqSeen = 0; const int q = CtSceneLeadPlaceSeq();
      if (fm->f.vm && fm->pObj >= 0 && q != leadSeqSeen && fm->atX < 0) { const uint8_t* lw = CtSceneMem7E(fm->f.vm);
        fm->px = (lw[0x1800 + fm->pObj * 2] | (lw[0x1801 + fm->pObj * 2] << 8)) / 16.0;
        fm->py = (lw[0x1880 + fm->pObj * 2] | (lw[0x1881 + fm->pObj * 2] << 8)) / 16.0;
        fm->leadStartX = (int)fm->px; fm->leadStartY = (int)fm->py; fm->doorFromX = fm->px; fm->doorFromY = fm->py; }   // (the frame's start, as C0/99DE reads it)
      leadSeqSeen = q; }
    double stepFromX = fm->px, stepFromY = fm->py;           // where C0/A810 leaves him if the step's ticket is dropped
    fm->moved = fieldPlayerCollide(&fm->f.C, fm->f.vm, fm->pObj, &fm->pz, &fm->px, &fm->py, fm->dx, fm->dy, fm->prun, 1, &fm->camReqX, &fm->camReqY);   // engine 8-way feelers + 9923 actor collision
    // The five ROM bytes C0/9E3F reads, copied out of this host's collision scratch page into the
    // scene's WRAM at their real addresses: the post-collision velocity, the pre-adjust direction intent
    // ($1D2C/$1D2D -- what C0/9EFC's dispatch turns into a follower's facing) and the terrain-shape byte.
    // fieldPlayerCollide zeroes $1D2C/2D/32/33 itself on an idle frame, so these are never stale.
    if (fm->f.vm) { uint8_t* lw = CtSceneMem7E(fm->f.vm);
                lw[0x1D2C] = g_collRam[0x1D2C]; lw[0x1D2D] = g_collRam[0x1D2D];
                lw[0x1D32] = g_collRam[0x1D32]; lw[0x1D33] = g_collRam[0x1D33];
                lw[0x1D34] = g_collRam[0x1D34]; }
    // The lead's facing is C0/9E84's arm (CtPlayerAnimSelect, move.c): reached from his op B0 (C0/3040 -> C0/9E29) on the
    // intent pair $1D2C/$1D2D C0/881E just published, dispatched by `JSR ($9FF7,X)`. Only a visit of the lead's B0 runs
    // it: a lead whose script is elsewhere keeps his facing however the d-pad points. player_anim_9e84.md.
    int leadRan9E84 = 1;
    { long fRomLen = 0; const uint8_t* fRom = CtBattleRom(&fRomLen);
      if (fRom && fRomLen >= 0x10000) {
        // X = $0197 = 02, this host's player slot. The routine starts from the lead's own `$1600,X` (the diagonal arms
        // keep it when it is one of their two, C0/A108), which a script may have turned since the host last took it.
        // player_anim_9e84.md.
        if (fm->f.vm) fm->pfac = CtSceneMem7E(fm->f.vm)[0x1600 + fm->pObj * 2] & 3;
        g_collRam[0x1600 + 2] = (uint8_t)(fm->pfac & 3);
        // ...and its animation: the routine's tails (A171 walk, A18C run / head-shake, A1E9 idle and blink, A254 ladder)
        // set $1680,X and zero $1681,X / $1601,X on a change (A175). They are the VM's WRAM, seeded into this page and
        // copied back only on a visit that reaches 9E84 (op 0xB0's, C0/3002 -> 3040 -> 9E29). player_anim_9e84.md.
        uint8_t* ls = (fm->f.vm && CtSceneActorAtB0(fm->f.vm, fm->pObj)) ? CtSceneMem7E(fm->f.vm) : NULL;
        if (!ls && fm->f.vm) CtSceneLeadAnimPend(fm->f.vm);   // (his B0's visit runs 9E84 if he parks there this pass)
        if (ls) CtSceneLeadAnimRan(fm->f.vm);              // (this frame's one run: his B0's visit skips it)
        if (fm->f.vm) leadRan9E84 = ls != NULL;           // (a pending visit sets the facing itself: ct_vm.c's B0 arm)
        if (ls) { g_collRam[0x1682] = ls[0x1680 + fm->pObj * 2]; g_collRam[0x1683] = ls[0x1681 + fm->pObj * 2];
                  g_collRam[0x1603] = ls[0x1601 + fm->pObj * 2];
                  // ...and the two DP bytes 9E84's arms keep: the idle counter $0158/$0159 (A171 / A18C `STZ $58` on a
                  // step, A22A `TSB $58` #8000 at the blink's roll; C0/EC60 counts it) and the $FE00 cursor $01F8 the
                  // roll advances (A231 INC $F8) -- the scene's, which every other reader shares.
                  g_collRam[0x0158] = ls[0x0158]; g_collRam[0x0159] = ls[0x0159]; g_collRam[0x01F8] = ls[0x01F8];
                  g_collRam[0x011F] = ls[0x011F]; g_collRam[0x0162] = ls[0x0162]; }   // (A1E9's `LDA $62` / A1F7's `LDA $1F`)
        // ...and `$0197`: 9E84 runs with Y = the lead's own index and its tails test `CPY $97` (A19A the run's
        // head-shake, A1E9 the idle's decision pose), so on this page, where the lead is slot 2, `$97` is 02 for the call
        // (the page holds the scene's for C0/9923's collision). player_anim_9e84.md.
        { const uint8_t lead97 = g_collRam[0x0197]; g_collRam[0x0197] = 2;
          CtPlayerAnimSelect(g_collRam, fRom, (int)fRomLen, 2);   // C0/9E29's head: JSR C0/9E84
          g_collRam[0x0197] = lead97; }
        if (ls) { ls[0x1680 + fm->pObj * 2] = g_collRam[0x1682]; ls[0x1681 + fm->pObj * 2] = g_collRam[0x1683];
                  ls[0x1601 + fm->pObj * 2] = g_collRam[0x1603];
                  ls[0x0158] = g_collRam[0x0158]; ls[0x0159] = g_collRam[0x0159]; ls[0x01F8] = g_collRam[0x01F8]; }
        if (leadRan9E84) fm->pfac = g_collRam[0x1600 + 2] & 3;
      } else { static int once; if (!once++)
        fprintf(stderr, "[lead] no ROM image: C0/9E84's facing arm cannot run -- the lead's facing will hold\n"); } }
    if (fm->f.vm && (fm->dx || fm->dy) && leadRan9E84) CtSceneActorSetFacing(fm->f.vm, fm->pObj, fm->pfac);   // the lead's own facing (a follower's
                                                               // comes from the velocity it is handed, not
                                                               // from a history of the lead's facing)
    if (fm->f.vm && (fm->px != stepFromX || fm->py != stepFromY)) CtSceneLeadStepFrom(fm->f.vm, stepFromX, stepFromY);   // (ct_vm.c, the ticket)
    if (fm->f.vm) CtSceneSetActorPosF(fm->f.vm, fm->pObj, fm->px, fm->py);   // the lead PC tracks the player so a later
                                                               // script that drives Crono (the curtain
                                                               // activate -> raise-arms) doesn't snap
                                                               // him back to the bed-exit position
    // Touch: C0/9923's scan (inside fieldPlayerCollide, by CtPlayerControl) records the object in $01EB, which op 0xB0's
    // lead branch (C0/3054 -> C0/3154) consumes in the VM. The fade suppression is the port's, not a ROM mechanism: the
    // player may walk during a transition, but it should not start a battle.
    if (fm->f.vm && fm->fade) CtSceneSetTouchHit(fm->f.vm, -1);
  }
  else if (!fm->battlePhase && fm->f.vm && CtSceneExplore(fm->f.vm) && !(fm->tbActive && fm->isChoice) && fm->nameId < 0 && !fm->atbGate && !fm->gameOver &&
           (fm->mlBody || fm->held881E)) {
    // Camera pan while the lead is script-locked (leadBusy): the request is computed without moving the lead; the VM
    // camera's 99DE deadzone decides. The step is computed on copies, with C0/881E's bytes ($1D2C-$1D34) published, and
    // handed to his B0 (C0/3040 -> 9E29; ct_vm.c CtSceneLeadDeferStep), which takes it or drops it.
    if (!fm->fieldHeld) {
      // ...and his animation: 3040's `JSR C0/9E29` opens with 9E84 on every B0 visit of the lead, so a function that
      // returns onto his B0 this pass runs the facing / anim arm there, d-pad or not. player_anim_9e84.md.
      CtSceneLeadAnimPend(fm->f.vm);
      double dpx = fm->px, dpy = fm->py; int dpz = fm->pz;
      fieldPlayerCollide(&fm->f.C, fm->f.vm, fm->pObj, &dpz, &dpx, &dpy, fm->cdx, fm->cdy, fm->crun, 1, &fm->camReqX, &fm->camReqY);
      { uint8_t* lw = CtSceneMem7E(fm->f.vm);
        lw[0x1D2C] = g_collRam[0x1D2C]; lw[0x1D2D] = g_collRam[0x1D2D];
        lw[0x1D32] = g_collRam[0x1D32]; lw[0x1D33] = g_collRam[0x1D33];
        lw[0x1D34] = g_collRam[0x1D34]; }
      fm->pz = dpz;                                            // the commit's $0155 (C0/9D54) stands either way
      if (dpx != fm->px || dpy != fm->py) CtSceneLeadDeferStep(fm->f.vm, dpx, dpy);
      if (fm->fade) CtSceneSetTouchHit(fm->f.vm, -1);
    } else
    fieldPlayerCollide(&fm->f.C, fm->f.vm, fm->pObj, &fm->pz, &fm->px, &fm->py, fm->cdx, fm->cdy, fm->crun, 0, &fm->camReqX, &fm->camReqY);
  }
  else if (!fm->battlePhase && fm->f.vm && !CtSceneExplore(fm->f.vm) && CtSceneMem7E(fm->f.vm)[0x0120] && !(fm->tbActive && fm->isChoice) &&
           fm->nameId < 0 && !fm->atbGate && !fm->gameOver && !fm->fieldHeld && fm->mlBody) {
    // C0/881E with explore off: 8833 skips only the d-pad (C0/88EE); `8840 LDA $0120 / BEQ ->884C / JSR C0/8A6D` runs the
    // collision, whose head C0/88E5 copies the momentum $1D2A/$1D2B into the scroll request $2E/$30. C0/8A6D works on the
    // lead's words $1800/$1880,X, which a placing op (8B, C0/5709's family) changes: read them back first.
    { const uint8_t* lw = CtSceneMem7E(fm->f.vm);
      fm->px = (lw[0x1800 + fm->pObj * 2] | (lw[0x1801 + fm->pObj * 2] << 8)) / 16.0;
      fm->py = (lw[0x1880 + fm->pObj * 2] | (lw[0x1881 + fm->pObj * 2] << 8)) / 16.0; }
    // The step stands on the ticket the lead's op B0 arms (C0/3040), which A810 integrates (AB06 `LDA $1A01,X / BEQ`). A
    // function another object installs on him (the blade's `CALLpc0 fn3` in 0A7: C0/6031-6034 `STZ $1A80,X / STZ
    // $1A01,X`, X = the lead) drops the ticket armed earlier in that pass -- the tick takes the step back
    // (CtSceneLeadStepFromLocked) -- and has his next visit run that function, not B0: no step that frame.
    int atB0 = CtSceneActorAtB0(fm->f.vm, fm->pObj) && !CtSceneLeadInstalled(fm->f.vm);
    double stepFromX = fm->px, stepFromY = fm->py;
    // A lead not on his B0 when the frame starts may return onto it within this pass (op 00's return C0/5F74 -> B0 ->
    // C0/3040 -> 9E29, whose 9E53/9E5D copy this frame's `$1D32/$1D33` into `$1900/$1980,X`), so the step is computed on
    // copies and handed to his B0 (CtSceneLeadDeferStep), as the explore-on busy branch does.
    double dpx = fm->px, dpy = fm->py;
    if (atB0) fieldPlayerCollide(&fm->f.C, fm->f.vm, fm->pObj, &fm->pz, &fm->px, &fm->py, 0, 0, 0, 1, &fm->camReqX, &fm->camReqY);
    else { fieldPlayerCollide(&fm->f.C, fm->f.vm, fm->pObj, &fm->pz, &dpx, &dpy, 0, 0, 0, 1, &fm->camReqX, &fm->camReqY);
           if (dpx != fm->px || dpy != fm->py) CtSceneLeadDeferStep(fm->f.vm, dpx, dpy); }
    // ...and C0/881E's bytes are the scene's here too: the momentum's velocity C0/9175 leaves in $1D32/$1D33 (with the
    // intent and shape bytes) is what the lead's B0 pushes into the ring and what the followers' gap test reads (A275
    // `LDA $1D32 / ORA $1D33`: 0x18 behind a moving lead, 0x10 behind a standing one). party_follower_ring.md.
    { uint8_t* lw = CtSceneMem7E(fm->f.vm);
      lw[0x1D2C] = g_collRam[0x1D2C]; lw[0x1D2D] = g_collRam[0x1D2D];
      lw[0x1D32] = g_collRam[0x1D32]; lw[0x1D33] = g_collRam[0x1D33];
      lw[0x1D34] = g_collRam[0x1D34]; }
    if (atB0) {
      if (fm->px != stepFromX || fm->py != stepFromY) CtSceneLeadStepFromLocked(fm->f.vm, stepFromX, stepFromY);
      CtSceneSetActorPosF(fm->f.vm, fm->pObj, fm->px, fm->py);
    }
  }
}

// main()'s frame loop: the $0117 transfer consumer (C0/1770-18D6). Moved out unchanged (D8).
static void fieldTransferConsumer(FieldMain* fm) {
  if (fm->f.vm) {                                          // the $0117 transfer consumer (ROM C0/1770-18D6):
    int ran = 0;                                       // inert unless the event VM set $0117 (op 0xD8/0xE5)
    if (fm->battlePhase && fm->battleBootPostAt >= 0 && fm->frameNo >= fm->battleBootPostAt) {
      fm->battleBootPostAt = -1;                           // C0/18A7 `JSL C1:0000` -> C0/1BAB (see the entry)
      fm->liveHost.bootApuFrames = fieldBattleBootPost(fm->audio, fm->f.vm); fm->liveHost.bootPostPending = 0;
    }
    if (fm->battlePhase) {
      fieldBattleFrame(fm);   // the fight's frame (moved out of main() unchanged, D8)
    } else {
      int entered = 0;                                 // the detect+staging path; interactive -> enters battle mode
      fieldBattleConsumer(fm->f.vm, !fm->selftest, &fm->liveHost, &ran, &fm->gameOver, &entered);
      if (entered && getenv("CT_BATTLE_HOSTDUMP")) {   // debug: the host struct as each fight is entered (<path>.<n>)
        static int hdN; char hp[512]; snprintf(hp, sizeof hp, "%s.%d", getenv("CT_BATTLE_HOSTDUMP"), hdN++);
        FILE* hf = fopen(hp, "wb"); if (hf) { fwrite(&fm->liveHost, sizeof fm->liveHost, 1, hf); fclose(hf); }
        { char dp[600]; snprintf(dp, sizeof dp, "%s.data", hp); CtDebugDumpWritableSections(dp); }   // + the globals
        fprintf(stderr, "[hostdump] f%d %s (%u bytes)\n", fm->frameNo, hp, (unsigned)sizeof fm->liveHost);
      }
      if (entered) {                                   // that frame composes the freshly-staged field (no VM tick interposed)
        // Entry cut (battle_stance.md addendum 7, T3a): the field->battle position change is an instantaneous cut -- the
        // module rebuilds the OAM from the battle-formation staging (field arrays cleared at C1:CE04). Not ported: the
        // CD/0000 boot transition that masks it (battle_hud_render.md Q6).
        fm->battlePhase = 1;
        costSig("battle", fm->frameNo, 0);
        // One CGRAM: until the battle's first NMI (CD/08B4 -> CF/E3C0) uploads its page, the screen is drawn with
        // what the field's last NMI (C0/712E) left there, the PCs' rows 13-15 included, so the first battle compose
        // starts from the field's colours.
        memcpy(fm->liveHost.fxCgram, g_fieldCgram, sizeof fm->liveHost.fxCgram);
        if (getenv("CT_BATTLE_TRACE"))                 // module f0 <-> field frameNo anchor (debugging aid:
          fprintf(stderr, "battlephase: begins at field f%d\n", fm->frameNo);   // battletrace prints module frames)
        // The SPC driver mode (audio_driver_mode.md): C0/1BAB sets $1E10 and uploads the battle sample set; `$2A1F` bit 6
        // (C0/1BB7) takes C0/1BD5 instead, `70 01`, the SFX set with no battle song (C7/08E3). Under the rule the post is
        // C1/0000's, two frames on: C0/177D, C0/1790-1797 and C0/188C wait before C0/18A7 `JSL C1:0000`
        // (battleBootBandArm).
        if (fieldRuleNmiOnHold()) { fm->battleBootPostAt = fm->frameNo + 2; fm->liveHost.bootPostPending = 1; fm->liveHost.bootApuFrames = 0; }
        else fm->liveHost.bootApuFrames = fieldBattleBootPost(fm->audio, fm->f.vm);
        // The boot's first wait is that JSL (sequence_table.md 11.10): the cartridge's C1/0000 runs at `70`+2 and its
        // eighteen setup passes only after C7/0004 returns -- 13 frames for the demo's `70 01` sample set, ~55 for a song.
        fm->liveHost.bootSyncFree = hostSyncFree();      // (free: priced at none, not unpriced -- the boot's own frames stay)
        // Arm mode-entry isolation: a held A at entry must be released before the first command edge;
        // prevBattleA=1 makes the current hold a non-edge, battleAReleased=0 blocks until A goes up.
        fm->battleAReleased = 0; fm->prevBattleA = 1; fm->prevBattleU = 0; fm->prevBattleD = 0; fm->prevBattleB = 0;
        fm->prevBattleL = 0; fm->prevBattleR = 0;
      }
    }
    if (ran && !fm->btBattleFrame) fm->btBattleFrame = fm->frameNo ? fm->frameNo : 1;
  }
}

// The frame loop's location-change machine (D8): fade 1 = the 15 -> 0 ramp out, 3 = the load (black, nothing runs),
// 2 = the ramp in.
static void fieldFadeFrame(FieldMain* fm) {
  if (fm->fade == 1) {                                    // fading out (15 -> 0)
    if (!fm->romFade) fm->fadeBri -= FADE_STEP;               // the host ramp only when the ROM is not driving
    if (fm->fadeBri <= 0) {                               // black -> perform the captured transition
      fm->fadeBri = 0;
      // Apply the ROM's pending location change: C0/0C76's head, on the frame whose `0C91 LDA $19 / BEQ ->0C9A` reads
      // $0119 = 0. It commits once, through the VM's C0/0C9A (CtSceneExitCommit), the frame's tick returns at once and
      // the load follows on the next frame. Guarded on the staged change not having landed ($0100 != $0112), and not when
      // leaving the overworld: the world exit C2/1100 writes $0100-$0108 itself, and the ROM never clears $0117.
      { uint8_t* rl2 = CtWramSys(fieldWram());
        if (rl2 && !fm->inWorld && fm->f.vm && (rl2[0x0117] & 0x80) &&
            (rl2[0x0100] != rl2[0x0112] || rl2[0x0101] != rl2[0x0113]))
          CtSceneExitCommit(fm->f.vm); }
      if (fm->pendKind == 1 || fm->pendKind == 3) {          // -> a scene (a field door, or an overworld entry)
        // Not the story flags either: $7F:0000-01FF is WRAM too and the ROM writes none of it on a load
        // (wram_load_census.md 5). The scene is built in the host's image, which already holds them, so flags
        // written during the fade-out or an overworld visit stay (gm = NULL).
        const uint8_t* gm = NULL;
        (void)fm->pendHasFlags; (void)fm->pendFlags;
        // Nothing to carry across the door: the active party ($2980-82), the packed battle-mode config
        // byte ($2990 bit6) and the live char sheet ($2600) are plain $7E, and $7E outlives the scene.
        fieldFree(&fm->f);
        fm->coldResetHold = 0;                          // a location is being loaded: C0/0097 runs again after it
        g_ctLzSpriteCycles = 0;                     // ...and this load's object pass owns the sprite decompressions
        // the CPU work from the vblank to C0/1B73's JSL: C0/0B86 stands at line 229 h ~295 on every field-to-field load
        // traced (5,751 master: the pad latch's 4,224, then the NMI-off stretch's start), and C0/0B86 -> the JSL is
        // 3,018-3,102 (C0/00F4's head, C0/092B, C0/1B53's arm)
        g_loadSpcBaseOn = (g_loadSpcLead == 1 && fm->audio) ? 1 : 0;   // the vblank the stretch starts after (C0/0C9A's commit)
        if (g_loadSpcBaseOn) { g_loadSpcBase = CtAudioApuCycles(fm->audio); g_loadSpcBaseF = fm->frameNo; }
        if (g_loadSpcLead && fm->audio)
          CtAudioAdvance(fm->audio, g_loadSpcLead == 2 ? OW_EXIT_SPC_LEAD : g_loadSpcLead == 3 ? STAGE_END_SPC_LEAD :
                                g_loadSpcLead == 4 ? REBOOT_SPC_LEAD : g_loadSpcLead == 5 ? STAGE_TEARDOWN_SPC_LEAD :
                                g_loadSpcLead == 6 ? GATE_WARP_SPC_LEAD : LOAD_SPC_LEAD);
        else if (fm->coldResetCyc && fm->audio) CtAudioAdvance(fm->audio, RESET_LOAD_SPC_LEAD);   // a reset's load: the scan and C0/005D first
        g_loadSpcLead = 0;
        if (!fieldLoad(&fm->assets, &fm->f, fm->pendDest, gm)) fm->running = 0;
        else {
          fm->noPcShot = -1;              // a reload re-arms the no-PC check below: the New Game
                                      //   reboot re-enters the same scene 0, and the window the
                                      //   user sees is that one, not the one under the shell
          fm->scene = fm->pendDest; fm->px = (fm->pendX >= 0) ? fm->pendX : fm->f.spawnX;   // pendX/Y = -1 (--reentertest) -> the
          fm->py = (fm->pendY >= 0) ? fm->pendY : fm->f.spawnY; fm->pfac = fm->pendFac; fm->pz = 1;   // dest scene's own spawn (C0/0C4C's 01;
                                                                          //   C0/9DC3 below stores the arrival's)
          // The entry law reads the arrival tile, not the foot: C0/7553 `LDA $0103 / CMP $52` (and C0/7506 the
          // $0102 twin). py is a foot anchor, `(tile*256 + $FF + 1)/16` = (tile+1)*16 whenever arrival bit 3 is
          // clear (the ChangeLocation and reboot sites), so `py / 16` would put the camera 16 px low. Each staging
          // site carries the tile it staged; an entry that has none (a --reentertest spawn) keeps the foot's tile.
          // (the map header's BG2/BG3 scroll, C0/A385-A4FB, was decoded in fieldLoad before the init: CtWramLayerScrollDecode)
          if (fm->f.vm) CtSceneLoadCameraEntry(fm->f.vm, fm->pendTileX >= 0 ? fm->pendTileX : (int)fm->px / 16,
                                                  fm->pendTileY >= 0 ? fm->pendTileY : (int)fm->py / 16);
          // The load, priced as the ROM runs it (field_cost.c ct_field_load_cycles), on the WRAM the load left -- once the
          // map header's layer bytes are in (C0/A385-A4FB's $0BC9/$0BCA, which decide C0/286C's BG3 builder: 315,802
          // cycles on loc 002) and before the host's own halves of C0/286C below write their part of the pass into it
          // (the doors, the chests' cells, the tilemap): the walk takes those arms itself, on the bytes the pass starts from.
          { long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);
            fm->loadWalkCyc = (rimg && fm->f.vm) ? ct_field_load_cycles(rimg, rl, CtWramSys(fieldWram()), fm->pendDest, &fm->loadWalk) : -1;
            const char* dw = getenv("CT_LOADWALK_DUMP");   // CT_LOADWALK_DUMP=<prefix>: the WRAM the walk read, per load
            if (dw && *dw) { char fn[512]; snprintf(fn, sizeof fn, "%s_%03X.wram", dw, fm->pendDest);
              FILE* fo = fopen(fn, "wb"); if (fo) { fwrite(CtWramSys(fieldWram()), 1, 0x20000, fo); fclose(fo); } } }
          if (fm->f.vm) fieldDoorListApply("load", fm->frameNo);   // C0/286C's first JSR (the list C0/28AA just emptied)
          fieldPaletteText(CtWramSys(fieldWram()));    // C0/2887 JSR C0/70E9: the text palette and the page copy
          fieldChestPrebumpWram(CtWramSys(fieldWram()), CtWramGlb(fieldWram()), fm->scene, fm->f.C.cw, fm->f.C.ch);   // 0A50 -> A712
          fieldEntryTilemapFill(&fm->f, fm->scene);            // C0/0A73-0AC0: the entry's tilemap build + DMA
          fieldPassObjSlots();                         // C0/2872 JSR C0/6F79
          // The ROM's C0/7506 entry law (cam = clamp((arrTile-8)*16, mask $1D1A-$1D1D), 16-aligned) runs on every
          // scene load: fieldLoad seeded the new mask, and CtSceneLoadCameraEntry above seeds the camera from the
          // arrival tile.
          memset(fm->animPlay, 0, sizeof fm->animPlay); memset(&fm->pPlay, 0, sizeof fm->pPlay); memset(fm->sidePlay, 0, sizeof fm->sidePlay); memset(fm->tallPlay, 0, sizeof fm->tallPlay); memset(fm->sideShown, 0, sizeof fm->sideShown);
          fm->pIdleCtr = 0; fm->pBlink = 0; fm->pAnimMode = 0;        // reset the field idle-blink timer on a scene change
          // C0/0103 / C0/01CC JSR C0/7F7E -> 7F87-7F95: the load clears the whole page $7E:1D00-1DFF by DMA (C0/2DF1), the
          // controller's momentum $1D2A/$1D2B with it; this host's controller page is that page (MEASURED, leg 134, loc 0F4 -> 0F5:
          // the wind's $1D2B = 10 reached the new room's first step, the lead one pixel down).
          memset(g_collRam + 0x1D00, 0, 0x100);
          const int arrZ = fieldArrivalTileMode(&fm->f.C, fm->px, fm->py, fm->f.vm);   // C0/9DC3: $1D34, $0155 and the PCs' pairs from the
                                                          //   arrival tile (else a ladder's climb flag walks through the door)
          fm->load9dc3 = ct_load_9dc3_cycles(g_collRam[0x1D58], g_collRam[0x1D6A], g_collRam[0x1D30]);   // ...and its arm's cost
          if (fm->f.vm) fm->pz = CtSceneMem7E(fm->f.vm)[0x0155] & 3;  // pz mirrors the byte C0/9DC3 just stored
          else if (arrZ >= 0) fm->pz = arrZ & 3;              // (no scene VM: the value C0/9DFE stores)
          // The lead starts where its fn0 last wrote $1800/$1880: C0/42B8's arrival, or a later `8B`/`8D` in the same fn0
          // (ct_vm.c pcLeadInitArm, which leaves the arrival's write to the host). The plane and $1D34 above stay the
          // arrival tile's (C0/9DDE reads $0102/$0103).
          if (fm->f.vm) { int L = CtScenePlayerObj(fm->f.vm);
                      if (!CtSceneLeadScriptPlaced(fm->f.vm, L, &fm->px, &fm->py)) CtSceneSetActorPosF(fm->f.vm, L, fm->px, fm->py); }
          // ...and C0/2881 -> C0/B0E6, the entry's sweep: the objects in the window are latched ($0F00,X = 80, C0:B175)
          // before any script's first visit, so one that dies on its first visit gets C0/A910's falling edge and its box
          // is cancelled. It runs where C0/286C does, C0/2848's first JSR, on the first frame of the entry ramp.
          fm->entrySweepPend = fm->f.vm != NULL;
          fm->inWorld = 0;
          if (fm->worldTest && fm->pendKind == 3) { fm->wtStage = 2;
            printf("worldtest: ENTERED location %03X at tile (%d,%d)\n", fm->pendDest, (int)fm->pendX / 16, ((int)fm->pendY - 15) / 16); }
        }
      } else if (fm->pendKind == 2) {                    // scene -> overworld (wd was set up at the trigger)
        // The $7E image is the host's for the whole run, so scene 0 -> overworld -> loc 271 -> loc 2 keeps a
        // new-game choice (the ATB selector) through both hops with nothing captured here.
        fieldFree(&fm->f);
        if (fm->pendWorld >= 0) { fm->haveWorld = worldInit(&fm->assets, &fm->wd, fm->pendWorld); fm->pendWorld = -1; }   // a world's own exit
        worldEnterAt(&fm->wd, fm->pendWX, fm->pendWY);
        // C2/012F zero-fills $0000-$00EF (`STZ $00 / MVN $00,$00` over $EF bytes) and C2/0143 `LDA #80 / STA $1C`: the
        // world opens force-blanked at brightness 0, and only a fade object (op 0x29 in the world's own script) lights it.
        // Measured on the forest hop: `$1C = 80 00` written at C2:0147 on the $0100 frame.
        if (fm->wd.wram) { fm->wd.wram[0x1C] = 0x80; fm->wd.wram[0x1D] = 0x00; }
        { long rl = 0; const uint8_t* rimg = CtBattleRom(&rl); if (rimg) CtWorldSetRom(rimg, rl); CtWorldSetIrisCircle(CtIrisCircleImage); }   // bank-$C2 VM scripts
        if (fm->ngIntro) {                               // --newgame 496-pan only: swap the base (sparse,
          if (!owBootstrapObjects()) {               // (the snapshot path: the capture's objects and camera)
            worldOverlayIntroSeed(&fm->wd);
            // ...and the camera of the same instant (saves/field_re/start_scene.state f0: $20 = 0178, $26 = 014B, $E3 = 2F, $E7 = 29).
            // From here the pan is the cutscene's own object scripts -- C2/066C / C2/0568 scroll $20/$26 and keep
            // the cells $E3/$E7 (see the ngIntro frame below) -- so the cells must be the camera's, as the ROM's are.
            fm->wd.cam.bg1h = fm->wd.cam.bg2h = NG_PAN_START_X; fm->wd.cam.bg1v = fm->wd.cam.bg2v = NG_PAN_START_Y;
            fm->wd.cam.pendDx = fm->wd.cam.pendDy = 0;
            CtWorldTilemapBuild(&fm->wd.stm, fm->wd.wram, &fm->wd.cam);
          }
          // The cells follow the camera the entry placed (the bootstrap path: the op's tile, CtWorldEnter); left at the
          // loader's zero-fill, the first frame read them as a script's move to tile (0,0).
          for (int b = 0; b < 2; b++) {
            fm->wd.wram[0xE3 + b * 2] = (uint8_t)fm->wd.stm.e3[b]; fm->wd.wram[0xE4 + b * 2] = (uint8_t)(fm->wd.stm.e3[b] >> 8);
            fm->wd.wram[0xE7 + b * 2] = (uint8_t)fm->wd.stm.e7[b]; fm->wd.wram[0xE8 + b * 2] = (uint8_t)(fm->wd.stm.e7[b] >> 8);
          }
        }
        // interactive) object seed for the intro cutscene's flock+fair spawner-master seed (pc=06CD).
        // Interactive overworld entry (ngIntro==0) leaves the sparse base seed intact -> no fair, gulls->0.
        g_owNoMarker = fm->ngIntro ? 1 : 0;              // era-OBJ suppression tracks cutscene mode ($027C=0):
        // 1 = the intro pan + its post-pan fade-out (non-interactive); 0 = an interactive overworld entry
        // (a normal door/world-exit), where the "1000 A.D." placard is allowed once the player idles >=84.
        fm->inWorld = 1; fm->worldTick = 0; fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget(); fieldLowKnown(0x1000, 0x1000, 0);
        if (fm->worldTest) { fm->wtStage = (fm->wtStage == 2) ? 3 : 1;
          printf("worldtest: on the OVERWORLD at (%d,%d), stage %d\n", fm->pendWX, fm->pendWY, fm->wtStage); }
      }
      // Arrive only once a destination has been captured (the commit lands at black; the poll further down names it).
      // Arrived -> the load's own fade-in: this frame is C0/2848's entry frame (`JSR C0/286C`, brightness 0, no C0/00BF
      // in it), so it runs no VM tick (loadFadeEntry). The port loads at once and owes the load's frames back, priced
      // from the ROM's work (disasm/notes/field_load_cost.md; the overworld loader, sec. 10, ct_lz_world_load_cycles);
      // CT_OW_LOAD_REST is only the fallback for the rest of C2's window, measured on world 0.
      #define CT_OW_LOAD_REST  3087224L   /* 8.90 load frames, measured on world 0 */
      // No entry ramp of the host's own: the window runs from the commit to the world counter's first tick (the first
      // NMI, the first object pass). The world's own script lights it: every bootstrap spawns a fade-in object (op 0x29
      // -> C2/2105; `29 02` on an ordinary entry, `29 06` on world 0's cutscene arm, `29 00` = a cut on the attract's
      // flyover), which steps $1D itself.
      if (fm->pendKind) {
        fieldPendingFrame(fm);   // the pending transition's frame (moved out of main() unchanged, D8)
      }
    }
  } else if (fm->fade == 3) {                             // the load: black, and nothing runs
    // The cartridge's clock (a HARNESS mode, CT_LITTAPE; never the game's): the frames the cartridge's `$0119` left 00 on.
    // A load whose own count ends within three frames of one ends on it -- the NMI-off load clock is the timing class
    // the game does not reproduce (CLAUDE.md), and a leg graded on the cartridge's clock takes its loads' lengths too.
    { int L = fieldLitTapeNext(fm->frameNo);
      int lit = 0;
      if (L >= 0 && !fm->inWorld) { int want = L - fm->frameNo; if (want >= 1 && want - fm->loadHold <= 3 && fm->loadHold - want <= 3) { fm->loadHold = want; lit = 1; } }
      int R = lit ? -1 : fieldClkTapeNext(fm->frameNo);           // ...else the cartridge's clock resumes where its load ended
      if (R >= 0 && !fm->inWorld) { int want = R - fm->frameNo; if (want >= 1 && want - fm->loadHold <= 3 && fm->loadHold - want <= 3) fm->loadHold = want; } }
    if (--fm->loadHold <= 0) {
      if (fm->inWorld) { fm->fade = 0; fm->fadeBri = 15; }        // C2's first NMI: the world's own fade object takes the screen
      else { fm->fade = 2; fm->fadeBri = 0; fm->loadFadeEntry = 1; fm->loadRamp = 1; fm->loadFadeF0 = fm->frameNo; }
    }
  } else if (fm->fade == 2) {                             // fading in
    if (fm->entrySweepPend && fm->f.vm) { CtScenePalSweepEntry(fm->f.vm); CtSceneOamHideLow(fm->f.vm); fm->entrySweepPend = 0; }   // C0/2848 JSR C0/286C -> C0/B0E6, B262
    // C0/2848, the load's own ramp, is a loop inside the loader (C0/0094 calls it once): `JSR C0/286C / BNE ->2866`
    // ($011E != 0 skips the ramp), then 284D `INC $19`, C0/881E with $1F = 0, C0/00BF, C0/EC60 while $0119 < $0F, and
    // 2866 `STZ $1E / STZ $0407`. The counter is $0119 itself; the main loop resumes on the frame after the $0F
    // iteration.
    // ...unless its scripts met op 0xFF < $90 (C0/3FAF), whose own fade loop runs inside the C0/00BF call: $0119 is the
    // op's from its frame on (see ffPro). load_ramp_gate.md.
    if (fm->loadRamp && !fm->inWorld && fm->f.vm && (CtSceneSequence(fm->f.vm) >= 0 || CtSceneGateWarp(fm->f.vm) >= 0)) {
      fm->loadRamp = 0; fm->fade = 0;
    } else if (fm->loadRamp && !fm->inWorld && fm->f.vm) {
      uint8_t* rwi = CtWramSys(fieldWram());
      int b = rwi ? rwi[0x0119] : fm->fadeBri;
      // 2848 `JSR C0/286C / BNE ->2866`: C0/286C ends `LDA $1E / RTS`, so a location entered by op 0xDE/0xDF
      // ($011E = 1) runs no ramp: $0119 stays what the load left (0, C0/0BA2) and the scene lights itself, by its
      // own `F0 F4` (C0:1F3F, loc 0AD) or by a wipe (`FF 93` with C0/22D8 holding `$19 = 0F`, loc 01C; ct_vm.c
      // ctWipeFrame).
      if (fm->loadRampSkip) {                             // 284B BNE ->2866 (latched at the load, above)
        if (rwi) rwi[0x011E] = 0;                     // 2866 STZ $1E
        rwi[0x0407] = 0;                              // 2868 STZ $0407
        fm->fade = 0; fm->loadRamp = 0; fm->fadeBri = 15;         // the scene's own $0119 (sc->bright) is what shows
        CtSceneSyncBright(fm->f.vm);
        if (fm->selftest || getenv("CT_LOADCOST")) printf("loadfade: C0/2848 skipped ($011E) -- $0119=%02X vmb=%d, main loop resumes at f%d\n",
                             rwi[0x0119], CtSceneBright(fm->f.vm), fm->frameNo);
      }
      else if (b >= 0x0F) {                                // 2860: the $0F iteration has already run -> main loop
        if (rwi) rwi[0x011E] = 0;                     // 2866 STZ $1E
        fm->fade = 0; fm->loadRamp = 0; fm->fadeBri = 15;         // ($0119 is $0F here -- the screen is up)
        if (fm->selftest || getenv("CT_LOADCOST")) printf("loadfade: C0/2848 ramp done -- $0119 01->0F, main loop resumes at f%d"
                             " (entry f%d, %d frames)\n", fm->frameNo, fm->loadFadeF0, fm->frameNo - fm->loadFadeF0);
      }
      // The loop's C0/00BF can make a script's `JSL $C7:0004` whose handshake holds the CPU in C7's poll (C7/0A74-0A77)
      // for frames: the iteration has not come back round to 284D. And on the frame it returns C0/EC60 still waits (`INC
      // $0152`, the NMI clears it): 284D is the next frame's. Measured on route leg 00: load_ramp_gate.md.
      else if (CtSceneMainLoopParked(fm->f.vm)) { }       // (still inside that iteration's C0/00BF: no INC)
      else { b = (b + 1) & 0xFF;                      // 284D INC $19
             if (rwi) rwi[0x0119] = (uint8_t)b;
             CtSceneSyncBright(fm->f.vm);                 // one byte: an init `F0 00` is ramped up by this INC,
                                                      // so an armed `F0 F4` finds its target met (loc 2: C0:1F59
                                                      // clears $0118 on the first main-loop frame, f77)
             fm->fadeBri = (b > 15) ? 15 : b; }
    } else {                                          // the overworld's entry fade, and the naming
                                                      // screen's, are bank C2's -- not derived:
      fm->fadeBri += FADE_STEP;                           // the port's own ramp stands in for them.
      if (fm->fadeBri >= 15) { fm->fadeBri = 15; fm->fade = 0; }
    }
  }
}

// The frame loop's $C3 special sequence (D8): one frame of the stage op 0xFF < $80 asked for, once its own fade is over.
static void fieldSequenceFrame(FieldMain* fm) {
  uint8_t* w = CtWramSys(fieldWram());
  // C0/3FD6 `LDX #06FF / TXS` throws away whatever the field was inside, C0/2848's ramp included: its tail `2866 STZ
  // $1E / STZ $0407` never runs, so a `DE` staged by the same scripts leaves $011E = 1 for the location the sequence
  // reboots into (disasm/notes/load_ramp_gate.md). The ramp stops itself on the frame after the op; this is the same
  // stop for a request that meets no ramp.
  if (fm->loadRamp) { fm->loadRamp = 0; fm->fade = 0; }
  if (!CtEntry5StageHas((uint8_t)fm->seqId)) w[0x0384] = (uint8_t)fm->seqId;   // C3/0038 STA $0384 (entry 5's: after C0/260E's waits)
  // $7E:3003 `AND #$1F / ASL A / TAX / JSR ($3043,X)`: the operand is masked to a table index, so `FF 61` is
  // entry 1 (the staff credits) and `FF 02` entry 2 (the title); sequence_table.md is the map.
  int seqEntry = fm->seqId & 0x1F;
  // Entry 2 is opened like every other, once per request: a second `FF 02` in a run (the attract aborted by a
  // button: its world script zeroes $7F0062 and 1B1 reads 0 as "title") plays the whole title again.
  if (fm->seqId == 2 && !fm->seqOpen) {
    CtTitleIntroReset(&titleIntro);                     // $7E:3000 -> `JSR ($3043,X)` = $7E:5978
    fm->seqOpen = seqEntry + 1;
    seqCommonInitWram(w, (uint8_t)fm->seqId);
    // (the reset's sends, the setup's JSL and its spin run with the NMI off: C3/0014 `STA $4200 = 01`, the NMI on
    // only at 7E:3019 `STA $4200 = A1` after them, so they keep the listing's clock, NMI-off work's own rule)
    if (fm->audio) CtAudioSetRuleNmiOff(fm->audio, 1);
    // ...on the quiet background: C3:0014 left no NMI and no HDMA
    if (fm->audio && g_ruleAudio) CtAudioSetEngineMode(fm->audio, 2);
    g_titleWall = 0;
    int titleTimed = fm->audio && g_titleOpenSpc;            // the iteration's slice waits (above): the posts are the stretch's
    if (titleTimed) CtAudioAdvance(fm->audio, TITLE_OPEN_AT + TITLE_RESET_LEAD);
    CtTitleIntroDriverReset(&titleIntro, (uint8_t)fm->seqId);   // 30E9 JSR $3177, before the entry's setup
    if (titleTimed) CtAudioAdvance(fm->audio, TITLE_SONG_LEAD);
    CtTitleIntroSetupSound(&titleIntro); fm->seqHold = CT_TITLE_SETUP_HOLD;
    if (fm->audio) CtAudioSetRuleNmiOff(fm->audio, 0);
    if (fm->audio && g_ruleAudio) CtAudioSetEngineMode(fm->audio, 0);
    if (titleTimed) CtAudioAdvance(fm->audio, TITLE_TAIL);
    g_titleOpenSpc = 0;
    // ...and the hold is the setup's own waits: $3775 `JSL $C7:0004` is synchronous (song_load_freeze.md) and $5AAA
    // then spins on $2143, both NMI off, so the animation starts U + S frames after the post (title_intro.md). The
    // loader clock prices them where the SPC's state at the post is the console's; an unpaced run keeps the power-on
    // figure.
    { static int ls = -1; if (ls < 0) ls = getenv("CT_AUDIO_LOCKSTEP") ? 1 : 0;
      if (fm->audio && hostSoundInstant()) fm->seqHold = 0;   // (instant uploads: the song lands at once, the picture with it)
      else if (titleTimed) {
        // the whole stretch at phase 0 past the vblank: its frames are the boundaries it crosses
        long long W = TITLE_OPEN_AT + TITLE_RESET_LEAD + TITLE_SONG_LEAD + TITLE_TAIL + g_titleWall;
        fm->seqHold = (int)(W / LD_FRAME_MASTER);
      }
      else if (fm->audio && (ls || g_sndPaced || g_ruleAudio)) fm->seqHold = g_titlePostFrames + g_titleSpinFrames; }
  }
  // CT_STAGE_HANDOFF_WRAM=<path>: the 128 KB a native stage opens on (before its C3:0000), to diff against the cartridge's
  // (ct.exe --xlatentries / --peek); `stage-handoff: frame F $0384=XX` names the frame (tools/stage_rule_cmp.py).
  int seqWasOpen = fm->seqOpen;
  if (fm->seqId != 2 && !fm->seqOpen) { const char* hp = getenv("CT_STAGE_HANDOFF_WRAM");
    if (hp) { FILE* hf = fopen(hp, "wb"); if (hf) { fwrite(w, 1, 0x20000, hf); fclose(hf); } }
    // CT_STAGE_HANDOFF_VRAM=<path>: the VRAM a stage opens on (the field's image, g_fieldVram) and the live CGRAM page
    // $7E:2200 -- 64 KB + 512 bytes, the cartridge --peek's .vram / .oam layout (tools/entry3_stage_cmp.py).
    const char* vp = getenv("CT_STAGE_HANDOFF_VRAM");
    if (vp && *vp) { FILE* vf = fopen(vp, "wb");
      if (vf) { fwrite(g_fieldVram, 2, 0x8000, vf); fwrite(w + 0x2200, 1, 0x200, vf); fclose(vf);
                printf("stage-handoff: vram+cgram of loc %03X -> %s\n", fm->scene, vp); } } }
  // The race: `FF 00` / `FF 09` (entries 0 and 9 are one routine, $7E:3B48) and the attract's `FF 60` ($0384 bit 6).
  // seq_race.c runs the whole stage over the host's WRAM and ends in the teardown's reboot into the staged location;
  // its opening is priced like the other entries' (CtRaceStageSetupCycles; sequence_table.md sec. 12).
  if (fm->seqId != 2 && !fm->seqOpen && (seqEntry == 0 || seqEntry == 9)) {
    CtRaceIo rio = raceIoFor(w);
    stagePicOpen(); rio.pic = &g_stagePic;
    g_raceOpening = 1; g_raceOpenPostMaster = 0; g_raceDeferredN = 0;
    stageOpenSpcLead(fm->audio, fm->seqId);
    int opened = CtRaceStageOpen(w, (uint8_t)fm->seqId, &rio) == 0;
    g_raceOpening = 0;
    if (opened) {
      fm->seqOpen = seqEntry + 1; fm->raceOn = 1; fm->raceEnded = 0;
      long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);
        long od = 8L * (0x100 + 0x1500 + 0x200), os = CtRaceStageSetupCycles((uint8_t)fm->seqId);
        long sp = (long)g_raceOpenPostMaster;
        if (oc > 0) fm->seqHold = (int)((oc + od + os + sp) / CT_LOAD_FRAME_CYCLES);
        printf("sequence: entry %d (the race) opening at f%d -- %ld + %ld + %ld + the song's %ld cycles = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, sp, fm->seqHold);
      }
    } else printf("sequence: entry %d -- the native race declined (CtRaceStageOpen)\n", seqEntry);
  }
  // The ending (stage 1: its logic). Entries 10, 11, 14, 15 (`FF 2A` / `FF 2B`, `FF 2E` / `FF 2F`) are one setup,
  // $7E:8538: seq_ending.c runs the stage over the host's WRAM (bit 5: no driver reset); the opening is priced per
  // entry (CtEndingStageSetupCycles; sequence_table.md sec. 13). All four draw their picture (CtEndingPicHas;
  // ending-ff2a/ff2b/ff2e/ff2f-picture-native-vs-oracle).
  if (fm->seqId != 2 && !fm->seqOpen && CtEndingStageHas((uint8_t)fm->seqId)) {
    CtRaceIo rio = raceIoFor(w);
    if (CtEndingPicHas((uint8_t)fm->seqId)) { stagePicOpen(); rio.pic = &g_stagePic; }
    g_raceDeferredN = 0;                         // (its setup NMI's posts: raceSndPost)
    stageOpenSpcLead(fm->audio, fm->seqId);
    if (CtEndingStageOpen(w, (uint8_t)fm->seqId, &rio) == 0) {
      fm->seqOpen = seqEntry + 1; fm->endOn = 1; fm->endEnded = 0;
      long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);
        long od = 8L * (0x100 + 0x1500 + 0x200), os = CtEndingStageSetupCycles((uint8_t)fm->seqId);
        if (oc > 0) fm->seqHold = seqOpeningHold(oc, os);
        printf("sequence: entry %d (the ending) opening at f%d -- %ld + %ld + %ld cycles = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, fm->seqHold);
      }
    } else printf("sequence: entry %d -- the native ending declined (CtEndingStageOpen)\n", seqEntry);
  }
  // Entry 3 from the story (stage 1: its logic): `FF 23` in scenes 102-107; the teardown reboots into the Epoch's
  // world 1F6. The attract's `FF 63` (bit 6) is the same stage on its other arm. Priced like the others
  // (sequence_table.md sec. 14).
  if (fm->seqId != 2 && !fm->seqOpen && CtEntry3StageHas((uint8_t)fm->seqId)) {
    CtRaceIo rio = raceIoFor(w);
    stagePicOpen(); rio.pic = &g_stagePic;                      // its picture (stage 2, seq_entry3pic.c)
    g_raceDeferredN = 0;                         // (its setup NMI's posts: raceSndPost)
    stageOpenSpcLead(fm->audio, fm->seqId);
    if (CtEntry3StageOpen(w, (uint8_t)fm->seqId, &rio) == 0) {
      fm->seqOpen = seqEntry + 1; fm->endOn = 2; fm->endEnded = 0;
      long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);
        long od = 8L * (0x100 + 0x1500 + 0x200), os = CtEntry3StageSetupCycles((uint8_t)fm->seqId);
        if (oc > 0) fm->seqHold = seqOpeningHold(oc, os);
        printf("sequence: entry %d (the story's panorama) opening at f%d -- %ld + %ld + %ld cycles = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, fm->seqHold);
      }
    } else printf("sequence: entry %d -- the native entry 3 declined (CtEntry3StageOpen)\n", seqEntry);
  }
  // Entry 4 (stage 1: its logic). `FF 24` in scene 301 after the Black Tyranno (obj21 fn3, glb[236] bit 7 set):
  // Lavos falls through space onto the planet, the two scripts run to their end and the teardown reboots into 301, whose
  // obj0 fn1 now hides Azala and the Tyranno. Priced like the others: the overlay's C3/0557 cycles, the init's DMAs, the
  // setup's 1938002 (sequence_table.md sec. 15).
  if (fm->seqId != 2 && !fm->seqOpen && CtEntry4StageHas((uint8_t)fm->seqId)) {
    CtRaceIo rio = raceIoFor(w);
    stagePicOpen(); rio.pic = &g_stagePic;                      // its picture (stage 2, seq_entry4pic.c)
    g_raceDeferredN = 0;                         // (its setup NMI's posts: raceSndPost)
    stageOpenSpcLead(fm->audio, fm->seqId);
    if (CtEntry4StageOpen(w, (uint8_t)fm->seqId, &rio) == 0) {
      fm->seqOpen = seqEntry + 1; fm->endOn = 3; fm->endEnded = 0;
      long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);
        long od = 8L * (0x100 + 0x1500 + 0x200), os = CtEntry4StageSetupCycles();
        if (oc > 0) fm->seqHold = seqOpeningHold(oc, os);
        printf("sequence: entry %d (Lavos falls) opening at f%d -- %ld + %ld + %ld cycles = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, fm->seqHold);
      }
    } else printf("sequence: entry %d -- the native entry 4 declined (CtEntry4StageOpen)\n", seqEntry);
  }
  // Entry 5 (stage 1: its logic). Not an `FF` op: `$0139 = 0B`, C0/21E1's entry 0B (C0/260E, ct_vm.c) requests A =
  // 85. Its opening is NOT the others' NMI-off load: C3:003B `BIT #80` turns the NMI back on before the overlay's
  // C3/0557, so the frames are the waits alone: C0/260E's two C0/EC60 and the `JSR $31B0`s (sequence_table.md sec.
  // 17).
  if (fm->seqId != 2 && !fm->seqOpen && CtEntry5StageHas((uint8_t)fm->seqId)) {
    CtRaceIo rio = raceIoFor(w);
    stagePicOpen(); stagePicFieldRegs(w); rio.pic = &g_stagePic;   // its picture (seq_entry5pic.c): the room's, kept
    memcpy(g_e5Hold, fm->fb, sizeof g_e5Hold);                     // (the opening's picture: the field's last)
    uint8_t e5List[13]; const int e5Enemies = fieldEnemyList0617(fm->f.vm, e5List);   // (C0/024C's, on the field's WRAM)
    g_raceDeferredN = 0;                         // (its setup NMI's posts: raceSndPost)
    stageOpenSpcLead(fm->audio, fm->seqId);
    const uint8_t e5Was0384 = w[0x0384];
    if (CtEntry5StageOpen(w, (uint8_t)fm->seqId, &rio) == 0) {
      w[0x0384] = e5Was0384;                    // (C3/0038's store comes after C0/260E's waits: e5FieldWaits)
      fm->seqOpen = seqEntry + 1; fm->endOn = 6; fm->endEnded = 0;
      long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);
        long od = 8L * (0x100 + 0x1500 + 0x200), os = CtEntry5StageSetupCycles();
        // 260E's two EC60, then 710F and 3010 JSR $31B0 -- and between the two EC60, C0/2628 `JSR C0/024C`: with no
        // enemy (`$019D` = 80) 0253 `LDA $9D / BMI` takes C0/034B, the regroup, whose tail `BRL C0/00EB` waits a
        // frame (with one the call returns at once: 0257-027D). sequence_table.md sec. 17.
        fm->seqHold = 2 + (e5Enemies == 0 ? 1 : 0) + 2;
        fm->e5FieldWaits = 2 + (e5Enemies == 0 ? 1 : 0); fm->e5Seq = fm->seqId;   // (the open frame and the next: the field's NMI, the clock ticks)
        printf("sequence: entry %d (the vortex after Magus) opening at f%d -- %ld + %ld + %ld cycles = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, fm->seqHold);
      }
    } else printf("sequence: entry %d -- the native entry 5 declined (CtEntry5StageOpen)\n", seqEntry);
  }
  // Entry 7 (stage 1: its logic). `FF 07` in scene 476 (loc 1DC, the Day of Lavos after the lost final battle; obj1's
  // loop with glb[170] bit 5 set): the script runs to its endless yield, task $63D5 waits for a pad press, and 128 frames
  // after it $63F5 resets the console (`JML $00FF00` -> C0/FF00 -> FD/C000: the cold init, back to the title). Priced like
  // the others: the overlay's C3/0557 cycles, the init's DMAs, the setup's 2534972 (sequence_table.md sec. 16).
  if (fm->seqId != 2 && !fm->seqOpen && CtEntry7StageHas((uint8_t)fm->seqId)) {
    CtRaceIo rio = raceIoFor(w);
    stagePicOpen(); rio.pic = &g_stagePic;                      // its picture (stage 2, seq_entry7pic.c)
    g_raceDeferredN = 0;                         // (its setup NMI's posts: raceSndPost)
    stageOpenSpcLead(fm->audio, fm->seqId);
    if (CtEntry7StageOpen(w, (uint8_t)fm->seqId, &rio) == 0) {
      fm->seqOpen = seqEntry + 1; fm->endOn = 4; fm->endEnded = 0;
      long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);
        long od = 8L * (0x100 + 0x1500 + 0x200), os = CtEntry7StageSetupCycles();
        if (oc > 0) fm->seqHold = seqOpeningHold(oc, os);
        printf("sequence: entry %d (the Day of Lavos) opening at f%d -- %ld + %ld + %ld cycles = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, fm->seqHold);
      }
    } else printf("sequence: entry %d -- the native entry 7 declined (CtEntry7StageOpen)\n", seqEntry);
  }
  // Entry 6 (stage 1: its logic). `FF 26` in scene 432 (loc 1B0, the Epoch's cockpit after the time gauge's 1999
  // A.D.; obj11 fn3 with glb[186] bit 7): the Epoch dives into Lavos's shell, the scripts run to their end ($34E3) and the
  // teardown reboots into loc 1DA, which obj11 staged (`CHANGELOC 1DA`). Priced like the others: the overlay's C3/0557
  // cycles, the init's DMAs, the setup's 5216178 (sequence_table.md sec. 17).
  if (fm->seqId != 2 && !fm->seqOpen && CtEntry6StageHas((uint8_t)fm->seqId)) {
    CtRaceIo rio = raceIoFor(w);
    stagePicOpen(); rio.pic = &g_stagePic;                      // its picture (stage 2, seq_entry6pic.c)
    g_raceDeferredN = 0;                         // (its setup NMI's posts: raceSndPost)
    stageOpenSpcLead(fm->audio, fm->seqId);
    if (CtEntry6StageOpen(w, (uint8_t)fm->seqId, &rio) == 0) {
      fm->seqOpen = seqEntry + 1; fm->endOn = 5; fm->endEnded = 0;
      long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);
        long od = 8L * (0x100 + 0x1500 + 0x200), os = CtEntry6StageSetupCycles();
        if (oc > 0) fm->seqHold = seqOpeningHold(oc, os);
        printf("sequence: entry %d (the Epoch into Lavos) opening at f%d -- %ld + %ld + %ld cycles = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, fm->seqHold);
      }
    } else printf("sequence: entry %d -- the native entry 6 declined (CtEntry6StageOpen)\n", seqEntry);
  }
  if (fm->seqId != 2 && !fm->seqOpen) {
    fm->seqOpen = CtTitleIntroResetStage(&titleIntro, seqEntry) ? seqEntry + 1 : -1;
    if (fm->seqOpen > 0) { seqCommonInitWram(w, (uint8_t)fm->seqId);  // a native entry: the overlay's init is ours to make
                       CtTitleIntroDriverReset(&titleIntro, (uint8_t)fm->seqId); }   // (30E9: skipped for $0384 bit 5)
    // ...and its opening costs frames: C3/0014 (`LDA #01 / STA $4200`, no NMI), C3/0056-006F's overlay decompression
    // (JSL C3/0557), then the common init ($3063) and the entry's setup, all black. Priced: ct_lz_rom_cycles, the
    // setup's (CtTitleIntroStageSetupCycles) and the init's three DMAs at eight cycles a byte, over
    // CT_LOAD_FRAME_CYCLES.
    if (fm->seqOpen > 0) { long orl = 0; const uint8_t* orb = CtBattleRom(&orl);
      if (orb && orl > 0x3E0005) {
        uint32_t osrc = 0xC30000u | CtRomByte(orb, orl, 0x3E0003) | ((uint32_t)CtRomByte(orb, orl, 0x3E0004) << 8);       // C3/0056 LDA $FE0003
        long oc = ct_lz_rom_cycles(orb, (size_t)orl, ct_lz_hirom_offset(osrc), 0);      // dst $7E: the even arm
        long od = 8L * (0x100 + ((fm->seqId & 0x80) ? 0x14E0 : 0x1500) + 0x200);         // $3092 / $30BD / $3843 DMAs
        long os = CtTitleIntroStageSetupCycles(seqEntry);
        if (oc > 0) fm->seqHold = (int)((oc + od + os) / CT_LOAD_FRAME_CYCLES);
        printf("sequence: entry %d opening at f%d -- %ld cycles of C3/0557 + %ld DMA + %ld setup = %d black frame(s)\n",
               seqEntry, fm->frameNo, oc, od, os, fm->seqHold);
      } }
  }
  if (fm->seqOpen > 0 && !seqWasOpen && fm->seqId != 2) {
    fm->seqOpenFrame = fm->frameNo;
    if (getenv("CT_STAGE_HANDOFF_WRAM")) printf("stage-handoff: frame %d $0384=%02X -> %s\n", fm->frameNo, fm->seqId, getenv("CT_STAGE_HANDOFF_WRAM"));
  }
  if (fm->seqSeen != fm->scene) { fm->seqSeen = fm->scene;
    char seqMsg[96];
    snprintf(seqMsg, sizeof seqMsg, " = sequence-table entry %d, and the overlay's machine plays it.", seqEntry);
    printf("sequence: op-0xFF %02X -> JML $C3:0000 ($0384=%d)%s (at f%d)\n", fm->seqId, fm->seqId,
           fm->seqId == 2 ? " = the TITLE screen ($7E:5978), and the overlay's machine plays it."
         : fm->seqOpen > 0 ? seqMsg
                       : " -- overlay not ported: holding.", fm->frameNo);
    /* (the title's setup sound and hold happen at its open, above) */ }
  if (fm->seqId == 2) {
    // The exit is the overlay's: $7E:5B99 leaves on any button, latches so it fires once, installs $7E:34AB and
    // only then decides about $7F0060 (`BIT #$30`: holding L or R suppresses it, which drops the boot into the
    // attract demo). $34AB hands over to $34C2, which walks the brightness 15 -> 0 and sets $7E:0000 fifteen
    // frames later. The host hands the machine the pad and reads what it decided.
    if (!fm->seqBri0) fm->seqBri0 = titleIntro.bri;             // full brightness, before any fade
    uint16_t joy = 0;                                   // the $4218 layout C3/0A8E puts in $0002
    if (fm->nmOk || fm->wsStart) joy |= 0x1000;                 // Start
    if (fm->talkPressed || fm->wsB) joy |= 0x0080;              // A
    CtTitleIntroInput(&titleIntro, joy);
    if (titleIntro.exitFlag && !w[0x10000 + 0x60]) {    // 7E:5BB5 LDA #01 / STA $7F0060
      w[0x10000 + 0x60] = 1;
      printf("sequence: START -> $7F0060=1, reboot into loc %03X\n", w[0x0100] | (w[0x0101] << 8));
    }
    // (The fade's end, $34C2 setting $7E:0000, is taken in its own frame, below with the native stages'.)
    if (!titleIntro.done && titleIntro.bri == fm->seqBri0) fm->seqFadeAt = titleIntro.frame;
  } else if (fm->seqOpen > 0 && (fm->raceOn || fm->endOn)) {
    // The native stages' end is taken in the frame of the NMI that ended (below, after the frame's picture), except the
    // Day of Lavos' console reset, whose cold init is this frame's (coldResetReq, below).
    if (fm->endOn == 4 && fm->endEnded) {
      CtRaceIo rio = raceIoFor(w);
      CtEntry7StageClose(w, &rio);
      CtSceneSequenceDone(fm->f.vm);
      fm->coldResetReq = 1; fm->coldResetWhy = "7E:63FA JML 00:FF00";   // $63F5's `JML $00FF00`: the console's reset (C0/FF00 ->
      printf("sequence: the Day of Lavos ended -> reset\n");    //   FD/C000) -- the cold init below, not $0100's reboot
      fm->seqOpen = 0; fm->endOn = 0; fm->endEnded = 0;
    }
  }   // (every other entry's end, the plain fade $7E:34E3, is taken in its own frame too: below)
}

// The frame loop's menu block (D8): one frame of the field menu, the shop, the naming, the save point, the exchange
// and the loader shell while menuPhase is up and the field is not held.
static void fieldMenuPhaseFrame(FieldMain* fm) {
    if (g_mbOn) mbDrain();                               // the menu NMI's C2/8663: the records the last frame queued
    mbDumpAt(fm->frameNo);                                   // CT_MENUBUF_DUMP (docs/DEBUG_SURFACE.md)
    fieldPadNmi(fm->padSerial);                              // the NMI's pad latch runs under the menu too (no other path reached this frame)
                                                           // (fieldFree ran at the hop) but the menu program is
                                                           // the same one -- s7/glb were hoisted above the
                                                           // module split for this reason.
    if (fm->menuPhase == 2) {                                  // the shell's frame count (see menuShellF)
      fm->menuShellF++;
      if (fm->menuShellF == fm->menuShellS0 - 1 && !fm->inWorld) fm->s7[0x407] = 0;   // C2/8073 `STZ $0407` (the overworld never set it)
      // C2/C32E's FC4C ($6E00-$6FFF <- $7E:4E00, the menu's BG3 rows 48-63): the ribbon's panel for tab $0411 = 3
      // (C2/9B54 -> C2/C2FF, run by C2/9A13, the ribbon's build, and C2/9A70, a move onto it), screen 4 behind it. The
      // port keeps no $7E:4E00: those words are not known (fieldRingMenuOpen).
      if (!fm->inWorld && (fm->menuScreen == 4 || (fm->menuScreen == 0 && fm->menuOpt == 3))) fieldRingSpan(0x6E00, 0x6FFF, 0);
    }
    // $7E:0D00, C2/8ECC's RNG cursor: C2/842F increments it in the menu's NMI, so once per frame from the first menu
    // NMI (S0 = C+16) through the close's fade-out; C2/940D's WRAM fill zeroed it at the switch (after the RTL C0/0905
    // puts the field's byte back).
    if ((fm->menuPhase == 2 && fm->menuShellF >= fm->menuShellS0) || fm->menuPhase == 4) {
      fm->menuRngCur = (fm->menuRngCur + 1) & 0xFF;
      fm->s7[0x0D00] = (uint8_t)fm->menuRngCur;
    }
    // The NMI-path clock (C2/85AE): paused by $0407 = FF through the X path's entry fade; no NMI at all through the
    // init chain (C..C+15) and through the field's reload (phase 5); live from S0 on and during the field fade-in.
    if (!(fm->menuPhase == 2 && fm->menuShellF < fm->menuShellS0) && fm->menuPhase != 5)
      CtMenuClockTick(fm->s7);
    // The bag hidden while the items are confiscated ($0D7E = FF, C2/9875): the Equip and Item screens' substates C2/A11A /
    // C2/ADD0 `JSR C2/90FC` -- `$2400-$25FF -> $7E:9B96` (MVN, $200 bytes), then the ids `$2400-$24FF` zeroed (STZ / MVN
    // $FD) -- and their exits C2/A101 / C2/ADC3 (C2/9B71's dispatch by $0411) `JSR C2/9121`, the $200 bytes back. Here a frame
    // after the screen's entry (the cartridge: $67 = 2 at f67421, the clear at f67422; leg 125) and at its exit.
    { static int bagHidden = 0;
      int inBag = fm->menuPhase == 2 && (fm->menuScreen == 1 || fm->menuScreen == 2);
      if (inBag && !bagHidden && fm->s7[0x0D7E]) {
        memcpy(fm->s7 + 0x9B96, fm->s7 + 0x2400, 0x200); memset(fm->s7 + 0x2400, 0, 0x100); bagHidden = 1;
      } else if (!inBag && bagHidden) { memcpy(fm->s7 + 0x2400, fm->s7 + 0x9B96, 0x200); bagHidden = 0; } }
    // The exchange's BG3 wave task (C2/CECE -> FF/F716): every second frame from P, through the close's fade and its
    // `$2141` wait, until the `11` post's JSLs hold the CPU (no step on the frame the close posts `11`). The task is the
    // menu's: after C2/82B2's RTL nothing steps it, and `$0D0C` / `$0D0E` / `$0F10` / `$0F11` are the caller's again
    // (C0/0905's restore). Measured on playthrough leg 156: menu2_form_screen.md.
    if (fm->menuExchOn && (fm->menuPhase == 2 || fm->menuPhase == 4) && fm->menuExchWaveP >= 0 && fm->frameNo > fm->menuExchWaveP && !((fm->frameNo - fm->menuExchWaveP) & 1) &&
        fm->menuExchSong != 2 && !fm->menuExchHold &&
        !(fm->menuPhase == 4 && fm->menuBri <= 0 && fm->menuExchSong == 1 && !menuExchBusy())) {
      long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
      CtMenuExchWaveTick(fm->s7, rom, rl);
    }
    if (fm->menuPhase == 1) {                                  // entry fade: 15 frames, 1 step/frame (C0/1949)
      // menuT = k on the frame of the k-th `DEC $19` ($0119 = 15 - k): the X path's first DEC is the edge frame itself
      // (C0/193E), the shop's the next main-loop iteration (C0/0C76 -> C0/0CCE). The frame's picture is $0119 = 15 - k;
      // the switch C (C0/1958 force blank + `JSL $C2:8000`) is the frame after the 15th DEC, k = 16 (menu_shell_timing.md
      // sec. 4.1/4.2).
      fm->menuT++;
      // ...and the fade's own frame work: the X path's iteration is `DEC $19 / JSL FD/C2C1 / JSR C0/EC60` (C0/1949-1953,
      // $0153 flips), the shop's `DEC $19 / JSR C0/881E / JSL FD/FFF7 / JSR C0/EC60` (C0/0CD4-0CE5, the colour records
      // tick), and under both the field's IRQ steps the tiles. Only the switch's frame comes here on the field (the
      // fade's own frames, the edge's included, are fieldEntry's).
      if (fm->f.vm && fm->menuT >= 1 && fm->menuT <= 15) {
        if (!MENU_VIA_C8()) CtHdmaTableBuild(fm->s7);
        else fieldColourRecords(fm->s7);
        fieldIrqTiles(fm->f.sd, fm->s7, fm->frameNo);
        // ...ending in `JSR C0/EC60` (C0/1953 / C0/0CE5): the idle counter $0158 counts the fade's frames.
        if (!fm->inWorld) fieldWaitEC60(fm->s7);
      }
      int bri = 15 - fm->menuT; if (bri > 15) bri = 15; if (bri < 0) bri = 0;
      // ...and the byte itself: C0/1949 / C0/0CD4 / C0/19B2 `DEC $19`. The field is halted under the fade, so nothing
      // reads it before the resume's C0/2829 puts it back up.
      if (fm->f.vm && !fm->inWorld && fm->menuT >= 1) { fm->s7[0x0119] = (uint8_t)bri; CtSceneSyncBright(fm->f.vm); }
      for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->menuFb[i] * bri / 15);
      if (fm->menuT >= 16) {
        fieldMenuOpenFrame(fm);   // the menu open after its 16 frames (moved out of main() unchanged, D8)
      }
    } else if (fm->menuPhase == 2 && fm->menuShellF <= fm->menuShellP) {
      fieldMenuFrame(fm);   // the menu's frame (phase 2) (moved out of main() unchanged, D8)
    } else if (fm->menuPhase == 2) {                           // the mode-1 main screen (module-owned frame)
      fieldMenuShellFrame(fm);
    } else if (fm->menuPhase == 4) {
      fieldMenuCloseFrame(fm);   // the menu's phase 4 (moved out of main() unchanged, D8)
    } else if (fm->menuPhase == 5) {                           // the reload: black, NMI off, no input, no clock
      memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
      // The cartridge's clock (the HARNESS mode, CT_LITTAPE; never the game's), as a location load's black takes it
      // (fade == 3, above): a reload whose own count ends within three frames of the cartridge's first lit frame ends on it.
      if (!fm->inWorld) { int L = fieldLitTapeNext(fm->frameNo);
        if (L >= 0) { int want = L - fm->frameNo, left = fm->menuReloadW - fm->menuReloadT;
          if (want >= 1 && want - left <= 3 && left - want <= 3) fm->menuReloadW = fm->menuReloadT + want; } }
      if (++fm->menuReloadT >= fm->menuReloadW || hostSyncFree()) {   // (free: no reload black)   // C0/2824's first INC is the next frame's
        fm->menuPhase = 3; fm->menuT = 0;
        // C0/286C's tail, `28A1 JSR C0/0B28 / 28A4 JSR C0/EC60`: C0/0B28's `JSL FD/C124 / JSL FD/C2C1 / JSL FD/C1EE`
        // builds the tables once more with $0119 still 00 (the wave's phase steps, the set bit flips; MEASURED, leg 55:
        // the cartridge's FD/C2C1 at f2983 line 24, $1DFB 00 -> 01) before its vblank wait, and the reload's last wait
        // counts one idle frame too. (FD/C124's records are fieldEntryTilemapFill's.)
        if (fm->f.vm && !fm->inWorld) { CtHdmaTableBuild(fm->s7); fieldWaitEC60(fm->s7); }
      }
    } else {                                               // resume fade-in (C0/2824: 15 frames, field
      fm->menuT++;                                             // still frozen - synchronous EC60 loop)
      if (fm->f.vm && fm->menuT >= 1 && fm->menuT <= 15) {              // C0/2829-2839: INC $19, C0/881E, C0/00DE = `JSL FD/C2C1 /
        CtHdmaTableBuild(fm->s7);                              //   JSL FD/FFF7`, then the NMI wait -- and the IRQ's tiles
        fieldColourRecords(fm->s7);
        fieldIrqTiles(fm->f.sd, fm->s7, fm->frameNo);
        if (!fm->inWorld) fieldWaitEC60(fm->s7);                   // C0/2839 JSR C0/EC60: the idle counter counts the resume too
      }
      int bri = fm->menuT; if (bri > 15) bri = 15;
      // C0/2829 INC $19 (01 .. 0F over the resume); the byte is the scene's brightness (as fieldResume's).
      if (fm->f.vm && !fm->inWorld) { fm->s7[0x0119] = (uint8_t)bri; CtSceneSyncBright(fm->f.vm); }
      for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->menuFb[i] * bri / 15);
      if (fm->menuT >= 15) {
        fm->menuPhase = 0; mbClose();                          // (the menu buffers' model ends with the visit)
        fm->s7[0x407] = 0;                                     // C0/2844 STZ $0407 (resume complete)
        if (fm->menuShopOn || fm->menuSavePtOn) {                  // C0/0D33-0D39: $0117 bit6 off, $0118 bit6 on -> the
          const char* what = fm->menuSavePtOn ? "savepoint" : "shop";
          fm->menuShopOn = 0; fm->menuSavePtOn = 0; fm->menuScreen = 0;   //   op's next visit steps over it (C0/3774)
          if (fm->f.vm) CtSceneShopDone(fm->f.vm);
          if (getenv("CT_SHOPTRACE")) printf("%s: f%d closed, script resumes\n", what, fm->frameNo);
        }
        if (fm->menuNameOn) {                                  // the same C0/0D33-0D39 handshake: the op's next visit
          fm->menuNameOn = 0; fm->menuScreen = 0;                  //   steps over it and the script goes on
          if (fm->f.vm) CtSceneNameDone(fm->f.vm);
          if (getenv("CT_NAMETRACE")) printf("naming: f%d closed, script resumes\n", fm->frameNo);
        }
        if (fm->menuExchOn) {                                  // C0/19EB-19F7 (the Y path's return, `C8 00`'s too): $0117
          if (fm->menuExchOn == 2 && fm->f.vm) CtSceneShopDone(fm->f.vm);   //   bit6 -> $0118 bit6, so a parked `C8 00` steps over
          if (getenv("CT_SHOPTRACE")) printf("exchange: f%d closed, party %02X %02X %02X\n", fm->frameNo,
                                             fm->s7[0x2980], fm->s7[0x2981], fm->s7[0x2982]);
          fm->menuExchOn = 0; fm->menuExchMhOk = 0; fm->menuExch68 = 0; fm->menuExchSong = 0; fm->menuExchHold = 0; fm->menuExchTail = 0; fm->menuExchWaveP = -1; CtMenuExchFigure(0); fm->menuScreen = 0;
        }
        if (fm->menuTest) {
          printf("menutest: %s (panels %d, hp %d/%d %d/%d, resume %s)\n",
                 (fm->mtDataOk && fm->mtResumeOk && fm->mtItemOk && fm->mtStatusOk && fm->mtTechOk && fm->mtConfigOk && fm->mtFormOk && fm->mtSaveOk) ? "PASS" : "FAIL",  // + Item/Status/Tech/Config/Form/Save
                 fm->mtNp, fm->mtHp[0], fm->mtHp[1], fm->mtHp[2], fm->mtHp[3],
                 fm->mtResumeOk ? "byte-identical" : "DIVERGED");
          fm->running = 0;
        }
      }
    }
    presentShot(fm->fb, CAMW, CAMH, fm->frameNo, (CtWramSys(fieldWram())[0x100] | (CtWramSys(fieldWram())[0x101] << 8)), "menu");
    hostPresentMot(fm->pr, fm->fb, CAMW, 0);
    if (!fm->selftest && !g_noPace) hostPace();
    fieldByteWatch(fm->frameNo); fm->frameNo++; g_sndTraceFrame = g_ctAudioTraceFrame = fm->frameNo;
    if (fm->selftest && fm->frameNo >= fm->selftestFrames) {           // safety: a stuck menu must not spin forever
      if (fm->menuTest) printf("menutest: FAIL (timeout in menuPhase %d)\n", fm->menuPhase);
      // --selftest <out.raw>: the frame just presented, as the field path's end-of-run dump would write it (that
      // dump is below the `continue`). A drive that ends on a shell screen (e.g. the boot Load list, screen $0E)
      // lands here. (--menutest's <out.raw> is its own: the menu frame at menuT 20.)
      if (fm->shot && !fm->menuTest) { FILE* fp = fopen(fm->shot, "wb"); if (fp) { uint32_t w = CAMW, h = CAMH; fwrite(&w, 4, 1, fp); fwrite(&h, 4, 1, fp); fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); } }
      if (fm->menuNameOn && getenv("CT_MENUSFX_COUNT")) {      // screen $0D's tallies (the field path's summary is not
        printf("menusfx-count: %d post(s) from %d row change(s)\n", g_menuSfxPosts, g_menuSfxMoves);   // reached)
        if (g_nameSfxSeen) {
          printf("namesfx-count: %d post(s) from %d event(s), %d silent\n",
                 g_nameSfxPosts, g_nameSfxEvents, g_nameSfxSilent);
          // a reject does not close the screen (C2/E231 BNE ->E22B RTS): its other half is the screen still up
          if (fm->menuPhase == 2)
            printf("namesfx-open: screen STILL OPEN at the last frame, committed name '%s'\n", CtGetName(fm->menuNameId));
        }
      }
      // The menu block ends in `continue`, so the run's selftest summary is not reached while the menu is
      // up; this is where a headless run reports where the drive navigated to (for the menu-sound checks).
      if (getenv("CT_MENUSFX_COUNT")) {
        fieldMenuSfxCount(fm);   // the CT_MENUSFX_COUNT probe (moved out of main() unchanged, D8)
      }
      fm->running = 0;
    }
}


// main()'s state before the first frame (D8): the frame loop's buffers, the animation, menu, textbox, battle, world
// and fade machines' starting values.
static void fieldStateInit(FieldMain* fm) {
  fm->fb = (uint8_t*)calloc((size_t)CAMW * CAMH * 3, 1);   // zeroed: the pre-first-compose frame
                                                                // (the --menutest f0 menu freeze) is black,
                                                                // not malloc garbage - deterministic canary
  fm->sidx = (uint8_t*)malloc(CT_SPR_W * CT_SPR_H); 
  fm->front = (uint8_t*)malloc((size_t)FIELD_WMAX * CAMH);   // per-frame: pixels a prio-3 sprite half covers
  fm->pmask = (uint8_t*)malloc((size_t)FIELD_WMAX * CAMH);   // per-frame: every player pixel (stencil exclusion)
   memset(fm->animPlay, 0, sizeof fm->animPlay);   // per-actor scripted playback
  memset(fm->sidePlay, 0, sizeof fm->sidePlay);   // (the widescreen's side objects' own, picture only)
  memset(fm->tallPlay, 0, sizeof fm->tallPlay);   // (the extra lines' own, picture only)
  memset(fm->sideShown, 0, sizeof fm->sideShown);   // ...and which of them the sides drew last frame
   memset(&fm->pPlay, 0, sizeof fm->pPlay);                // the player (idle/walk/run + idle-blink/headshake)
  fm->pIdleCtr = 0; fm->pBlink = 0;     // field idle-anim timer (C0/A1FD $58, threshold 0x2FF) + the blink-armed flag
  fm->pAnimMode = 0;                // the lead's live $1680 anim mode -- what C0/9E84's 9EA4 arm holds
  fm->pLastAf = -1;                 // ...and the assembly frame it drew (the selftest anim signature)
  fm->pLeadHold = 0; fm->pLeadShown = -1; fm->pLeadHoldAf = -1;   // the battle epilogue's $0F01 for the lead, held for the drain
  fm->pRng = 0x2C9E3D1Bu;      // advanced each frame -> the random idle-blink trigger (ROM gates on $FE00[$F8])
  fm->owExitWait = 0; fm->owExitOff = 0;              // the overworld's state 3 (C2/2402): NMIs left before $0100, and the record
  // The world's main loop inside C2/0462's `JSL C7/0004`: the NMIs go on (the object pass, the lead), but `$1BEC` stands
  // at FF (C2/045D), so C2/2ED9 refuses every request (C2/2EDE BMI), and a `$027C` = 3 the pass sets (C2/35E5) is taken up
  // only when the JSL returns. Measured on playthrough leg 72: audio_commands.md.
  fm->owMainStall = 0; fm->owExit3Pend = 0;
  fm->owEnterCd = 0; fm->running = 1; fm->frameNo = fm->vehicleFrameBase;   // the overworld entry debounce (an A press held across an
  fm->gameOver = 0;                // battle outcome-1 with $2A1F bit5 clear -> the C0/02A0 defeat sequence
  fm->goPhase = 0;                 //   0 = not in it; 1 = (a) awaiting a button edge, world still
                                   //   ticking; 2 = (b) the screen fade, world still ticking
  fm->goBri = 15;                  //   the $0119 analogue drained one step per frame during (b)
  // ---- Battle phase (op-0xD8 handoff -> JSL C1/0000) ----
  // While battlePhase != 0 the field's per-frame pipeline is skipped, but compose/present still runs: the ROM battle plays
  // on the live field map. One CtBattleTick a frame; on the end frame fieldBattleFinish runs (ack + C0/0283), so the
  // parked op 0xD8 sees $0118 with no VM tick in between. F8 = the ROM's controller-2 debug instant end (C1/8357).
  fm->battlePhase = 0;  memset(&fm->liveHost, 0, sizeof fm->liveHost);
  fm->battleReturnHold = 0;   // frames the field's return from a battle still owes (C0/0304's reload, after the ack)
  fm->battleReturnWait = -1;  // under the rule: which of the chain's five C0/00EB this frame ends in (0 = the ack's), else -1
  fm->battleReturnStall = 0;  // ...and frames the chain spends in C7's poll inside a segment (C0/0330's sound posts)
  fm->fieldIrqPreFlip = 0;    // this frame's line-211 IRQ came before its main thread's C0/00DE flip (see the return chain)
  fm->fieldIrqLoadPrev = 0;   // the last frame was inside a location load (fade == 3): no NMI has armed this frame's IRQ
  fm->fieldIrqCommit = 0;     // this frame's iteration committed a location change (C0/0C9A): the load starts in it
  fm->battleExitPoll = 0;     // the module is in CD/0428-0436's SPC poll (CtBattleExitPoll), before CD/043E's chain
  fm->battleBootPostAt = -1;  // the rule: the host frame C1/0000 posts C0/1BAB's JSL (the entry + 2)
  fm->battleTailLeft = 0;     // frames of the module's exit tail still to run before the ack (CD/043E's upload + CD/0444)
  // The reset (C0:FF00 -> FD:C000 -> C0/000E), taken by the attract's demo battle on a button (battle.c
  // battleDemoAbortFrame). coldResetHold: the field frame loop is
  // dead until that reboot's load (the CPU is in the reset, not in C0/0097); coldResetCyc: the reset's CPU time, owed
  // as black frames by the load; battleInidisp: $2100 as the battle's NMI wrote it this frame (CD/0900-0925).
  fm->coldResetHold = 0; fm->coldResetCyc = 0; fm->coldResetWall = 0; fm->battleInidisp = 0x0F;
  fm->prevBattleA = 0;             // A-key held-state for the battle command edge (Z/Space; F8 is separate)
  fm->prevBattleU = 0; fm->prevBattleD = 0;   // Up/Down held-state -> the battle menu-nav edges (sec. B); field frozen
  fm->prevBattleL = 0; fm->prevBattleR = 0;   // Left/Right held-state -> target-select nav (battle_scenario2.md T3.1)
  fm->prevBattleB = 0;             // B-key held-state (X/Backspace) -> the target-select cancel edge (P5.1)
  fm->battleAReleased = 0;         // mode-entry isolation: the A that confirmed the field trigger may still be
                                   // held when battle begins; it must go up once after entry before the
                                   // first command edge counts (ROM $00F6 fresh-press semantics)
  // ---- X-button menu (C0/1920 X edge -> C0/192F gates -> JSL C2/8000 A=1 at C0/1960; exit C2/82B4 RTL -> resume
  // C0/1964-1984) ----
  // menuPhase: 0 off; 1 = entry fade (15 frames, C0/1949 DEC $19 1/frame); 2 = the menu screen (the module owns the
  // frame); 3 = resume fade-in (C0/2824, 15 frames). During phases 1 and 3 the field is frozen (both ROM fades are
  // synchronous EC60 loops). menu_entry.md.
  fm->menuPhase = 0; fm->menuT = 0; fm->prevXBtn = 0; fm->prevBBtn = 0;
  // The menu shell's clock (disasm/notes/menu_shell_timing.md). menuShellF counts the frames since the switch C (the `JSL
  // $C2:8000` of C0/1960 / C0/0D18 / C2/2552): C..C+15 the NMI-off init chain, S0 = C+16 the first scheduler scan, P =
  // where C2/83B2 spawns the fade-in ($0D10 climbs over P+2..P+9, C2/83D0); the close is phases 4 (C2/83CA's fade-out) and
  // 5 (the field's reload, C0/01A5 .. C0/286C). menuBri = $0D10; the picture shows the previous frame's value (C2/8455),
  // menuBriPic.
  fm->menuShellF = 0; fm->menuShellP = 0; fm->menuBri = 15; fm->menuBriPic = 15; fm->menuReloadW = 0; fm->menuReloadT = 0;
  fm->menuFadeLive = 0;   // C2/83B2's task (slot 0) is alive: spawned at P, it ends at 15 (or at 0)
  // S0, the scheduler's first scan, as menuShellF: the init chain's NMI-off stretch (C0/0B5D .. C2/8087) crosses
  // floor(cycles / CT_FRAME_CPU_CYCLES) frame boundaries (menu_cost.h, priced at C); 16 on the overworld's path
  fm->menuShellS0 = 16;
  fm->menuFrozen = (uint8_t*)malloc((size_t)CAMW * CAMH * 3);   // the image C2/82B6's task kill freezes
  // The caller's RAM, put aside for the menu and put back after it (the menu program owns WRAM while it runs): the field's
  // C0/011B `$7E:0920-1DFF -> $7F:2000` and C0/01A5 -> C0/0905 the reverse; the overworld's C2/2E23 six blocks (kOwStash)
  // and C2/2E72 the reverse. The copies live here, not at the ROM's $7F addresses: the port keeps the field's event script
  // at $7F:2000 live. menu_shell_timing.md, menu2_overworld_entry.md.
  fm->menuStash = (uint8_t*)malloc(0x60F8);        // the larger of the two: the overworld's six blocks, 0x60F8 bytes
  fm->menuStashOw = -1;                                   // -1 none, 0 the field's block, 1 the overworld's six
  // C2/2535 -> C2/2E23 -> C2/2552: after the overworld's fade object, NMI off and the six-block stash before `JSL
  // C2:8000`. The six MVNs move 0x60F8 bytes at 7 CPU cycles a byte (three FastROM fetches of the instruction at 6
  // master cycles, the WRAM read and write at 8, two internal at 6 = 46 master cycles): 1,141,904 cycles, 3.29 of a
  // load frame's CPU (CT_LOAD_FRAME_CYCLES), so three whole black frames, C2/8000 in the fourth.
  fm->menuOwStashT = -1;
  fm->menuPrevDx = 0; fm->menuPrevDy = 0;   // headless drive: last script direction, so a new one is a new press
  fm->menuOpt = 0; fm->prevLBtn = 0; fm->prevRBtn = 0; fm->prevABtn = 0;   // the ribbon: selected option 0..5
  fm->menuEnterPending = 0; fm->menuEnterFirst = 0;              // C2/9A77's screen (built next frame) / its first E984 call
  fm->menuOptShown = 0; fm->menuRibbonWait = 0;                  // the hover on screen while C2/9B54 builds the new tab
  // ...and what that hover was BUILT from: the screens' cursor cells $0412-$041A as they stood at the move, before
  // C2/9A4D-9A62's STZs ($0415 $0416 $0412 $0413 $0417 $0418 $0419 $041A), with the port's own mirrors of them (the Equip
  // hover's bright member, the Save hover's panel). The move rebuilds nothing of the old tab, so its picture stays as
  // built for the builder's yields: the Item list's top row, the Tech tab, the member windows.
  memset(fm->menuHoverCells, 0, sizeof fm->menuHoverCells); fm->menuHoverStat0412 = 0; fm->menuHoverSavePanel = -1;
  // 1 = this frame's handler reaches no C2/F28D (the clock into the tilemap, $7E:3390): the TIME cells on screen are the
  // last build's. Its four callers (C2/9A3A, A0B7, A238, D3AA) and the frames that skip them: menu_shell_timing.md.
  fm->menuClockKept = 0;
  fm->menuScreen = 0;                                         // $7E0067 screen id (0 ribbon; 1..6 sub)
  // (menuShop: at file scope since the menu frame moved out of main(), D8)
  fm->menuShopOn = 0;                                         // 1 = this menu open came from a parked op 0xC8 $80-$BF
  fm->menuSavePtOn = 0;                                       // 1 = from a parked op 0xC8 with an even operand: mode 6
  // Screen $07, the party exchange (menu mode 5, C2/C7A6; menu.c CtMenuExch*): menuExchOn 1 = the field's Y (C0/1985 ->
  // C0/19A7's fade, the X path's), 2 = a parked op `C8 00` (C0/0CC7's fade, the shop's). menuExch68 is its $68 (1 the
  // picker C2/C7E0, 2 the second pick C2/C6B9), menuExchSong C2/CB8B's $0F0F (song $3E was posted), menuExchOld its $0F0E.
  fm->menuExchOn = 0; fm->menuExch68 = 0; fm->menuExchSong = 0; fm->menuExchOld = 0; fm->menuExchHold = 0; fm->prevYBtn = 0;
  fm->menuExchTail = 0;                                  // screen $07's close: C2/82B2's second C2/83CA wait (no song) done
  fm->menuExchWaveP = -1;   // the frame the exchange's BG3 wave task (C2/CECE -> FF/F716) first ran: P
  // Screen $0D (op 0xC8 $C0-$FF -> mode 3, C2/808F[3]): the ATB selector and the naming keyboard are one screen of the
  // shell, C2/E1E3's substates -- 0 the router C2/E1ED, 1 the keyboard C2/E21E, 2 the selector C2/E236, 3 the naming
  // build C2/E201, 4 the "Enter a name" prompt C2/E209. menuName68 is its $68, menuNameOut C2/83CA's fade-out running
  // (the selector's confirm, C2/E264), menuNameId the character ($0A01 -> $71, C2/806B).
  fm->menuNameOn = 0; fm->menuName68 = 0; fm->menuNameOut = 0; fm->menuNameId = 0;
  // Screen $0E, the load list (op 0xC8, operand odd -> C0/0D00 `LDA #00`: mode 0). Its exits are reboots, not the
  // shell's RTL: C2/8000's blank-cart short circuit (28061 JMP C2/832F) at C, and C2/8320 after the list's A.
  // ldrRebootPend is the reboot the shell hands the field path: -1 = the new game ($0100 = 0), >= 0 = a loaded
  // slot, -2 = none.
  fm->menuLoaderOn = 0; fm->ldrRebootPend = -2;
                                                               // + L/R/A edge state (edge-detected like B)
  // $0412 = the member cursor as C2/9D17 stores it after that frame's C2/9E76 (fm->menuStat0412); the dim a frame shows is
  // the $0412 C2/9E76 read, i.e. before the store (fm->menuStatDimSlot) -- the boxes follow the hand one frame late.
  fm->menuStat0412 = 0; fm->menuStatDimSlot = 0;
  fm->menuStatSub = 0; fm->menuStatSlot = 0; fm->menuStatChar = 0;    // screen 1 (Equip/Status): sub 0=char-select
  fm->menuEqListRise = -1;   // C2/A4AF's climb into the candidate list: 4 on the A frame (C2/A518 runs before the loop's
                             // first yield), +4 a frame, -1 when done
  // ...and the way back, C2/A64D -> C2/A697 (after B, or after a commit): 36 on the press frame, -4 a frame; 36/32 are
  // the settled list (the press frame and C2/A64D's one yield), 28..4 the column coming down, 0 = the gear panel
  fm->menuEqListFall = 0;
  fm->menuEqRowsHold = 0;    // the frame the descent ends: the gear panel's list is C2/A45D's, drawn the next frame
  fm->menuEqListFresh = 0;   // the climb's last frame: the list and its hand are up, the preview (C2/A5C3) is next frame's
  fm->menuEquipSlot = 0;     // screen 1 sub 1 = Equip: slot cursor 0..3
  fm->menuEqSlide = -1;      // the entry (C2/9C4C): 0 = the A frame (C2/A71E's setup), 1..24 = C2/A7B7's steps (the 24th
                             //   also C2/A321's build), 25 = C2/9C5E's tail (blip #2 + the list), -1 = the gear select
  fm->menuEqExit = -1;       // the way back (C2/9C98): 0 = the B frame, 1 = C2/A85C's build, 2 = its setup, 3..26 = C2/A970's
                             //   steps (the 24th also C2/A2CD's member select, still without its hand), -1 = none
  fm->menuEqKey = -1;        // $84, the gear select's dirty key = $0077 + $71 (FF forces a rebuild: C2/9C4C, C2/9CEF)
  fm->menuEqA45D = 0;        // C2/9EFD yielded: the next frame is C2/A45D's (the list rebuilt, the scrollbar spawned)
  fm->menuEqLRYield = 0;     // C2/A04C yielded (an L/R member switch): the next frame is C2/9ED6's, no input read
  fm->menuEqSlideStep = 0; fm->menuEqSlideO = 0;   // C2/9F90's one-row slide: the step on screen (1..3) and its $0DAB
  fm->menuEqPrevId = -1;     // the candidate C2/A5C3 last previewed (the slide's frames skip it)
  fm->menuItemSlideStep = 0; fm->menuItemSlideO = 0;   // the Item list's one-row slide (C2/ACC3's loop), as the Equip's
  fm->menuTechListRan = 0;   // the Tech list's handler has run since its A (C2/BDEB's "Skill Pts" block is that handler's)
  fm->menuMemSlide = 0; fm->menuMemDir = 0;            // C2/9DAF, the member select's scroll: steps done (1..11) and its way
  fm->menuSbTask = 0;        // task slot 4 = C2/8BB8, the scrollbar (spawned by C2/8B93, killed by C2/8255 masks with 0x10;
                             //   2 = held by the Tech target's C2/B466 STZ $00D0 until C2/B4BA INC $D0: not stepped, still drawn)
  fm->prevUBtn = 0; fm->prevDBtn = 0;                             // (hand on party $0054/$0412), 1=detail; +Up/Dn edge
  // Screen 1's candidate list (ROM substate 3, C2/9CA5; menuStatSub == 2 here, menuEqCand below): the ROM keeps it
  // in $7E:0F00 (ids) / $0F62 (counts), the count in $0FC6 and the scroll in $0FC8; the host holds it because the
  // menu module only renders over $7E. Screen 3's tab and list cursor (menuTech* below): $7E:0418 (0 Single /
  // 1 Double / 2 Triple, Left/Right with wrap, C2/B520), $0F48 (the list row) and $0F4A (its scroll).
  fm->menuSaveDoWrite = 0;                                    // a Yes on the prompt falls into the same
                                                              //   C2/CF37 arm an empty slot takes
  // C2/CF37 = the write, `JSR C2/821E` (a frame), C2/D19F, `JMP C2/821E` (another); then C2/CF21 queues the rows' BG2 /
  // BG3 uploads and C2/D32C redraws the summary panel. So the old rows show two more frames, the old panel three, and a
  // Yes keeps the prompt up through the two yields (C2/CF7B -> C2/CF37, then C2/D4D5).
  memset(fm->menuSaveShowSram, 0, sizeof fm->menuSaveShowSram);
  fm->menuSaveRowsHold = 0; fm->menuSavePanelHold = 0; fm->menuSavePromptHold = 0; fm->menuSavePromptShown = 0;
  fm->menuSavePrompt = 0;                                     // screen 6 sub-state 2: the overwrite prompt.
                                                              //   0 = down; 3 = Yes, 4 = No (the ROM's $0054
                                                              //   over the same $7E:9380 node graph).
  { const CtMenuRepeat r0 = { 0, 0, 1 }; fm->menuRepU = r0; fm->menuRepD = r0;   // the d-pad repeat machine, one per
    fm->menuRepL = r0; fm->menuRepR = r0; }   //   direction ($00F4/$00F5)
  fm->menuTechTab = 0; fm->menuTechRow = 0; fm->menuTechScroll = 0;
  fm->menuTechTgt = 0;          // the target overlay's cursor (ROM $0054 - $0DBB)
  fm->menuTechPre = 0;          // C2/B4F7 LDA #0A / JSR C2/822B: the cast's 10-frame sleep, then C2/8F55
  fm->menuTechOvBuild = 0;      // C2/BE79 yielded after its first half (C2/BA2F): its second (C2/BEDC) runs next frame
  fm->menuTechOvFirst = 0;      // ... and it is the overlay's FIRST build: nothing of it is on screen yet (the list is)
  fm->menuTechRet = 0;          // C2/9016 is dead: C2/8F55 returns on the next frame (the MP, C2/BE79)
  memset(fm->menuTechShown, 0, sizeof fm->menuTechShown);                      // the HP/MP C2/BEDC last drew into the party panels
  fm->menuTechShownMp = -1;                                  // ... and the caster panel's MP (C2/BA2F)
  fm->menuTechShownHp = -1;                                  // ... and its HP, the same draw's
  fm->menuTechPopCurve = -1; fm->menuTechPopPool = 0;            // C2/9016's FF/CEBA index and pool (1 HP / 2 MP)
                                    // C2/8E82's numbers per party slot (-1 = none)
  fm->menuRngCur = 0;      // $7E:0D00 -- +1 every menu frame, for the whole menu
            // the list rows C2/A569 last drew, while the bag has moved
  fm->menuEqShowCount = 0;
  fm->menuEqCount = 0; fm->menuEqCell = 0; fm->menuEqScroll = 0;
  memset(fm->menuEqCand, 0, sizeof fm->menuEqCand); memset(fm->menuEqCnt, 0, sizeof fm->menuEqCnt);
  fm->menuCfgCur = 0;                                         // screen 4 (Config): the cell id 0..20 ($0054)
  fm->menuCfgSub = 1;                                         //   and its substate ($0068): 1 grid, 2 button
                                                              //   editor, 3 the Battle-Gauge 3-option row
  fm->menuSaveCur = 0;                                        // screen 6 (Save, C2/CED4): slot cursor 0..2 ($0079)
  fm->menuSaveHoverPanel = -1;                                // the ribbon's Save preview = the screen left by B (C2/D0DB)
  fm->ldrCur = -1;                                            // load screen ($0E): row cursor $0054 (0..2 slots,
  fm->ldrPrevDir = 0; fm->ldrDone = 0;                            //   3 = New Game); -1 = the shell is not up yet
  fm->seqSeen = -1;                                           // scene a $C3 sequence (op 0xFF < $90)
  fm->ldrPendSlot = -1;                                       // the list's pick: a slot, or -1 = New Game
  fm->ldrFadeF = 0;                                           // C2/8320's C2/83CA: how many steps it took
  fm->noPcVisit = 0;                                          // ...and how many have been checked
  fm->noPcShot = -1;                                          // scene whose "no PC loaded" composition
                                                              //   was already checked (once per scene)
  fm->ldrShot = -1;                                           // load screen: the cursor row whose
                                                              //   composed frame has been hashed
  // The sequence machine carries the PPU's VRAM (64 KB), so it lives in static storage rather
  // than on this frame -- there is only ever one of it, and Reset re-seeds it on every entry.
  CtTitleIntroReset(&titleIntro);
  // ...and its exit's two sound commands ($7E:34AB / $34C2) reach the SPC through the same $7E:1E00
  // mailbox and the same `JSL $C7:0004` the field VM and the battle use. Attached even without an
  // SPC: the stores still land on the WRAM page, as they do on hardware with the driver's
  // latch down, and `post` is then inert.
  { static CtTitleSoundSink tsink; tsink.ctx = fm->audio; tsink.mail = titleSoundMail;
    tsink.post = titleSoundPost; tsink.wait = titleSoundWait;
    g_titleMail = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
    CtTitleIntroSetSoundSink(&titleIntro, &tsink); }
  fm->introShot = -1;                                       // last swing frame checked
  fm->seqFadeAt = 0; fm->seqBri0 = 0;                           // where $7E:34C2's brightness ramp began
  fm->seqShot = 0;                                            // the parked sequence's frame signature
  fm->seqOpen = 0;                                            // a non-title table entry is running
  fm->seqOpenFrame = 0;                                       // ...the frame its C3:0000 ran on
  fm->raceOn = 0; fm->raceEnded = 0;                              // ...as the native race (seq_race.h): open / END met
  fm->endOn = 0; fm->endEnded = 0;                                // ...as the native ending (seq_ending.h: 1), entry 3 (seq_entry3.h: 2)
                                                              //    or entry 4 (seq_entry4.h: 3)
  fm->gwN = NULL;                                        // the gate warp ($FD), native (seq_gwarp.c)
  fm->gwNState = 0;
  fm->gwOpenF = -0x7FFFFFF;                      // the frame the native warp took over on (its head's NMI was still the field's)
  fm->seqHold = 0;                                            // frames of the setup still to run
  fm->e5FieldWaits = 0; fm->e5Seq = 0; fm->e5TickFrame = -0x7FFFFFF;                                       // entry 5: C0/260E's waits still on the field's NMI (the clock)
                                                              //   before the machine's first NMI
                                                              //   (>0 = its index + 1, -1 = not ported)
                                                              //   is printed once, on its first draw
                                                              //   was announced for (-1 = none yet)
  fm->menuFormSlot = 0; fm->menuFormPick = -1;
  memset(fm->mtSprSeq, 0, sizeof fm->mtSprSeq);            /* the animating member's pose, one per menu frame */
  fm->mtSprChar = -1;                   // screen 5 (Form, C2/C621): picker slot ($0054 /
                                                             // $0F0D) + first-picked slot (-1 = none, $0F00)
  fm->menuItemRow = 0; fm->menuItemScroll = 0;                   // screen 2 (Item, C2/AA34): list cursor row 0..9 +
  fm->menuItemLabel = -1; fm->menuItemPicked = -1; fm->menuItemTgt = -1;  // scroll ($0416); label cell (-1 list, 0 Use/Move,
                                                             // 1 Organize); picked abs slot ($0F00, -1 none);
                                                             // target-select member (-1 not in it, 0..2 = $54-0x0C)
  fm->menuItemInfo = -1;       // Item substate 5: the equipment info panel's item (C2/AE91), -1 = none
  fm->menuItemSub = 2; fm->menuItemSubSeen = 0xFF;               // the Item screen's $68 (1 labels, 2 list, 3 picked, 4
                                                             //   organize) and C2/E984's copy of it, $0D17
  fm->menuTechFresh = 0;                                     // the Tech build's frame (C2/B979): no list, no bar
  fm->menuWinColour = 0;                                     // the window colour in VRAM/CGRAM (C2/C511: open + cell 6)
  fm->menuWinDim = -1;                                       // the colour the last C2/A0E7 halved into CGRAM row 4
  fm->menuCfgFresh = 0;                                      // the Config build's frame (C2/C3B5): no bar, the ribbon's
                                                             //   colour window still up ($0D13 untouched until C2/BF47)
  fm->menuItemOrg = 0;                                       // C2/AB4A: 1 = the sort's frame (C2/AB62 + its yield),
                                                             //   2 = C2/AE43's (the rows rebuilt, $54 := 0A, $68 := 1)
  memset(fm->menuItemShowBag, 0, sizeof fm->menuItemShowBag);                     // the rows on screen until C2/AE43 + FBE3 redraw them
  fm->menuItemTgtBuild = 0;                                  // C2/AF42's frames: 1 = the A's (C2/AFB5), 2 = C2/AFED's
                                                             //   (the panels), 0 = the overlay up ($0D13 bit 2)
  memset(fm->menuItemShown, 0, sizeof fm->menuItemShown);                      // the HP/MP C2/AFED last drew into the overlay's panels
  fm->menuItemPopCurve = -1; fm->menuItemPopPool = 0; fm->menuItemPopBits = 0;   // C2/9016: FF/CEBA index, 1 HP / 2 MP, $0F5D
                                    // C2/8E82 / C2/8EAB's numbers per party slot
  fm->menuItemB31C = 0;                                      // the pop-up is over: C2/B31C next frame
  fm->menuItemTabX = 0;                                      // a Tab's `$0DBD` (C2/B200): C2/B2E0 runs before C2/B31C
  fm->menuItemAllTask = 0;                                   // task slot 6 = C2/8AFD, an all-party item's three hands
  fm->menuNavHandOk = 1;                                     // C2/E954: this frame's nav hand ($0D9B was 0)
  fm->menuItemPopPal = 0x3FCB9CL;                           // the pop-up's colours: C2/8F55 FF/CB9C, C2/B2A7 FF/CBAC
  fm->menuItemPinTask = 0;                                   // task slot 6 = C2/89F2, the picked row's blinking hand
  fm->menuFormPickTask = 0;                                  // task slot 6 = C2/8A45, the Form's picked panel's hand
  fm->menuFormAnimReq = 0;                                   // C2/C805 ran this frame: its C2/C840 JSR C2/C973;
                                                             //   -1 = C2/C6E7's STZ $1811 for all seven (all still)
  fm->menuSprBuiltAtP = 0;                                  // the exchange's build played the blocks at P (C2/F643)
  fm->menuExchMhOk = 0;      // the exchange's last host (its close's fade redraws with it)
  fm->menuItemAAFF = 0;                                      // C2/AAFF yielded: the next frame redraws the rows, $68 := 2
  fm->menuFb = (uint8_t*)malloc((size_t)CAMW * CAMH * 3);
  memset(&mSave, 0, sizeof mSave);
              // --menutest: press-instant vs resume-instant fidelity
  memset(&fm->mtPre, 0, sizeof fm->mtPre); memset(&fm->mtPost, 0, sizeof fm->mtPost);
  fm->mtNp = 0; fm->mtDataOk = 0; fm->mtResumeOk = 0; fm->mtFnv = 0;
  fm->mtItemOk = 0;                // scripted Right+A -> Item screen decodes "Pendant" + B returns
  fm->mtStatusOk = 0;              // scripted Left+A+A -> Status screen 1 detail decodes correctly
  fm->mtTechOk = 0;                // scripted RR+A+A -> Tech screen 3 lists Crono's learned singles
  fm->mtConfigOk = 0;              // scripted R+A -> Config screen 4 decodes the settings list
  fm->mtFormOk = 0;                // scripted R+A+pick0+Down+pick1 -> Form swap $2980 00,01->01,00
  fm->mtSaveOk = 0;                // scripted R+A -> Save screen 6 reads the 3 SRAM slots (all empty)
  memset(fm->mtHp, 0, sizeof fm->mtHp);         // Crono cur/max, Marle cur/max (for the verdict line)
  fm->btBattleFrame = 0;           // --battletest: the frame the battle module ran (0 = not yet)
  fm->battleResolved = 0; fm->battleResolveFrame = 0;  // set the frame an interactive battle hands back (battlePhase
                                   // 1->0), for the post-victory return probe (battle_forest_return.md AD.5 step 6)
  fm->ngIntro = 0; fm->ngIntroT = 0;   // new-game 1000 A.D. overworld intro: 1 = the scripted pan is running; ngIntroT = its frame
  // One-shot for the boot cinematic. `newGame` is a session flag that is never consumed, and every exit goes
  // through the one overworld-entry handler, so without this every overworld entry would replay the 1000 A.D. pan
  // and the flock/fair cutscene seed. The boot chain stages one overworld entry (loc 496); this consumes it.
  // Not derived: the ROM's own gate lives in the C2 cinematic's script (story state).
  fm->ngIntroDone = 0;
  // Scene-transition fade (the SNES INIDISP model, like op 0xF0): 0 = none, 1 = fading out, 2 = fading in, 3 = the load's
  // own black window (see loadHold); fadeBri 0..15 scales the final frame; FADE_STEP = brightness levels per frame. A
  // frame of the load hands the CPU 357368 - 10480 (DRAM refresh) master cycles (field_load_cost.md).
  fm->fade = 0; fm->fadeBri = 15;
  fm->gwPhase = 0; fm->gwCtr = 0; fm->gwOp = 0; fm->gwLoop = 0;   // op-0xFF $80-$8F gate warp (gate_warp_fd_family.md)
  fm->ffPro = 0;         // op-0xFF < $90's own fade C0/3FC1-3FD1, ahead of either target: 1 = DECing, 2 = the jump's
                         //   frame (3FD3), 3 = over (or never ran: $0119 was 0 at the op) -- see the block before the warp
  fm->GW_SETUP = 113;      // FD/DB97's cost with NMI off, measured: the frames between the $0119
                                 // ramp reaching 0 and the effect counter's first 0, on both oracle
                                 // states (scene8_gate_cutscene f2360->f2473, taban f2465->f2578)
  fm->loadFadeF0 = -1;   // the frame the location landed = C0/2848's entry frame; the ramp ends 15 later
  // Whose fade-in `fade == 2` is: C0/2848's ramp belongs to the location load and is clocked by the ROM's $0119; the
  // naming screen and the ATB selector fade the field back in through a different routine with no $0119 ramp behind it.
  // (The brightness is this frame's $0119: the NMI uploads INIDISP, OAM and CGRAM together. The wipe's first frame also
  // takes the window the next C0/22D8 call writes: fieldWipeMask.)
  fm->loadRamp = 0;
  // C0/2848 decides at its entry, not at its end. `2848 JSR C0/286C / 284B BNE ->2866` reads `$011E` (C0/286C ends
  // `LDA $1E / RTS`) on the frame the load finishes, and only the tail `2866 STZ $1E` clears it, after the ramp has
  // run or been skipped. The ramp's iterations tick the new location's scripts (C0/00BF), so a script that stages
  // the next location with op 0xDE/0xDF sets `$011E` again during them. Latched here, at the load.
  fm->loadRampSkip = 0;
  // A WRAM seed taken inside that ramp (the CPU in the loop C0/284D-2864, `$0119` between 01 and 0E): no byte of WRAM says
  // so, so the harness that made the seed does, CT_SEED_LOADFADE=1 (tools/playthrough.py). The ramp goes on from the
  // seed's `$0119`. playthrough_leg_ledger.md.
  { const char* sl = getenv("CT_SEED_LOADFADE");
    if (sl && *sl == '1' && fm->loadWramPath) { fm->fade = 2; fm->loadRamp = 1; fm->loadFadeF0 = 0; } }
  fm->owVehicleModule = 0;   // the last overworld frame ran a vehicle's lead module ($027E != 0; world.c obLeadModule)
  fm->owEventModule = 0;     // ...or an event cell's ($0280 / $0281 != 0: the lead's own row in the pass)
  // The time gauge's phases ($027C = 8, C2/261D -> C2/6A34, disasm/notes/ow_time_gauge.md): 1 the world fading out (C2:2EC1,
  // 18 NMIs), 2 the NMI-off load (C2/2E23 + C2/6A34's half), 3 the gauge live (its own 18 NMIs, then a check after each),
  // 4 its fade-out (C2:74B3, 18 NMIs), 5 the NMI-off return (C2/2E72 + C2/2C93), 6 the world fading in (C2:2EC4, 17 NMIs).
  fm->owGaugePh = 0; fm->owGaugeT = 0; fm->owGaugeN = 0; fm->owGaugeEarly = 0; fm->owGaugeTrip = 0;
  // The world map's phases ($027C = 6, C2/258D -> C2/631F, disasm/notes/ow_world_map.md), the same shape: 1 the world's mosaic
  // and fade (C2:2EC7, 34 NMIs), 2 the NMI-off load (the stash + C2/631F's half), 3 the map live (a check after each NMI),
  // 4 its last 17 NMIs, 5 the NMI-off return (the stash back, C2/03EF, C2/2C93), 6 the world coming back (C2:2ED0, 41 NMIs).
  fm->owMapPh = 0; fm->owMapT = 0; fm->owMapEarly = 0;
  fm->owEntryEarly = 0;                                 // the world loader's NMI taken at once (C2/23CC in a vblank)
  fm->owPassHold = 0;   // frames the overworld stands still inside its pass's inline JSL (world.c obNative)
  fm->owPassResume = 0;  // ...and the suspended pass resumes on the frame after them
  fm->entrySweepPend = 0;   // C0/286C's C0/B0E6 owed by a location change, made on the entry ramp's first frame (fade 2)
  fm->loadPostTotal = 0;  // the load's object-pass cycles (g_ctLzSpriteCycles) when its scripts' init was done: where its
                           //   queued sound JSLs stand from its end (CtSceneLoadPostCycles)
   fm->loadWalkCyc = -1;   // the location load walked (field_cost.c) on the WRAM fieldLoad left
  fm->load9dc3 = 1928;    // ...and C0/9DC3's arm on the arrival tile (ct_load_9dc3_cycles), the host's half
  fm->loadW = 0; fm->loadW0 = 0;   // a walked load's CPU + sound-driver work from the NMI-off, and the hold it gave
  memset(&fm->loadWalk, 0, sizeof fm->loadWalk);
  fm->loadHold = 0;      // frames still owed to the load itself (fade == 3): the ROM is inside
                         // C0/00F4 with the screen blank and nothing else running at all
  fm->pendKind = 0;   // transition captured at fade-out start: 0 none, 1 scene->scene door, 2 scene->overworld, 3 overworld->scene
  fm->pendWorld = -1; // pendKind 2 from the overworld itself: the world C0:0000 loads (worldInit at the commit)
  fm->pendDest = 0; fm->pendFac = 0; fm->pendHasFlags = 0;
  fm->pendStateLoc = -1;   // debug F9 across scenes: the location being entered, whose ct_debug.state is restored at its end
  // pendX/pendY are the 16-bit ROM position scaled to pixels, so they carry the 4 fractional bits C0/42EE-430A puts
  // in the low byte ($FF = .9375, $7F = 7.9375); see the arrival-flag rule at the changeloc consumer below. -1 stays
  // the sentinel.
  fm->pendX = 0; fm->pendY = 0;
  fm->pendTileX = -1; fm->pendTileY = -1;   // the arrival tile the entry was staged with ($0102/$0103) -- what the
                                        //   camera entry law reads (C0/7506 / C0/755A); -1 = the dest's own spawn
  fm->pendWX = 0; fm->pendWY = 0;                                              // overworld destination pixels
  fm->selftestFrames = (fm->tframes > 0) ? fm->tframes : (fm->talkObj >= 0 ? 50 : 1);  // --frames honored; talk default 50
  // dialogue paging + typewriter state (per open box)
  fm->tbStr = NULL; fm->tbStrLen = 0; fm->tbPage = 0; fm->tbReveal = 0; fm->tbN = 1;
  fm->tbLastIdx = -1; fm->tbLastTbl = -2;
  // plain text uses the line model (smooth scroll); choices keep the page model
  fm->tbNL = 1; fm->tbLine = 0; fm->tbTop = 8; fm->tbAdv = 0; fm->lastCamY = 0;
  fm->tbAnim = 0;   // a view of the machine's $0127 (C0/1FFF, C0/2036), read where it is used; the host never counts it
  fm->tbPageFollowed = 0;  // the window already moved for the page the machine is ramping (8..C)
  // The window's four line slots, as VRAM holds them (drawTbSlots), and the line buffer $7E:F000 they are filled from:
  // tbBufPos/tbBufN = the line being typed and how many of its characters, cleared by C0/20B2 at every break (215B /
  // 2161) and page (1FB4). The field NMI (C0/EB79) copies the buffer into window line $0131 while $0136 != 0.
  for (int k = 0; k < 4; k++) { fm->tbSlotPos[k] = -1; fm->tbSlotN[k] = 0; } fm->tbBufPos = -1; fm->tbBufN = 0;
  fm->tbLineStepDue = 0; fm->tbBreakAt = -1;   // a break's iteration was spent (the next one steps $0131) / the break paid for
  fm->tbNPause = 0; fm->tbPauseNext = 0; fm->tbAutoEnd = 0;   // code 03 (TB_PAUSE)
  fm->tbClose = 0; fm->tbWasActive = 0; fm->tbWasChoice = 0;   // the close ramp (C0/2032) + the edge that arms it
  fm->choiceSel = 0; fm->didSelect = 0;                    // selected option in a decision box
  fm->nmLastId = -1; fm->nmRow = 0; fm->nmCol = 0; fm->nmPos = 0; memset(fm->nmBuf, 0, sizeof fm->nmBuf);  // name-entry screen state
                                                                            // (5-slot buffer, nmPos = cursor)
  // nmCt = the ROM's working buffer $0F00..$0F05 in its own encoding: prefilled by a 6-byte MVN of the character's name
  // record (C2/E489-E49A); a typed key stores the raw grid byte (C2/E33D), a backspace $FF (C2/E302). The commit's trim
  // and the duplicate validator read this (CT glyph codes against the $7E:2C23 records; $FF erased, $EF a typed space).
  memset(fm->nmCt, 0, sizeof fm->nmCt);
  fm->nmMsgShow = 0;                             // the "Enter a name" prompt is up (C2/E40E's $0D13 = 7F, until C2/E209)

  // the selector's cursor row ($54: 0 ACTIVE, 1 WAIT) and its description typewriter (drawn frames since C2/E5D3
  // restaged it; huge = settled) -- screen $0D's, run in the menu block
  fm->atbSelRow = 0;
  fm->atbTypeStep = 1 << 20;

  fm->powerOnLoad = 0;                               // the load below is the power-on's (its window begins on frame 0)
  fieldPowerOnAudio(fm);   // the power-on's sound start (the driver boot and the first posts).
  // ---- A world-map capture as the start: `--loadwram` of a state whose $0100 is a world (>= 0x1F0) ----
  // The world loads (worldInit), the loader's placement runs on the capture's position (worldEnterAt; party $0283/$0285,
  // camera $20 / $26 = the position less (128,112)) without the entry's song post, and the capture's WRAM goes back over
  // what the placement rebuilt. No fade: the capture's screen is lit. Harness only.
  fieldWorldCaptureStart(fm);   // a world-map capture as the start (--loadwram of a world state): the world loads and the loader's placement runs on the capture's position.
  // The capture's objects are its entry's only: every later world entry is the ROM's (C2/2C1D's clear and the bootstrap
  // script). Left set, the bridges would hold $1C/$1D lit under the exit's fade-out object, which then never reaches
  // C2/2103 (`STZ $1BF6`), and the next world's fade-in dies on the bit (C2/2116).
  g_owObjFromCapture = 0;
}

// the power-on's sound start (the driver boot and the first posts). Moved out of fieldStateInit unchanged (D8).
static void fieldPowerOnAudio(FieldMain* fm) {
  if (fm->powerOn && fm->audio && CtAudioReady(fm->audio)) {
    uint8_t* cw = CtWramSys(fieldWram());
    // The frame grid: a slice runs vblank to vblank and frame k's posts follow the vblank that opens it. Power-on (c 0)
    // is line 0, inside the frame the first vblank (line 225, 37 lines before the next line 0) closes, so frame 0 has
    // no SPC at all. On the rule's cartridge (PEEK_APUTRACE) every END f<k> from f3 on is at APU k x 17,088 - 2,414.
    CtAudioFrameOrigin(fm->audio, LD_FRAME_MASTER + (262L - 225L) * 1364L);
    CtAudioAdvance(fm->audio, POWERON_TO_C7);            // FD:C000, C0/000E's clears: the SPC runs from its own power-on
    long long um = 0; int uf = 0;
    if (CtAudioColdBoot(fm->audio, &um, &uf)) fm->coldResetWall = POWERON_TO_C7 + (long)um;
    CtAudioSeedMailboxPage(fm->audio, cw);
    fm->coldResetCyc = RESET_SRAM_SCAN;
    printf("power-on: C0/0053 JSL C7:0000 uploaded the driver from the SPC's boot ROM: %lld master cycles, %d frame(s)\n", um, uf);
    fm->coldResetHold = 1; fm->fadeBri = 0; fm->powerOnLoad = 1;
    { int rl = cw[0x0100] | (cw[0x0101] << 8), rtx = cw[0x0102], rty = cw[0x0103], rb = cw[0x0104];
      fm->pendKind = 1; fm->pendDest = rl;
      fm->pendX = (rtx * 256 + ((rb & 0x04) ? 0x00 : 0x80)) / 16.0;
      fm->pendY = (rty * 256 + ((rb & 0x08) ? 0x7F : 0xFF)) / 16.0;
      fm->pendTileX = rtx; fm->pendTileY = rty; fm->pendFac = rb & 3;
      fm->pendHasFlags = 1; memcpy(fm->pendFlags, cw + 0x10000, 0x200);
      fm->fade = 1;
      printf("reboot: JML C0:0000 -> loc %03X tile(%d,%d) bits%02X\n", rl, rtx, rty, rb); }
  }
}

// a world-map capture as the start (--loadwram of a world state): the world loads and the loader's placement runs on the capture's position. Moved out of fieldStateInit unchanged (D8).
static void fieldWorldCaptureStart(FieldMain* fm) {
  if (fm->loadWramPath && g_owObjFromCapture && fm->haveWorld && fm->f.vm) {
    uint8_t* hw = CtWramSys(fieldWram());
    int wl = (hw[0x0100] | (hw[0x0101] << 8)) & 0x1FF;
    int wpx = hw[0x0283] | (hw[0x0284] << 8), wpy = hw[0x0285] | (hw[0x0286] << 8);
    static uint8_t keepCap[0x20000];
    memcpy(keepCap, hw, sizeof keepCap);
    fieldFree(&fm->f);
    fm->haveWorld = worldInit(&fm->assets, &fm->wd, wl - 0x1F0);
    if (fm->haveWorld) {
      g_owCaptureStart = 1; worldEnterAt(&fm->wd, wpx, wpy); g_owCaptureStart = 0;
      memcpy(hw, keepCap, sizeof keepCap);
      // ...and its colours: the capture's CGRAM is its shadow $0920 as the NMI last uploaded it (C2/01A6), which the
      // loader's writes past its own CGRAM DMA reach only that way (C2/2D91's OBJ palette 1 at $0A40).
      for (int c = 0; c < 256; c++) fm->wd.cgw[c] = (uint16_t)(hw[0x0920 + c * 2] | (hw[0x0921 + c * 2] << 8));
      worldPalRefresh(&fm->wd, 0, 256);
      // (...and the rest of the camera is the capture's as well: BG3's scroll `$24` / `$2A`, the drift's fractions and
      //  the dust wave's phase, which the placement began afresh -- leg 132, seeded on 2300 A.D.'s world: `$24` F4DC on
      //  the cartridge's row f0 and FFFC in the port, the dust 3668-4003 px off on every picture)
      CtWorldCamSeed(&fm->wd.cam, hw);
      fm->wd.mv.posX = fm->wd.mv.probeX = (uint16_t)wpx; fm->wd.mv.posY = fm->wd.mv.probeY = (uint16_t)wpy;   // the exact pixel (the
      fm->wd.cam.bg1h = fm->wd.cam.bg2h = (uint16_t)(hw[0x20] | (hw[0x21] << 8));                  //   entry rounds to the
      fm->wd.cam.bg1v = fm->wd.cam.bg2v = (uint16_t)(hw[0x26] | (hw[0x27] << 8));                  //   8-px cell)
      CtWorldTilemapBuild(&fm->wd.stm, fm->wd.wram, &fm->wd.cam);
      fm->wd.entryLatch = (uint16_t)(hw[0x1B32] | (hw[0x1B33] << 8));
      { long rl = 0; const uint8_t* rimg = CtBattleRom(&rl); if (rimg) CtWorldSetRom(rimg, rl); CtWorldSetIrisCircle(CtIrisCircleImage); }
      g_owNoMarker = 0; fm->inWorld = 1; fm->worldTick = 0; fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget(); fieldLowKnown(0x1000, 0x1000, 0); fm->fade = 0; fm->fadeBri = 15; fm->pendKind = 0;
      fprintf(stderr, "[loadwram] a world capture: world %d entered at its own (%d,%d), camera (%d,%d)\n",
              wl - 0x1F0, wpx, wpy, fm->wd.cam.bg1h, fm->wd.cam.bg1v);
    }
  }
}

// --walktest <dir> (D8): walk through the engine's 8-way feeler collision until blocked.
static int fieldModeWalkTest(FieldMain* fm) {
  int dx = fm->walkDir == 'r' ? 1 : fm->walkDir == 'l' ? -1 : 0, dy = fm->walkDir == 'd' ? 1 : fm->walkDir == 'u' ? -1 : 0;
  int run = getenv("CT_RUN") != NULL;                                   // headless run test: CT_RUN=1
  double sx0 = fm->px, sy0 = fm->py; int steps = 0;
  for (int s = 0; s < 900; s++) {
    if (!fieldPlayerCollide(&fm->f.C, fm->f.vm, fm->f.vm ? CtScenePlayerObj(fm->f.vm) : 1, &fm->pz, &fm->px, &fm->py, dx, dy, run, 1, NULL, NULL)) break;   // engine feelers + actor collision
    steps++;
  }
  printf("walktest: scene %d dir %c: (%.1f,%.1f) -> (%.1f,%.1f) subtile=(%d,%d)/256 %d steps %s\n",
         fm->scene, fm->walkDir, sx0, sy0, fm->px, fm->py, ((int)(fm->px * 16)) & 0xFF, ((int)((fm->py - 1) * 16)) & 0xFF,
         steps, steps < 899 ? "BLOCKED" : "open");
  fieldFree(&fm->f); CtAssetsClose(&fm->assets); return 0;
}

// main()'s audio bring-up (D8): the device (interactive or CT_AUDIO_FORCE) and/or the rule's headless SPC, the
// driver upload; any failure degrades to a silent run.
static void fieldAudioOpen(FieldMain* fm) {
  if ((fm->audioOn && (!fm->selftest || getenv("CT_AUDIO_FORCE")) && !getenv("CT_NOAUDIO")) || fm->ruleSpc) {
    SDL_AudioSpec want, have;
    memset(&want, 0, sizeof want);
    want.freq = fm->audioHz; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 2048;
    if (fm->audioOn && (!fm->selftest || getenv("CT_AUDIO_FORCE")) && !getenv("CT_NOAUDIO"))
      fm->audioDev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (fm->audioDev || fm->ruleSpc) {
      if (fm->audioDev) {
        fm->audioHz = have.freq;
        fm->audioSamplesPerFrame = fm->audioHz / 60;            // one NTSC frame's worth (snes/dsp.c's 534@32040*32)
        fm->audioBuf = (int16_t*)calloc((size_t)fm->audioSamplesPerFrame * 2, sizeof(int16_t));
      }
      // the same cached ROM the battle gfx use -- or, for a reference that runs the sound processor's ROM program
      // (CT_AUDIO_SPC=ref / lockstep, CT_AUDIO_FROM_ROM), the dump itself when the engine runs on the empty image
      const char* spcMode = getenv("CT_AUDIO_SPC");
      int audioRef = getenv("CT_AUDIO_FROM_ROM") || (spcMode && (!strcmp(spcMode, "ref") || !strcmp(spcMode, "lockstep")));
      long arl = 0; const uint8_t* arom = audioRef ? CtBattleDumpRom(&arl) : CtBattleRom(&arl);
      // the sound's data from the asset container (CT_ASSET_SND_*: the driver, songs, samples, effect sets) when it holds
      // them -- the ROM is then not read for the sound; CT_AUDIO_FROM_ROM=1 takes them from the ROM (the comparison)
      fm->audio = fm->powerOn ? CtAudioInitPowerOn(arom, arl, getenv("CT_AUDIO_FROM_ROM") ? NULL : &fm->assets)
                      : CtAudioInitWith(arom, arl, getenv("CT_AUDIO_FROM_ROM") ? NULL : &fm->assets);
      if (fm->audio && fm->ruleSeeded) CtAudioSeedFromApu(fm->audio, fm->seedSpc->apu);   // (the rule: the image's own SPC)
      if (fm->audio && CtAudioRuleOn() && !g_ruleAudio) CtAudioSetRuleOff(fm->audio, 1);   // (the rule: not this SPC)
      // --loadstate with the snapshot's SPC beside it (`<state>.apu`, written by F5): the restored WRAM already holds the
      // CPU's side of the APU protocol, so neither the mailbox seed nor the song re-stage below may write over it -- the
      // SPC goes back with it instead, as F9 does.
      char stateApu[1024] = "";
      if (fm->loadStatePath && fm->stateRestored && !fm->ruleSeeded) {
        snprintf(stateApu, sizeof stateApu, "%s.apu", fm->loadStatePath);
        FILE* af = fopen(stateApu, "rb");
        if (af) fclose(af);
        else { fprintf(stderr, "[loadstate] no %s -- the location's song starts from a cold driver\n", stateApu); stateApu[0] = 0; }
      }
      if (fm->audio && CtAudioReady(fm->audio) && fm->f.vm) {
        if (!fm->ruleSeeded && !stateApu[0]) CtAudioSeedMailboxPage(fm->audio, CtSceneMem7E(fm->f.vm));     // the $C7:00FF tail incl. the $1E05 latch
        g_fieldAudio = fm->audio;
        CtWorldSetJsl(owSoundJsl);                    // the overworld pass's inline JSL (C2/2F0F)
        { static CtSoundSink sink; sink.ctx = fm->audio; sink.post = fieldSoundPostVm; sink.port = fieldSoundPort; sink.songBytes = fieldSoundSongBytes;
          CtSceneSetSoundSink(&sink); CtSceneLoadPostsMode(1); }   // the VM's six sound ops reach the SPC (a load's
                                                                    //   last ones in its last frame: CtSceneLoadPostsFlush)
        // ...and the battle module's anim-script SFX reach it through the same wire (battle.h's
        // CtBattleSoundSink; disasm/notes/battle_sfx_ops_inputs.md sec. 6). Same `post`, because both sides
        // stage the same $7E:1E00 mailbox on the same WRAM image -- battle.c runs on CtSceneMem7E too.
        { static CtBattleSoundSink bsink; bsink.ctx = fm->audio; bsink.post = fieldSoundPost;
          bsink.voices = fieldSoundVoices;          // so a battle SFX can be checked on its output
          bsink.port = g_ruleAudio ? fieldSoundPort : NULL;   // CD/0432's `LDA $002141` (CtBattleExitPoll): only an SPC
                                                     //   that stands for the cartridge's answers it; else it reads 0
          bsink.postRule = g_ruleAudio ? fieldSoundPostBattleRule : NULL;   // the rule: priced, the main thread stalls
          bsink.frameSpc = g_ruleAudio ? fieldSoundFrameSpc : NULL;          // ...and a headless fight's SPC runs
          CtBattleSetSoundSink(&bsink); }
        // In the ROM the $C7 upload tail seeds $1E00-$1EFF at boot, before any location load. Here the first
        // scene loads before the SPC exists, and CtAudioSeedMailboxPage's memset wipes the command fieldLoad
        // staged, so the scene's song is re-staged once after the seed (the same $F6 record through the same
        // path). Later loads find the page live.
        if (!fm->ruleSeeded && !stateApu[0] && !fm->powerOn) { int song = fieldLocationSong(fm->scene);   // (a seeded SPC already plays the image's song; the power-on's is the reset's load's, below)
          uint8_t* mm = CtSceneMem7E(fm->f.vm);
          if (fm->ruleSpc) CtAudioSetEngineMode(fm->audio, 2);         // (the rule: a location load's JSLs run with the NMI off)
          mm[0x1E01] = 0x00; mm[0x1E02] = 0xFF; mm[0x1E03] = 0xFF; mm[0x1E00] = 0x81;
          CtAudioService(fm->audio, mm);                            // C0/1B6E stop/prepare
          if (song >= 0) { mm[0x29AE] = (uint8_t)song;
                           mm[0x1E01] = (uint8_t)song; mm[0x1E00] = 0x10;
                           CtAudioService(fm->audio, mm); }         // C0/1B86 load + play
          if (fm->ruleSpc) CtAudioSetEngineMode(fm->audio, 0); }
        if (stateApu[0] && !CtAudioLoadState(fm->audio, stateApu))
          fprintf(stderr, "[loadstate] %s did not load -- the SPC stays cold (the music may break)\n", stateApu);
        if (fm->audioDev) SDL_PauseAudioDevice(fm->audioDev, 0);
        fprintf(stderr, "[audio] SPC700 up: driver in ARAM, %d Hz, %d samples/frame, the sound's data from %s\n",
                fm->audioHz, fm->audioSamplesPerFrame, CtAudioFromAssets(fm->audio) ? "the asset container" : "the ROM");
      } else {
        fprintf(stderr, "[audio] no ROM (CT_ROM) or upload incomplete -- silent\n");
        if (fm->audioDev) SDL_CloseAudioDevice(fm->audioDev);
        fm->audioDev = 0;
        free(fm->audioBuf); fm->audioBuf = NULL;
        CtAudioFree(fm->audio); fm->audio = NULL;
      }
    }
  }
}

// main()'s window (D8, present.h): the software renderer under the logical size for a headless run, the player's
// window, backend, driver and vsync for an interactive one, and the options overlay. 0 = no window.
static int fieldWindowOpen(FieldMain* fm) {
  memset(&fm->pc, 0, sizeof fm->pc);
  fm->pc.title = "Belthasar"; fm->pc.w = CAMW * 2; fm->pc.h = CAMH * 2; fm->pc.picW = CAMW; fm->pc.picH = CAMH;
  fm->pc.software = !g_hostInteractive && (fm->selftest || g_noPace); fm->pc.logical = !g_hostInteractive; fm->pc.vsync = 1; fm->pc.sdlDriver = "";
  if (g_hostInteractive) {
    const CtSettings* st = CtSettingsGet();
    hostWindowSize(&fm->pc.w, &fm->pc.h);
    fm->pc.fullscreen = st->fullscreen; fm->pc.backend = st->backend; fm->pc.sdlDriver = st->renderDriver; fm->pc.vsync = st->vsync;
    fm->pc.hidden = getenv("CT_OVERLAY_SHOT") != NULL;     // (the probe: no window on the player's screen)
    { const char* sz = getenv("CT_OVERLAY_SHOT_SIZE"); int sw = 0, sh = 0;   // (the probe at a screen's size: the scale modes)
      if (fm->pc.hidden && sz && sscanf(sz, "%dx%d", &sw, &sh) == 2 && sw > 0 && sh > 0) { fm->pc.w = sw; fm->pc.h = sh; fm->pc.fullscreen = 0; } }
  }
  fm->pr = CtPresentCreate(&fm->pc);
  if (!fm->pr) { printf("FAIL: no window: %s\n", SDL_GetError()); return 0; }
  fm->win = CtPresentWindow(fm->pr);
  if (g_hostInteractive) {                             // the picture is placed by hostDstRect, the overlay on top
    hostApplyVideo(fm->pr);
    fprintf(stderr, "[video] %s\n", CtPresentName(fm->pr));
    if (CtOverlayInit(fm->pr)) fprintf(stderr, "[options] F1: options (%s)\n", CtSettingsPath());
#ifdef __APPLE__
    if (CtOverlayAvailable()) CtMacInstallSettingsMenu();
#endif
  }
  return 1;
}

// CT_OWBOAT_SHOT=<out.raw> (D8): the overworld next to the coastal boat, the ambient VM a few frames, the composed view.
static int fieldModeOwBoatShot(FieldMain* fm) {
  // These two fixtures enter the world without a location change, which the ROM never does: C0/0066 dispatches
  // into bank C2 only after the loader has committed $0100/$0102/$0104, and worldEnterSong reads $0104 to pick
  // the loader arm (C2's $7F:040C dispatch; bit 7 = the cutscene loader). So stage the entry as an exit does and
  // commit it. Interactive entry = the cutscene bit clear (the oracle's forest exit: $0104 = 01).
  { uint8_t* r0 = CtWramSys(fieldWram());
    if (r0) { r0[0x0112] = 0xF0; r0[0x0113] = 0x01;        // dest loc $01F0 = world 0
              r0[0x0114] = 0; r0[0x0115] = 0; r0[0x0116] = 0;   // arrival cell + flags, no bit7
              CtWramCommitLocation(fieldWram(), 0); } }
  int bx = 496, by = 336;
  for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE) {
    const uint8_t* B = fm->wd.objSnap + (b - OWOBJ_BASE);
    if ((B[0] | (B[1] << 8)) == OWOBJ_CLASS_VM && B[OWOBJ_ATTR] == 0xB4) { bx = B[OWOBJ_XPOS] | (B[OWOBJ_XPOS + 1] << 8); by = B[OWOBJ_YPOS] | (B[OWOBJ_YPOS + 1] << 8); break; }
  }
  worldEnterAt(&fm->wd, bx + 48, by + 48);                  // camera centres on the player, boat up-left
  int nfr = atoi(getenv("CT_OWBOAT_FRAMES") ? getenv("CT_OWBOAT_FRAMES") : "40");
  uint8_t* sfb = malloc((size_t)CAMW * CAMH * 3);
  for (int f = 0; f < nfr; f++) { CtWorldDrawListReset(fm->wd.wram); CtWorldAmbientFrame(fm->wd.wram, &fm->wd.cam, &fm->wd.stm);
                                  owLatchShow(&fm->wd); CtWorldOamBuild(fm->wd.wram, fm->wd.cam.bg2h, fm->wd.cam.bg2v); }
  worldCompose(&fm->wd, sfb);
  FILE* of = fopen(getenv("CT_OWBOAT_SHOT"), "wb");
  if (of) { uint16_t wh[2] = { CAMW, CAMH }; fwrite(wh, 2, 2, of); fwrite(sfb, (size_t)CAMW * CAMH * 3, 1, of); fclose(of); }
  { uint32_t fnv = 2166136261u;                        // render canary over the composed OW view
    for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) { fnv ^= sfb[i]; fnv *= 16777619u; }
    printf("owcompose: %dx%d fnv32=%08X\n", CAMW, CAMH, fnv); }
  // The frame each live ambient object shows, decoded from the ROM descriptor its anim sub-VM is parked on
  // (CtWorldAnimFrame): piece count, signed anchor and tile name, without pixels.
  { int shown = 0;
    for (int b = OWOBJ_BASE; b < OWOBJ_END && shown < 4; b += OWOBJ_STRIDE) {
      const uint8_t* B = fm->wd.wram + b;
      if ((B[0] | (B[1] << 8)) != OWOBJ_CLASS_VM || !B[OWOBJ_ATTR]) continue;
      int dx, dy, nm, fl, n = CtWorldAnimFrame(B, &dx, &dy, &nm, &fl);
      if (!n) continue;
      int slot = -1;                                   // the derived atlas slot, when the tile is mapped
      for (int m = 0; m < CT_OWGULLMAP_N; m++) if (ctOwGullMap[m].name == nm) { slot = ctOwGullMap[m].slot; break; }
      printf("owframe: blk %04X attr=%02X anim=C3:%04X -> pieces=%d dx=%+d dy=%+d name=%03X flip=%d slot=%d\n",
             b, B[OWOBJ_ATTR], (unsigned)(B[OWOBJ_ANIM] | (B[OWOBJ_ANIM + 1] << 8)), n, dx, dy, nm, fl, slot);
      shown++;
    } }
  printf("owboat-shot: boat at world(%d,%d), %d ambient frames, boatN=%d -> %s\n",
         bx, by, nfr, fm->wd.boatN, getenv("CT_OWBOAT_SHOT"));
  free(sfb); return 0;
}

// CT_OWRIDE_TEST=<wram> (D8): the boat-ride VM on an oracle overworld WRAM, its pc and position as they advance.
static int fieldModeOwRideTest(FieldMain* fm) {
  static uint8_t owtmp[0x20000];
  FILE* wf = fopen(getenv("CT_OWRIDE_TEST"), "rb");
  size_t owgot = wf ? fread(owtmp, 1, 0x20000, wf) : 0;
  if (wf) fclose(wf);
  if (owgot != 0x20000) {                             // short read/open failure: comparing zeros/garbage
    fprintf(stderr, "owride: FAILED to read 128KB wram from %s (got %u bytes)\n",
            getenv("CT_OWRIDE_TEST"), (unsigned)owgot);   // below would be a false verdict -- bail
    return 1;
  }
  // Does the base $7F:0400 blob already contain the ride scripts? Compare $7F:0400..1A00.
  int d = -1; for (int i = 0x400; i < 0x1A00; i++) if (fm->wd.wram[0x10000 + i] != owtmp[0x10000 + i]) { d = i; break; }
  printf("owride: base $7F:0400-1A00 vs oracle: %s (firstDiff=$7F:%04X)\n", d < 0 ? "IDENTICAL" : "DIFFERS", d);
  // load objects only ($0B30-$1B30) keeping the base scripts, unless CT_OWRIDE_FULL=1
  if (getenv("CT_OWRIDE_FULL")) memcpy(fm->wd.wram, owtmp, 0x20000);
  else memcpy(fm->wd.wram + OWOBJ_BASE, owtmp + OWOBJ_BASE, 0x1000);
  CtWorldCamSeed(&fm->wd.cam, fm->wd.wram);
  int nfr = atoi(getenv("CT_OWRIDE_FRAMES") ? getenv("CT_OWRIDE_FRAMES") : "1200");
  uint16_t lastpc = 0xFFFF;
  for (int f = 0; f <= nfr; f++) {
    const uint8_t* B = fm->wd.wram + OWOBJ_CHILD_BASE;
    uint16_t pc = (uint16_t)(B[OWOBJ_PC] | (B[OWOBJ_PC + 1] << 8));
    int x = B[OWOBJ_XPOS] | (B[OWOBJ_XPOS + 1] << 8), y = B[OWOBJ_YPOS] | (B[OWOBJ_YPOS + 1] << 8);
    if (pc != lastpc) { printf("owride f%d boat pc%04X pos(%d,%d)\n", f, pc, x, y); lastpc = pc; }
    CtWorldDrawListReset(fm->wd.wram);
    CtWorldAmbientFrame(fm->wd.wram, &fm->wd.cam, &fm->wd.stm);
  }
  printf("owride: done %d frames\n", nfr); return 0;
}

// main()'s fresh scene entry (D8): the lead's C0/5709 placement, the C0/7506 camera, then C0/286C's door list, text
// palette, chests, tilemaps, object slots and palette sweep.
static void fieldFreshEntry(FieldMain* fm) {
  // The ROM's order (objpal_allocator.md sec 8): the scene load C0/56B0 places every object through its script-init
  // runner C0/5709, and only then does the location entry C0/286C set the camera (0A50 -> 74A6 -> 7506/7553) and sweep
  // the palette slots (2881 -> C0/B0E6). The lead is placed here first, as C0/5709 does, unless its own fn0 placed it
  // (C0/42B8's arrival into $1800/$1880, or a later `8B`/`8D`: ct_vm.c pcLeadInitArm); the camera still takes the arrival
  // tile (C0/7553 reads $0103).
  int arrTX = (int)fm->px / 16, arrTY = (int)fm->py / 16;
  { int L = CtScenePlayerObj(fm->f.vm);                    // (--at is the harness's own placement and wins)
    if (fm->atX >= 0 || !CtSceneLeadScriptPlaced(fm->f.vm, L, &fm->px, &fm->py))
      CtSceneSetActorPosF(fm->f.vm, L, fm->px, fm->py); }            // the ROM's C0/5709 lead placement
  if (!fm->stateRestored)                                  // a fresh load: the C0/7506 entry law alone (C0/A385-A4FB's BG2/BG3
    CtSceneLoadCameraEntry(fm->f.vm, arrTX, arrTY);        //   scroll was decoded in fieldLoad, before the init, with the map)
  else {                                               // a --loadstate snapshot: the $1D page re-cleared and re-decoded
    CtSceneCameraEntry(fm->f.vm, arrTX, arrTY);            //   over the restored one, as this entry always did for it
    uint8_t m1, m2, m3; CtFieldSceneMapHeader(fm->f.sd, &m1, &m2, &m3);
    CtSceneLayerScrollLoad(fm->f.vm, m1, m2, m3);
  }
  fieldDoorListApply("load", g_sndTraceFrame);         // C0/286C's first JSR (the list C0/28AA just emptied)
  fieldPaletteText(CtWramSys(fieldWram()));            // C0/2887 JSR C0/70E9: the text palette and the page copy
  fieldChestPrebumpWram(CtWramSys(fieldWram()), CtWramGlb(fieldWram()), fm->scene, fm->f.C.cw, fm->f.C.ch);   // ...then 0A50 -> A712
  fieldEntryTilemapFill(&fm->f, fm->scene);                    // C0/0A73-0AC0: the entry builds the tilemaps and DMAs them
                                                      //   clamp((arrTile-8)*16, mask), 16-aligned. The
                                                      //   arrival tile = the spawn tile (foot = tile*16+8/+16).
  fieldPassObjSlots();                                 // C0/2872 JSR C0/6F79
  // C0/2881 -> C0/B0E6, needs both of the above. Not over a restored F5 snapshot: the sweep is a location load's, and the
  // snapshot already holds what it wrote ($0F00, the slots, the animation timers) as the frame it was taken left them.
  if (!fm->stateRestored) CtScenePalSweepEntry(fm->f.vm);
}

// --loadwram (D8): seed the VM, the lead, the camera, the window and the BG from a lake state's WRAM block.
static void fieldSeedFromLoadWram(FieldMain* fm) {
  if (fm->loadWramPath && fm->f.vm) {                           // --loadwram: seed the VM + player from a lake state's WRAM
    FILE* lf = fopen(fm->loadWramPath, "rb");
    uint8_t* fb = NULL; long sz = 0;
    if (lf) {
      fseek(lf, 0, SEEK_END); sz = ftell(lf); fseek(lf, 0, SEEK_SET);
      fb = (sz > 0) ? (uint8_t*)malloc((size_t)sz) : NULL;
      if (fb && fread(fb, 1, (size_t)sz, lf) != (size_t)sz) { free(fb); fb = NULL; }
      fclose(lf);
    }
    if (!fb) fprintf(stderr, "[loadwram] FAILED to read %s\n", fm->loadWramPath);
    else {
      long i = 0; while (i < sz && fb[i] != '\n') i++; i++;          // skip the header line
      uint8_t* wram = NULL;
      while (i + 11 <= sz) {
        if (fb[i + 3] != ':') break;
        int bsz = atoi((char*)(fb + i + 4));                          // "TAG:NNNNNN:<data>"
        if (memcmp(fb + i, "RAM", 3) == 0) {
          long n = bsz < 0x20000 ? bsz : 0x20000;                     // clamp to the block size AND the
          if (n > sz - i - 11) n = sz - i - 11;                       // file's actual remaining payload
          if (n < 0) n = 0;
          wram = (uint8_t*)calloc(1, 0x20000);
          if (wram) memcpy(wram, fb + i + 11, (size_t)n);
          break;
        }
        i += 11 + bsz;
      }
      if (wram) {
        CtSceneSeedFromWram(fm->f.vm, wram);
        // (Positions come from CtSceneSeedFromWram, which keeps the $1800/$1880 sub-pixel fraction; flooring
        //  them here would move the D9 staging walk, battle_ai_interp.md sec. 12.)
        int lead = wram[0x197] / 2;                                   // $0197 = lead-PC X-offset = index*2
        int lx = wram[0x1800 + lead * 2] | (wram[0x1801 + lead * 2] << 8);
        int ly = wram[0x1880 + lead * 2] | (wram[0x1881 + lead * 2] << 8);
        if (lx || ly) {                                               // only override the spawn if the WRAM carries a
          fm->px = lx / 16.0; fm->py = ly / 16.0;                             // real lead position (oracle states do; a hand-
          fm->camSeeded = 1;                                              // built seed leaves $1800 zero -> keep the scene's
          // ...and the plane the lead stands on. $0155 is the player's z (collision.c's `plane`, written back
          // by C0/9C5C, defaulted to 1 by the location load at C0/0C4C LDA #01 / STA $55). `pz` is the host's
          // mirror, and field.c pushes it into $0155 before every collision call, so it must take the seed's value.
          fm->pz = wram[0x0155] & 3;
          // ...and the lead's facing. The A handler probes with the lead's own byte (C0/1ACA LDX $97 /
          // LDA $1600,X / ASL A / JSR C0/1CFC); `pfac` is the host's mirror of it.
          fm->pfac = wram[0x1600 + lead * 2] & 3;
        }
        // the camera comes from the WRAM seed ($1D page memcpy'd by CtSceneSeedFromWram) -- live + mid-phase
        fprintf(stderr, "[loadwram] seeded VM from %s, lead obj%d at (%.0f,%.0f)\n", fm->loadWramPath, lead, fm->px, fm->py);
        fieldWindowFromRom(CtSceneMem7E(fm->f.vm));          // the seed is a loaded location: its window is $2991's
        // ...and its BG: the maps as its WRAM holds them (an open door is a bumped cell there, C0/0D4C) and the frame each
        // animated record shows (the seed's VRAM is not in the image); the colours follow the live page every frame.
        fieldMapFromWram(&fm->f, CtSceneMem7E(fm->f.vm), "loadwram");
        memset(g_ctMapVouch, 1, sizeof g_ctMapVouch);   // (the seed is the cartridge's WRAM, every byte of it)
        CtVmBgWramMark(0xC800, 0xE000, 1);
        g_fieldVramReal = fieldSeedVramFromEnv("loadwram");   // (no VRAM with the seed: the OBJ words are not the cartridge's)
        free(wram);
      } else fprintf(stderr, "[loadwram] FAILED to find RAM block in %s\n", fm->loadWramPath);
      free(fb);
    }
  }
}

// --battletest / --menutest (D8): seed the VM and the lead from the raw 128KB WRAM capture, and the arena's BG.
static void fieldSeedFromBattleWram(FieldMain* fm) {
  if (fm->btWram && fm->f.vm) {                                 // --battletest: seed the VM + player from the raw
    CtSceneSeedFromWram(fm->f.vm, fm->btWram);                  // 128KB WRAM image (reuses the --loadwram infra;
                                                        // the sidecar has no state-file framing)
    // (positions come from CtSceneSeedFromWram with their sub-pixel fraction, battle_ai_interp.md sec. 12.)
    int btLead = fm->btWram[0x197] / 2;                     // $0197 = lead-PC X-offset (idx*2)
    fm->px = (fm->btWram[0x1800 + btLead * 2] | (fm->btWram[0x1801 + btLead * 2] << 8)) / 16.0;
    fm->py = (fm->btWram[0x1880 + btLead * 2] | (fm->btWram[0x1881 + btLead * 2] << 8)) / 16.0;
    fm->camSeeded = 1;                                     // camera from the WRAM $1D page seed (mid-seek preserved)
    fprintf(stderr, "[battletest] seeded VM from %s, lead obj%d at (%.0f,%.0f)\n", fm->btWramPath, btLead, fm->px, fm->py);
    g_fieldVramReal = fieldSeedVramFromEnv("battletest");
    fieldWindowFromRom(CtSceneMem7E(fm->f.vm));              // the seed is a loaded location: its window is $2991's (the
                                                        //   load's own C0/7084 pass read the WRAM the seed replaced)
    // The arena is the field's BG as the IRQ last left it: a battle keeps the tile machine's records, its step tables and
    // the $7F:6000 characters, so what each animated record shows is read from them as for a --loadwram seed
    // (field_bg_anim.md). The map at $7E:3000 is not taken: nothing has checked it survives a battle.
    if (fm->f.sd && fieldTileAnimSeedShown(fm->f.sd, CtSceneMem7E(fm->f.vm))) {
      int nw = 0, nh = 0; uint8_t* nprio = NULL;
      uint8_t* nb = CtFieldSceneBake(fm->f.sd, &nw, &nh, &nprio);
      if (nb) { free(fm->f.base); free(fm->f.prio); fm->f.base = nb; fm->f.prio = nprio; fm->f.W = nw; fm->f.H = nh; } else free(nprio);
    }
  }
}

// --loadstate (D8): restore a debug F5 snapshot at start-up (the scene is already loaded, the pointers match).
static void fieldRestoreLoadState(FieldMain* fm) {
  if (fm->loadStatePath && fm->f.vm) {                           // --loadstate: restore a debug F5 snapshot at startup
    double plr[4]; int r = fieldStateLoad(fm->f.vm, fm->loadStatePath, plr);   // (scene already loaded, pointers match)
    fm->stateRestored = r > 0;
    if (r == 2) { fm->px = plr[0]; fm->py = plr[1]; fm->pz = (int)plr[2]; fm->pfac = (int)plr[3];   // full restore (incl. Z plane)
      fprintf(stderr, "[loadstate] restored %s, lead at (%.0f,%.0f)\n", fm->loadStatePath, fm->px, fm->py); }
    else if (r == 1) {                                   // older snapshot (VM only): resync from lead + derive Z
      int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, CtScenePlayerObj(fm->f.vm), &pl, &sp, &ax, &ay, &fa);
      fm->px = ax; fm->py = ay; fm->pfac = fa;
      fm->pz = CtSceneMem7E(fm->f.vm)[0x0155] & 3;               // the snapshot's own $0155, not the tile's `zb & 3`
      fprintf(stderr, "[loadstate] restored %s (VM only), lead at (%d,%d)\n", fm->loadStatePath, ax, ay);
    } else fprintf(stderr, "[loadstate] FAILED (wrong scene? rebuild?) for %s\n", fm->loadStatePath);
    if (r) fieldMapFromWram(&fm->f, CtSceneMem7E(fm->f.vm), "loadstate");
  }
}

// main()'s reads of the naming screen's cursor, window and message box and the menu font (D8).
static void fieldLoadNamingAssets(FieldMain* fm) {
  { uint32_t tl = 0; const uint8_t* tb = CtAssetGet(&fm->assets, CT_ASSET_NAMESPRITES, 1, &tl);  // cursor triangle
    if (tb && tl >= 2 + (uint32_t)tb[0] * tb[1] * 4) nsTri = tb; }
  { uint32_t nl = 0; const uint8_t* nb = CtAssetGet(&fm->assets, CT_ASSET_NAMEWIN, 0, &nl);       // window background
    if (nb && nl >= 4) nsWin = nb; }
  { uint32_t gl = 0; const uint8_t* gb = CtAssetGet(&fm->assets, CT_ASSET_NAMEMSG, 0, &gl);       // "Enter a name" box
    if (gb && gl >= 8) nsMsg = gb; }
  { uint32_t ml = 0; const uint8_t* mb = CtAssetGet(&fm->assets, CT_ASSET_MENUFONT, 0, &ml);     // menu font
    if (mb && ml >= 256 * 16) {
      menuFont = mb;
      memcpy(menuFontC2Buf, mb, sizeof menuFontC2Buf);                                     // C2/968D: FF/8C60 ...
      memcpy(menuFontC2Buf + 0x30 * 16, CtMenuFontOverlayC9FC(), 0x100);                   //   + FF/C9FC at 0x30
      menuFontC2 = menuFontC2Buf; } }
}

// main()'s ROM set-up (D8): the battle module's ROM image, the ROM-free fallback, the container's tables and LZ
// streams, and the VM's hooks into them.
static void fieldLoadRomTables(FieldMain* fm) {
  // The battle module's ROM tables (enemy stats CC/4700, names CC/6500, field enemy records E4/F600). Optional:
  // without them only a D8 battle stages zeroed enemy stats. The E4/F600 table is wired into the VM so a fresh
  // op-0x83 load writes the ROM's $1201,X byte (a WRAM-seeded scene already carries the oracle's value).
  { const char* rp = getenv("CT_ROM"); if (!rp) rp = "Chrono_Trigger_USA_SNES.sfc";
    const char* noRom = getenv("CT_NO_ROM");                     // the ROM-free gate: run as if no dump were here
    int romOk = (noRom && *noRom) ? 0 : CtBattleLoadRom(rp);     // default = the ROM in the cwd
    if (!romOk && fm->datpath && !(noRom && *noRom)) {                                     // not in cwd -> try next to the assets file, so
      char alt[520];                                            // running from build/ (`--assets ../ct_assets.dat`)
      const char* s1 = strrchr(fm->datpath, '/'); const char* s2 = strrchr(fm->datpath, '\\');   // still finds the ROM.
      const char* sep = s1 > s2 ? s1 : s2;                       // (else the ROM-dependent char-init/item-names/
      if (sep && (size_t)(sep - fm->datpath) < sizeof alt - 40) {    //  battle silently do nothing: $2600 stays
        size_t n = (size_t)(sep - fm->datpath) + 1;                  //  zeroed and the menu shows Crono at level 0.)
        memcpy(alt, fm->datpath, n); memcpy(alt + n, "Chrono_Trigger_USA_SNES.sfc", 28);
        romOk = CtBattleLoadRom(alt);
      }
    }
    // The ROM-free runtime (docs/ROM.md): a container made by the ROM-free setup holds every table and stream the
    // engine reads (CT_ASSET_TABLE / CT_ASSET_LZ), so no dump is needed. The engine still takes an image to index
    // through romview.h and src/lz.c: an empty one (zeros, never read; CT_ROM_CENSUS guards it like the dump).
    if (!romOk) {
      if (CtAssetsRomFree(&fm->assets) && CtBattleUseEmptyRom())
        { romOk = 1; fprintf(stderr, "[rom] no dump: running from %s alone (the ROM-free runtime)\n", fm->datpath ? fm->datpath : "ct_assets.dat"); }
      else
        fprintf(stderr, "[rom] note: ROM not found ('%s' + the assets dir), and the container is not a ROM-free one: "
                        "regenerate it (tools/setup.py) or name the dump with CT_ROM=<path>.\n", rp);
    }
    CtWorldSetOp4EHook(owWindowCallHook);                        // op 4E -> $C6:E241 / E27E through the translation
    // The ROM's small tables from the container (CT_ASSET_TABLE, src/romview.h); CT_TABLES_FROM_ROM=1 keeps the ROM.
    // (Before the handles below: the enemy records' pointer is the table's.)
    if (!getenv("CT_TABLES_FROM_ROM")) { CtRomViewUse(&fm->assets); CtRomViewPatch(CtRomApplyMemPatch); }
    if (romOk) { CtSceneSetEnemyRecTable(CtBattleFieldEnemyRecs(), 256 * 10);
      long rl = 0; const uint8_t* rb = CtBattleRom(&rl);          // + the full image for the load-op
      CtSceneSetRomImage(rb, rl); } }                             //   gfx/palette allocator mirrors
  // The LZ streams from the container (CT_ASSET_LZ, src/lz.h): a decompression of the ROM image's stream is served
  // from ct_assets.dat when it holds that stream (the bytes and both of C3/0557's costs); CT_LZ_FROM_ROM=1 keeps the ROM.
  { long rl = 0; const uint8_t* rb = CtBattleRom(&rl);
    if (rb && !getenv("CT_LZ_FROM_ROM")) { ct_lz_use_assets(&fm->assets, rb); ct_lz_add_rom_image(CtRomImage(NULL)); } }
  g_ctVramSink = fieldVramSink;                                   // the caption plane's DMAs (move.c) into this VRAM image
}

// CT_SPRITEPROBE=<sprite>,<frame> (moved out of main() unchanged, D8).
static int fieldModeSpriteProbe(FieldMain* fm) {
  int sp = 0, af = 0;
  sscanf(getenv("CT_SPRITEPROBE"), "%d,%d", &sp, &af);
  static uint8_t idx[CT_SPR_W * CT_SPR_H]; uint8_t pal[48];   // 72 KB: not on the stack
  uint32_t sl = 0;
  const uint8_t* sb = CtAssetGet(&fm->assets, CT_ASSET_SPRITE, (uint32_t)sp, &sl);
  int ok = sb ? CtComposeSprite(sb, sl, af, idx, pal) : -1;
  printf("sprite %d frame %d: blob=%u ok=%d\n", sp, af, sl, ok);
  FILE* pf = fopen("build/sprprobe.raw", "wb");
  if (pf) { fwrite(pal, 48, 1, pf); fwrite(idx, sizeof idx, 1, pf); fclose(pf); }
  return 0;
}

// CT_DUMPMAP=<path> [CT_DUMPMAP_COPY] (moved out of main() unchanged, D8).
static int fieldModeDumpMap(FieldMain* fm) {
  const char* cps = getenv("CT_DUMPMAP_COPY");       // optional "x1,y1,x2,y2,dx,dy,flags;..."
  if (cps && fm->f.sd) {
    int v[7], vi = 0, acc = 0, any = 0;
    for (const char* p = cps;; p++) {
      if (*p >= '0' && *p <= '9') { acc = acc * 16 + (*p - '0'); any = 1; }
      else if ((*p >= 'a' && *p <= 'f') || (*p >= 'A' && *p <= 'F')) { acc = acc * 16 + ((*p | 32) - 'a' + 10); any = 1; }
      else {
        if (any && vi < 7) v[vi++] = acc;
        acc = 0; any = 0;
        if (*p == ';' || !*p) {
          if (vi == 7) CtFieldSceneCopyTiles(fm->f.sd, v[0], v[1], v[2], v[3], v[4], v[5], v[6]);
          vi = 0;
          if (!*p) break;
        }
      }
    }
    int nw = 0, nh = 0; uint8_t* nprio = NULL;
    uint8_t* nb = CtFieldSceneBake(fm->f.sd, &nw, &nh, &nprio);
    if (nb) { free(fm->f.base); free(fm->f.prio); fm->f.base = nb; fm->f.prio = nprio; fm->f.W = nw; fm->f.H = nh; }
    CtFieldSceneDumpTiles(fm->f.sd, 23, 5, 27, 11);
  }
  FILE* mf = fopen(getenv("CT_DUMPMAP"), "wb");
  if (mf) { uint32_t dm[2] = {(uint32_t)fm->f.W, (uint32_t)fm->f.H};
            fwrite(dm, 8, 1, mf); fwrite(fm->f.base, (size_t)fm->f.W * fm->f.H * 3, 1, mf);
            if (fm->f.prio) fwrite(fm->f.prio, (size_t)fm->f.W * fm->f.H, 1, mf);   // + the FG prio mask
            fclose(mf); }
  printf("dumped %dx%d map\n", fm->f.W, fm->f.H);
  return 0;
}

// main()'s start-up choice (D8): the story flags $7F0000 the create-time prescan reads (--flags, the battletest
// capture, --loadwram, --loadstate, --newgame, the --boot SRAM scan) and the cold attract's power-on start.
static void fieldStoryFlagsSetup(FieldMain* fm, uint8_t* gmem) {
  if (fm->flagsPath) { FILE* gf = fopen(fm->flagsPath, "rb"); if (gf) { fm->haveFlags = (fread(gmem, 1, 0x200, gf) == 0x200); fclose(gf); } }
  if (fm->btWram) { memcpy(gmem, fm->btWram + 0x10000, 0x200); fm->haveFlags = 1; }   // battletest: the capture's own
                                                     // $7F0000 story flags (storyline 8 gates scene 6's cast)
  // --loadwram: the seed's own story flags must reach the create-time prescan too. fieldLoad runs every object's
  // fn0 before CtSceneSeedFromWram overlays the WRAM, and a storyline branch there (op 0x18, C0/6442 `LDA $7F0000 /
  // CMP op1 / BCS`) tested against zero flags takes the wrong arm (scene 129 would kill its cutscene controller).
  if (fm->loadWramPath && !fm->haveFlags) {
    uint8_t* lw = fieldReadLakeWram(fm->loadWramPath);
    if (lw) { memcpy(gmem, lw + 0x10000, 0x200); fm->haveFlags = 1; free(lw); }
  }
  // Only a seed that is an overworld capture restores the captured object array (owBootstrapObjects). A field seed's later
  // world entry is an ordinary entry, and the ROM bootstraps it like any other -- the ferry's pay (scene 18 / 56, `E0 F0 03
  // 3F 28`) reaches its ride only through that bootstrap.
  if (fm->loadWramPath) {
    uint8_t* lw = fieldReadLakeWram(fm->loadWramPath);
    if (lw) { g_owObjFromCapture = (lw[0x0100] | (lw[0x0101] << 8)) >= 0x1F0; free(lw); }
  }
  // --loadstate: the snapshot names its own scene ($0100 of the image it carries) and story page, so `--scene` is
  // optional. The restore below is same-scene only; a `--scene` that disagrees is reported, and the snapshot wins.
  if (fm->loadStatePath) {
    uint8_t sf[0x200]; int sl = CtSceneStateLoc(fm->loadStatePath, sf);
    if (sl >= 0) {
      if (fm->sceneSet && fm->scene != sl)
        fprintf(stderr, "[loadstate] %s was taken in loc %03X (scene %d), not scene %d -- loading its own\n",
                fm->loadStatePath, sl, sl, fm->scene);
      fm->scene = sl; fm->sceneSet = 1;
      if (!fm->haveFlags) { memcpy(gmem, sf, 0x200); fm->haveFlags = 1; }
    }
  }
  if (fm->newGame) {                       // new game: start at the title/naming scene 0 with the New-Game menu
    if (!fm->sceneSet) fm->scene = 0;          // flag glb[0x61]($7F0061)=1 set, so scene 0 runs the new-game setup
    gmem[0x61] = 1; fm->haveFlags = 1;     // (Crono naming + $54 bit7 + party init), not the attract demo (-> 433).
  }
  // ---- `--scene 433` from cold: the attract as the power-on reaches it ----
  // A cold `--scene` start into the attract (loc 1B1) plays the power-on that enters it (the reset C0/000E with its
  // driver upload, scene 0's boot script, 1B1's load with its sound posts C0/1B73 / C0/1B8B), on a blank cart. Frames
  // are numbered from the title's first tick; the 91 before it are -91..-1. boot_loader.md, "Source notes".
  fm->vehicleFrameBase = 0;
  if (fm->sceneSet && fm->scene == ATTRACT_LOC && !fm->loadWramPath && !fm->loadStatePath && !fm->newGame && !fm->bootNatural && fm->atX < 0 &&
      !fm->worldTest && !fm->battleTest && !fm->menuTest && fm->reenterDest < 0) {
    fm->bootNatural = 1; fm->scene = 0; fm->vehicleFrameBase = -ATTRACT_FRAME0; g_sramForceFresh = 1;
  }
  g_presentFrame0 = fm->vehicleFrameBase;
  // ---- --boot: the game's own cold entry (disasm/notes/boot_loader.md sec. 1) ----
  // The reset (C0/000E) runs C0/0057 `LDA #09 / JSL $C2:8004`, the SRAM scan C2/8D6A: a valid slot -> C2/95BB and
  // $7F0061 = 2, none -> C2/956E and $7F0061 = 0; scene 0's boot script routes on it. `--newgame` sets glb[0x61] = 1.
  if (fm->bootNatural) {
    if (!fm->sceneSet) fm->scene = 0;
    gmem[0x61] = (uint8_t)CtMenuSaveBootScan(fieldSram(), CT_SRAM_BYTES, CtWramSys(fieldWram()),
                                             ctCharBase, (long)sizeof ctCharBase);
    fm->haveFlags = 1;
    if (gmem[0x61] == 1) fm->newGame = 1;  // (never on the first pass -- the scan writes only 0 or 2)
    if (fm->selftest) printf("boot: SRAM scan (C2/8D6A) -> $7F0061=%d (%s)\n", gmem[0x61],
                         gmem[0x61] == 2 ? "cart holds a save" : "blank cart");
  }
}

// main()'s asset reads for the boxes, the naming screen and the menu's standing sprites (D8).
static void fieldLoadUiAssets(FieldMain* fm) {
  fm->fontLen = 0; fm->font = CtAssetGet(&fm->assets, CT_ASSET_FONT, 0, &fm->fontLen);
  if (fm->font && fm->fontLen < FONT_GLYPHS + FONT_GLYPHS * 48u) fm->font = NULL;  // widths + 84 glyphs x 48B =
                                                     // cDrawGlyphP's reach; renderers null-check font
  g_font = fm->font;                                     // for the headless battle-shot compose (see g_font)
  { uint32_t wl = 0; const uint8_t* wb = CtAssetGet(&fm->assets, CT_ASSET_WINDOW, 0, &wl);
    if (wb && wl >= 1 + (uint32_t)wb[0] * 256 * 3) { tbWinH = wb[0]; tbWinPx = wb + 1; } }
  for (int c = 0; c < 8; c++) {                                                            // the naming's portraits
    uint32_t pl = 0; const uint8_t* pb = CtAssetGet(&fm->assets, CT_ASSET_PORTRAIT, c, &pl);
    if (pb && pl >= 2 + (uint32_t)pb[0] * pb[1] * 3) nsPortrait[c] = pb;
  }
  { uint32_t sl = 0; const uint8_t* sb = CtAssetGet(&fm->assets, CT_ASSET_NAMESPRITES, 0, &sl);  // hand
    if (sb && sl >= 2 + (uint32_t)sb[0] * sb[1] * 4) nsHand = sb; }
  // The seven menu standing sprites. sprite id == charId for the PCs (the VM's own op->charId map,
  // pcSprite() in ct_vm.c: ops 0x57/5C/62/68/6A/6C/6D -> 0..6), so CT_ASSET_SPRITE[c] is character c.
  for (int c = 0; c < 7; c++) {
    uint32_t sl2 = 0, al2 = 0;
    const uint8_t* sb2 = CtAssetGet(&fm->assets, CT_ASSET_SPRITE, (uint32_t)c, &sl2);
    const uint8_t* an2 = CtAssetGet(&fm->assets, CT_ASSET_SPRITEANIM, (uint32_t)c, &al2);
    if (!sb2 || !an2 || al2 < 5 || !an2[0]) continue;
    mnSprBlob[c] = sb2; mnSprBlobLen[c] = sl2;         // kept for the animator's compose-any-frame hook
    mnSprAnim[c] = an2; mnSprAnimLen[c] = al2;
    int af2 = an2[3];                                  // the standing frame (measured on all seven)
    uint8_t* sidx2 = (uint8_t*)malloc(CT_SPR_W * CT_SPR_H); uint8_t spal2[48];
    if (!sidx2) continue;
    if (CtComposeSprite(sb2, sl2, af2, sidx2, spal2)) {
      int x0 = CT_SPR_W, x1 = -1, y0 = CT_SPR_H, y1 = -1;
      for (int yy = 0; yy < CT_SPR_H; yy++)
        for (int xx = 0; xx < CT_SPR_W; xx++)
          if (sidx2[yy * CT_SPR_W + xx]) {
            if (xx < x0) x0 = xx; if (xx > x1) x1 = xx;
            if (yy < y0) y0 = yy; if (yy > y1) y1 = yy;
          }
      if (x1 >= x0 && y1 >= y0 && (x1 - x0 + 1) <= 255 && (y1 - y0 + 1) <= 255) {
        int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
        uint8_t* blob = (uint8_t*)malloc(2 + (size_t)bw * bh * 4);
        if (blob) {
          blob[0] = (uint8_t)bw; blob[1] = (uint8_t)bh;
          for (int yy = 0; yy < bh; yy++)
            for (int xx = 0; xx < bw; xx++) {
              uint8_t v = sidx2[(y0 + yy) * CT_SPR_W + (x0 + xx)];
              uint8_t* d = blob + 2 + ((size_t)yy * bw + xx) * 4;
              d[0] = v ? spal2[v * 3] : 0; d[1] = v ? spal2[v * 3 + 1] : 0;
              d[2] = v ? spal2[v * 3 + 2] : 0; d[3] = v;   // alpha = the colour index (menu.c: F5ED/F628)
            }
          free(mnPartySprBuf[c]); mnPartySprBuf[c] = blob; mnPartySpr[c] = blob;
        }
      }
    }
    free(sidx2);
  }
}

// --desctest (moved out of main() unchanged, D8).
static int fieldModeDescTest(FieldMain* fm) {
  (void)fm;
  // --desctest: the item/equip description line through the renderer path (CtMenuEquipDesc, the Equip screen's
  // bottom bar), which reads the ROM's table ($CC:2EB1 via C2/F2F3, baked by tools/_gen_menudesc.py). No other
  // check covers this text. The ids span a plain heal, three other line kinds, a tab (its ROM form carries
  // quotes), two stat bonuses, an id whose ROM string is empty, and the longest string in the table.
  static const int ids[] = { 0xBD, 0xC6, 0xC7, 0xC8, 0xCD, 0x95, 0x96, 0x98, 0xB6, 0xD6, 0x74 };
  int n = 0, empty = 0;
  for (int k = 0; k < (int)(sizeof ids / sizeof ids[0]); k++) {
    char d[40];
    int got = CtMenuEquipDesc(ids[k], d, sizeof d);
    // a raw CT code (the closing quote 0xE2; the opening one is ASCII '"') prints as {E2}, so the check sees it
    char pr[160]; int o = 0;
    for (const unsigned char* q = (const unsigned char*)(got > 0 ? d : ""); *q && o < (int)sizeof pr - 5; q++)
      o += (*q >= 0x80) ? snprintf(pr + o, sizeof pr - o, "{%02X}", *q) : snprintf(pr + o, sizeof pr - o, "%c", *q);
    pr[o] = 0;
    printf("desctest: %02X -> \"%s\"\n", ids[k], pr);
    if (got > 0) n++; else empty++;
  }
  { int tot = 0, cnt = CtMenuDescTable(&tot);
    printf("desctest: %d shown, %d empty; table %d entries, %d non-empty (CC/2EB1)\n",
           n, empty, cnt, tot); }
  return 0;
}

// --battletest / --menutest (D8): headless defaults and the 128KB oracle WRAM capture. 0 = the capture cannot be read.
static int fieldBattleTestSetup(FieldMain* fm) {
  fm->btWram = NULL;                            // --battletest/--menutest: the raw 128KB oracle WRAM image
  if (fm->battleTest || fm->menuTest) {
    fm->selftest = 1;                                    // headless (SDL dummy driver + no frame governor)
    if (!fm->sceneSet) fm->scene = 6;                        // the capture is a scene-6 state (loc from its $0100)
    if (!fm->tframes) fm->tframes = fm->battleTest ? 3000 : 600; // frame cap (early exit on PASS/FAIL)
    if (fm->battleTest && !dbg.tbAutoAdv) dbg.tbAutoAdv = "1";   // auto-advance the script's textboxes (BB 04 victory line)
    // No automatic debug-end: --battletest runs the fight to the headless 4000-frame cap (fieldBattleConsumer) unless
    // CT_BATTLE_DEBUGEND is given. Note: do not arm it here with SDL_setenv; on Windows that is SetEnvironmentVariable,
    // which the CRT's getenv() never sees, so the platforms would differ.
    FILE* bf = fopen(fm->btWramPath, "rb");
    if (bf) {
      fm->btWram = (uint8_t*)calloc(1, 0x20000);
      if (fm->btWram && fread(fm->btWram, 1, 0x20000, bf) != 0x20000) { free(fm->btWram); fm->btWram = NULL; }
      fclose(bf);
    }
    if (!fm->btWram) { printf("%s: FAIL (cannot read 128KB wram '%s')\n", fm->battleTest ? "battletest" : "menutest", fm->btWramPath); return 0; }
  }
  return 1;
}

// main()'s option loop (D8): every `--option` sets FieldMain or runs a whole mode and returns its exit code;
// FIELD_ARGS_GO = carry on into the game.
static int fieldParseArgs(FieldMain* fm, int argc, char** argv) {
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--menucost") && i + 1 < argc) return fieldModeMenuCost(argc, argv, i);  // the menu open's priced slot scan for a battery (menu_cost.h),
    // --passcost <wram> <loc hex>: C0/286C's pass priced over a WRAM image taken AT the pass (an oracle dump, `ct.exe
    // --hookpc 286C` with CT_HOOK_DUMPWRAM) -- how field_cost.c is graded against the cartridge's traces
    // (tools/reload_cost_cmp.py). --reloadcost <wram> <loc hex> <x|c8>: the whole reload stretch over the WRAM the menu
    // leaves at its RTL.
    if ((!strcmp(argv[i], "--passcost") || !strcmp(argv[i], "--reloadcost")) && i + 2 < argc) {
      static uint8_t rom[0x400000], wr[0x20000];
      FILE* fr = fopen("Chrono_Trigger_USA_SNES.sfc", "rb"); FILE* fw = fopen(argv[i + 1], "rb");
      long rl = fr ? (long)fread(rom, 1, sizeof rom, fr) : 0;
      if (fw) { size_t n = fread(wr, 1, sizeof wr, fw); (void)n; }
      if (fr) fclose(fr); if (fw) fclose(fw);
      int loc = (int)strtol(argv[i + 2], NULL, 16);
      CtReloadCost rc; long v;
      if (!strcmp(argv[i], "--passcost")) v = ct_field_pass_cycles(rom, rl, wr, loc, &rc);
      else v = ct_field_reload_cycles(rom, rl, wr, loc, (i + 3 < argc && !strcmp(argv[i + 3], "c8"))
                                      ? CT_RELOAD_CALLER_C8 : CT_RELOAD_CALLER_X, &rc);
      printf("%s: loc %03X pre %ld pass %ld (slot-1 run %ld, %d drawn) total %ld%s%s\n", argv[i] + 2, loc, rc.pre,
             rc.pass, rc.vm, rc.objects, v, rc.why ? " -- NOT WALKED: " : "", rc.why ? rc.why : "");
      return 0;
    }
    if (!strcmp(argv[i], "--asccensus")) {                  // every PC anim script's opcodes (battle.c CtBattleAscCensus)
      if (!CtBattleLoadRom("Chrono_Trigger_USA_SNES.sfc")) { printf("asccensus: no ROM\n"); return 1; }
      CtBattleAscCensus(); return 0;
    }
    if (!strcmp(argv[i], "--walktest") && i + 1 < argc) { fm->walkDir = argv[++i][0]; continue; }  // headless sub-pixel walk
    if ((!strcmp(argv[i], "--assets") || !strcmp(argv[i], "--datonly")) && i + 1 < argc) fm->datpath = argv[++i];
    else if (!strcmp(argv[i], "--tables") && i + 1 < argc) i++;   // the table pack (a data-free build; read above)
    else if (!strcmp(argv[i], "--scene") && i + 1 < argc) { fm->scene = atoi(argv[++i]); fm->sceneSet = 1; }
    else if (!strcmp(argv[i], "--itemdemo")) g_itemDemo = 1;    // seed a wounded party + Tonic/items to test the item menu
    else if (!strcmp(argv[i], "--boot")) fm->bootNatural = 1;      // the game's own cold entry (boot_loader.md):
                                                              // C0/0057's SRAM scan decides $7F0061, scene 0's
                                                              // boot script then routes title / load / new game.
    else if (!strcmp(argv[i], "--newgame")) fm->newGame = 1;       // start a NEW GAME: scene 0 (naming + flag init,
                                                              // glb[0x61]=1) -> the overworld-pan changeloc is
                                                              // shortcut straight to the bedroom (loc 2), skipping
                                                              // the C2 1000 A.D. intro cinematic (498..271 chain).
    else if (!strcmp(argv[i], "--sramcheck") && i + 1 < argc) return fieldModeSramCheck(argc, argv, i);
    else if (!strcmp(argv[i], "--loadcheck") && i + 1 < argc) return fieldModeLoadCheck(argc, argv, i);
    else if (!strcmp(argv[i], "--loadflags") && i + 1 < argc) fm->flagsPath = argv[++i];
    else if (!strcmp(argv[i], "--walkscript") && i + 1 < argc) fm->walkScript = argv[++i];  // selftest: "u:30,r:10,a:1,." per-frame input
    else if (!strcmp(argv[i], "--walkpipe")) { fm->walkPipe = 1; fm->walkScript = ""; }   // a harness feeding the keys live
    else if (!strcmp(argv[i], "--walkfile") && i + 1 < argc) {   // the same, read from a file (a route past the command line's 32 K)
      FILE* wf = fopen(argv[++i], "rb"); long wn = 0; char* ws = NULL;
      if (wf) { fseek(wf, 0, SEEK_END); wn = ftell(wf); fseek(wf, 0, SEEK_SET); ws = (char*)malloc((size_t)wn + 1);
                if (ws) { wn = (long)fread(ws, 1, (size_t)wn, wf); ws[wn] = 0; } fclose(wf); }
      if (!ws) { fprintf(stderr, "--walkfile: cannot read %s\n", argv[i]); return 1; }
      fm->walkScript = ws;
    }
    else if (!strcmp(argv[i], "--play") && i + 1 < argc) fm->playScript = argv[++i];        // goal-directed drive (see the runner)
    else if (!strcmp(argv[i], "--talk") && i + 1 < argc) fm->talkObj = atoi(argv[++i]);
    else if ((!strcmp(argv[i], "--tframes") || !strcmp(argv[i], "--frames")) && i + 1 < argc) fm->tframes = atoi(argv[++i]);  // selftest: frames before capture
    else if (!strcmp(argv[i], "--page") && i + 1 < argc) fm->targetPage = atoi(argv[++i]);  // selftest: auto-advance to page N
    else if (!strcmp(argv[i], "--choose") && i + 1 < argc) fm->chooseSel = atoi(argv[++i]); // selftest: cursor on option N
    else if (!strcmp(argv[i], "--select")) fm->doSelect = 1;                                 // selftest: actually pick it
    else if (!strcmp(argv[i], "--at") && i + 2 < argc) { fm->atX = atoi(argv[i + 1]); fm->atY = atoi(argv[i + 2]); i += 2; }  // place the player (px py)
    else if (!strcmp(argv[i], "--loadwram") && i + 1 < argc) fm->loadWramPath = argv[++i];  // seed the VM from a lake state's WRAM (reproduce a savestate)
    else if (!strcmp(argv[i], "--statesize")) { printf("ctfs: sizeof(CtScene)=%u\n", CtSceneStateSize()); exit(0); }   // debug: the CTFS layout this build loads (tools/fixtures.py)
    else if (!strcmp(argv[i], "--loadstate") && i + 1 < argc) fm->loadStatePath = argv[++i];  // debug: restore an F5 snapshot at startup (same --scene)
    else if (!strcmp(argv[i], "--showprio")) fm->showPrio = 1;                              // debug: tint foreground tiles red
    else if (!strcmp(argv[i], "--gotoexit")) fm->gotoExit = 1;
    else if (!strcmp(argv[i], "--worldtest")) fm->worldTest = 1;   // headless: house -> overworld -> market -> overworld
    else if (!strcmp(argv[i], "--wramlife")) g_wramLifeOn = 1; // sentinel-probe the $7E lifetime per load
    else if (!strcmp(argv[i], "--reentertest") && i + 1 < argc) { fm->reenterDest = atoi(argv[++i]); fm->selftest = 1; }  // enter scene N via a transition
    else if (!strcmp(argv[i], "--battletest")) {               // headless: the GATO battle end-to-end (op 0xD8 ->
      fm->battleTest = 1;                                          // staging -> module -> debug-end -> Silver Points),
      if (i + 1 < argc && argv[i + 1][0] != '-') fm->btWramPath = argv[++i];   // checked against the pinned oracle bytes
    }
    else if (!strcmp(argv[i], "--menutest")) {                 // headless: X-menu open/close end-to-end (scripted X ->
      fm->menuTest = 1;                                            // fade -> save -> menu screen fnv32 + panel data ->
      if (i + 1 < argc && argv[i + 1][0] != '-') fm->btWramPath = argv[++i];   // B -> restore, resume byte-identical)
    }
    else if (!strcmp(argv[i], "--selftest")) { fm->selftest = 1; if (i + 1 < argc && argv[i + 1][0] != '-') fm->shot = argv[++i]; }
    else if (!strcmp(argv[i], "--seqstage")) return fieldModeSeqStage(argc, argv, i);
    else if (!strcmp(argv[i], "--owop05")) return fieldModeOwOp05(argc, argv, i);
    else if (!strcmp(argv[i], "--wipecall") && i + 2 < argc) return fieldModeWipeCall(argc, argv, i);
    else if (!strcmp(argv[i], "--owwincall") && i + 3 < argc) return fieldModeOwWinCall(argc, argv, i);
    else if (!strcmp(argv[i], "--owwinmask") && i + 4 < argc) return fieldModeOwWinMask(argc, argv, i);
    else if (!strcmp(argv[i], "--wipemask") && i + 1 < argc) return fieldModeWipeMask(argc, argv, i);
    else if (!strcmp(argv[i], "--seqhdma")) return fieldModeSeqHdma(argc, argv, i);
    else if (!strcmp(argv[i], "--seqtimeline")) return fieldModeSeqTimeline(argc, argv, i);
    else if (!strcmp(argv[i], "--sprtest")) fm->sprTest = 1;   // (printed after the assets load)
    else if (!strcmp(argv[i], "--desctest")) fm->descTest = 1;   // (printed after the assets load)
    else if (!strcmp(argv[i], "--wingradtest")) return fieldModeWinGradTest(argc, argv, i);
    else if (!strcmp(argv[i], "--techtest")) return fieldModeTechTest(argc, argv, i);
    else if (!strcmp(argv[i], "--equiptest") && i + 1 < argc) return fieldModeEquipTest(argc, argv, i);
    else if (!strcmp(argv[i], "--itemtest") && i + 2 < argc) return fieldModeItemTest(argc, argv, i);   // headless item Use/Move/Organize logic check
  }
  return FIELD_ARGS_GO;
}

// main()'s frame loop, the block under `if (btDone || fm->frameNo >= fm->selftestFrames - 1)`: moved out unchanged (D8).
static void fieldBattleTestEnd(FieldMain* fm, uint8_t* s, uint8_t* g, int locW, int ackedBack) {
  int ok = 0, tot = 0;
#define BTCHK(cond, ...) do { tot++; if (cond) ok++; else { printf("battletest: MISMATCH "); printf(__VA_ARGS__); printf("\n"); } } while (0)
  if (locW == 19) {
    // ---- FOREST scenario (battle_scenario2.md T4.1/T4.4): 3x Hetake ----
    // Staged enemy recs $29BF+12*slot (T4.1, against the oracle's forest_pre.raw.wram capture).
    static const uint8_t kFRec[3][12] = {
      { 0x07,0x03,0x08,0x0F,0x05,0x5E,0x00,0x00,0x01,0x40,0xC0,0x7F },
      { 0x05,0x05,0x08,0x0F,0x05,0x5E,0x00,0x00,0x01,0x40,0xC0,0x7F },
      { 0x0A,0x07,0x08,0x0F,0x04,0x5E,0x00,0x00,0x01,0x40,0xC0,0x7F },
    };
    // Byte +4 ($0F01,X, the animation frame) is excluded: a FIFO pop in C0/CA76's drain commits it, which the port
    // runs to completion where the ROM's raster deadline stops it (frame_wiring.md); its values are printed below.
    // +0..+4 come from the staging snapshot: the exit's CF/FC08 has rewritten them by now (g_stagedRecs).
    for (int slot = 0; slot < 3; slot++) {
      uint8_t got[12];
      memcpy(got, s + 0x29BF + slot * 12, 12);
      memcpy(got, g_stagedRecs + (0x29BF - 0x29B0) + slot * 12, 5);
      int bad = 0;
      for (int k = 0; k < 12; k++) if (k != 4 && got[k] != kFRec[slot][k]) bad = 1;
      BTCHK(!bad,
            "$%04X slot%d rec mismatch (excl +4): got %02X %02X %02X %02X .. %02X... want %02X %02X %02X %02X .. %02X...",
            0x29BF + slot * 12, slot,
            got[0], got[1], got[2], got[3], got[5],
            kFRec[slot][0], kFRec[slot][1], kFRec[slot][2], kFRec[slot][3], kFRec[slot][5]);
    }
    printf("battletest: anim-frame bytes (+4 = $0F01, EXCLUDED -- the accepted 1-frame drain lead):"
           " got %02X %02X %02X, oracle %02X %02X %02X\n",
           g_stagedRecs[0x0F + 4], g_stagedRecs[0x0F + 12 + 4], g_stagedRecs[0x0F + 24 + 4],
           kFRec[0][4], kFRec[1][4], kFRec[2][4]);
    // $AF0D (the id mirror, written by stageAll only; unlike $AF02, the live alive-list, it is never
    // rewritten by battleApplyDamage on death) stays 5E 5E 5E FF.. through a whole fight, so this check
    // holds under CT_BATTLE_DEBUGEND (pre-combat) and CT_BATTLE_MASHA (post-victory) alike.
    static const uint8_t kIdMirror[8] = { 0x5E,0x5E,0x5E,0xFF,0xFF,0xFF,0xFF,0xFF };
    BTCHK(memcmp(s + 0xAF0D, kIdMirror, 8) == 0, "$AF0D=%02X%02X%02X%02X.. want 5E5E5EFF.. (id mirror)",
          s[0xAF0D], s[0xAF0E], s[0xAF0F], s[0xAF10]);
    BTCHK(s[0x2989] == 0x02, "$2989=%02X want 02 (D8 imm1)", s[0x2989]);
    BTCHK(s[0x2A1F] == 0x00, "$2A1F=%02X want 00 (D8 imm2)", s[0x2A1F]);
    BTCHK(s[0x2980] == 0x00 && s[0x2981] == 0x01 && s[0x2982] == 0x80,
          "$2980..2=%02X%02X%02X want 000180 (party: Crono+Marle)", s[0x2980], s[0x2981], s[0x2982]);
    int hpMax = s[0x5FB2] | (s[0x5FB3] << 8);       // Hetake slot0 block $5FAD: +5 maxHP
    char nm[16]; CtBattleEnemyName(0x5E, nm, sizeof nm);
    int statsOk = (s[0x5FAD] == 0x5E && hpMax == 14 && strcmp(nm, "Hetake") == 0);
    printf("battletest: battle f%d, id $5FAD=%02X maxHP=%d name='%s' ack=%s\n",
           fm->btBattleFrame, s[0x5FAD], hpMax, nm, ackedBack ? "clean" : "PENDING");
    if (fm->liveHost.endReason == 1)
      printf("battleloop: victory f%d pcAttacks=%d cronoHP=%d marleHP=%d\n",
             fm->liveHost.frames, fm->liveHost.pcAttacks,
             s[0x5E30] | (s[0x5E31] << 8),
             (s[0x2981] & 0x80) ? -1 : (s[0x5EB0] | (s[0x5EB1] << 8)));
    if (fm->liveHost.endReason == 3)                     // the run-off end (battle_flee.md 5.2)
      printf("battleloop: flee f%d cronoHP=%d marleHP=%d 1EC=%d\n", fm->liveHost.frames,
             s[0x5E30] | (s[0x5E31] << 8), (s[0x2981] & 0x80) ? -1 : (s[0x5EB0] | (s[0x5EB1] << 8)), fm->liveHost.glb[0x1EC]);
    if (getenv("CT_SOLIDLIVE")) { int g = 0, d = 0, n = CtSceneSolidLive(&g, &d); printf("solidlive: battletest entered=%d gated=%d reached=%d deflected=%d\n", n, g, n - g, d); }
    printf("battletest: %s (staging %d/%d, stats %s (Hetake HP 14), ack %s)\n",
           (ok == tot && statsOk && ackedBack) ? "PASS" : "FAIL",
           ok, tot, statsOk ? "OK" : "BAD", ackedBack ? "clean" : "PENDING");
  } else {
    // ---- GATO scenario ----
    // GATO slot-3 record pinned from the oracle staging capture (gato_t2.raw.wram @ $29E3)
    static const uint8_t kSlot3[12] = { 0x08,0x06,0x08,0x0F,0x04,0x92,0x00,0x42,0x01,0x00,0x80,0x7F };
    for (int bi = 0; bi < 12; bi++) {
      // +7 has two correct values: the staging holds 0x42 (bit 6 = the field object's move-mode 6, bit 1 = $1201 & 3)
      // and C1/B3BB masks it to 0x40 at every battle exit (writer C1:B3C6) -- 0x42 after a pre-combat end
      // (CT_BATTLE_DEBUGEND), 0x40 after a fought-out victory. +0..+4 come from the staging snapshot (the exit's
      // CF/FC08 rewrites them).
      int want = kSlot3[bi], got = (bi < 5) ? g_stagedRecs[0x29E3 - 0x29B0 + bi] : s[0x29E3 + bi];
      BTCHK(got == want || (bi == 7 && got == (want & 0x40)),
            "$%04X=%02X want %02X (GATO slot-3 rec +%d)", 0x29E3 + bi, got, want, bi);
    }
    BTCHK(s[0x19D] == 0x10, "$019D=%02X want 10 (eligible list = obj8*2)", s[0x19D]);
    BTCHK(s[0x19E] == 0x80, "$019E=%02X want 80 (list terminator)", s[0x19E]);
    BTCHK(s[0x2989] == 0x92, "$2989=%02X want 92 (D8 imm1)", s[0x2989]);
    BTCHK(s[0x2A1F] == 0x20, "$2A1F=%02X want 20 (D8 imm2)", s[0x2A1F]);
    BTCHK(s[0x102] == 8 && s[0x103] == 11, "$0102/03=(%d,%d) want (8,11) (lead respawn cell)", s[0x102], s[0x103]);
    BTCHK(s[0x1A3 + 3] == 0x10, "$01A6=%02X want 10 (slot-3 back-map)", s[0x1A3 + 3]);
    int hpMax = s[0x6132] | (s[0x6133] << 8);        // GATO block $612D (slot 3): +5 maxHP
    char nm[16]; CtBattleEnemyName(0x92, nm, sizeof nm);
    int statsOk = (s[0x612D] == 0x92 && hpMax == 76 && strcmp(nm, "Gato") == 0);
    int ptsOk = (g[0x52] == 0x0F);
    printf("battletest: battle f%d, id $612D=%02X maxHP=%d name='%s' points=$%02X\n",
           fm->btBattleFrame, s[0x612D], hpMax, nm, g[0x52]);
    // --- battleloop: pin a real (non-debug) HP-kill resolution (CT_BATTLE_MASHA fight). endReason==1
    //     = the ATB loop's victory ($7F01EC=0). Module victory frame + PC attacks + final party HPs.
    if (fm->liveHost.endReason == 1)
      printf("battleloop: victory f%d pcAttacks=%d cronoHP=%d marleHP=%d\n",
             fm->liveHost.frames, fm->liveHost.pcAttacks,
             s[0x5E30] | (s[0x5E31] << 8),
             (s[0x2981] & 0x80) ? -1 : (s[0x5EB0] | (s[0x5EB1] << 8)));
    if (fm->liveHost.endReason == 3)                     // the run-off end (battle_flee.md 5.2)
      printf("battleloop: flee f%d cronoHP=%d marleHP=%d 1EC=%d\n", fm->liveHost.frames,
             s[0x5E30] | (s[0x5E31] << 8), (s[0x2981] & 0x80) ? -1 : (s[0x5EB0] | (s[0x5EB1] << 8)), fm->liveHost.glb[0x1EC]);
    if (getenv("CT_SOLIDLIVE")) { int g = 0, d = 0, n = CtSceneSolidLive(&g, &d); printf("solidlive: battletest entered=%d gated=%d reached=%d deflected=%d\n", n, g, n - g, d); }
    printf("battletest: %s (staging %d/%d, stats %s (Gato HP 76), points %s)\n",
           (ok == tot && statsOk && ptsOk) ? "PASS" : "FAIL",
           ok, tot, statsOk ? "OK" : "BAD", ptsOk ? "0F" : "MISSING");
  }
#undef BTCHK
  fm->running = 0;
}

// main()'s frame loop, the block under `if (fm->menuTest)`: moved out unchanged (D8).
void fieldMenuTestFrame(FieldMain* fm, CtMenuHost* mhp, int* closeReqp) {
  // Scripted sub-screen drive (no SDL): the ribbon canary is pinned at menuT==20 (screen 0, opt 0).
  // Then Right (opt 1 = Item), A (screen 2), assert the item name decoded from ROM $CC, dump the Item
  // frame, B (back to the ribbon, screen 0), close the menu.
  if (fm->menuT == 21) fm->menuOpt = CtMenuRibbonStep(fm->menuOpt, +1);   // Right: opt 0 -> 1 (Item)
  if (fm->menuT == 22) fm->menuScreen = fm->menuOpt + 1;                  // A (C2/9A77-9A81): $0067 := 2 (Item)
  if (fm->menuT == 30) {                                          // Item screen settled (rendered above)
    long rl = 0; const uint8_t* rb = CtBattleRom(&rl);
    int ids[8], cnts[8], nn = 0;
    for (int i = 0; i < 0xF2 && nn < 8; i++) { int id = fm->s7[0x2400 + i]; if (!id) break;
      ids[nn] = id; cnts[nn] = fm->s7[0x2500 + i]; nn++; }
    char nm0[16] = ""; if (nn > 0) CtMenuItemName(rb, rl, ids[0], nm0, sizeof nm0);
    int nameOk = (nn >= 1 && !strcmp(nm0, "Pendant"));        // 0xD6 -> "Pendant" (ROM $CC/0B5E)
    printf("menuitem: screen=%d items=[%s%s] %s\n", fm->menuScreen, nm0, (nn > 1 ? ",..." : ""),
           (fm->menuScreen == 2 && nameOk) ? "PASS" : "FAIL");
    if (fm->shot) {                                               // dump the Item frame (visual compare)
      char ishot[600]; snprintf(ishot, sizeof ishot, "%s.item.raw", fm->shot);
      FILE* fp = fopen(ishot, "wb");
      if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
                fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
    }
    fm->mtItemOk = (fm->menuScreen == 2 && nameOk);
  }
  if (fm->menuT == 31) fm->mtItemOk = (fm->mtItemOk && fm->menuScreen == 2); // (still on Item before B)
  if (fm->menuT == 32) { fm->menuScreen = 0;                          // B (C2/9A98): sub-screen -> ribbon (screen 0)
                     fm->mtItemOk = (fm->mtItemOk && fm->menuScreen == 0); }
  // Scripted Status drive: from the ribbon (opt 1 after the Item flow) Left -> opt 0 (Equip/Status),
  // A -> screen 1 char select on the first PC (Crono, slot 0), A -> Crono's detail, assert the
  // char-sheet decode (name/LV/HP + weapon + a few stats), dump the frame, B -> char select, B -> ribbon,
  // then close.
  if (fm->menuT == 34) fm->menuOpt = CtMenuRibbonStep(fm->menuOpt, -1);   // Left: opt 1 -> 0 (Equip/Status)
  if (fm->menuT == 35) { fm->menuScreen = 1; fm->menuStatSub = 0; fm->menuStatSlot = 0;   // A -> screen 1 char-select
    for (int k = 0; k < 3; k++) if (!(fm->s7[0x2980 + k] & 0x80)) { fm->menuStatSlot = k; break; } }
  if (fm->menuT == 36 && fm->shot) {                                  // dump the char-select frame (hand on PC)
    char cshot[600]; snprintf(cshot, sizeof cshot, "%s.select.raw", fm->shot);
    FILE* fp = fopen(cshot, "wb");
    if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
              fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
  }
  if (fm->menuT == 37) { fm->menuStatSub = 1; fm->menuStatChar = fm->s7[0x2980 + fm->menuStatSlot] & 7; }  // A -> detail
  if (fm->menuT == 42) {                                          // Status detail settled (rendered above)
    long rl = 0; const uint8_t* rb = CtBattleRom(&rl);
    const uint8_t* sh = fm->s7 + 0x2600 + (size_t)(fm->menuStatChar & 7) * 0x50;
    const char* cnm = CtGetName(fm->menuStatChar & 7);
    int lv = sh[0x12], hp = sh[3] | (sh[4] << 8);
    char wpn[16] = ""; CtMenuItemName(rb, rl, sh[0x29], wpn, sizeof wpn);   // +0x29 Weapon id -> name
    int pwr = sh[0x0B], mdef = sh[0x11], next = sh[0x2B] | (sh[0x2C] << 8);
    int spd = sh[0x0D] + 1;                                  // Speed displays raw+1 (oracle: raw 12 -> 13)
    int ok = (fm->menuScreen == 1 && fm->menuStatSub == 1 && !strcmp(cnm, "Crono")
              && lv == 1 && hp == 70 && !strcmp(wpn, "Wood Sword")
              && pwr == 5 && spd == 13 && mdef == 2 && next == 20);  // sheet $2600: +29 wpn, +0B pwr, +0D spd, +11 mdef, +2B next
    printf("menustatus: screen=%d char=%s lv%d hp%d wpn=%s pwr%d spd%d mdef%d next%d %s\n",
           fm->menuScreen, cnm, lv, hp, wpn, pwr, spd, mdef, next, ok ? "PASS" : "FAIL");
    if (fm->shot) {                                               // dump the Status frame (visual compare)
      char sshot[600]; snprintf(sshot, sizeof sshot, "%s.status.raw", fm->shot);
      FILE* fp = fopen(sshot, "wb");
      if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
                fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
    }
    fm->mtStatusOk = ok;
  }
  if (fm->menuT == 44) { fm->menuStatSub = 0;                         // B: detail -> char-select (two-level back)
                     fm->mtStatusOk = (fm->mtStatusOk && fm->menuScreen == 1 && fm->menuStatSub == 0); }
  if (fm->menuT == 46) { fm->menuScreen = 0;                          // B: char-select -> ribbon (screen 0)
                     fm->mtStatusOk = (fm->mtStatusOk && fm->menuScreen == 0); }
  // Scripted Tech drive: from the ribbon (opt 0) Right,Right -> opt 2 (Tech), A -> screen 3 char select
  // on Crono (slot 0), A -> Crono's Single-tech detail; assert the learned-tech decode (name + MP from
  // the ROM $CC tables, gated on the FF/F850 learned bitfield), dump the frame, B -> char select,
  // B -> ribbon.
  if (fm->menuT == 48) fm->menuOpt = CtMenuRibbonStep(fm->menuOpt, +1);   // Right: opt 0 -> 1
  if (fm->menuT == 49) fm->menuOpt = CtMenuRibbonStep(fm->menuOpt, +1);   // Right: opt 1 -> 2 (Tech)
  if (fm->menuT == 50) { fm->menuScreen = 3; fm->menuStatSub = 0; fm->menuStatSlot = 0;   // A -> screen 3 char-select
    for (int k = 0; k < 3; k++) if (!(fm->s7[0x2980 + k] & 0x80)) { fm->menuStatSlot = k; break; } }
  if (fm->menuT == 51) { fm->menuStatSub = 1; fm->menuStatChar = fm->s7[0x2980 + fm->menuStatSlot] & 7; }  // A -> detail
  if (fm->menuT == 56) {                                          // Tech detail settled (rendered above)
    long rl = 0; const uint8_t* rb = CtBattleRom(&rl);
    int cid = fm->menuStatChar & 7; const char* cnm = CtGetName(cid);
    int tids[8], mps[8]; int tn = CtMenuTechList(mhp, cid, 0, tids, mps, NULL, NULL, 8);   // tab 0 = Single
    char t0[16] = ""; if (tn > 0) CtMenuTechName(rb, rl, tids[0], t0, sizeof t0);   // 1 -> "Cyclone"
    int ok = (fm->menuScreen == 3 && fm->menuStatSub == 1 && !strcmp(cnm, "Crono")
              && tn == 1 && !strcmp(t0, "Cyclone") && tn > 0 && mps[0] == 2);
    printf("menutech: screen=%d char=%s techs=%d tech0=%s mp%d %s\n",
           fm->menuScreen, cnm, tn, t0, tn > 0 ? mps[0] : 0, ok ? "PASS" : "FAIL");
    if (fm->shot) {                                               // dump the Tech frame (visual compare)
      char tshot[600]; snprintf(tshot, sizeof tshot, "%s.tech.raw", fm->shot);
      FILE* fp = fopen(tshot, "wb");
      if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
                fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
    }
    fm->mtTechOk = ok;
  }
  if (fm->menuT == 58) { fm->menuStatSub = 0;                         // B: detail -> char-select (two-level back)
                     fm->mtTechOk = (fm->mtTechOk && fm->menuScreen == 3 && fm->menuStatSub == 0); }
  if (fm->menuT == 60) { fm->menuScreen = 0;                          // B: char-select -> ribbon (screen 0)
                     fm->mtTechOk = (fm->mtTechOk && fm->menuScreen == 0); }
  // Scripted Config drive: from the ribbon (opt 2 after Tech) Right -> opt 3 (Config), A -> screen 4;
  // assert the settings list decode (name + value from the ROM FF/D3FE table and the live $7E0D86
  // config bytes, C2/C4BC's arithmetic, matched to the oracle's $0DCF), dump the frame, B -> ribbon.
  if (fm->menuT == 62) fm->menuOpt = CtMenuRibbonStep(fm->menuOpt, +1);   // Right: opt 2 -> 3 (Config)
  if (fm->menuT == 63) { fm->menuScreen = fm->menuOpt + 1; fm->menuCfgCur = 0; }   // A (C2/9A77-9A81): $0067 := 4 (Config)
  if (fm->menuT == 70) {                                          // Config screen settled (rendered above)
    char line[512]; int ln = 0, c = 0;
    for (int i = 0; i < CT_MENU_CONFIG_COUNT; i++) {          // build the full list
      char nn[24], vv[12];
      if (!CtMenuConfigItem(mhp, i, nn, sizeof nn, vv, sizeof vv)) break;
      ln += snprintf(line + ln, sizeof line - ln, "%s%s=%s", i ? "|" : "", nn, vv);
      c++;
    }
    int ok = (fm->menuScreen == 4 && c == 12                      // the pinned oracle values (menu_open_gato2):
              && strstr(line, "Stereo=On")                    //   cursor0 $0DCF=0x28 -> "On" (recon)
              && strstr(line, "Battle Mode=Active")           //   $0D89=1 base 0x18 -> 0x19 "Active"
              && strstr(line, "Battle Speed=|")               //   $0D91=0 base 0x1E -> 0x1E "" (blank)
              && strstr(line, "Control Pad=Standard")         //   $0D87=0 base 0x16 -> 0x16 "Standard"
              && strstr(line, "Skill/Item Info.=On")          //   $0D8F=1 base 0x1A -> 0x1B "On"
              && strstr(line, "Battle Mes. Speed=5"));        //   $0D90=4 base 0x2A -> 0x2E "5"
    printf("menuconfig: screen=%d sets=%d %s %s\n", fm->menuScreen, c, line, ok ? "PASS" : "FAIL");
    if (fm->shot) {                                               // dump the Config frame (visual compare)
      char cshot[600]; snprintf(cshot, sizeof cshot, "%s.config.raw", fm->shot);
      FILE* fp = fopen(cshot, "wb");
      if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
                fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
    }
    fm->mtConfigOk = ok;
  }
  if (fm->menuT == 72) { fm->menuScreen = 0;                          // B: Config -> ribbon (screen 0)
                     fm->mtConfigOk = (fm->mtConfigOk && fm->menuScreen == 0); }
  // Scripted Form drive (menu_open_items.md 3.1). At storyline 08 the ROM refuses screen 5: its
  // substate-0 handler C2/C627 computes ($0F0B + $0F0C) and bounces back to the ribbon when it is < 2,
  // and Crono is locked by $7F01DF, leaving one exchangeable member. The drive goes through the
  // player's A-handler and asserts the refusal, and tests CtMenuFormSwap (C2/C70C) as a direct call.
  if (fm->menuT == 74) fm->menuOpt = CtMenuRibbonStep(fm->menuOpt, +1);   // Right: opt 3 -> 4 (Form)
  if (fm->menuT == 75) {                                          // A on opt 4 -> the gate decides
    int gFree = 0, gRes = 0;
    CtMenuFormRoster(fm->s7, fm->glb, &gFree, &gRes);
    int wouldOpen = (gFree + gRes) >= 2;
    fm->menuScreen = wouldOpen ? 5 : 0;                           // C2/C634 BCS open / C2/C636 STZ $67
    fm->menuFormPick = -1;                                        // C2/C649 scans the panel array
    fm->menuFormSlot = CtMenuFormEntryCell(fm->s7, fm->glb);              //   from cell 0, not $2980
    printf("menugate: opt4 A -> $0F0B=%d $0F0C=%d $7F01DF=%02X sum=%d -> screen=%d (%s)\n",
           gFree, gRes, fm->glb[0x01DF], gFree + gRes, fm->menuScreen,
           wouldOpen ? "OPEN" : "REFUSE -- the ROM bounces to the ribbon");
  }
  if (fm->menuT == 76) fm->menuFormPick = fm->menuFormSlot;               // A: pick slot 0 (C2/C674 -> $0F00)
  if (fm->menuT == 77) fm->menuFormSlot = 1;                          // Down: cursor -> slot 1 (Marle)
  if (fm->menuT == 78) {                                          // A: pick slot 1 -> swap (C2/C70C)
    int b0 = fm->s7[0x2980], b1 = fm->s7[0x2981];
    // Roster slots, not cursor cells: the gate above refused, so there is no picker state (with
    // Crono locked the cursor has one selectable cell). The routine C2/C70C is called directly; the
    // player path's entry-vs-cell indexing is graded by field-menu-form-panels-compacted.
    CtMenuFormSwap(fm->s7, 0, 1);
    fm->menuFormPick = -1;
    int a0 = fm->s7[0x2980], a1 = fm->s7[0x2981], a2 = fm->s7[0x2982];
    // The verdict is about the swap routine (C2/C70C); the gate above is asserted separately.
    int ok = (b0 == 0x00 && b1 == 0x01 && a0 == 0x01 && a1 == 0x00 && a2 == 0x80);
    // The entry gate (C2/C627 + C2/CD2B) is printed with the swap: $0F0B/$0F0C and the lock
    // bitfield decide whether screen 5 may open at all.
    int fFree = 0, fRes = 0;
    CtMenuFormRoster(fm->s7, fm->glb, &fFree, &fRes);
    printf("menuform: screen=%d party %02X,%02X -> %02X,%02X swap %s (gate $0F0B=%d $0F0C=%d $7F01DF=%02X -> %s)\n",
           fm->menuScreen, b0, b1, a0, a1, ok ? "PASS" : "FAIL",
           fFree, fRes, fm->glb[0x01DF],
           (fFree + fRes) >= 2 ? "OPEN" : "REFUSE");
    fm->mtFormOk = ok;
  }
  if (fm->menuT == 79 && fm->shot) {                                  // dump the Form frame (post-swap, visual)
    char fshot[600]; snprintf(fshot, sizeof fshot, "%s.form.raw", fm->shot);
    FILE* fp = fopen(fshot, "wb");
    if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
              fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
  }
  if (fm->menuT == 80) { CtMenuFormSwap(fm->s7, 0, 1);                // swap back: restore 00 01 80 (the resume
    fm->mtFormOk = (fm->mtFormOk && fm->s7[0x2980] == 0x00 && fm->s7[0x2981] == 0x01 && fm->s7[0x2982] == 0x80); }  // must match)
  if (fm->menuT == 82) { fm->menuScreen = 0;                          // B: Form -> ribbon (screen 0)
                     fm->mtFormOk = (fm->mtFormOk && fm->menuScreen == 0); }
  // Scripted Save drive (menu_open_items.md 4.1). With no save point the ROM refuses screen 6: C2/CEDC tests bit
  // 6 of ($0D34|$0294|$0299|$029E), and C2/9875 set $0D34 = 0xFFFF at the open ($0100 < 0x1F0, $7F01CE bit 15
  // clear). The drive asserts the refusal and tests CtMenuSaveSlot (FF/F9C4 signature + C2/D19F summary) as a
  // direct call.
  if (fm->menuT == 84) fm->menuOpt = CtMenuRibbonStep(fm->menuOpt, +1);   // Right: opt 4 -> 5 (Save)
  if (fm->menuT == 85) {                                          // A on opt 5 -> the gate decides
    int wouldOpen = CtMenuSaveCanOpen(fm->s7, fm->glb);
    fm->menuScreen = wouldOpen ? 6 : 0; fm->menuSaveCur = 0;          // C2/CEEA BEQ open / C2/CEEC STZ $67
    int loc = fm->s7[0x0100] | (fm->s7[0x0101] << 8);
    printf("menusavegate: opt5 A -> $0100=%04X $7F01CE=%02X%02X $0294|99|9E=%02X -> screen=%d (%s)\n",
           loc, fm->glb[0x01CF], fm->glb[0x01CE],
           fm->s7[0x0294] | fm->s7[0x0299] | fm->s7[0x029E], fm->menuScreen,
           wouldOpen ? "OPEN" : "REFUSE -- the ROM bounces to the ribbon");
  }
  if (fm->menuT == 90) {                                          // slot reader under test (direct call)
    char sl[64]; int sn = 0, used = 0;
    for (int i = 0; i < CT_MENU_SAVE_SLOTS; i++) {            // read each slot (all empty: no SRAM)
      CtMenuSaveSummary s; int u = CtMenuSaveSlot(mhp, i, &s);
      sn += snprintf(sl + sn, sizeof sl - sn, "%s%s", i ? "," : "", u ? "used" : "empty");
      used += u;
    }
    // The verdict is about the slot reader (the gate above decides screen 6): it must agree with
    // the ROM's validity gate slot by slot, with no SRAM (every slot empty) and with a written one.
    int ok = 1;
    for (int i = 0; i < CT_MENU_SAVE_SLOTS; i++) {
      CtMenuSaveSummary s2;
      if (!!CtMenuSaveSlot(mhp, i, &s2) != !!CtMenuSaveSlotValid(mhp->sram, mhp->sramLen, i)) ok = 0;
    }
    (void)used;
    printf("menusave: screen=%d slots=%d [%s] %s\n", fm->menuScreen, CT_MENU_SAVE_SLOTS, sl, ok ? "PASS" : "FAIL");
    if (fm->shot) {                                               // dump the Save frame (visual compare)
      char sshot[600]; snprintf(sshot, sizeof sshot, "%s.save.raw", fm->shot);
      FILE* fp = fopen(sshot, "wb");
      if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
                fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
    }
    fm->mtSaveOk = ok;
  }
  if (fm->menuT == 92) { fm->menuScreen = 0;                          // B: Save -> ribbon (screen 0)
                     fm->mtSaveOk = (fm->mtSaveOk && fm->menuScreen == 0); }
  if (fm->menuT == 94) (*closeReqp) = 1;                              // then close the whole menu (C2/82B4)
}

// main()'s frame loop, the block under `if (fm->sprTest)`: moved out unchanged (D8).
static int fieldModeSprTest(FieldMain* fm) {
  // --sprtest: for every charId, the menu standing sprite the host composes and where it lands: sprite asset,
  // assembly frame, opaque crop and the placed box under both anchors. The regression check's expected boxes
  // come from oracle --peek captures (see the block above mBlitSprAnchored in menu.c); Robo, Ayla and Magus
  // come from spliced states, as no fixture has them in the active party.
  CtMenuHost sh; memset(&sh, 0, sizeof sh);
  for (int c = 0; c < 7; c++) sh.partySpr[c] = mnPartySpr[c];
  for (int c = 0; c < 7; c++) {
    uint32_t al3 = 0; const uint8_t* an3 = CtAssetGet(&fm->assets, CT_ASSET_SPRITEANIM, (uint32_t)c, &al3);
    const uint8_t* bl = mnPartySpr[c];
    printf("sprtest: char=%d %-5s spr=%d frame=%d", c, CtGetName(c), c, (an3 && al3 >= 5) ? an3[3] : -1);
    if (!bl) { printf(" NO ART\n"); continue; }
    printf(" blob=%dx%d", bl[0], bl[1]);
    for (int panel = 0; panel < 3; panel++) {
      int fy, fx, x0, x1, y0, y1;
      CtMenuFormGeom(panel, NULL, &fy, &fx);
      if (CtMenuSprBox(&sh, c, fx, fy, &x0, &x1, &y0, &y1))
        printf(" form%d=%d..%d,%d..%d", panel, x0, x1, y0, y1);
    }
    { int x0, x1, y0, y1;
      if (CtMenuSprBox(&sh, c, 28, 56, &x0, &x1, &y0, &y1))
        printf(" tech0=%d..%d,%d..%d", x0, x1, y0, y1); }
    printf("\n");
  }
  return 0;
}

// main()'s frame loop, the block under `if (rw)`: moved out unchanged (D8).
static int fieldModeRenderWram(FieldMain* fm, const char* rw) {
  FILE* wf = fopen(rw, "rb");
  uint8_t* w = wf ? (uint8_t*)calloc(1, 0x20000) : NULL;
  if (w && fread(w, 1, 0x20000, wf) != 0x20000) { free(w); w = NULL; }
  if (wf) fclose(wf);
  if (!w) { printf("renderwram: FAIL (cannot read 128KB wram '%s')\n", rw); return 2; }
  { const char* sa = getenv("CT_BATTLE_RENDER_SETACT");        // force a seat active (driven-state fixture)
    if (sa) { int seat = atoi(sa) & 3; w[0x95D5] = (uint8_t)seat; w[0x95DC + seat] = 0;   // $95DC,seat = the menu LINE
              if (w[0xA6D9 + seat] == 0xFF) w[0xA6DE]++;                            //   cursor (0=Att default)
              w[0xA6D9 + seat] = (uint8_t)seat; w[0x9609] = 0;
              // ...and what the ROM does in answer: the queue head is that seat (C1/058A `$95D5 = $A6D9[$A6DD]`,
              // reached by C1/1224's L/R cycle) and the rebuild lays its command window into the frame rows
              // (C1/081E). The cartridge's own state (bat9_lake + Right x3, f189): $A6D9 = 00 FF 02, $95D5 = 02.
              w[0xA6DD] = (uint8_t)seat; CtBattleHudChromeRebuild(w); } }
  CtBattleHost hh; memset(&hh, 0, sizeof hh);
  // The ladder's per-seat pose is an index, and 0 is a valid one -- a memset-0 host would publish
  // pose 0 for every seat and paint it over the idle stance. Same reason fxKnockTarget/mvPendAtk/
  // fxAtkPose are re-armed to -1 below.
  for (int seat = 0; seat < 3; seat++) { hh.pcLadderPose[seat] = -1; hh.pcLadderWin[seat] = -1; }
  hh.mem = w; hh.glb = w + 0x10000; hh.frames = 400;          // past CT_BATTLE_COMBAT_LIVE_F (82) + every gate
  hh.renderFramesAbs = 1;                                      // (no boot ran: CtBattleRenderClock reads hh.frames as is)
  // CT_BATTLE_RENDERFRAME=<n>: render the seed at module frame n instead of 400, to reach the frame-count
  // gates (CT_BATTLE_COMBAT_LIVE_F = 82, the idle cycles, the bracket pulse). Below 82 the pre-combat baked
  // stance layer draws.
  { const char* rf = getenv("CT_BATTLE_RENDERFRAME"); if (rf) hh.frames = atoi(rf); }
  // CT_BATTLE_RENDER_VICTORYHOLD=<n>: put the seed in the victory state at hold frame n: arm the pose-window
  // ladder as C1/8186 -> C1/356D does (window +0x28) and tick its stepper n times, through the same
  // CtBattlePcLadderArm/Tick the battle loop calls. A mid-battle seed cannot reach the victory arm otherwise.
  { const char* vh = getenv("CT_BATTLE_RENDER_VICTORYHOLD");
    if (vh) { int n = atoi(vh); hh.victoryHold = n > 0 ? n : 1;
              CtBattlePcLadderArm(&hh, 0x28, 0);
              for (int t = 0; t < hh.victoryHold; t++) CtBattlePcLadderTick(&hh); } }
  for (int k = 0; k < 16; k++) { hh.palK[k] = -1; hh.palKind[k] = 0; }   // the live CGRAM page = the base page (0 would be black)
  // The rest of what the battle NMI and the boot leave in the host comes from the seed, not from zeros: the
  // per-combatant OBJ palette bytes are the ROM's $9888 (default) / $993C (live), and the CGRAM is the live
  // page CF/E3C0 uploads ($7E:2200).
  for (int i = 0; i < 11; i++) { BT_OBJPALDEF(&hh, i) = w[0x9888 + i]; BT_OBJPAL(&hh, i) = w[0x993C + i]; }
  // The three PC bytes are not seed state at all: CC/E6F8 stores 0A/0C/0E unconditionally, by seat, and a seed
  // captured before the boot (gato_t0: $9888 = 80 ..) would otherwise hand every seat slot 0.
  for (int i = 0; i < 3; i++) { BT_OBJPALDEF(&hh, i) = (uint8_t)(0x0A + 2 * i); if (w[0x993C + i] != 0x08) BT_OBJPAL(&hh, i) = BT_OBJPALDEF(&hh, i); }
  memcpy(hh.fxCgram, w + 0x2200, sizeof hh.fxCgram);
  // ...as the NMI shipped it: CF/E5AA writes the bracket's grey after the upload, so the picture of the seed's frame
  // carries the previous step (oracle gato_cyclone f392: $A4EF = 1F, WRAM $233C = D1:5980[1F], PPU = D1:5980[1E]).
  // A seed whose counter is not a running one (a pre-battle image) is left as it is.
  { long rl = 0; const uint8_t* rr0 = CtBattleRom(&rl);
    int a = w[0xA4EF];
    if (rr0 && a < 0x3E && rl > 0x115980 + 2 * 0x3E) {
      int m = w[0xA101] ? (w[0x9F46] ^ 0x08) : w[0x9F46];
      int c = ((m & 0x08) ? 0x1BC : 0x13C);                   // $23BC / $233C in the page
      int pa = (a == 0) ? 0x3D : a - 1;
      hh.fxCgram[c] = CtRomByte(rr0, 0x400000L, (long)(0x115980 + pa * 2)); hh.fxCgram[c + 1] = CtRomByte(rr0, 0x400000L, (long)(0x115980 + pa * 2 + 1));
    } }
  hh.fxKnockTarget = -1; hh.mvPendAtk = -1; hh.fxAtkPose = -1;   // inert action state (mvInited=0 -> the
                                                                 //   general enemy render reads the seed's
                                                                 //   own $974A/$96DE, facing_engine sec. 5)
  uint8_t* rfb = (uint8_t*)calloc((size_t)CAMW * CAMH, 3);    // black bg (combatant + HUD surface only)
  const uint8_t* rrom = CtBattleRom(NULL);
  // CT_BATTLE_IDLETRACE: before the render, run the idle-tick cursor walk (battle.c battleIdleWalk) from the seed's own
  // walk state for CT_BATTLE_IDLESWEEP frames (default 682); CT_BATTLE_WALKTRACE prints every commit/tick/defer. The
  // phase is the seed's $E5 (1 = the CPU in the idle tick's first wait, 0 = its second). battle_3pc_lucca_frog.md.
  if (getenv("CT_BATTLE_IDLETRACE")) {
    const char* sv = getenv("CT_BATTLE_IDLESWEEP"); int sw = sv ? atoi(sv) : 682;
    CtBattleIdleSeed(&hh, w);
    for (int sf = 1; sf <= sw; sf++) { hh.frames = sf; CtBattleIdleStep(&hh); }
    hh.frames = 400;
  }
  // CT_BATTLE_MVSWEEP=<n>: the same plus the mover: seed every per-slot mover byte from the WRAM
  // (CtBattleMoverSeed) and step the mode machine and the mover n frames with the idle walk; CT_BATTLE_MVTRACE
  // prints every phase step. The live feet compare with --monitor "7E1D0C:11,7E1D23:11,7E9737:8,7E98A7:8" on
  // the same state until the oracle's AI arms a new mode (this host runs no AI).
  { const char* mv = getenv("CT_BATTLE_MVSWEEP");
    if (mv) {
      int sw = atoi(mv);
      CtBattleIdleSeed(&hh, w); CtBattleMoverSeed(&hh, w);
      for (int sf = 1; sf <= sw; sf++) { hh.frames = sf; CtBattleIdleStep(&hh); CtBattleMoveStep(&hh); }
      hh.frames = 400;
    } }
  battleCombatantsRender(rfb, w, &hh);                            // every combatant layer, in the ROM's
                                                              //   OAM order (the seed's own $1D23 Y sort)
  battleBracketRender(rfb, w, &hh);                           // active-PC selection bracket (foot-anchored)
  // CT_BATTLE_RENDER_RESULTLINE=<kind>:<val>: stage one victory reward line with its box in the held phase and
  // draw it where the interactive compose does, before the HUD strip, so the strip's overlap in a strip-top
  // battle shows. Host fields only; the line's cadence stays battle.c's.
  { const char* rlv = getenv("CT_BATTLE_RENDER_RESULTLINE");
    if (rlv) { int kind = 0, val = 9; sscanf(rlv, "%d:%d", &kind, &val);
               hh.resultKind[0] = (uint8_t)kind; hh.resultVal[0] = val; hh.resultN = 1;
               hh.resultLine = 0; hh.resultPhase = 1; hh.resultPhaseT = 0;
               hh.victoryHold = CT_BATTLE_VICTORY_CELEBRATE;
               CtBattleResultLineText(&hh, 0);                 // (the line's text into the strip, as the machine's post)
               long rrl = 0; (void)CtBattleRom(&rrl);
               battleResultsRender(rfb, &hh, fm->font, rrom, rrl); } }
  int rphase = (w[0x95D5] < 3) ? 1 : 0;
  { const char* bp = getenv("CT_BATTLEHUD_PHASE"); if (bp) rphase = atoi(bp); }
  // The iris band, read back from the pixels: snapshot the frame, draw the strip, and report which renderY
  // rows changed. That is the band $CA1E/$CA1F describe, measured rather than restated.
  uint8_t* pre = (uint8_t*)malloc((size_t)CAMW * CAMH * 3);
  if (pre) memcpy(pre, rfb, (size_t)CAMW * CAMH * 3);
  CtBattleHudRender(rfb, w, NULL);                           // a WRAM fixture: the image its NMI would upload
  if (pre) {
    int btop = -1, bbot = -1;
    for (int y = 0; y < CAMH; y++)
      if (memcmp(pre + (size_t)y * CAMW * 3, rfb + (size_t)y * CAMW * 3, (size_t)CAMW * 3)) {
        if (btop < 0) btop = y;
        bbot = y;
      }
    char bb[24];
    if (btop < 0) snprintf(bb, sizeof bb, "none");
    else          snprintf(bb, sizeof bb, "%d..%d(%d)", btop, bbot, bbot - btop + 1);
    printf("renderwram: hudband $CA1E=$%02X $CA1F=%d rows=%s\n", w[0xCA1E], w[0xCA1F], bb);
    free(pre);
  }
  printf("renderwram: phase=%d act=$%02X box2=%d\n", rphase, w[0x95D5],
         (rphase && w[0xA6DB] != 0xFF) ? 1 : 0);
  // Window origins, read back from the pixels. Every window here draws an unbroken white line on its second
  // row only, so each row with a >= 100 px white run marks a window top (row - 1), and the run length says
  // which: 147 = the HUD strip (boxes x2..253 with bevels), 249 = the results/message box. The list covers the
  // strip's per-battle side ($7E:2989 bit 1 -> g_bhudStripDy) and the message box's opposite side.
  { char runs[128]; int n = 0; runs[0] = 0;
    for (int y = 0; y < CAMH; y++) {
      int run = 0, best = 0;
      for (int x = 0; x < CAMW; x++) {
        const uint8_t* p = rfb + ((size_t)y * CAMW + x) * 3;
        if (p[0] == 255 && p[1] == 255 && p[2] == 255) { if (++run > best) best = run; }
        else run = 0;
      }
      if (best >= 100 && n < (int)sizeof runs - 16)
        n += snprintf(runs + n, sizeof runs - n, "%s%d:%d", n ? "," : "", y - 1, best);
    }
    printf("renderwram: hud $2989=$%02X bit1=%d windows=[%s]\n",
           w[0x2989], (w[0x2989] >> 1) & 1, runs); }
  // The message band, read back from the pixels: its height (the preset entry's cnt = $18) and two interior
  // rows of its colour ramp at a text-free column.
  { int top = -1, bot = -1;
    for (int y = 1; y < CAMH && top < 0; y++) {            // the message box's own white border row
      int run = 0, best = 0;
      for (int x = 0; x < CAMW; x++) { const uint8_t* p = rfb + ((size_t)y * CAMW + x) * 3;
        if (p[0] == 255 && p[1] == 255 && p[2] == 255) { if (++run > best) best = run; } else run = 0; }
      if (best >= 240) top = y - 1;
    }
    if (top >= 0) {
      bot = top;
      for (int y = top; y < CAMH && g_bBoxRow[y]; y++) bot = y;   // ...down the rows the window drew (its last
                                                           //  lines are the subtract's black: no pixel tells them)
      // Rows 3, 13 and 16 are the oracle's samples (battle_results_band.md); rows 19 and 20 are the two the lifted
      // window could not reach (the field band had clipped them), now the frame's own colours through the math.
      const uint8_t* q3 = rfb + ((size_t)(top + 3) * CAMW + 210) * 3;
      const uint8_t* q13 = rfb + ((size_t)(top + 13) * CAMW + 210) * 3;
      const uint8_t* q16 = rfb + ((size_t)(top + 16) * CAMW + 210) * 3;
      const uint8_t* q19 = rfb + ((size_t)(top + 19) * CAMW + 210) * 3;
      const uint8_t* q20 = rfb + ((size_t)(top + 20) * CAMW + 210) * 3;
      printf("renderwram: msgbox=%d..%d(%d) row3=%d,%d,%d row13=%d,%d,%d row16=%d,%d,%d row19=%d,%d,%d row20=%d,%d,%d\n", top, bot,
             bot - top + 1, q3[0] >> 3, q3[1] >> 3, q3[2] >> 3, q13[0] >> 3, q13[1] >> 3, q13[2] >> 3,
             q16[0] >> 3, q16[1] >> 3, q16[2] >> 3, q19[0] >> 3, q19[1] >> 3, q19[2] >> 3, q20[0] >> 3, q20[1] >> 3, q20[2] >> 3);
      // Where the text sits inside the band, from the pixels, relative to the band top so one signature holds
      // at both band positions: the pen starts at $0234 = 8 (C2/57DF; C2/5DE7 / C2/5E02 use $0234 as pixel X)
      // and the glyph cell tops out at band row 6 (oracle forest_battle_3hetake line 1: ink x 8..154 over
      // renderY 14..23 with the band at 8; bat4_lake: the same x over 190..199 with the band at 184).
      { int tx0 = 1 << 30, tx1 = -1, td0 = -1, td1 = -1;
        for (int y = top; y <= bot; y++) {
          int run = 0, best = 0, lo = 1 << 30, hi = -1, n2 = 0;
          for (int x = 0; x < CAMW; x++) {
            const uint8_t* p2 = rfb + ((size_t)y * CAMW + x) * 3;
            if (p2[0] > 240 && p2[1] > 240 && p2[2] > 240) {
              if (x < lo) lo = x;
              if (x > hi) hi = x;
              n2++;
              if (++run > best) best = run;
            } else run = 0;
          }
          // A >= 100 px run is the window's white border row; n2 < 4 is the single-pixel corner highlight at
          // x=4 that the oracle has too (chrome, not text; the oracle's text rows all carry >= 4 lit pixels).
          if (hi < 0 || best >= 100 || n2 < 4) continue;
          if (lo < tx0) tx0 = lo;
          if (hi > tx1) tx1 = hi;
          if (td0 < 0) td0 = y - top;
          td1 = y - top;
        }
        if (tx1 < 0) printf("renderwram: msgtext=none\n");
        else printf("renderwram: msgtext=x%d..%d dy=%d..%d\n", tx0, tx1, td0, td1); }
    } else printf("renderwram: msgbox=none\n");
  }
  for (int k = 0; k < 3; k++) {                               // sec. 2.1/2.2: the 3 party rows (name/HP/palette)
    if (w[0x2980 + k] & 0x80) { printf("renderwram: seat%d ABSENT\n", k); continue; }
    int cid = w[0x2980 + k] & 7, rbase = 0x5E2D + k * 0x80;
    int hp = w[rbase + 3] | (w[rbase + 4] << 8), mp = w[rbase + 7] | (w[rbase + 8] << 8);
    int npal = (w[0x95D5] == k) ? 2 : 3;
    // pose = the seed's live $9907[cmb] (the captured idle assembly, battle_3pc_lucca_frog.md sec. 1.4); stance
    // = what pcStanceIdx() renders for the charId (equal to the seed's for the captured PCs: Crono, Lucca 0x31
    // in bat8, Frog 0x3B in bat9). sel = the per-charId normal selector $9877 = CD/4007[cid] (sec. 1.3: Crono
    // 0x00 / Lucca 0x05 / Frog 0x08; Marle's 0x0F is her separate ranged path).
    int fac = CtBattlePcFacing(w, NULL, k);   // entry law from the staged feet (no host)
    int stance = pcStanceIdx(cid, fac);
    int sel = (cid == 1) ? 0x0F : (rrom ? CtRomByte(rrom, 0x400000L, (long)(0x0D4007 + cid)) : -1);
    printf("renderwram: seat%d cid=%d hp=%d mp=%d namePal=%d pose=$%02X facing=%d stanceIdx=$%02X sel=$%02X\n",
           k, cid, hp, mp, npal, w[0x9907 + k], fac, stance & 0xFF, sel & 0xFF);
  }
  { CtBattleOamEntry be[4];                                  // the bracket as C1/1115 builds it for this seed
    if (CtBattleBracketBuild(&hh, w, be))
      printf("renderwram: bracket seat%d origin=(%d,%d) corners=(%d,%d)/(%d,%d)/(%d,%d)/(%d,%d)\n",
             w[0x95D5], be[0].x, be[0].y, be[0].x, be[0].y, be[1].x, be[1].y, be[2].x, be[2].y, be[3].x, be[3].y);
    else printf("renderwram: bracket none ($95D5=%02X $9609=%02X)\n", w[0x95D5], w[0x9609]); }
  // Enemy staging (battle_3pc_lucca_frog.md sec. 3): each staged slot's record ($29BF + 12*slot: rel, prio, id) and its
  // id-indexed ROM facts (CC/4700 stats and HP, CC/5E00 reward, CC/8B08 AI, CC/6500 name, E4/F600 anim set, whose byte
  // +4 is the stand/dissolve class). The enemy pose is not drawn into this frame: battle_pose_staging.md.
  for (int slot = 0; slot < 8; slot++) {
    const uint8_t* e = w + 0x29BF + slot * 12;
    int eid = e[5]; if (eid == 0xFF || e[6] != 0) continue;    // FF = empty high-slot; +6!=0 = not staged
    int ehp = rrom ? (CtRomByte(rrom, 0x400000L, (long)(0x0C4700 + eid * 23)) | (CtRomByte(rrom, 0x400000L, (long)(0x0C4700 + eid * 23 + 1)) << 8)) : -1;
    const uint8_t* rw2 = rrom ? CtRomPtr(rrom, 0x400000L, 0x0C5E00 + (long)eid * 7, 7) : 0;
    const uint8_t* as2 = rrom ? CtRomPtr(rrom, 0x400000L, 0x24F600 + (long)eid * 10, 10) : 0;
    int aip = rrom ? (CtRomByte(rrom, 0x400000L, (long)(0x0C8B08 + eid * 2)) | (CtRomByte(rrom, 0x400000L, (long)(0x0C8B08 + eid * 2 + 1)) << 8)) : -1;
    char enm[16] = ""; CtBattleEnemyName(eid, enm, sizeof enm);
    // the general-render resolution for this slot (battle_facing_engine.md sec. 5): seed mode/facing ->
    // idle window rest pose (the $97D9 cursor-0 law). ded= the id has a dedicated renderer instead.
    char gen[32] = " gen=ded";
    if (eid != 0x92 && eid != 0x5E) {
      uint8_t ps[8]; int md = w[0x974A + slot], fc = w[0x96DE + slot] & 3;
      if (md == 0xFF) md = 0;
      if (CtBattleEnemyIdleWin(eid, md, fc, ps, NULL))
        snprintf(gen, sizeof gen, " gen=$%02X/m%d/f%d", ps[0], md, fc);
      else snprintf(gen, sizeof gen, " gen=none");
    }
    printf("renderwram: enemy slot%d id=$%02X rel=(%d,%d) prio=%d HP=%d dissolve=%d XP=%d G=%d TP=%d ai=$CC%04X ai0=%02X%02X%02X%02X name='%s'%s\n",
           slot, eid, e[0], e[1], e[4], ehp, as2 ? as2[4] : -1,
           rw2 ? (rw2[0] | (rw2[1] << 8)) : -1, rw2 ? (rw2[2] | (rw2[3] << 8)) : -1, rw2 ? rw2[6] : -1,
           aip & 0xFFFF, rrom ? CtRomByte(rrom, 0x400000L, (long)(0x0C0000 + (aip & 0xFFFF))) : 0, rrom ? CtRomByte(rrom, 0x400000L, (long)(0x0C0000 + (aip & 0xFFFF) + 1)) : 0,
           rrom ? CtRomByte(rrom, 0x400000L, (long)(0x0C0000 + (aip & 0xFFFF) + 2)) : 0, rrom ? CtRomByte(rrom, 0x400000L, (long)(0x0C0000 + (aip & 0xFFFF) + 3)) : 0, enm, gen);
  }
  uint32_t rfnv = 2166136261u;
  for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) rfnv = (rfnv ^ rfb[i]) * 16777619u;
  printf("renderwram: fnv=%08X\n", rfnv);
  { const char* op = getenv("CT_BATTLE_RENDEROUT");
    if (op) { FILE* of = fopen(op, "wb");
              if (of) { uint32_t wh[2] = { (uint32_t)CAMW, (uint32_t)CAMH }; fwrite(wh, 4, 2, of);
                        fwrite(rfb, (size_t)CAMW * CAMH * 3, 1, of); fclose(of); } } }
  free(rfb); free(w);
  return 0;
}

// main()'s frame loop, the block under `if (getenv("CT_OWBOOTSTRAP") && fm->haveWorld)`: moved out unchanged (D8).
static int fieldModeOwBootstrap(FieldMain* fm) {
  int wid = atoi(getenv("CT_OWBOOTSTRAP"));
  if (!worldInit(&fm->assets, &fm->wd, wid)) { printf("owboot: world %d did not load\n", wid); return 1; }
  memset(fm->wd.wram + OWOBJ_BASE, 0, OWOBJ_END - OWOBJ_BASE);
  uint8_t* B0 = fm->wd.wram + 0x0C30;                     // C2/048A's scan starts at $0C30, not $0B30
  B0[0] = (uint8_t)(OWOBJ_CLASS_VM & 0xFF); B0[1] = (uint8_t)(OWOBJ_CLASS_VM >> 8);
  B0[OWOBJ_PC] = 0x00; B0[OWOBJ_PC + 1] = 0x04; B0[OWOBJ_PC + 2] = 0x7F;
  // Note: the bootstrap scripts branch on WRAM: world 0's third op is `27 04 01 80` ("if ($0104 & $80) == 0
  // jump"), and $0104 is the arrival-flags cell, so the set built depends on the entry state.
  // CT_OWBOOTSTRAP_ARRIVAL varies it.
  if (getenv("CT_OWBOOTSTRAP_ARRIVAL"))
    fm->wd.wram[0x0104] = (uint8_t)strtol(getenv("CT_OWBOOTSTRAP_ARRIVAL"), NULL, 16);
  printf("owboot: $0104 = %02X\n", fm->wd.wram[0x0104]);
  // worldInit copies sixteen bytes to $1B9B..$1BAA. The bootstrap scripts test $1BAB, one past the end, so
  // print the span and its neighbour.
  printf("owboot: $1B9B =");
  for (int k = 0; k < 18; k++) printf(" %02X", fm->wd.wram[0x1B9B + k]);
  printf("   ($1BAB = %02X)\n", fm->wd.wram[0x1BAB]);
  printf("owboot: $7F:0400 =");
  for (int k = 0; k < 12; k++) printf(" %02X", fm->wd.wram[0x10400 + k]);
  printf("\n");
  int nfr = getenv("CT_OWBOOTSTRAP_FRAMES") ? atoi(getenv("CT_OWBOOTSTRAP_FRAMES")) : 16;
  for (int f = 0; f < nfr; f++) {
    CtWorldDrawListReset(fm->wd.wram);
    CtWorldAmbientFrame(fm->wd.wram, &fm->wd.cam, &fm->wd.stm);
  }
  // Compared with the oracle: objSnap is the capture the world asset was packed from, so its class per slot is what the
  // cartridge built for the same entry. The bootstrap slot $0C30 is skipped; the palette-row classes $1DD4 and $1E38
  // depend on where in their cycle the capture was taken, print as `cycle` and stay out of the counts (CT_OWPALTRACE
  // checks them). ow_objvm.md.
#define OWBOOT_CYCLE(c) ((c) == 0x1DD4 || (c) == 0x1E38)
  int live = 0, same = 0, diff = 0;
  for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE) {
    const uint8_t* B = fm->wd.wram + b;
    const uint8_t* S = fm->wd.objSnap + (b - OWOBJ_BASE);
    unsigned cls = B[0] | (B[1] << 8), scls = S[0] | (S[1] << 8);
    if (OWBOOT_CYCLE(cls)) cls = 0;
    if (OWBOOT_CYCLE(scls)) scls = 0;
    if (!cls && !scls) {
      if (B[0] | B[1] | S[0] | S[1])
        printf("owboot: +%04X built=%04X oracle=%04X cycle\n", b, B[0] | (B[1] << 8), S[0] | (S[1] << 8));
      continue;
    }
    live += cls ? 1 : 0;
    const char* tag = (b == 0x0C30) ? "boot" : (cls == scls ? "ok" : "DIFF");
    if (b != 0x0C30) { if (cls == scls) same++; else diff++; }
    printf("owboot: +%04X built=%04X oracle=%04X pc=%04X %s\n", b, cls, scls,
           B[OWOBJ_PC] | (B[OWOBJ_PC + 1] << 8), tag);
  }
  // ...and the same comparison slot-blind: placement depends on the order C2/048A's first-fit hands out blocks
  // (how the spawns interleave across frames), so the set of objects built is the stronger check.
  { uint16_t bc[64], oc[64]; int bn = 0, on = 0;
    for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE) {
      if (b == 0x0C30) continue;                     // the bootstrap slot, excluded on both sides as above
      const uint8_t* B = fm->wd.wram + b;                //   (here it may also have died through op $52)
      const uint8_t* S = fm->wd.objSnap + (b - OWOBJ_BASE);
      unsigned c1 = B[0] | (B[1] << 8), c2 = S[0] | (S[1] << 8);
      if (c1 && !OWBOOT_CYCLE(c1)) bc[bn++] = (uint16_t)c1;
      if (c2 && !OWBOOT_CYCLE(c2)) oc[on++] = (uint16_t)c2;
    }
    for (int i = 1; i < bn; i++) { uint16_t v = bc[i]; int j = i - 1;
      while (j >= 0 && bc[j] > v) { bc[j + 1] = bc[j]; j--; } bc[j + 1] = v; }
    for (int i = 1; i < on; i++) { uint16_t v = oc[i]; int j = i - 1;
      while (j >= 0 && oc[j] > v) { oc[j + 1] = oc[j]; j--; } oc[j + 1] = v; }
    int setSame = (bn == on);
    for (int i = 0; setSame && i < bn; i++) if (bc[i] != oc[i]) setSame = 0;
    printf("owboot: world %d SET %s -- %d built, %d in the capture\n",
           wid, setSame ? "MATCHES the oracle" : "DIFFERS from the oracle", bn, on);
  }
  printf("owboot: world %d after %d frames -- %d live, %d slot(s) match the oracle, %d differ\n",
         wid, nfr, live, same, diff);
#undef OWBOOT_CYCLE
  return diff ? 1 : 0;
}

// main()'s frame loop, the block under `for (int i = 0; i < fm->nact && fm->n < 78; i++)`: moved out unchanged (D8).
static void fieldSpriteOrder(FieldMain* fm) {
  for (int i = 0; i < fm->nact && fm->n < 78; i++) {
    if (dbg.noNpc) break;                              // probe: hide all NPC sprites
    if (dbg.hideObj && i == atoi(dbg.hideObj)) continue;  // probe: hide one obj
    if (i == fm->pObj) continue;                           // the lead PC = the host's player (drawn separately at
    if (fm->actorAf[i] < 0) continue;                      // the draw gate's SEC (above): not on the screen
    int pl, sp, ax, ay, fa;                            // px/py; drawing it here too would show it twice)
    CtSceneActor(fm->f.vm, i, &pl, &sp, &ax, &ay, &fa);
    int pv = CtSceneActorPrio(fm->f.vm, i);                // 0x8E fixed prio 0/1 on both halves:
    // An occluder is an ordinary OBJ that loses to the BG and keeps its place in the OAM order: a $0F80 prio-0/1 sprite
    // blanks a sprite pixel only where it is in front of it, so it cuts at its own turn in the draw list. The test reads
    // the stored pair $0C00,X / $0C01,X as the anim drain does (C0/CD47..), both below priority 2, and not class 3 (a
    // fixed 2, C0/E4D1). An object with only one such half is drawn below and drawSprite stencils that half's units.
    // field_obj_priority_pair.md.
    const uint8_t* w7o = CtSceneMem7E(fm->f.vm);
    uint32_t ol = 0; const uint8_t* ob = pl ? CtAssetGet(&fm->assets, CT_ASSET_SPRITE, (uint32_t)sp, &ol) : NULL;
    if (pl && ((w7o[0x0C00 + i * 2] >> 4) & 3) < 2 && ((w7o[0x0C01 + i * 2] >> 4) & 3) < 2
        && !(ob && ol > 0 && (ob[0] & 3) == 3)) {    // placed only -- a
      if (dbg.stenDbg) fprintf(stderr, "[sten] obj%d spr=%d at(%d,%d) prio=%02X layer=%d\n", i, sp, ax, ay, pv, fieldPrioLayer(pv));
      fm->order[fm->n] = i; fm->oy[fm->n] = ay; fm->lay[fm->n] = fieldPrioLayer(pv); fm->sten[fm->n] = 1; fm->n++; fm->nSten++;
      continue;                                        // a see-through-to-the-map stencil
    }                                                  // (the intro blanket over sleeping Crono)
    // `pl` is already the ROM's camera-window test: $0F00,X, the latch C0/A810 maintains through C0/A88D (C0/A947 for
    // class 7); the draw-list gate C0/B127 runs the same four compares ($C3 = $1D0A-4, $C4 = $1D0C+4, $C5 = $1D0E, $C6 =
    // $1D10+5, against the object's tile doubled). In pixels: camX-32..camX+CAMW+31 and camY-16..camY+CAMH+47.
    if (pl) { fm->order[fm->n] = i; fm->oy[fm->n] = ay; fm->lay[fm->n] = fieldPrioLayer(pv); fm->sten[fm->n] = 0; fm->n++; }
  }
}

// main()'s frame loop, the block under `if (CtScenePollLocChange(fm->f.vm, &lc, &lx, &ly, &lf, &lst))`: moved out unchanged (D8).
static void fieldLocChangeFrame(FieldMain* fm, int lc, int lx, int ly, int lf, int lst) {
  costSig("loc", fm->frameNo, lc & 0x1FF);
  if (getenv("CT_EXITDBG")) { const uint8_t* cw = CtWramSys(fieldWram());   // the words C0/0C9A left (after the tick)
    fprintf(stderr, "exitcommit: f%d $0100=%02X%02X $0105=%02X%02X $0107=%02X $0108=%02X $0109=%02X\n", fm->frameNo,
            cw[0x101], cw[0x100], cw[0x106], cw[0x105], cw[0x107], cw[0x108], cw[0x109]); }
  if (lc >= 0x1F0 && !(fm->newGame && dbg.ngSkip && !fm->ngIntroDone)) {   // op-0xE0 to loc >= 0x1F0 is an overworld
    int destWorld = lc - 0x1F0;                              // entry (world = loc - 0x1F0, so 496 = world 0),
    // Always reload, as the ROM's C2 loader runs on every overworld entry: worldInit unpacks the world into
    // the host $7E/$7F, including the tilemap at $7E:5800..6FFF, and the battle module runs on that same image
    // (stageAll writes the PC and enemy blocks at $5E2D..$63AC, inside the tilemap).
    owDirtyHook();                                            // CT_OWDIRTY test fixture
    fm->haveWorld = worldInit(&fm->assets, &fm->wd, destWorld);          // not a field ChangeLocation; applies to any
                                                              // caller (e.g. the scene-18 boat-ride pay
    if (fm->haveWorld) {                                         // `E0 F0 03 3F 28`)
      fm->pendKind = 2;
      if (fm->newGame && !fm->ngIntroDone) { fm->ngIntroDone = 1;              // the boot's one cinematic entry (see the decl)
        fm->pendWX = 568; fm->pendWY = 564; fm->ngIntro = 1; fm->ngIntroT = 0;     // new-game: the scripted 1000 AD
        // ...entered as every other world: at the op's tile (scene 0's `E0 F0 81 3F 38`), the cutscene's own
        // objects from the world's bootstrap (owBootstrapObjects). The (568,564) above is the snapshot path's.
        if (owBootstrapObjects()) { fm->pendWX = lx * 8; fm->pendWY = ly * 8; } }
      else { fm->pendWX = lx * 8; fm->pendWY = ly * 8; fm->ngIntro = 0; }   // intro pan (568,564). Else: the arrival tile
      if (fm->f.vm) { CtSceneGetFlags(fm->f.vm, fm->flagsBuf); fm->haveFlagsBuf = 1; }   // -> ow px. (A ferry pay is one of these:
                                                                          // the world's bootstrap plays the ride.)
      if (fm->selftest) printf("overworld entry: scene %d -> world %d at (%d,%d) ngIntro=%d f%d\n",   // (lx*8,ly*8)
                           fm->scene, destWorld, fm->pendWX, fm->pendWY, fm->ngIntro, fm->frameNo);
      fm->fade = 1;
    }
  } else {
    if (fm->newGame && lc >= 0x1F0) { fm->ngIntroDone = 1; lc = 2; lx = 8; ly = 8; lf = 1; }  // new-game shortcut: scene 0's op-0xE0
                                                    // (consumes the same one-shot; the skip replaces the pan)
                                                    // stages loc 496 (the 1000 A.D. overworld intro pan);
                                                    // skip that C2 cinematic (498->271 router) and drop the
                                                    // player into the bedroom (loc 2, tile 8,8), the
                                                    // post-cinematic playable state. Flags carry.
    fm->pendKind = 1;                                   // the committed field location: loaded at
    fm->pendDest = lc;                                  // black, as every committed change is.
    // Arrival placement = C0/42B8-430F, the lead PC's slot-0 arm of the location loader: the tile is the high byte of
    // $1801/$1881 and the low byte comes from $0104 (C0/42EA BIT #08 -> $1880 = $7F else $FF; C0/42FC BIT #04 ->
    // $1800 = $00 else $80). (px, py) = the words / 16. changeloc_arrival_subtile.md.
    { const uint8_t* w7e = CtWramSys(fieldWram()); int la = w7e[0x0104];
      fm->pendX = (lx * 256 + ((la & 0x04) ? 0x00 : 0x80)) / 16.0;
      fm->pendY = (ly * 256 + ((la & 0x08) ? 0x7F : 0xFF)) / 16.0;
      fm->pendTileX = lx; fm->pendTileY = ly; }
    fm->pendFac = lf;
    fm->pendHasFlags = 1; CtSceneGetFlags(fm->f.vm, fm->pendFlags);         // carry the story flags (storyline 10)
    if (fm->selftest) printf("changeloc: scene %d -> %d at f%d tile(%d,%d) fac%d style%d\n",
                         fm->scene, fm->pendDest, fm->frameNo, lx, ly, lf, lst);
    fm->fade = 1;
  }
}

// main()'s frame loop, the block under `for (int i = 0; !fm->battleCompose && i < fm->n; i++)`: moved out unchanged (D8).
static void fieldSpriteGather(FieldMain* fm) {
  for (int i = 0; !fm->battleCompose && i < fm->n; i++) {
    if (fm->sten[i] && fm->oamPass) { if (!fm->winOn) continue; }
    else if (fm->sten[i]) {                                // a $0F80 prio-0/1 occluder, cutting at its
      // own turn in the OAM order: its low index wins the overlap against everything painted
      // before it, and its priority 0/1 then loses to the opaque room BG, so the net effect is a
      // stencil back to the map (sleeping Crono's body under the blanket). Sprites drawn after it
      // are in front of it and paint over the hole. The order alone decides; it is the ROM's.
      int o = fm->order[i], pl, sp, ax, ay, fa;
      CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);
      int occTag = CtMotSprite(fm->mot, o, ax, ay);        // (its stencil is the map's colour, the occluder's place in depth)
      uint32_t sl2 = 0;
      const uint8_t* sb2 = pl ? CtAssetGet(&fm->assets, CT_ASSET_SPRITE, (uint32_t)sp, &sl2) : NULL;
      int sbx[4];
      if (sb2 && CtComposeSpriteBox(sb2, sl2, fm->actorAf[o], fm->sidx, fm->spal, sbx))
        for (int y = sbx[1]; y <= sbx[3]; y++)
          for (int x = sbx[0]; x <= sbx[2]; x++) {
            if (!fm->sidx[y * CT_SPR_W + x]) continue;
            const char* sdy = dbg.stenDy; const char* sdx = dbg.stenDx;
            int px2 = ax - fm->camx - CT_SPR_OX + x + (sdx ? atoi(sdx) : 0);
            int py2 = ay - fm->camy - CT_SPR_OY + y + (sdy ? atoi(sdy) : 1);   // SNES OBJ renders 1 scanline
            if (px2 < 0 || px2 >= fm->cw || py2 < 0 || py2 >= fm->ch) continue;    // below OAM y; clip to the
            if (fm->winOn && bgWinAt(px2, py2)) { fm->occlWin++; continue; }       // map region (cw/ch), so a room smaller
            fm->occlCut++;                                                     // than the
            size_t bo = fieldBaseAt(&fm->f, fm->camx + px2, fm->camy + py2);          // screen is not read OOB
            if (dbg.stenViz) { uint8_t* dd = fm->fb + ((size_t)py2 * g_fw + px2) * 3;
              dd[0] = 255; dd[1] = 0; dd[2] = 255; }
            else memcpy(fm->fb + ((size_t)py2 * g_fw + px2) * 3, (bgWinPart(px2, py2, fm->f.W, fm->f.H) ? g_bgWinPic : fm->f.base) + bo * 3, 3);
            fm->front[(size_t)py2 * g_fw + px2] = 0;
            CtMotTag(fm->mot, px2, py2, occTag ? occTag : CtMotMapOwner(fm->motCov ? fm->motCov[bo] : 1, 0));
            CtMotSpriteHole(fm->mot, px2, py2, occTag);
          }
      // An occluder only loses where BG1/BG2 are on screen, and a window can take them off it. The field's layer order is
      // mode 1 with BG3's priority bit (BGMODE 09, C0/EA7D): BG3.1, OBJ3, BG1.1, BG2.1, OBJ2, BG1.0, BG2.0, OBJ1, BG3.0,
      // OBJ0, backdrop; a layer a window masks off a pixel is not in the list (the Telepod iris: W12SEL=0x22). So the
      // pixels the BG still owns are stencilled above and the ones the window took are drawn, through the ordinary sprite
      // path and its clip. field_iris_window.md.
      if (!fm->winOn) continue;
    }
    if (fm->order[i] < 0) {                                // player (Crono, sprite 0). Scripted
      // anims targeted at PC1 (party-call ops 0x05-07 -> obj 1) override idle/walk: the
      // raise-arms when opening the curtain etc. Facing follows the script while active.
      // Player field anim mode (the lead's $1680): the collision clamp C0/8A6D never touches the anim state, and the
      // phase advance C0/C98A cycles on the class $1100 + timer $1601. Modes: 0 idle, 1 walk (C0/5614; a walk into a wall
      // keeps the cycle), 6 run ($00F8 bit 1, moving), 0x17 the run-into-wall head-shake (C0/A246), 0x21 the idle blink
      // (C0/A1F7). Mode 1 below plays the chosen anim by index. player_anim_9e84.md.
      int am = 0, ai = 0, ail = 0, alp = 0, ast = 0, agen = 0, pfa = fm->pfac, pmv = (fm->dx != 0 || fm->dy != 0);
      // Use the script's anim for the lead PC whenever control is locked. The ROM's rule is $011F alone: the player
      // controller (C0/8833) drives the lead's $1680 only when control is active, so while locked the script's last-set
      // anim mode/frame holds, even between script beats; unlocking (E3 01) hands it back to the controller.
      if (fm->f.vm && fm->ctlLocked && CtSceneActorCount(fm->f.vm) > 1) {
        agen = CtSceneActorAnim(fm->f.vm, fm->pObj, &am, &ai, &ail, &alp, &ast);
        if (am != 0) { int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, fm->pObj, &pl, &sp, &ax, &ay, &fa); pfa = fa; }
        if (CtSceneActorMoving(fm->f.vm, fm->pObj) && !CtSceneActorVecMove(fm->f.vm, fm->pObj)) pmv = 1;  // scripted walk
        // (a vector slide -- op 0x9C/0x9D, the bell-bob -- keeps the idle pose: no walk cycle)
      } else {                                          // free-roam player: pick the ROM anim mode
        // C0/9E84's first arm (9E88-9EA3), the tile-mode override (field_ladder_anim.md): `$1D34` is the tile
        // side-channel of the collision commit (C0/9D6A; C0/9BDD sets 4 for collision shape 30, the ladder; C0/9D8C ORs
        // in 08 for a conveyor). Ladder with vertical intent ($1D2D) -> A254, anim mode $1B; without, 9EA4 zeroes $1681,Y
        // / $1601,Y and leaves $1680. The conveyor arm (`INC $E5`, 9E91) is not reachable in this host: $1D34 never gets
        // bit 3 (an asset gap).
        int d34 = g_collRam[0x1D34];                    // 9E88 LDA $1D34 / 9E8B BEQ ->9EAF
        int pwant;
        if (d34 & 0x04) {                               // 9E8D BIT #04 / 9E8F BNE ->9E95
          if (g_collRam[0x1D2D] == 0) {                 // 9E95 LDA $1D2D / 9E98 BEQ ->9EA4
            pwant = fm->pAnimMode;                          // 9EA4: the mode is not written at all...
            fm->pPlay.frame = 0; fm->pPlay.delay = 0;           //   ...only $1681,Y / $1601,Y are zeroed
          } else pwant = 0x1B;                          // 9EA1 BRL ->A254, k = $1B (ladder climb)
        } else
        pwant = (fm->dx || fm->dy) ? (fm->prun ? (fm->moved ? 6 : 0x17) : 1)   // run: moving->run / blocked->headshake; walk->walk
                           : (fm->pBlink ? 0x21 : 0);               // idle -> blink after the random timer
        fm->pAnimMode = pwant;                              // the $1680 the 9EA4 arm holds on to
        am = 1; ai = pwant;                             // mode 1 = play anim `ai` directly (real frames+delays)
        // C0/5614: the controller stamps the lead's $1680 anim mode every free-roam frame, so a stale script
        // shape (op 0xAC) the lead still holds cannot resurface when control re-locks. Idle = 0 matches
        // C0/5667/569C ($1680 := 0).
        if (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1) CtSceneSetActorAnim(fm->f.vm, fm->pObj, 0, 0);
      }
      // The sleeping player draws as his animated sprite (the toss anim AA 17); the blanket/headboard BG hides his body
      // through foreground priority (BG1/BG2 prio-1 tiles over OBJ-priority-2 sprites). No display override.
      // The lead is the object $0197 names: drawn with the graphics its own character's load put in its record (the sheet
      // of $1101,X), not with Crono's.
      int leadSpr = 0;
      if (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1 && fm->pObj >= 0) {
        int q0, q1 = -1, q2, q3, q4;
        CtSceneActor(fm->f.vm, fm->pObj, &q0, &q1, &q2, &q3, &q4);
        if (q1 >= 0) leadSpr = q1;
      }
      uint32_t al = 0; const uint8_t* an = CtAssetGet(&fm->assets, CT_ASSET_SPRITEANIM, (uint32_t)leadSpr, &al);
      int done = 0;
      int pma = (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1) ? CtSceneActorMoveAnim(fm->f.vm, fm->pObj) : 0;
      int af = animTickActor(&fm->pPlay, an, al, am, ai, ail, alp, ast, agen, pmv, fm->prun, pma, pfa, &done);
      // The lead is drawn from $0F01,X, like every object: the drain's commit C0:CC17 writes the lead's $0F01,X as it
      // writes an NPC's. pPlay still runs: its `done` is the lead's anime-once completion. $FF = CAD9's "no frame yet".
      if (CtSceneFrameLegsOn() && fm->f.vm) {
        const uint8_t* m7 = CtSceneMem7E(fm->f.vm);
        if (m7[0x0F01 + fm->pObj * 2] != 0xFF) af = m7[0x0F01 + fm->pObj * 2];
      }
      // The lead's $0F01 after a battle. Only the drain changes $0F01,X afterwards (C0/CBDC commits a frame when the
      // lookup differs, C0/CC04 `CMP $0F01,X / BNE`), and the battle's epilogue writes it directly (C0/08CB, the
      // fight's last pose; seeded at the ack) with the anim timer zeroed (C0/08FA STZ $1601). So that pose stays until
      // the drain commits another frame, or the lead's own anim moves (the player-controlled walk, whose state pPlay owns).
      if (fm->pLeadHold) {
        int dr = fm->f.vm ? CtSceneMem7E(fm->f.vm)[0x0F01 + fm->pObj * 2] : fm->pLeadShown;
        if (fm->pLeadHoldAf < 0) fm->pLeadHoldAf = af;
        if (dr != fm->pLeadShown || af != fm->pLeadHoldAf) fm->pLeadHold = 0;
        else af = fm->pLeadShown;
      }
      fm->pLastAf = af;                                     // the selftest's player-anim signature
      if (done && fm->f.vm) CtSceneAnimFinished(fm->f.vm, fm->pObj);
      if (fm->f.vm && !fm->pLeadHold) CtSceneMem7E(fm->f.vm)[0x0F01 + fm->pObj * 2] = (uint8_t)af;   // the lead's $0F01,X mirror (see actor loop)
      if (dbg.pdbg)
        fprintf(stderr, "[p f%d] scr=%d am=%d ai=%d agen=%d pfa=%d af=%d ctlLocked=%d nSten=%d\n", fm->frameNo,
                fm->f.vm ? CtSceneActorScripted(fm->f.vm, fm->pObj) : -1, am, ai, agen, pfa, af, fm->ctlLocked, fm->nSten);
      // Foot tile for priority = the high byte of the lead's own $1880 (py = word/16, the word the collision
      // probes): pressed against a solid foreground tile from above, the stored $1881 is T-1 (sub $FF), so the
      // sprite keeps tile T-1's behind priority and draws behind it, not on top.
      int footY = (int)fm->py;
      // The lead's OAM priority is its stored pair, $0C00/$0C01,X, as the OAM builder reads it (C0/CE84 / CE8F;
      // src/oam.c). Writers: the loader (C0/453B), op 0x8E (C0/4C74), the placement ops (C0/4B98..), C0/9DC3 at the load,
      // the step commit C0/9D62, the mover's tile change (C0/ADB6) and the restores (C0/A2BD). Priority 3 ($30) = in
      // front of the BG priority-1 foreground; below it, behind. field_obj_priority_pair.md.
      int tf, bf, tp, bp;                               // tp/bp = the OBJ priority 0-3 of each byte
      { const uint8_t* w7 = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
        if (w7 && CtSceneActorCount(fm->f.vm) > 1) { tp = (w7[0x0C00 + fm->pObj * 2] >> 4) & 3; bp = (w7[0x0C01 + fm->pObj * 2] >> 4) & 3;
          // ...as the lead's template took them, like every object's below (move.c CtAnimShownPrio): the step commit's
          // store (C0/9D62) is on the screen only from his next template. field_obj_priority_pair.md.
          { uint8_t lp0, lp1;
            if (CtSceneFrameLegsOn() && CtAnimShownPrio(fm->pObj, &lp0, &lp1)) { tp = (lp0 >> 4) & 3; bp = (lp1 >> 4) & 3; } } }   // (THE LEAD'S TEMPLATE TOO)
        else { footPrio(&fm->f.C, (int)fm->px, footY, &tf, &bf); tp = tf ? 3 : 2; bp = bf ? 3 : 2; }
        tf = tp == 3; bf = bp == 3; }
      // The step commit's rule (C0/9B41: $0C00/$0C01 = 0x20 | (footTileBit << 4)): base priority 2, behind the
      // priority-1 room foreground, promoted to 3 only by a front foot tile. Through the bed intro the pair stays
      // 0x20, so the bed frame cuts Crono's legs while the blanket sprite (the stencil pass) hides his upper body.
      if (dbg.pdbg) fprintf(stderr, "  player pos(%d,%d) footY=%d foottile=(%d,%d) tf=%d bf=%d\n",
                                     (int)fm->px, (int)fm->py, footY, (int)fm->px / 16, footY / 16, tf, bf);
      // The lead PC is drawn here, not in the actor loop, so it also needs the lead's own op-0x88 effects and
      // the window clip the actor loop applies (e.g. the scene-8 gate-entry warp, obj3 fn11 `88 20 1E 08`,
      // cycles Crono's own palette, and the closing gate clips him).
      int prstart = 0, prspan = 0, prphase = 0;
      int prot = (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1) ? CtSceneActorPalRot(fm->f.vm, fm->pObj, &prstart, &prspan, &prphase) : 0;
      int pbstart = 0; uint16_t pbbgr[16];
      int pbn = (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1) ? CtSceneActorPalBlob(fm->f.vm, fm->pObj, &pbstart, pbbgr) : 0;
      // The lead PC is not exempt from his own priority pair: the ROM parks the PC at OBJ priority 0 and lets the window
      // decide (around the Telepod: $0F80 = 00, pair 00/00; the script promotes him to $0F80 33, pair 30/30 after). The
      // pair is read per unit: drawSprite stencils a priority-0/1 pixel back to the map wherever the window has not taken
      // BG1/BG2 off it. pOccl is the trace's "both halves".
      int pPv = (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1) ? CtSceneActorPrio(fm->f.vm, fm->pObj) : 0x80;
      int pOccl = tp < 2 && bp < 2;
      CtStencilSrc pStenSrc = { fm->f.base, fm->f.W, fm->f.H, fm->camx, fm->camy, fm->cw, fm->ch, NULL };
      const uint8_t* pShadow = NULL;                     // the lead's OBJ palette slot row ($0F81,X >> 1)
      if (fm->f.vm && fm->pObj >= 0) { const uint8_t* m7e = CtSceneMem7E(fm->f.vm);
        pShadow = g_fieldCgram + 0x100 + ((m7e[0x0F81 + fm->pObj * 2] >> 1) & 7) * 32; }   // (the uploaded rows, C0/712E)
      if (fm->f.vm && fm->pObj >= 0) g_bObjPalCur = (CtSceneMem7E(fm->f.vm)[0x0F81 + fm->pObj * 2] >> 1) & 7;   // its OAM palette
      g_motOwn = CtMotSprite(fm->mot, fm->pObj, (int)fm->px, (int)fm->py);
      // A frame whose main loop stops in a sound upload never reaches its integrate (the lead's `$1800/$1880 +=
      // velocity`, C0/AAFD from C0/A810 at C0/00D3, comes after the event pass a script's `JSL C7/0004` holds). The
      // host's (px, py) took the step on the first frame and the VM commits it on the resume, so the picture is drawn
      // from the words.
      double dpx = fm->px, dpy = fm->py;
      if (fm->f.vm && fm->pObj >= 0 && CtSceneMainLoopParked(fm->f.vm) && CtSceneActorCount(fm->f.vm) > 1) {
        const uint8_t* lw = CtSceneMem7E(fm->f.vm);
        dpx = (lw[0x1800 + fm->pObj * 2] | (lw[0x1801 + fm->pObj * 2] << 8)) / 16.0;
        dpy = (lw[0x1880 + fm->pObj * 2] | (lw[0x1881 + fm->pObj * 2] << 8)) / 16.0;
      }
      int pnp = drawSprite(&fm->assets, fm->fb, fm->sidx, fm->spal, leadSpr, af, (int)dpx - fm->camx, (int)dpy - fm->camy, fm->front, tp, bp,
                 prot ? prstart : 0, prot ? prspan : 0, prphase, pbstart, pbn, pbbgr,
                 0, fm->pmask, pShadow, &pStenSrc);
      g_bObjPalCur = -1;
      // CT_ACTDBG: the lead PC's own depth answer, printed only when it changes: the byte, whether
      // that makes him an occluder, whether a window is open, and whether he ended up on screen.
      { static int lastPv = -1, lastOccl = -1, lastWin = -1, lastVis = -1;
        int win = fm->winOn, vis = pnp > 0;
        if (dbg.actDbg && (pPv != lastPv || pOccl != lastOccl || win != lastWin || vis != lastVis)) {
          fprintf(stderr, "[pcprio f%d] $0F80=%02X occl=%d win=%d vis=%d\n", fm->frameNo, pPv & 0xFF, pOccl, win, vis);
          lastPv = pPv; lastOccl = pOccl; lastWin = win; lastVis = vis;
        } }
      // (post-control the player walks behind room foreground tiles normally, via footPrio)
    } else {
      int o = fm->order[i], pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);
      int pv = CtSceneActorPrio(fm->f.vm, o), tf, bf;
      // The op-0x8E byte is the auto switch: $0F80 bit 7 chooses what fills $0C00/$0C01 in the three routines that write
      // the pair (C0/4C74 the op, C0/4C42 the loader's re-derive, C0/AD90 + C0/ADFA the mover's). Set -> auto, the foot
      // tile's prop bit 6 (C0/4C8B-4CA8: 0x20 | (prop & 0x40) >> 2); clear -> fixed: $0C01 (bottom) = pv & 0x30, $0C00
      // (top) = (pv << 4) & 0x30 (C0/4CB7-4CC8, C0/ADD7-ADE8). The render reads the stored pair, since other writers
      // (C0/9DC3, the restores) can change it after these. field_obj_priority_pair.md.
      int tp, bp;                                            // each byte's OBJ priority 0-3 (drawSprite, per unit)
      { const uint8_t* w7 = CtSceneMem7E(fm->f.vm);
        tp = (w7[0x0C00 + o * 2] >> 4) & 3;                     // $0C00, the top half
        bp = (w7[0x0C01 + o * 2] >> 4) & 3;                     // $0C01, the bottom half
        // ...as the object's template took them: the pieces' attributes are the template's (C0/CD47..), so a pair the
        // mover changed since is on the screen only from the next template (move.c CtAnimShownPrio).
        { uint8_t tp0, tp1;
          if (CtSceneFrameLegsOn() && CtAnimShownPrio(o, &tp0, &tp1)) { tp = (tp0 >> 4) & 3; bp = (tp1 >> 4) & 3; } }   // (THE TEMPLATE'S PRIORITY)
        tf = tp == 3; bf = bp == 3; }
      int rstart = 0, rspan = 0, rphase = 0;                 // op-0x88 palette rotation (the Telepod swirl)
      int rot = CtSceneActorPalRot(fm->f.vm, o, &rstart, &rspan, &rphase);
      int bstart = 0; uint16_t bbgr[16];                     // op-0x88 blob (the contour ring)
      int bn = CtSceneActorPalBlob(fm->f.vm, o, &bstart, bbgr);
      if (dbg.drawDbg)
        fprintf(stderr, "[draw f%d] obj%d spr=%d af=%d at(%d,%d) foot(%d,%d) prio=%02X mode=%02X topF=%d botF=%d layer=%d solid=%d rot=%d/%d/%d blob=%d@%d\n",
                fm->frameNo, o, sp, fm->actorAf[o], ax, ay, ax/16, ay/16, pv, CtSceneActorMode(fm->f.vm, o) & 0xFF, tf, bf, fieldPrioLayer(pv), CtSceneActorSolid(fm->f.vm, o), rstart, rspan, rphase, bn, bstart);
      // A PC revealed inside the gate shares the gate's priority through $0F80/$0C00/$0C01: the draw list reads it
      // (a fixed prio-0/1 object is an occluder), and an occluder carries the window clip through `sten[i]`.
      const uint8_t* aShadow = NULL;                     // the object's OBJ palette slot row ($0F81,X >> 1)
      { const uint8_t* m7e = CtSceneMem7E(fm->f.vm);
        aShadow = g_fieldCgram + 0x100 + ((m7e[0x0F81 + o * 2] >> 1) & 7) * 32; }
      g_bObjPalCur = (CtSceneMem7E(fm->f.vm)[0x0F81 + o * 2] >> 1) & 7;   // its OAM palette (the colour window's math)
      // A whole-object occluder (sten[i]) was already stencilled above and draws only inside the window here; any
      // other object may still carry a priority-0/1 unit, which drawSprite stencils itself from the same map.
      CtStencilSrc aStenSrc = { fm->f.base, fm->f.W, fm->f.H, fm->camx, fm->camy, fm->cw, fm->ch, NULL };
      g_motOwn = CtMotSprite(fm->mot, o, ax, ay);
      int np = drawSprite(&fm->assets, fm->fb, fm->sidx, fm->spal, sp, fm->actorAf[o], ax - fm->camx, ay - fm->camy, fm->front, tp, bp,
                 rot ? rstart : 0, rot ? rspan : 0, rphase, bstart, bn, bbgr,
                 (fm->winOn && (fm->sten[i] || CtSceneActorColorGated(fm->f.vm, o))) ? fm->winOn : 0, NULL, aShadow,
                 fm->sten[i] ? NULL : &aStenSrc);
      g_bObjPalCur = -1;
      if (fm->sten[i]) fm->occlDrawn += np;
    }
  }
}

// main()'s frame loop, the block under `while (SDL_PollEvent(&fm->e))`: moved out unchanged (D8).
static void fieldPollEvents(FieldMain* fm) {
  while (SDL_PollEvent(&fm->e)) {
    hostCursorEvent(&fm->e);
    if (fm->e.type == SDL_QUIT) fm->running = 0;           // window X: quit only (never resolves a battle -- see battlePhase)
    else if (fm->e.type == SDL_CONTROLLERDEVICEADDED) fieldPadOpen();
    else if (fm->e.type == SDL_CONTROLLERDEVICEREMOVED) {
      if (g_pad && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_pad)) == fm->e.cdevice.which) {
        SDL_GameControllerClose(g_pad); g_pad = NULL; g_padUsed = 0; fieldPadOpen(); } }
    else if (fm->e.type == SDL_CONTROLLERBUTTONDOWN) {
      if (!g_padUsed) { g_padUsed = 1; CtTouchPadReset(); }   // the controller in use: the touch pad hides
      if (fm->e.cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE && CtOverlayAvailable()) { fm->optionsReq = 1; continue; }
      uint16_t pb = fieldPadButtonOf(fm->e.cbutton.button);   // the same edges a key gives (below)
      if (pb & PAD_A) { fm->talkPressed = 1; fm->nmType = 1; }
      if (pb & PAD_UP) fm->upPressed = 1;
      if (pb & PAD_DOWN) fm->downPressed = 1;
      if (pb & PAD_LEFT) fm->leftPressed = 1;
      if (pb & PAD_RIGHT) fm->rightPressed = 1;
      if (pb & PAD_ST) fm->nmOk = 1;
      if (pb & PAD_B) fm->nmDel = 1;
    }
    else if (fm->e.type == SDL_FINGERDOWN || fm->e.type == SDL_FINGERMOTION || fm->e.type == SDL_FINGERUP) {
      // the virtual gamepad's fingers (its buttons' edges are made below, like the stick's); its MENU button = F1.
      // A touch brings it back after a controller hid it.
      if (fm->e.type == SDL_FINGERDOWN && g_padUsed && g_hostInteractive && CtTouchPadEnabled(0)) { g_padUsed = 0; g_touchOn = 1; }
      if (g_touchOn && (CtTouchPadEvent(&fm->e) & CT_TOUCH_MENU) && CtOverlayAvailable()) fm->optionsReq = 1;
    }
  #ifdef __ANDROID__
    else if (fm->e.type == SDL_APP_WILLENTERBACKGROUND) CtTouchPadReset();   // the fingers' ups are not seen there
    else if (fm->e.type == SDL_APP_DIDENTERFOREGROUND) { g_hostT0 = -1.0; g_hostFrames = 0; }   // no catch-up after a pause
  #endif
    else if (fm->e.type == SDL_KEYDOWN && !fm->e.key.repeat) {   // !repeat: a held key auto-repeats SDL_KEYDOWN; these
      // are edge flags (talk/nav/name/F8), so only the fresh press counts (ROM $00F6 edge-detect). Held
      // movement reads SDL_GetKeyboardState (level), not these events.
      int k = fm->e.key.keysym.sym;
      if (k == SDLK_F1 && CtOverlayAvailable()) { fm->optionsReq = 1; continue; }
  #ifdef __ANDROID__
      if (k == SDLK_AC_BACK && CtOverlayAvailable()) { fm->optionsReq = 1; continue; }   // the Back button: the options
  #endif
      uint16_t pb = fieldKeyPadOf(fm->e.key.keysym.scancode);  // the pad buttons this key is bound to (settings.h)
      if (k == SDLK_ESCAPE) fm->running = 0;
      if (pb & PAD_A) fm->talkPressed = 1;
      if (pb & PAD_UP) fm->upPressed = 1;
      if (pb & PAD_DOWN) fm->downPressed = 1;
      if (pb & PAD_LEFT) fm->leftPressed = 1;
      if (pb & PAD_RIGHT) fm->rightPressed = 1;
      if (k == SDLK_F8) fm->battleEndReq = 1;                 // consumed only while battlePhase (below)
      if (pb & PAD_A) fm->nmType = 1;                         // A: type the highlighted key
      if (pb & PAD_ST) fm->nmOk = 1;                          // Start: confirm the name
      if (pb & PAD_B) fm->nmDel = 1;                          // B: backspace
    }
  }
}

// main()'s frame loop, the block under `if (getenv("CT_MENUSFX_COUNT"))`: moved out unchanged (D8).
static void fieldMenuSfxCount(FieldMain* fm) {
  printf("menusfx-menu: phase=%d screen=%d opt=%d sub=%d itemrow=%d label=%d pick=%d\n",
         fm->menuPhase, fm->menuScreen, fm->menuOpt, fm->menuStatSub, fm->menuItemRow, fm->menuItemLabel, fm->menuItemPicked);
  // The two entry gates the ribbon can refuse on, and the module byte they are read against, so a
  // refused Save/Form can be told from a script that never got there.
  printf("menusfx-menu-gates: ow=%d loc=%04X $027C=%02X savept=%d saveCanOpen=%d formCanOpen=%d"
         " party=%02X%02X%02X lock=%02X formSlot=%d formPick=%d\n",
         fm->inWorld, fm->s7[0x0100] | (fm->s7[0x0101] << 8), fm->s7[0x027C], (fm->glb[0x01CF] & 0x80) ? 1 : 0,
         CtMenuSaveCanOpen(fm->s7, fm->glb), CtMenuFormCanOpen(fm->s7, fm->glb),
         fm->s7[0x2980], fm->s7[0x2981], fm->s7[0x2982], fm->glb[0x01DF], fm->menuFormSlot, fm->menuFormPick);
  // The Config screen's state (printed below as menucfg): the twelve working bytes $0D86..$0D91, the
  // three packed bytes $2990-92 (B writes them; they are in save record 0) and the button map $2993..$299B.
  // The Equip screen's state: the four equipped ids and the derived block the recompute wrote (C2/9137:
  // 7 stats +0x36..+0x3C, Atk +0x3D, Def +0x3E, the max-HP word +0x3F/+0x40), plus the candidate list.
  { const uint8_t* sh = fm->s7 + 0x2600 + (size_t)(fm->menuStatChar & 7) * 0x50;
    char cd[40]; int cn = fm->menuEqCount > 6 ? 6 : fm->menuEqCount;
    for (int q = 0; q < cn; q++) snprintf(cd + q * 2, 3, "%02X", fm->menuEqCand[q]);
    cd[cn * 2] = 0;
    printf("menuequip: char=%d sub=%d slot=%d gear=%02X/%02X/%02X/%02X stats=%02X%02X%02X%02X%02X%02X%02X"
           " atk=%02X def=%02X hp=%d cand=%d[%s] cell=%d\n",
           fm->menuStatChar, fm->menuStatSub, fm->menuEquipSlot, sh[0x29], sh[0x27], sh[0x28], sh[0x2A],
           sh[0x36], sh[0x37], sh[0x38], sh[0x39], sh[0x3A], sh[0x3B], sh[0x3C], sh[0x3D], sh[0x3E],
           sh[0x3F] | (sh[0x40] << 8), fm->menuEqCount, cd, fm->menuEqCell); }
  // The Tech screen's group walk: the tab ($7E:0418), the row/scroll, and the built list as id:mp pairs.
  { CtMenuHost th; memset(&th, 0, sizeof th); th.mem = fm->s7;
    { long rl3 = 0; th.rom = CtBattleRom(&rl3); th.romLen = rl3; }
    int ti[16], tm[16], tg[16], td[16];
    int tcid = fm->s7[0x2980 + fm->menuStatSlot] & 7;
    if (fm->menuStatSub == 1) tcid = fm->menuStatChar & 7;
    int tnn = CtMenuTechList(&th, tcid, fm->menuTechTab, ti, tm, tg, td, 16);
    char tb[128]; int tw = 0; tb[0] = 0;
    for (int q = 0; q < tnn && tw < 100; q++)
      tw += snprintf(tb + tw, sizeof tb - tw, "%s%02X:%d%s", q ? "," : "", ti[q], tm[q], td[q] ? "d" : "");
    char tdesc[40] = "";                           // ... and the bottom bar's own string, so the
    if (fm->menuStatSub == 1 && fm->menuTechRow < tnn)     // description table CC/3A09 is graded too
      CtMenuTechDesc(ti[fm->menuTechRow], tdesc, sizeof tdesc);
    printf("menutech: char=%d tab=%d row=%d scroll=%d n=%d [%s] desc=\"%s\"\n",
           tcid, fm->menuTechTab, fm->menuTechRow, fm->menuTechScroll, tnn, tb, tdesc); }
  // The party's live pools: what an Item use or a tech cast actually did.
  { char pl[96]; int pw = 0; pl[0] = 0;
    for (int q = 0; q < 3; q++) {
      int pid = fm->s7[0x2980 + q]; if (pid & 0x80) continue;
      const uint8_t* sh2 = fm->s7 + 0x2600 + (size_t)(pid & 7) * 0x50;
      pw += snprintf(pl + pw, sizeof pl - pw, "%s%d:%d/%d,%d/%d", pw ? " " : "", pid & 7,
                     sh2[3] | (sh2[4] << 8), sh2[0x3F] | (sh2[0x40] << 8),
                     sh2[7] | (sh2[8] << 8), sh2[9] | (sh2[10] << 8));
    }
    printf("menuparty: %s\n", pl); }
  { char w[40], k[24];
    for (int i = 0; i < 12; i++) snprintf(w + i * 2, 3, "%02X", fm->s7[0x0D86 + i]);
    for (int i = 0; i < 9; i++)  snprintf(k + i * 2, 3, "%02X", fm->s7[0x2993 + i]);
    printf("menucfg: cell=%d sub=%d work=%s packed=%02X%02X%02X live=%s\n",
           fm->menuCfgCur, fm->menuCfgSub, w, fm->s7[0x2990], fm->s7[0x2991], fm->s7[0x2992], k); }
  printf("menusfx-menu-count: %d post(s) from %d event(s), %d silent\n",
         g_mnSfxPosts, g_mnSfxEvents, g_mnSfxSilent);
}

// main()'s frame loop, the block under `if (fm->walkScript)`: moved out unchanged (D8).
static void fieldWalkScriptFrame(FieldMain* fm) {
  // The scan resumes at the token that held the last frame (a harness speed-up only: the same token is found as a
  // scan from the start finds it, and a frame number that goes back restarts it) -- a route of 3.4 M frames and
  // 10^5 tokens rescanned from its start every frame cost O(frames x tokens).
  static const char* wsCurBase = NULL; static const char* wsCurP = NULL; static int wsCurAt = 0;
  static unsigned wsCurPrevHm = 0;                     // the keys the token before the cached one held
  if (wsCurBase != fm->walkScript || fm->frameNo < wsCurAt) { wsCurBase = fm->walkScript; wsCurP = fm->walkScript; wsCurAt = 0; wsCurPrevHm = 0; }
  const char* p = wsCurP;
  int at = wsCurAt;
  unsigned prevHm = wsCurPrevHm;
  while (*p) {
    const char* tokP = p;
    char c = *p++;
    unsigned hm = 0;
    if (c == 'H') hm = (unsigned)strtoul(p, (char**)&p, 16);
    if (*p == ':') p++;
    int n = (int)strtol(p, (char**)&p, 10);
    if (fm->frameNo >= at && fm->frameNo < at + n) {
      wsCurP = tokP; wsCurAt = at; wsCurPrevHm = prevHm;
      if (c == 'H') {
        // A held key's edge is a key the token before did not hold, as the cartridge's pad reads it: the route's
        // `100:2,100:2` is A held four frames, one press (the --walkfile parser above, the same rule). MEASURED,
        // playthrough leg 17 (the queen's room): the second token's A was a second press in the port, which probed
        // obj 21 while the box was still closing (f2891) -- the cartridge activates it only on the next real A (f2931).
        unsigned nb = fm->frameNo == at ? (hm & ~prevHm) : 0;
        fm->wsMask = (uint16_t)hm;
        if (hm & 0x080) fm->wsDx = 1; else if (hm & 0x040) fm->wsDx = -1;
        if (hm & 0x020) fm->wsDy = 1; else if (hm & 0x010) fm->wsDy = -1;
        if (nb & 0x010) fm->upPressed = 1;   if (nb & 0x020) fm->downPressed = 1;
        if (nb & 0x040) fm->leftPressed = 1; if (nb & 0x080) fm->rightPressed = 1;
        if (hm & 0x100) { fm->wsAHeld = 1; if (nb & 0x100) fm->talkPressed = 1; }
        if (nb & 0x001) fm->wsB = 1;
        if (nb & 0x008) fm->wsStart = 1;
        if (nb & 0x200) fm->wsMenu = 1;
        break;
      }
      // u/d/l/r also raise the d-pad edge on the token's first frame, as 'a' raises A: a decision box's option
      // cursor reads `upPressed`/`downPressed` (the choice-cursor block below), while the direction itself is a
      // level (wsDy, held for the token's span). Movement is frozen while a choice box is up, so the level and
      // the edge never contend. Same variables the keys feed, no behaviour of its own, as b/s/m.
      if (c == 'u') { fm->wsDy = -1; if (fm->frameNo == at) fm->upPressed = 1; }
      else if (c == 'd') { fm->wsDy = 1; if (fm->frameNo == at) fm->downPressed = 1; }
      else if (c == 'l') { fm->wsDx = -1; if (fm->frameNo == at) fm->leftPressed = 1; }
      else if (c == 'r') { fm->wsDx = 1; if (fm->frameNo == at) fm->rightPressed = 1; }
      else if (c == 'z') { fm->wsDx = -1; fm->wsDy = 1; }   // diagonals (stairs): z=down-left,
      else if (c == 'x') { fm->wsDx = 1; fm->wsDy = 1; }    // x=down-right, q=up-left, e=up-right
      else if (c == 'q') { fm->wsDx = -1; fm->wsDy = -1; }
      else if (c == 'e') { fm->wsDx = 1; fm->wsDy = -1; }
      else if (c == 'a' && fm->frameNo == at) fm->talkPressed = 1;
      else if (c == 'A') { fm->wsAHeld = 1; if (fm->frameNo == at) fm->talkPressed = 1; }   // a pad's held A (the menu reads the level)
      else if (c == 'b' && fm->frameNo == at) fm->wsB = 1;        // B (name-entry backspace / menu cancel)
      else if (c == 's' && fm->frameNo == at) fm->wsStart = 1;    // Start (name-entry accept)
      else if (c == 'm' && fm->frameNo == at) fm->wsMenu = 1;     // X (open the menu)
      break;
    }
    at += n;
    prevHm = c == 'H' ? hm : 0;
    if (*p == ',') p++;
  }
}

// main()'s frame loop, the block under `if (fm->menuT >= 16)`: moved out unchanged (D8).
static void fieldMenuOpenFrame(FieldMain* fm) {
  // C0/011B field-state save at black: $0102-4 lead tile/facing + the $7F1D09-26 block (see the mSave declaration).
  // Its head re-requests an open message box (`011B LDA $29 / BEQ ->0129 | LDA #01 / STA $29 | LDA #00 / STA $26 |
  // STZ $27`): after the menu C0/1F87 walks 1..5 again and C0/1FCD creates the window anew (the side re-resolved,
  // the string restarted: C0/1FF4 JSR C0/20F2 -> JSL C2/0003), so a re-requested box is laid out again from its
  // start.
  if (fm->f.vm && fm->s7[0x0129]) { fm->s7[0x0129] = 1; fm->s7[0x0126] = 0; fm->s7[0x0127] = 0; fm->tbLastIdx = -1; }
  fm->s7[0x102] = (uint8_t)((int)fm->px >> 4); fm->s7[0x103] = (uint8_t)((int)fm->py >> 4); fm->s7[0x104] = (uint8_t)fm->pfac;
  // C0/012C `LDY $97` / `LDA $1801,Y` / `$1881,Y` / `$1600,Y`: the three bytes come from the lead's slot, whose
  // position the port keeps in px/py (above). With no lead ($0197 = 0080, the sentinel: loc 0 under the load
  // shell) there is no position to keep: the ROM reads whatever sits at $1881 / $1901 / $1680, and so does this
  // (from power-on FF 00 00, so the New Game reboot goes to loc 000 tile (255, 0)).
  { int ly = fm->s7[0x0197] | (fm->s7[0x0198] << 8);
    if (ly & 0x80) { fm->s7[0x102] = fm->s7[(0x1801 + ly) & 0xFFFF]; fm->s7[0x103] = fm->s7[(0x1881 + ly) & 0xFFFF];
                     fm->s7[0x104] = fm->s7[(0x1600 + ly) & 0xFFFF]; } }
  // C0/013D-01A4, the rest of the save, into the WRAM where C0/01A5's reload reads it back: each party slot's
  // ($0197,X >= 0) $1800 / $1880 and $0C00 words to $7F:1D09 / 1D0F / 1D15 + X, $01AB-$01AD to $7F:1D1B-1D1D,
  // $7F:3728 / 3748 / 3768 / 3781 to $7F:1D1E-1D25 and the window wave's $1DF9 to $7F:1D26 (C0/01FF puts it back).
  // C0/0918's MVN of $0920-$1DFF to $7F:2000 is not made: the port keeps the field's page live under the menu.
  for (int x = 0; x < 6; x += 2) {
    int sl = fm->s7[0x0197 + x];
    if (sl & 0x80) continue;                                     // C0/0142-0144 `LDA $97,X / BMI`
    for (int b = 0; b < 2; b++) {
      fm->s7[0x11D09 + x + b] = fm->s7[0x1800 + sl + b]; fm->s7[0x11D0F + x + b] = fm->s7[0x1880 + sl + b];
      fm->s7[0x11D15 + x + b] = fm->s7[0x0C00 + sl + b];
    }
  }
  fm->s7[0x11D1B] = fm->s7[0x01AB]; fm->s7[0x11D1C] = fm->s7[0x01AC]; fm->s7[0x11D1D] = fm->s7[0x01AD];
  for (int b = 0; b < 2; b++) {
    fm->s7[0x11D1E + b] = fm->s7[0x13728 + b]; fm->s7[0x11D20 + b] = fm->s7[0x13748 + b];
    fm->s7[0x11D22 + b] = fm->s7[0x13768 + b]; fm->s7[0x11D24 + b] = fm->s7[0x13781 + b];
  }
  fm->s7[0x11D26] = fm->s7[0x1DF9];
  mSave.px = fm->px; mSave.py = fm->py; mSave.pz = fm->pz; mSave.pfac = fm->pfac;   // camera lives in mem.s (VM frozen)
  // C0/013D-0164: `LDA $97,X / BMI / TAY`: slot k's object is the one the slot table $0197/$0199/$019B names, not
  // an object whose $1100 mode reads k (a scene's party ops rewrite the table before the menu opens), and an empty
  // slot (bit 7) writes nothing: its $7F:1D09 record keeps what the last save left. The records are the WRAM
  // image's, written above; the way out (C0/1A6F) reads them from there.
  mSave.valid = 1;
  // ROM $7E:0194-0196, the party shadow C0/1A1B compares against on the way out. Taken here,
  // with the rest of the C0/011B field-state save, so a Form exchange is detectable at close.
  mSave.party[0] = fm->s7[0x2980]; mSave.party[1] = fm->s7[0x2981]; mSave.party[2] = fm->s7[0x2982];
  if (fm->inWorld) { fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget(); fieldLowKnown(0x1000, 0x1000, 0); mbOpen(0); }   // (the overworld's image is not the field's)
  else { fieldRingMenuOpen(fm->menuExchOn != 0, fm->menuLoaderOn != 0,     // C2/8096 -> C2/940D + records (and C2 works in $7E:3000-$669F)
                           MENU_RIBBON() && !fm->menuTest);   // (the ribbon's mode: mb*; not the --menutest tour)
         g_ringForeign = 0; fieldMapVouchForget(); }
  fm->menuPhase = 2; fm->menuT = 0; fm->prevBBtn = 1; fm->menuSprBuiltAtP = 0;   // require a fresh B press to close ($00F6 is an
                                                     // edge byte - a key held across the open must not
                                                     // instantly dismiss the screen)
  fm->prevLBtn = fm->prevRBtn = fm->prevABtn = 1;                // same edge guard for the ribbon L/R/A keys

  // $0407 is released by C2/8073 at C+15 (menuShellF == 15 below), the frame before the first menu NMI.
  fm->menuShellF = 0; fm->menuBri = 0; fm->menuBriPic = 0; fm->menuRngCur = 0;   // C2/940D's fill zeroes $0D00 / $0D10
  // P = S0 + the screen's substate 0 (menu_shell_timing.md sec. 2.3): the ribbon's tab builder yields twice on tabs
  // 0/1/4/5 and once on 2/3 (C2/A0AC / A0BD). S0 = C + the boundaries the init's NMI-off stretch crosses
  // (menu_cost.h: C0/011B over the PC slots, the caller's arm, C2/8000's mode test, C2/D156 over the battery,
  // C2/816A over the roster): 16 with no save, 17 with one, 19 with three.
  { long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    int caller = fm->menuExchOn == 1 ? CT_MENU_CALLER_Y : fm->menuExchOn == 2 ? CT_MENU_CALLER_C8_00
               : (fm->menuNameOn || fm->menuShopOn || fm->menuSavePtOn) ? CT_MENU_CALLER_C8_HI
               : fm->menuLoaderOn ? CT_MENU_CALLER_C8_ODD : CT_MENU_CALLER_X;
    int mode = fm->menuExchOn ? 5 : fm->menuLoaderOn ? 0 : fm->menuNameOn ? 3 : fm->menuShopOn ? 2 : fm->menuSavePtOn ? 6 : 1;
    long st = ct_menu_open_stretch(rom, rl, fm->s7, fieldSram(), mode, caller);
    fm->menuShellS0 = st > 0 ? (int)(st / CT_FRAME_CPU_CYCLES) : 16;
    fm->menuShellS0 = costBiased("menu", fm->frameNo, fm->menuShellS0, 1);   // (CT_COSTBIAS: measurement only)
    if (getenv("CT_MENUSHELL")) printf("menushell: f%d C, NMI-off stretch %ld cycles = %.3f frames -> S0 = C+%d\n",
                                       fm->frameNo, st, st / (double)CT_FRAME_CPU_CYCLES, fm->menuShellS0); }
  fm->menuShellP = fm->menuShellS0 + (fm->menuShopOn ? 4 : ((fm->menuOpt == 2 || fm->menuOpt == 3) ? 1 : 2));
  // Under the rule (menuRuleNmiOnHold): the shop's substate 0, C2/D52B `JSR C2/DACA` / `INC $68 / JMP C2/83B2`,
  // has no yield (the 4 frames above were the one-frame valve rolling C2/DACA's CPU into real time), so the
  // fade-in task is spawned in S0's own frame. The ribbon's tab builder yields (C2/A0AC, A0BD) are the ROM's own
  // waits and do not move.
  if (fm->menuShopOn && menuRuleNmiOnHold()) fm->menuShellP = fm->menuShellS0;
  // Screen $07's substate 0 (C2/C7AC) reaches C2/C649 and C2/83B2 two scheduler scans after S0, and the song task
  // C2/CB8B spawns holds the CPU in its `JSL C7/0004`s, so with the song the two scans come after them (below).
  if (fm->menuExchOn) fm->menuShellP = fm->menuShellS0 + 2;
  // Screen $0B's substate 0 (C2/D4F8): C2/9AAD / C2/D065 / C2/D0E5, then C2/83B2 spawns the fade-in, two frames
  // after S0.
  if (fm->menuSavePtOn) fm->menuShellP = fm->menuShellS0 + 2;
  // Screen $0D's substate 0, C2/E1ED: $299F | $71 zero -> C2/E576 builds the selector and C2/83B2 spawns in the
  // same frame (P = S0); otherwise C2/E201 -> C2/E40E, CPU work the valve's logical oracle rolls into four frames
  // and the rule's into none (nameBuildFrames).
  if (fm->menuNameOn) fm->menuShellP = fm->menuShellS0 + (((fm->s7[0x299F] | fm->menuNameId) & 0xFF) ? nameBuildFrames() : 0);
  // Screen $0E's substate 0, C2/E613: `JSR C2/E7C3` (the slot list), `INC $68 / JMP C2/83B2`: spawn = S0 + 1 on
  // the logical oracle without the rule (menu_shell_timing.md 2.3). (S0 above counts the battery's slot scan,
  // C2/D156.)
  if (fm->menuLoaderOn) fm->menuShellP = fm->menuShellS0 + 1;
  // Under the rule (menuRuleNmiOnHold): C2/E613 has no yield either (the + 1 was the valve rolling C2/E7C3's CPU
  // into real time), so the spawn is S0's.
  if (fm->menuLoaderOn && menuRuleNmiOnHold()) fm->menuShellP = fm->menuShellS0;
  // The mode-3 shell is up: C0/1958 -> C0/1960 JSL $C2:8000 -> C2/8064 -> C2/8068 JSR C2/8096, the five-command
  // prelude, the open's first sound. C2/8133 (the mode-1 open) unpacks the config $2990-92 into $0D86..$0D91 and
  // C2/C3B5 / C2/C43A lay the nav table at $7E:9380. menu_shell_timing.md.
  memcpy(fm->menuStash, fm->s7 + 0x0920, 0x14E0); fm->menuStashOw = 0;   // C0/011B, before C0/1960 `JSL $C2:8000`
  menuShellPrelude(fm->s7, fm->menuNameOn ? "naming" : fm->menuLoaderOn ? "loader" : "menu");   // C2/8068 JSR C2/8096
  // (the rest of the init -- C2/940D's fill, C2/8133 / C2/8139, the screen's substate 0 -- is the shell's, below)
}

// main()'s frame loop, the block under `if (fm->pendKind)`: moved out unchanged (D8).
static void fieldPendingFrame(FieldMain* fm) {
  long lcDma = 0, lcCyc = 0; long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);
  // Walked (field_cost.c): every leg of C0/0B5D -> C0/0B38 on the WRAM the load left, the object pass's ops as
  // the VM ran them (g_ctLzSpriteCycles, below) and C0/9DC3's arm (load9dc3). ct_lz_load_cost (the packets and a
  // measured first pass) stays only for a load the walk refuses (loadWalk.why: a leg it does not decide).
  int walked = 0;
  if (rimg && !fm->inWorld) {
    if (fm->loadWalkCyc >= 0) { lcCyc = fm->loadWalk.total + fm->load9dc3; walked = 1; }
    else lcCyc = ct_lz_load_cost(rimg, (size_t)rl, fm->pendDest, &lcDma, NULL);
  }
  // ...and the object pass's own decompressions, which no table can give: WHICH sprite sheets a location
  // loads depends on its objects' load ops and on C0/5C90's per-scene dedup, so the loaders count them as
  // they run (lz.h, g_ctLzSpriteCycles) and the window holds for them like the rest.
  if (!fm->inWorld) { fm->loadPostTotal = g_ctLzSpriteCycles; lcCyc += g_ctLzSpriteCycles; g_ctLzSpriteCycles = 0; }
  // Rounded up, as the ROM's arithmetic is: the window ends inside C0/286C at `JSR C0/EC60`, a wait for the next
  // vblank. Two kinds of time: lcCyc/lcDma are CPU and DMA work, of which a load frame hands 346888 cycles; the
  // JSLs are priced on the loader clock (wall time, 357368 a frame), so they must not be divided by the CPU share.
  // field_load_cost.md.
  const int fromReset = fm->coldResetCyc != 0;      // this load is the reset's C0:0066
  lcCyc += fm->coldResetCyc; fm->coldResetCyc = 0;     // a reset's C0/000E ran before this load (and in the same black): its DMA
  long lcWall = fm->coldResetWall; fm->coldResetWall = 0;   // ...and its JSL C7:0000
  const long owExitW = g_owExitWall; g_owExitWall = 0;   // ...or the world's exit before it (C2/246D -> C0/0B5D)
  if (!fm->inWorld) lcWall += owExitW;
  // ...and C0/1B8B's song JSL, inside the load: its whole-frame boundaries and the lines around them.
  { int sp = (!fm->inWorld && fm->f.vm) ? CtSceneLoadSongPrice() : -1;
    if (sp >= 0) lcWall += loadSinkWall(sp); }
  if (walked) {
    // The ROM's frames (CLAUDE.md, NMI-off loads): the stretch from C0/0B5A starts at phase 0, so its CPU work W
    // crosses floor(W / F) boundaries before C0/0B38's `LDA $4210 / BPL` (which waits a frame more past the
    // vblank's first 37 lines: ct_nmi_wait_frames), and C0/0B3F's NMI is followed by C0/EC60's wait: the first `INC
    // $19` is ct_nmi_wait_frames(W) + 1 frames after the commit = the port's loadHold + 2.
    long W = lcCyc + (long)((double)lcWall * (double)CT_LOAD_FRAME_CYCLES / 357368.0);
    fm->loadHold = ct_nmi_wait_frames(W) - 1;
    fm->loadW = W; fm->loadW0 = fm->loadHold;                // (the queued posts' SPC time joins W when they are flushed)
  } else {
    fm->loadW = 0;
    double lf = (double)(lcCyc + lcDma) / CT_LOAD_FRAME_CYCLES + (double)lcWall / 357368.0;
    fm->loadHold = (int)lf; if ((double)fm->loadHold < lf) fm->loadHold++;
  }
  // A load's window begins on the frame the load runs; a reset's on the reset's frame (C0/000E), and the port loads
  // one iteration after it, the window's second frame. The power-on's stretch starts on frame 0 and the port loads
  // in that same iteration: one frame more. field_load_cost.md.
  if (fm->powerOnLoad) fm->loadHold++;
  else if (fromReset && fm->loadHold > 0) fm->loadHold--;
  fm->powerOnLoad = 0;
  if (fm->inWorld && rimg) {                        // bank C2's loader (see above)
    int owN = 0;
    // Walked (ct_lz_world_load_cycles): the whole stretch from C0/0B5A to C2/23CC's `STA $4200`, priced over the
    // world's packets and the camera's cells ($E3/$E7 = the camera >> 3), from phase 0. C2/23CC turns the NMI on
    // (the same edge as the field's C0/0B38 poll), so the first world NMI is ct_nmi_wait_frames(W) frames after the
    // commit's and the port's black frames are one less. CT_OW_LOAD_REST stays only for a world the walk refuses.
    const char* owWhy = NULL;
    uint16_t e3[2] = { (uint16_t)(fm->wd.cam.bg1h >> 3), (uint16_t)(fm->wd.cam.bg2h >> 3) };
    uint16_t e7[2] = { (uint16_t)(fm->wd.cam.bg1v >> 3), (uint16_t)(fm->wd.cam.bg2v >> 3) };
    long owW = ct_lz_world_load_cycles(rimg, (size_t)rl, fm->haveWorld ? fm->wd.world : 0, e3, e7, &owN, &owWhy);
    if (owW >= 0) {
      { long bo = owBlackOmenCyc(&fm->wd);          // C2/2D91 (C2/2D6A), story D4 on 1F0 / 1F1 / 1F2 / 1F6
        if (bo && getenv("CT_LOADCOST")) printf("loadwalk: world %d -- C2/2D91 %ld cycles\n", fm->haveWorld ? fm->wd.world : 0, bo);
        owW += bo; }
      owW += (long)((double)owExitW * (double)CT_LOAD_FRAME_CYCLES / 357368.0);   // (a world left for another)
      lcCyc = owW;
      fm->loadHold = ct_nmi_wait_frames(owW) - 1;
      // ...and when C2/23CC lands inside that vblank the NMI is taken at once, before C2/23CF's `JSR C2/046E` reads
      // `$4B`: C2/0346 waits for the NEXT change, so the main loop's first look at `$1BEC` (C2/23EF) follows the
      // second NMI, and a request the first pass staged (the Epoch's `86`, C2/4387) is overwritten unposted by the
      // second pass's own (the world's song `10`, C2/18F9) -- the ROM's C2/0454 rule (owNmiOffFrames' *early).
      fm->owEntryEarly = ct_nmi_wait_frames(owW) == (int)(owW / 346886L);
      if (getenv("CT_LOADCOST")) printf("loadwalk: world NMI at C2/23CC %s (%ld into its frame)\n",
                                        fm->owEntryEarly ? "taken at once" : "at the next vblank", owW % 346886L);
      if (getenv("CT_LOADCOST")) printf("loadwalk: world %d -- %ld cycles, %d packet(s), cells %02X/%02X %02X/%02X\n",
                                        fm->haveWorld ? fm->wd.world : 0, owW, owN, e3[0], e7[0], e3[1], e7[1]);
    } else {
      if (getenv("CT_LOADCOST")) printf("loadwalk: world %d -- NOT WALKED: %s\n", fm->haveWorld ? fm->wd.world : 0, owWhy ? owWhy : "?");
      fm->owEntryEarly = 0;
      lcCyc = ct_lz_world_cost(rimg, (size_t)rl, fm->haveWorld ? fm->wd.world : 0, &owN) + CT_OW_LOAD_REST + owBlackOmenCyc(&fm->wd);
      fm->loadHold = (int)((lcCyc + CT_LOAD_FRAME_CYCLES - 1) / CT_LOAD_FRAME_CYCLES);
      // Under the rule (NMI-on work never costs frames) the window's last frame is not the load's: C2/23CC turns
      // the NMI on (`LDA #81 / STA $4200`) and waits (C2/23CF JSR C2/046E -> C2/0346), and the first NMI's object
      // pass builds the tilemap (C2/0A5A / C2/0A8D), NMI-on work the rule holds. CT_OW_LOAD_REST was measured
      // without the rule, so it carries that frame.
      if (fieldRuleNmiOnHold() && fm->loadHold > 0) fm->loadHold--;
    }
  }
  // ...and the port loads one iteration after the commit: C0/0C9A commits and then `LDX #06FF / TXS / BRL C0/0000`,
  // while the port learns the destination from the tick's poll. A walked load counts its frames from the commit; a
  // load the walk refuses, and the world, keep the one-iteration-late accounting, with the object/script load
  // (C0/0A14, 56D4, B192, 56A6, 28AA) unpriced: field_load_cost.md sections 7 and 9.

  fm->owEnterCd = 20; fm->pendKind = 0; fm->loadFadeF0 = fm->frameNo;
  { const uint8_t* lw = CtWramSys(fieldWram());   // 284B `BNE ->2866`, read once, here
    fm->loadRampSkip = (lw && lw[0x011E]) ? 1 : 0; }
  if (hostSyncFree()) fm->loadHold = 0;            // (the free mode: the load's black is the CPU's, not the game's)
  fm->loadHold = costBiased("load", fm->frameNo, fm->loadHold, 0);   // (CT_COSTBIAS: measurement only)
  if (fm->loadHold > 0) { fm->fade = 3; fm->fadeBri = 0; }
  else if (fm->inWorld) { fm->fade = 0; fm->fadeBri = 15; }  // the world lights itself (its fade object), see above
  else { fm->fade = 2; fm->fadeBri = 0; fm->loadFadeEntry = 1; fm->loadRamp = 1; }
  costSig(fm->inWorld ? "world" : "load", fm->frameNo, fm->inWorld ? (fm->haveWorld ? fm->wd.world : 0) : fm->scene);
  int opsN = 0;
  if ((fm->selftest || getenv("CT_LOADCOST")) && !fm->inWorld)
    printf("loadwalk: scene %d -- packets %ld anim %ld objects %ld party %ld pass %ld 9dc3 %ld vm %ld (ops %ld x%d)%s%s%s%s\n",
           fm->scene, fm->loadWalk.packets, fm->loadWalk.anim, fm->loadWalk.objects, fm->loadWalk.party, fm->loadWalk.pass, fm->load9dc3, fm->loadPostTotal,
           CtSceneLoadOpCycles(NULL), (CtSceneLoadOpCycles(&opsN), opsN),
           fm->loadWalk.why ? " -- NOT WALKED: " : "", fm->loadWalk.why ? fm->loadWalk.why : "",
           CtSceneLoadCostWhy() ? " -- op: " : "", CtSceneLoadCostWhy() ? CtSceneLoadCostWhy() : "");
  if (fm->selftest || getenv("CT_LOADCOST")) {
    if (lcWall) printf("loadcost: %s %d -- %ld cycles + %ld DMA + %ld on the loader clock = %d black frame(s) at f%d\n",
                       fm->inWorld ? "world" : "scene", fm->inWorld ? (fm->haveWorld ? fm->wd.world : -1) : fm->scene,
                       lcCyc, lcDma, lcWall, fm->loadHold, fm->frameNo);
    else printf("loadcost: %s %d -- %ld cycles + %ld DMA = %d black frame(s) at f%d\n",
                       fm->inWorld ? "world" : "scene", fm->inWorld ? (fm->haveWorld ? fm->wd.world : -1) : fm->scene,
                       lcCyc, lcDma, fm->loadHold, fm->frameNo); }
}

// main()'s frame loop, the block under `} else if (fm->menuPhase == 4)`: moved out unchanged (D8).
static void fieldMenuCloseFrame(FieldMain* fm) {
  // C2/83CA's fade-out, one step a frame over the frozen image; the frame after it reaches 0 is the RTL (C2/82C1:
  // `$2100 = 80`, restore the stack, RTL): B .. B+6 = 13 .. 1, B+7 = 0, RTL at B+8 from a full 15 (sec. 3.1).
  if (fm->menuBri > 0) {
    fm->menuBri = (fm->menuBri - 2 < 0) ? 0 : fm->menuBri - 2;
    if (fm->menuLoaderOn) fm->ldrFadeF++;
    // Screen $07's close is C2/CC0E's own fade (C2/83CA), not C2/82B2's: no task is killed until the song is back,
    // so BG3's wave (FF/F716) and C2/F643's sprite blocks go on under the fade. menu2_form_screen.md.
    if (fm->menuExchOn && fm->menuExchMhOk) {
      CtMenuSprTick(&menuExchMh);
      CtMenuExchWaveNext(fm->menuExchWaveP >= 0 && !((fm->frameNo + 1 - fm->menuExchWaveP) & 1) &&
                         fm->menuExchSong != 2 && !fm->menuExchHold);
      CtMenuRenderExchange(&menuExchMh, fm->menuFrozen, !(fm->s7[0x0DA0] & 1));
    }
    for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->menuFrozen[i] * fm->menuBri / 15);
  } else if (fm->menuExchOn && fm->menuExchSong == 1 && menuExchBusy()) {
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);            // C2/CC28 `LDA $2141 / BEQ` -- C2/CC2E JSR C2/821E: the driver
                                                       //   still answers the `81 08`
  } else if (fm->menuExchOn && fm->menuExchSong == 1) {
    // Screen $07's close, C2/CC23-CC4B after its C2/83CA: the song put back (`$2141` = 0, `11 <$0F0E> 80 80`
    // (C2/CBEB) and `81 10 xx xx` with xx = $04FB, or FF when it is 0 (C2/CBF7)) before C2/C802 JMP C2/82B2's RTL.
    // Their JSLs (the field song's upload) are frames of black before the RTL.
    int fr = 0;
    fm->s7[0x1E00] = 0x11; fm->s7[0x1E01] = (uint8_t)fm->menuExchOld; fm->s7[0x1E02] = 0x80; fm->s7[0x1E03] = 0x80;
    fieldSoundFlush(fm->s7);
    if (g_fieldAudio) { int f1 = 0; CtAudioLastPostRaster(g_fieldAudio, &f1, NULL, NULL); fr += f1; }
    uint8_t v = fm->s7[0x04FB] ? fm->s7[0x04FB] : 0xFF;
    fm->s7[0x1E00] = 0x81; fm->s7[0x1E01] = 0x10; fm->s7[0x1E02] = v; fm->s7[0x1E03] = v;
    fieldSoundFlush(fm->s7);
    if (g_fieldAudio) { int f2 = 0; CtAudioLastPostRaster(g_fieldAudio, &f2, NULL, NULL); fr += f2; }
    g_mnSfxPosts += 2; g_mnSfxEvents += 2; g_mnSfxSeen = 1;
    { static int ls = -1; if (ls < 0) ls = getenv("CT_AUDIO_LOCKSTEP") ? 1 : 0;
      fm->menuExchHold = ((ls || g_sndPaced || g_ruleAudio) && !hostSoundInstant()) ? fr : 0; }
    fm->menuExchSong = 2;
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
    if (getenv("CT_MENUSFX")) printf("menusfx-menu: exchange close 11 %02X, 81 10 %02X (C2/CC33) -- %d frame(s)\n",
                                     fm->menuExchOld, v, fr);
  } else if (fm->menuExchHold > 0) {
    fm->menuExchHold--;
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
  } else if (fm->menuExchOn && fm->menuExchSong == 0 && !fm->menuExchTail) {
    // Screen $07's close with no song to put back ($0F0F = 0): C2/C7FF `JSR C2/CC0E / JMP C2/82B2`. C2/82B2 runs
    // C2/83CA again on $0D10 = 0 (C2/8403 -> C2/821E): one more NMI-on frame before C2/82C1's $2100 = 80 and the
    // RTL; the song path has the same wait. menu_shell_timing.md.
    fm->menuExchTail = 1;
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
  } else {
    // ---- The RTL (R): back in the caller (C0/1964 X / C0/0D1C shop / C2/2556 overworld).
    long reloadS1 = -1; const char* reloadS1Why = NULL;    // the C0/0206 run's CPU time (CtSceneSlot1Cycles)
    if (fm->menuStashOw == 0) memcpy(fm->s7 + 0x0920, fm->menuStash, 0x14E0);          // C0/01A5 -> C0/0905
    else if (fm->menuStashOw == 1) { size_t o = 0; for (int k = 0; k < 6; k++) {  // C2/2E72
           memcpy(fm->s7 + kOwStash[k].at, fm->menuStash + o, kOwStash[k].len); o += kOwStash[k].len; }
           if (fm->haveWorld) worldReloadMenuScratch(&fm->assets, &fm->wd); }   // ...and C2/2C93's decompressions into WRAM
    fm->menuStashOw = -1;
    // Menu exit (C2/82B4 RTL -> field resume C0/1964-1984). The ROM re-runs the field load chain
    // (C0/01A5: VRAM rebuild + $7F2000 script re-decompress) because the menu overwrote them. The port
    // keeps the CtScene alive across the menu (destroying it would reset the event VM, which the ROM
    // does not do), so the exit restages what the chain rebuilds and reconciles the party (C0/1A03).
    if (mSave.valid && fm->f.vm) {                       // C0/011B restore -- field only (no scene out
      //                                                  on the overworld; mSave.valid is 0 there)
      // C0/01A5's rebuild legs before its C0/0206 (01C3 C0/0960, 01C6 C0/6DCF, 01C9 C0/7084, 01CF C0/A33B, 01D2
      // C0/09DD, 01D5 C0/0A14), ahead of the slot-1 run below. `01AA JSL FD/C2C1` right after C0/0905's restore;
      // `01CC JSR C0/7F7E` clears the whole $1D page (the wave's phase $1DFB with it); `01FF LDA $7F1D26 / STA
      // $1DF9` puts the wave's switch back. menu_shell_timing.md section 10.
      CtHdmaTableBuild(fm->s7);
      memset(fm->s7 + 0x1D00, 0, 0x100);
      fieldMapHeaderStage(CtSceneMem7E(fm->f.vm), fm->scene);
      // 01C3 C0/0960 -> C0/6D2F: the location's BG1/BG2 characters DMA'd to VRAM $2000 again, the animated
      // records' slots with them: until each record's next step (FD/E022) the picture shows the tileset's own
      // graphics there. menu_shell_timing.md section 10.
      if (fm->f.sd) { static uint8_t vb[0x6000];
        for (int i = 0; i < 0x3000; i++) { vb[2 * i] = (uint8_t)g_fieldVram[0x2000 + i]; vb[2 * i + 1] = (uint8_t)(g_fieldVram[0x2000 + i] >> 8); }
        if (CtFieldSceneTileDma(fm->f.sd, 0x2000, vb, 0x6000)) g_irqMapDirty = 1; }   // (the flag re-bakes the BG)
      { uint8_t m1, m2, m3; CtFieldSceneMapHeader(fm->f.sd, &m1, &m2, &m3);
        CtWramLayerScrollDecode(fm->s7, m1, m2, m3); }
      fieldMaskBounds7477(&fm->f, fm->s7);                     // A4FD -> C0/7477-74A5 (MEASURED, leg 55: $1D1A-1D1D by C0:74A5)
      fm->s7[0x1DF9] = fm->s7[0x11D26];
      // Then C0/0206 `JSR C0/595C`: obj0's slot 1 run to its terminator over the fresh script, before the
      // reconcile (C0/1975 then C0/1978), the same trail the battle return (C0/0330) runs. A location whose
      // slot 1 re-posts its song or re-copies tiles does so here too.
      CtSceneRunObj0Slot1(fm->f.vm, "C0/0206");
      reloadS1 = CtSceneSlot1Cycles(&reloadS1Why);
      // The party reconcile, C0/1A03 (post-menu and post-battle). C0/1A1B compares $2980-82 with the shadow
      // $0194-0196 (the load's C0/0C34-0C44, refreshed by C0/1A5D-1A6D). Equal: only the positions go back.
      // Changed: every PC object is respawned (fn0, C0/597D) and the saved positions go by slot into the objects
      // $0197/$0199/$019B name now. menu2_shell_exit.md.
      int changed = (fm->s7[0x0194] != fm->s7[0x2980] || fm->s7[0x0195] != fm->s7[0x2981] || fm->s7[0x0196] != fm->s7[0x2982]);
      if (changed) {
        int nre = CtSceneReconcileParty(fm->f.vm);                // C0/597D on every character's object
        fm->s7[0x0194] = fm->s7[0x2980]; fm->s7[0x0195] = fm->s7[0x2981]; fm->s7[0x0196] = fm->s7[0x2982];   // C0/1A5D-1A6D
        if (getenv("CT_MENUSFX")) {
          int so[3];                                           // slot k's object in the table the respawns wrote
          for (int k = 0; k < 3; k++) {
            uint8_t sv = fm->s7[0x0197 + 2 * k];
            so[k] = (sv & 0x80 || sv / 2 >= CtSceneActorCount(fm->f.vm)) ? -1 : sv / 2;
          }
          printf("menureconcile: party %02X%02X%02X -> %02X%02X%02X, respawned %d, slots -> obj %d/%d/%d\n",
                 mSave.party[0], mSave.party[1], mSave.party[2],
                 fm->s7[0x2980], fm->s7[0x2981], fm->s7[0x2982], nre, so[0], so[1], so[2]);
        }
      }
      // C0/1A6F-1A97, by slot X = 0, 2, 4: `LDA $97,X / BMI skip / TAY`, then the stashed WORDS go into the object
      // the table names now: $7F1D09,X -> $1800,Y, $7F1D0F,X -> $1880,Y, $7F1D15,X -> $0C00,Y (the sub-pixel
      // nibble with them). An object whose words still read the stash is left as it stands unless it has no
      // position of its own yet. menu2_shell_exit.md.
      for (int x = 0; x < 6; x += 2) {
        int sv = fm->s7[0x0197 + x];
        if (sv & 0x80) continue;                                              // C0/1A74-1A76
        int wx = fm->s7[0x11D09 + x] | (fm->s7[0x11D0A + x] << 8), wy = fm->s7[0x11D0F + x] | (fm->s7[0x11D10 + x] << 8);
        // The store is the object's position whatever it held: the VM's own takes the words unless it already
        // stands on them. (Leg 122's exchange, `C8 00` f85609-f107717: Ayla's object 6 is respawned for slot 2
        // with its VM position at 0000 FFFF while its page words, the restored stash's, already read 1780 19FF;
        // a test on the words alone left it there and the cartridge's Ayla was never drawn: 34 px of the end.)
        double vx = 0, vy = 0;
        int had = CtSceneLeadScriptPlaced(fm->f.vm, sv / 2, &vx, &vy)
                  && ((int)lround(vx * 16.0) & 0xFFFF) == wx && ((int)lround(vy * 16.0) & 0xFFFF) == wy;
        if (!had && sv / 2 < CtSceneActorCount(fm->f.vm))
          CtSceneSetActorPosF(fm->f.vm, sv / 2, (int16_t)wx / 16.0, (int16_t)wy / 16.0);
        fm->s7[0x1800 + sv] = (uint8_t)wx; fm->s7[0x1801 + sv] = (uint8_t)(wx >> 8);    // C0/1A7B-1A7F
        fm->s7[0x1880 + sv] = (uint8_t)wy; fm->s7[0x1881 + sv] = (uint8_t)(wy >> 8);    // C0/1A82-1A86
        fm->s7[0x0C00 + sv] = fm->s7[0x11D15 + x]; fm->s7[0x0C01 + sv] = fm->s7[0x11D16 + x];   // C0/1A89-1A8D
        if (getenv("CT_MENUSFX")) {                    // what the object holds now (the VM's own position)
          double ox = -1, oy = -1;
          CtSceneLeadScriptPlaced(fm->f.vm, sv / 2, &ox, &oy);
          printf("menureconcile: slot %d obj %d at %04X %04X (stash %04X %04X%s) prio %02X%02X\n", x / 2, sv / 2,
                 (int)(ox * 16.0) & 0xFFFF, (int)(oy * 16.0) & 0xFFFF, wx, wy, had ? "" : ", moved",
                 fm->s7[0x0C01 + sv], fm->s7[0x0C00 + sv]);
        }
      }
      // C0/1A99-1AA9, the changed party's tail (C0/1A1B returns before it when the party is the shadow's): the
      // follower ring's cursors come back from the open's stash, `LDA $7F1D1B / STA $AB`, `$7F1D1C -> $AC`,
      // `$7F1D1D -> $AD`. The respawns' follower arm (C0/4356 `STZ $AB/$AC/$AD`) had zeroed them, and C0/A27D
      // moves a follower by the gap between two of them.
      if (changed) { fm->s7[0x01AB] = fm->s7[0x11D1B]; fm->s7[0x01AC] = fm->s7[0x11D1C]; fm->s7[0x01AD] = fm->s7[0x11D1D]; }
      // Then C0/B192 (`197B` / `19F9` / the shop's `0D30`, each right before its C0/2824): every object's staging
      // counter $1B00,X := 0 (count $7F2000, 8-bit count and index) and `BRL C0/E935` (the arena owners $0BC0-0BC7
      // := 80). The sweep below (C0/B0E6) zeroes only an object it admits. menu2_shell_exit.md.
      { uint8_t a = fm->s7[0x12000], y = 0;
        do { fm->s7[0x1B00 + y] = 0; y = (uint8_t)(y + 2); } while (--a);
        memset(fm->s7 + 0x0BC0, 0x80, 8); }
      fm->px = mSave.px; fm->py = mSave.py; fm->pz = mSave.pz; fm->pfac = mSave.pfac;
      // C0/2824 -> C0/286C's first JSR, C0/28E1: the map came back from C0/A33B with every door closed, and the
      // list (C0/01A5 does not run C0/28AA) opens again each one opened before the menu. (The render's copy of
      // the map was never closed, since the reload does not rebuild it, so this is the WRAM.)
      fieldDoorListApply("reload", fm->frameNo);
      fieldChestPrebumpWram(CtWramSys(fieldWram()), CtWramGlb(fieldWram()), fm->scene, fm->f.C.cw, fm->f.C.ch);   // 0A50 -> A712
      // ...and C0/286C's next leg, `286F JSR C0/0A50`: the camera from the saved arrival tile (C0/74A6 -> C0/7506 /
      // C0/7553 on $0102/$0103, not the camera the menu found: a scripted scroll does not survive the menu), C0/74AC's
      // window over the scroll C0/A33B decoded above, and the tilemaps built for that camera (C0/0A73) -- the
      // location load's entry, the $1D page being as fresh as after one.
      CtSceneLoadCameraEntry(fm->f.vm, fm->s7[0x0102], fm->s7[0x0103]);
      fieldEntryTilemapFill(&fm->f, fm->scene);
      fieldPassObjSlots();                         // C0/2872 JSR C0/6F79
      CtSceneMenuReloadObjects(fm->f.vm);              // C0/2875-2881: 7155 / E935 / B204 / A7E9 / B0E6 (the list rebuilt)
      fieldPaletteText(CtWramSys(fieldWram()));    // C0/2887 JSR C0/70E9 (the reload's C0/01C9 was the rows)
    }
    if (fm->menuTest && fm->f.vm) {                            // resume-instant fidelity vs the press instant
      mtSnapshot(fm->f.vm, fm->px, fm->py, fm->pz, fm->pfac, &fm->mtPost);
      fm->mtResumeOk = (memcmp(&fm->mtPre, &fm->mtPost, sizeof fm->mtPre) == 0);
    }
    if (fm->inWorld) {
      // The overworld's return (C2/2556 -> C2/2E72 -> C2/03EF -> C2/2C93 -> C2/2566, menu_shell_timing.md 3.3),
      // NMI off: C2/2E72's MVNs (0x60F8 bytes at 46 master cycles), C2/2C93's rebuild (ct_lz_world_return_cost)
      // and the measured remainder CT_OW_RETURN_REST (derived like CT_OW_LOAD_REST); then C2/2566's fade-in
      // object.
      #define CT_OW_RETURN_REST 964078L
      long rl = 0, cyc = 0; const uint8_t* rimg = CtBattleRom(&rl);
      for (int k = 0; k < 6; k++) cyc += (long)kOwStash[k].len * 46;
      if (rimg) cyc += ct_lz_world_return_cost(rimg, (size_t)rl, fm->haveWorld ? fm->wd.world : 0, NULL);
      cyc += CT_OW_RETURN_REST;
      fm->menuReloadW = (int)((cyc + CT_LOAD_FRAME_CYCLES - 1) / CT_LOAD_FRAME_CYCLES);
      fm->menuReloadT = 0; fm->menuPhase = 5; fm->menuT = 0;
      if (getenv("CT_MENUSHELL")) printf("menushell: f%d RTL world, return %ld cycles = %d frame(s)\n",
                                         fm->frameNo, cyc, fm->menuReloadW);
    }
    else {
      // The field's reload (C0/01A5 .. C0/286C, menu_shell_timing.md section 10): one NMI-off stretch from C0/0B5D
      // to C0/0B28's vblank wait C0/0B38, priced over the state just restored (field_cost.c). W = floor(C / F)
      // black frames follow the RTL's, + 1 by ct_nmi_wait_frames. Not ported: a leg the walk does not cover falls
      // back to the location-load estimate and says so.
      long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);
      int loc = (fm->s7[0x100] | (fm->s7[0x101] << 8)) & 0x1FF;
      CtReloadCost rc; memset(&rc, 0, sizeof rc);
      long cyc = rimg ? ct_field_reload_cycles_slot1(rimg, rl, fm->s7, loc, (fm->menuShopOn || fm->menuNameOn || fm->menuSavePtOn)
                                                     ? CT_RELOAD_CALLER_C8 : CT_RELOAD_CALLER_X,
                                                     reloadS1, reloadS1Why, &rc) : -1;   // slot 1: the VM's run
      if (cyc > 0) fm->menuReloadW = costBiased("reload", fm->frameNo, ct_nmi_wait_frames(cyc), 1);   // C0/0B38's wait: + 1 only past the vblank's 37 lines
      else {
        long dma = 0, lc = rimg ? ct_lz_load_cost(rimg, (size_t)rl, loc, &dma, NULL) : 0;
        double lf = (double)(lc + 190L * 1364 + dma) / CT_LOAD_FRAME_CYCLES;
        fm->menuReloadW = (int)lf; if ((double)fm->menuReloadW < lf) fm->menuReloadW++;
      }
      fm->menuReloadT = 0; fm->menuPhase = 5; fm->menuT = 0;
      if (getenv("CT_MENUSHELL"))
        printf("menushell: f%d RTL loc %03X, reload %ld cycles (pre %ld, pass %ld, %d drawn) = %d frame(s)%s%s\n",
               fm->frameNo, loc, cyc, rc.pre, rc.pass, rc.objects, fm->menuReloadW,
               rc.why ? " -- NOT WALKED, the load estimate: " : "", rc.why ? rc.why : "");
    }
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
  }
  fm->menuBriPic = fm->menuBri;
  if (fm->menuPhase == 4) fm->s7[0x0D10] = (uint8_t)fm->menuBri;  // C2/83F5 / C2/83E5 (the RTL frame leaves it to C0/0905)
}

// main()'s frame loop, the block under `} else if (fm->menuPhase == 2 && fm->menuShellF <= fm->menuShellP)`: moved out unchanged (D8).
static void fieldMenuFrame(FieldMain* fm) {
  // The init chain's RAM in its own order (menu_shell_timing.md section 2.2): C2/940D's fill zeroes $0C00-1DFF on
  // C+1 (both callers put their block back at the RTL, menuStash) and the direct page (C2/9503), which nothing
  // puts back for the field; C2/8133 and C2/8139 -> C2/9875 at C+15; the shop's C2/D52B -> C2/DACA at S0.
  if (fm->menuShellF == fm->menuShellP) fm->menuFadeLive = 1;   // C2/83B2: the fade-in task, spawned at P
  if (fm->menuShellF == 1) { memset(fm->s7 + 0x0C00, 0, 0x1200); fm->menuSbTask = 0;   // (C2/82B6's FF kill: no task survives)
                         memset(fm->s7, 0, 0x00F0);              // C2/9503: the direct page (see above)
                         fm->menuWinDim = -1; }                  // (the fill's $2E00-FFFF: the CGRAM shadow too)
  if (fm->menuShellF == fm->menuShellS0 - 1) {
    fm->menuWinColour = fm->s7[0x2991] & 7;                  // C2/983F: $0D8C = $2991 & 7 / JMP C2/C511
    CtMenuRosterLists(fm->s7);                           // C2/8115 + C2/8130 JSR C2/816A (+ FF/F813's $85)
    CtMenuConfigUnpack(fm->s7); CtMenuConfigBuild(fm->s7);   // C2/8133 (+ the screen build's nav table, C2/C3B5)
    CtMenuOpenFlags(fm->s7, fm->glb);                        // C2/9875's head: $0D32 / $0D34 / $0D36
    CtMenuOpenSheets(fm->s7);                            // C2/8139 -> C2/9875: the bag cleanup + the seven sheets
    CtMenuItemOpenGate(fm->s7, fm->glb);                     // ... and C2/9969: the Shelter's bit on a save point only
  }
  // The ribbon's substate 0 (C2/9A10 JSR C2/9AAD, C2/9A13 JSR C2/9B54) at S0; the tab builder's tail at P.
  if (g_mbOn && fm->menuScreen == 0 && fm->menuShellF == fm->menuShellS0) { mbMarble(); mbTabStart(fm->s7, fm->menuOpt); }
  if (g_mbOn && fm->menuScreen == 0 && fm->menuShellF == fm->menuShellP) mbTabEnd(fm->s7, fm->menuOpt);
  if (fm->menuNameOn && fm->menuShellF == fm->menuShellS0 - 1) fm->s7[0x0071] = (uint8_t)fm->menuNameId;   // C2/806B LDA $0A01 / STA $71
  if (fm->menuExchOn && fm->menuShellF == fm->menuShellS0 - 1) fm->s7[0x0067] = 0x07;   // C2/807F, C2/808F[5] (C+15)
  if (fm->menuLoaderOn && fm->menuShellF == fm->menuShellS0) {                  // S0: C2/E613 -> C2/E7C3 (C2/E7CF: the cursor on
    CtMenuHost lh; fieldLoaderHost(&lh);                   //   $30:7FE0's slot, else New Game)
    fm->ldrCur = CtMenuLoaderDefaultRow(&lh);
    if (fm->selftest) printf("loader: screen $0E open, %d slot(s), cursor row %d\n",
                         CtMenuLoaderOccupancy(&lh, NULL), fm->ldrCur);
  }
  if (fm->menuNameOn && fm->menuShellF == fm->menuShellS0 && fm->menuName68 == 0) {   // S0: C2/E1ED, the router
    fm->s7[0x299F] |= fm->s7[0x0071];                          // 2E1ED LDA $299F / ORA $71 / STA $299F / BNE
    if (!fm->s7[0x299F]) {                                 // 2E1F7 JSR C2/E576: the selector (the ROM's MVNs, C2/ED31
      fm->s7[0x0D0E] = 1; fm->s7[0x0D0F] = 0;                  //   $FF:C429, C2/86DD -- the picture is src/atbsel.h's),
      fm->s7[0x0D13] = 5;                                  //   $0D0E = 1, $0D13 = 5; $54 is the fill's 0 (ACTIVE)
      fm->atbSelRow = 0; fm->atbTypeStep = 1 << 20;            //   and $0D77 too, so the first call types (C2/E5D3)
      fm->menuName68 = 2;                                  // 2E1FA LDA #02 / STA $68 / JMP C2/83B2
    }
  }
  if (fm->menuNameOn && fm->menuShellF == fm->menuShellP && (fm->menuName68 == 0 || fm->menuName68 == 3)) {
    // C2/E201 -> C2/E40E's RAM when the build returns: the record prefilled into $0F00 (C2/E47B-E49A), $0F06 = 0,
    // the grid cursor $0F08/09, the prompt's gate C2/E528 on $299F and C2/E534's $0D13 / $299F; then C2/E204 `INC
    // $68` and C2/83B2's fade-in spawn (P). naming_screen_sfx.md.
    memcpy(fm->nmCt, fm->s7 + 0x2C23 + fm->menuNameId * 6, 6);
    for (int i = 0; i < 5; i++) fm->nmBuf[i] = ctToAscii(fm->nmCt[i]);
    fm->nmBuf[5] = 0; fm->nmPos = 0; fm->nmRow = 0; fm->nmCol = 0;
    int prompt = !(fm->s7[0x299F] | fm->s7[0x29A0]);
    if (prompt) fm->s7[0x0D9A]--;
    fm->s7[0x0D13] = prompt ? 0x7F : 0x1D; fm->s7[0x299F] = fm->s7[0x0D13];
    fm->nmMsgShow = prompt;
    fm->menuName68++;
  }
  if (fm->menuScreen <= 6 && ((fm->menuShellF == fm->menuShellP && fm->menuOpt == 0) || (fm->menuShellF == fm->menuShellS0 && fm->menuOpt == 4)))
    fm->menuWinDim = fm->menuWinColour;                      // C2/A0E7: the Equip tab's C2/A0E2 / the Form tab's C2/CA27
  if (fm->menuShellF == fm->menuShellS0 && fm->menuShopOn) {              // S0: C2/D52B -> C2/DACA, the shop's own build
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    int shopNo = CtSceneShop(fm->f.vm) & 0x3F;
    { const char* fsn = getenv("CT_SHOPNO"); if (fsn) shopNo = (int)strtol(fsn, NULL, 16) & 0x3F; }   // test only
    CtMenuShopOpen(&menuShop, fm->s7, fm->glb, rom, rl, shopNo);
    fm->menuWinDim = fm->menuWinColour;                      // C2/DB46 JSR C2/A0E7
    fm->s7[0x0D75] = 7;                                  // C2/DC26 LDA #07 / STA $0D75 (the build's sprite budget)
    if (getenv("CT_SHOPTRACE")) printf("shop: f%d built shop %02X: %d item(s) at S0 (C2/DACA); substate 1 at P+1\n",
                                       fm->frameNo, menuShop.shopNo, menuShop.nList);
  }
  // Screen $07's substate 0 (C2/C7AC): `$0D36 = $0D37 = $71` (0: C0/19C7's X), C2/CB8B (the song task) and the
  // roster C2/CD2B, at S0. C2/CB8B: unless $7F01CF bit 6, the song playing ($02AE, or $29AE when $0D32) goes to
  // $0F0E and, if it is not $3E already, $0F0F = 1 and a task (C2/CBBF: `$2141` = 0, then C2/CBEB `14 3E 80 80`,
  // C2/CBF7 `81 01 FF FF`, then `$2143 & 0F` != 0, C2/8216) whose JSLs and wait are the frames C2/C649 waits for.
  if (fm->menuShellF == fm->menuShellS0 && fm->menuExchOn) {
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    fm->s7[0x0071] = 0; fm->s7[0x0D36] = fm->s7[0x0071]; fm->s7[0x0D37] = fm->s7[0x0071];   // C2/C7AC-C7B3
    CtMenuExchRoster(fm->s7, fm->glb);                         // C2/CD2B
    CtMenuExchGraph(fm->s7, rom, rl);                      // the setup list's $FF:B77A -> $9380
    CtMenuExchPrompt(fm->s7, rom, rl);                     // C2/C9E5's C2/F905 + C2/FBB4: the prompt's text (at S0)
    fm->menuWinDim = fm->menuWinColour;
    fm->menuExchSong = 0; fm->s7[0x0F0F] = 0;                  // C2/CB8B STZ $0F0F
    if (!(fm->glb[0x01CF] & 0x40)) {                       // C2/CB8E-CB94
      uint8_t cur = fm->s7[0x0D32] ? fm->s7[0x29AE] : fm->s7[0x02AE];   // C2/CB96-CBA1
      fm->s7[0x0F0E] = cur; fm->menuExchOld = cur;
      if (cur != 0x3E) {                               // C2/CBA4-CBA8: C2/CBBF's task, posted below
        fm->s7[0x0F0F] = 1; fm->menuExchSong = 3;
        // C2/CBAB `LDX #0108 / STX $02 / JSR C2/CBF7`: `81 08 01 01`, the room's song down, posted here -- before the
        // task C2/CBBF is spawned (C2/CBB5) and long before its `14 3E` (leg 75: both on f976, the 81 first)
        fm->s7[0x1E00] = 0x81; fm->s7[0x1E01] = 0x08; fm->s7[0x1E02] = 0x01; fm->s7[0x1E03] = 0x01;   // C2/CBF7-CC06
        fieldSoundFlush(fm->s7);                           // C2/CC09 JSL C7/0004
      }
    }
    if (getenv("CT_SHOPTRACE")) printf("exchange: f%d S0, roster %02X%02X%02X%02X%02X%02X%02X%02X%02X free %d reserve %d, P = S0 + %d\n",
                                       fm->frameNo, fm->s7[0x0F02], fm->s7[0x0F03], fm->s7[0x0F04], fm->s7[0x0F05], fm->s7[0x0F06], fm->s7[0x0F07],
                                       fm->s7[0x0F08], fm->s7[0x0F09], fm->s7[0x0F0A], fm->s7[0x0F0B], fm->s7[0x0F0C], fm->menuShellP - fm->menuShellS0);
  }
  // C2/CBBF, the song task: `LDA $2141 / BEQ` (a yield a frame while the driver is busy), C2/CBEB `14 3E 80 80`, C2/CBF7
  // `81 01 FF FF`, C2/CBE0 the `$2143 & 0F` spin, C2/8216. Its JSLs and its spin are the frames before C2/C649 (P).
  if (fm->menuExchOn && fm->menuExchSong == 3 && fm->menuShellF >= fm->menuShellS0) {
    static int ls = -1; if (ls < 0) ls = getenv("CT_AUDIO_LOCKSTEP") ? 1 : 0;
    const int priced = (ls || g_sndPaced || g_ruleAudio) && !hostSoundInstant() && g_fieldAudio;
    uint8_t po[4] = { 0, 0, 0, 0 };
    if (priced) CtAudioPorts(g_fieldAudio, NULL, po);
    if (po[1]) { if (fm->menuShellP < fm->menuShellF + 3) fm->menuShellP = fm->menuShellF + 3; }   // C2/CBC5 BEQ not taken: C2/CBC7
                                                                                 //   JSR C2/821E, a frame
    else {
      int fr = 0, fw = 0;
      // The background the two JSLs meet is the menu's, not the field's: the menu NMI C2/8420 writes $420C = $0D13
      // & 7F only on a frame the main thread finished ($0D01 >= 0, C2/843C-8446), so the upload runs with the HDMA
      // the last full NMI left. Not derived: the cost of a menu's own channels ($0D13 != 0). field_load_cost.md.
      const int menuHdmaOff = g_ruleAudio && g_fieldAudio && !(fm->s7[0x0D13] & 0x7F);
      if (menuHdmaOff) CtAudioSetRuleHdma(g_fieldAudio, fm->s7, 1, 0, 0, -1);
      fm->s7[0x1E00] = 0x14; fm->s7[0x1E01] = 0x3E; fm->s7[0x1E02] = 0x80; fm->s7[0x1E03] = 0x80;   // C2/CBCC-CBF0
      fieldSoundFlush(fm->s7);                             // C2/CBF3 JSL C7/0004
      if (g_fieldAudio) { int f1 = 0; CtAudioLastPostRaster(g_fieldAudio, &f1, NULL, NULL); fr += f1; }
      fm->s7[0x1E00] = 0x81; fm->s7[0x1E01] = 0x01; fm->s7[0x1E02] = 0xFF; fm->s7[0x1E03] = 0xFF;   // C2/CBF7-CC06 ($02 = 01, $03 = FF)
      fieldSoundFlush(fm->s7);                             // C2/CC09 JSL C7/0004
      if (g_fieldAudio) { int f2 = 0; CtAudioLastPostRaster(g_fieldAudio, &f2, NULL, NULL); fr += f2;
                          if (priced) CtAudioWaitReplyNibble(g_fieldAudio, &fw); }   // C2/CBE0-CBE6
      if (menuHdmaOff) CtAudioSetRuleHdma(g_fieldAudio, NULL, 0, 0, 0, -1);
      // The JSLs hold the CPU, so substate 0's two scans come after them (P = the posts' end + 2). (A post a busy
      // driver delayed past S0 + 2 would find C2/C649 already run and hold only the fade-in, C2/C7CB's wait on
      // $00C0: not measured, taken as P.)
      { int pe = fm->menuShellF + 2 + (priced ? fr + fw : 0);
        fm->menuShellP = pe > fm->menuShellS0 + 2 ? pe : fm->menuShellS0 + 2; }
      fm->menuExchSong = 1;
      g_mnSfxPosts += 2; g_mnSfxEvents += 2; g_mnSfxSeen = 1;
      if (getenv("CT_MENUSFX")) printf("menusfx-menu: f%d exchange song 14 3E, 81 01 FF (C2/CBBF) -- %d + %d frame(s)\n",
                                       fm->frameNo, fr, fw);
    }
  }
  if (fm->menuShellF == fm->menuShellP && fm->menuExchOn) {         // C2/C7BC-C7C0 LDX #00 / JSR C2/C649, then the build
    CtMenuExchEntry(fm->s7);
    fm->menuExch68 = 1;                                    // C2/C65A INC $68 (the task's own $68: C2/81FF / C2/8211
                                                       //   swap it per scheduler slot, so the byte is not the screen's)
    CtMenuExchValidate(fm->s7);                            // C2/CAF3's C2/C805: $0F0D, $7F, $56 for the entry cell
    fm->s7[0x9689] = 0x17;                                 // C2/C7D5
    { long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
      CtMenuExchWaveInit(fm->s7, rom, rl);                 // C2/CE86 (FF/F677) and C2/CE9D: BG3's wave
      if (!fm->inWorld) fieldRingMenuExchChars(fm->s7, rom && rl >= 0x3FF7D8);   // C2/CE8A's CE96
      CtMenuExchWaveTick(fm->s7, rom, rl);                 // C2/CECE's first FF/F716 (at P)
      CtMenuExchFigure(1);                             // block 7's tiles uploaded ($8240, 7E:9693)
      fm->menuExchWaveP = fm->frameNo; }
    fm->s7[0x0D75] = 2;                                    // C2/CA39 ($0D75 = 02 by C2:CA3C at P)
    // The build's C2/CB74 JSR C2/C805 -> C2/C973 asks the cursor's member to walk, and C2/F643's task plays the
    // request in this same frame's scan (P, not P + 1). menu2_form_screen.md.
    { CtMenuHost sh; memset(&sh, 0, sizeof sh); sh.mem = fm->s7;
      for (int c = 0; c < 7; c++) { sh.spriteAnim[c] = mnSprAnim[c]; sh.spriteAnimLen[c] = mnSprAnimLen[c]; }
      CtMenuSprReset(&sh); fm->menuSprBuiltAtP = 1;
      CtMenuSprFormAnims(&sh, fm->s7[0x0F0D] < 9 ? fm->s7[0x0F0D] : -1, fm->s7[0x0F00] < 9 ? fm->s7[0x0F00] : -1);
      CtMenuSprTick(&sh); }
  }
  // P: C2/8A98's task steps now, after the build above: C2/D52B spawns it at the end of C2/DACA, so on the frame
  // the build runs (P = S0 under the rule) its first step follows the build's $0DA0 = $0DA3 = 0.
  if (fm->menuShellF == fm->menuShellP && fm->menuShopOn) CtMenuShopSpawnFrame(&menuShop);
  // The shell before the screen reads input: C..C+15 the init chain (force blank), S0..P substate 0 and the
  // builder's yields / C2/DACA. The picture is black ($0D10 = 0, zeroed by C2/940D's WRAM fill) and a press
  // edge that lands here is gone by the time the handler first runs (menu_shell_timing.md sec. 2.5).
  memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
  if (fm->menuShellF >= fm->menuShellS0) fieldMenuSfxTick(fm->s7);         // the mode-3 NMI's throttle drain, from S0 on
}

// main()'s frame loop, the block under `if (fm->decSt == 2)`: moved out unchanged (D8).
static void fieldDecisionFrame(FieldMain* fm) {
  // The cursor is live ($0162 == 2): CtSceneDecisionInput below takes this press as the confirm
  // (C0/1AF9 `LDA #03 / STA $62`) and state 7 closes on it (C0/20A0 -> 2058 -> 2081). Nothing else may
  // act on it: state 7 never reaches the $0134 reader at 20A5, and C0/1927 returns before the probes.
}

// main()'s frame loop, the block under `if (fm->walkPipe)`: moved out unchanged (D8).
static void fieldWalkPipeFrame(FieldMain* fm) {
  // The harness's key for this frame, as one `H<mask>` token's frame: `first` is the token's first frame (the key
  // changed), which raises the edges a token start raises. Asked once per frame number; a frame number seen again
  // keeps its key and its `first`, as a token's frame does.
  static int wpLast = -1; static unsigned wpHm = 0; static int wpFirst = 0;
  if (fm->frameNo != wpLast) {
    char buf[64] = { 0 }; unsigned hm = 0; int fi = 0;
    printf("wk %d\n", fm->frameNo); fflush(stdout);
    // `P <addr> <hex bytes>` lines first: the harness writes the field's WRAM (a flat $7E/$7F address) before the key.
    // `S <path>`: the debug snapshot F5 writes (the scene + `<path>.apu`, the SPC), for `--loadstate`.
    while (fgets(buf, sizeof buf, stdin) && (buf[0] == 'P' || buf[0] == 'S')) {
      if (buf[0] == 'S') {
        char sp[48] = { 0 }; double plr[4] = { fm->px, fm->py, (double)fm->pz, (double)fm->pfac };
        if (sscanf(buf + 1, "%47s", sp) == 1 && fm->f.vm) {
          int ok = fieldStateSave(fm->f.vm, sp, plr);
          if (ok && g_fieldAudio) { char na[64]; snprintf(na, sizeof na, "%s.apu", sp); CtAudioSaveState(g_fieldAudio, na); }
          fprintf(stderr, "[walkpipe] f%d snapshot %s: %s\n", fm->frameNo, sp, ok ? "ok" : "FAIL");
        }
        buf[0] = 0; continue;
      }
      unsigned a = 0; char hx[48] = { 0 };
      if (sscanf(buf + 1, "%x %47s", &a, hx) == 2 && fm->f.vm) {
        uint8_t* w7 = CtWramSys(fieldWram());
        for (int k = 0; hx[2 * k] && hx[2 * k + 1] && a + (unsigned)k < 0x20000; k++) {
          unsigned v = 0; sscanf(hx + 2 * k, "%2x", &v); w7[a + (unsigned)k] = (uint8_t)v;
        }
      }
      buf[0] = 0;
    }
    if (buf[0] == 'E') { if (g_wsEndAt < 0) g_wsEndAt = fm->frameNo; }   // `E`: the keys are spent (CT_DUMPWRAM_AT=end)
    else if (buf[0]) sscanf(buf, "%x %d", &hm, &fi);
    wpLast = fm->frameNo; wpHm = hm; wpFirst = fi;
  }
  unsigned hm = wpHm; int first = wpFirst;
  if (hm) {
    fm->wsMask = (uint16_t)hm;
    if (hm & 0x080) fm->wsDx = 1; else if (hm & 0x040) fm->wsDx = -1;
    if (hm & 0x020) fm->wsDy = 1; else if (hm & 0x010) fm->wsDy = -1;
    if (first) { if (hm & 0x010) fm->upPressed = 1;   if (hm & 0x020) fm->downPressed = 1;
                 if (hm & 0x040) fm->leftPressed = 1; if (hm & 0x080) fm->rightPressed = 1; }
    if (hm & 0x100) { fm->wsAHeld = 1; if (first) fm->talkPressed = 1; }
    if (first && (hm & 0x001)) fm->wsB = 1;
    if (first && (hm & 0x008)) fm->wsStart = 1;
    if (first && (hm & 0x200)) fm->wsMenu = 1;
  }
}

// main()'s frame loop, the block under `} else if (fm->battlePhase && fm->f.sd)`: moved out unchanged (D8).
static void fieldBattleNmiFrame(FieldMain* fm) {
  // The battle's frames: the arena is the field's BG drawn with the CGRAM the battle's NMI uploaded (CD/08B4 JSL
  // C1/0009 -> CF/E3C0, the whole live page: liveHost.fxCgram), the colours its sprites are drawn with. Every record
  // FD/E39C runs writes the page word by word (src/objslot.c), so a fade over CGRAM $10-$1F (CD/0E61's `50 10 10`
  // after the Frog Squash / the Ice Sword) lights only those colours from black, as on the cartridge.
  fm->bgDirty |= CtFieldSceneSetCgram(fm->f.sd, fm->liveHost.fxCgram);
  // ...and the characters and the tilemap a program's background swap ships (D1/ECF3, battle_effects.c battleBgSwapFrame).
  { int vw, bn; const uint8_t* bb;
    while (CtBattleBgDmaTake(&vw, &bb, &bn)) {
      for (int i = 0; i < bn / 2; i++) {
        int a = (vw + i) & 0x7FFF;
        g_fieldVram[a] = (uint16_t)(bb[2 * i] | (bb[2 * i + 1] << 8));
        if (a >= 0x6000 && a < 0x7800) g_ringKnown[a - 0x6000] = 1;
      }
      fieldLowKnown(vw, bn / 2, 1);
      if (vw >= 0x6000) fm->bgDirty = 1; else fm->bgDirty |= CtFieldSceneTileDma(fm->f.sd, vw, bb, bn);
    } }
  // ...with the field's tiles still animating: the battle's IRQ D1/FE97 runs FD/E022 on an odd $7C
  // (fieldBattleIrqTiles). Except on the module's tick 1 under the infinitely fast CPU: that frame is still the field's
  // (C0/1895-18A4; battle.c battleNmiTail), and C0:18A4's $0153 flip lands before line 211, so the field's IRQ steps
  // the tiles (C0/ECDB `LDA $0153 / AND #01 / BNE` -> C0/ED08 JSL FD/FFFD).
  if (!dbg.noAnim) {
    { static int tr = -1; if (tr < 0) tr = getenv("CT_TILEANIMTRACE") ? 1 : 0;
      if (tr && fm->liveHost.frames <= 3) printf("tileanim battle f%d tick %d $0153=%02X $7C=%02X ifast=%d\n", fm->frameNo, fm->liveHost.frames,
                                             CtSceneMem7E(fm->f.vm)[0x0153], CtSceneMem7E(fm->f.vm)[0x007C], fieldRuleIfast()); }
    // ...and the frame the fight is called in (the module's tick 0: op D8 ran in this frame's VM pass) is the field's
    // whole: its C0/00C7 flip, its NMI and its IRQ. The step's tiles are DMA'd on line 211 and are on the screen in the
    // next frame (battle_picture_lags.md): the DMAs of the frame before reach the scene now, this frame's are held
    // (fieldTileDmaHoldCb).
    fm->bgDirty |= fieldTileDmaFlush(fm->f.sd);
    g_bTileHold = 1;
    if (fm->liveHost.frames == 0 || (fieldRuleIfast() && fm->liveHost.frames == 1))
      fieldIrqTiles(fm->f.sd, CtSceneMem7E(fm->f.vm), fm->frameNo);
    else fieldBattleIrqTiles(fm->f.sd, CtSceneMem7E(fm->f.vm), fm->frameNo);
    g_bTileHold = 0;
  }
  // ...and with the battle's colour math, not the map header's: CGWSEL/CGADSUB from the shadow block the battle's NMI
  // ships ($BE95, D1/E7BB: HDMA channel 3), TM/TS from channel 4 ($BE8D, D1/E7AF's commit of $BE89) and BG3's tilemap
  // from channel 0 ($BC85) -- only once that NMI has shipped them. BG3 on an effect's tilemap ($7C00 on:
  // battleFxBg3PixelP's window) is the compositor's, so the bake leaves it out. battle_actionfx.md.
  if (fm->liveHost.frames > 0) { const uint8_t* bm = CtSceneMem7E(fm->f.vm);
    int fxBg3 = ((bm[0xBC87] & 0xFC) << 8) >= 0x7C00;
    int tm = bm[0xBE8D] & (fxBg3 ? 0x13 : 0x17), ts = bm[0xBE8E] & (fxBg3 ? 0x13 : 0x17);   // (OBJ, bit 4: CtFieldSceneMainScreen)
    fm->bgDirty |= CtFieldSceneSetScreen(fm->f.sd, 1, bm[0xBE95], bm[0xBE96], tm, ts); }
}

// main()'s frame loop, the block under `if (fm->fieldNmi)`: moved out unchanged (D8).
static void fieldNmiFrame(FieldMain* fm) {
  uint8_t* bw = CtSceneMem7E(fm->f.vm);
  // (on a frame whose main thread flipped $0153 after line 211 -- the return chain's heavy segments -- the IRQ read the
  //  value before the flip: fieldIrqPreFlip, set at the battle's ack)
  if (fm->fieldIrqPreFlip) bw[0x0153] ^= 0x01;
  // The line-211 IRQ is the NMI's to arm (C0/EA70, on every field NMI) and a location load runs with both off
  // (C0/00F4): none fires on a frame of the load, the commit's included, nor on the first frame after it, whose vblank
  // has armed none yet. field_bg_anim.md.
  const int irqLoad = (fm->fade == 3) || fm->fieldIrqCommit;
  { static int tr = -1; if (tr < 0) tr = getenv("CT_TILEANIMTRACE") ? 1 : 0;
    if (tr && (irqLoad || fm->fieldIrqLoadWas))
      printf("tileanim irq off f%d (load %d, the frame before %d) $0153=%02X\n", fm->frameNo, irqLoad, fm->fieldIrqLoadWas, bw[0x0153]);
    if (tr && getenv("CT_TILEANIMTRACE")[0] == '2')
      printf("tileanim irq f%d fade %d bri %d pend %d $0100=%02X%02X $0112=%02X%02X $0117=%02X $010F=%02X $0153=%02X\n", fm->frameNo, fm->fade,
             (int)fm->fadeBri, fm->pendKind, bw[0x0101], bw[0x0100], bw[0x0113], bw[0x0112], bw[0x0117], bw[0x010F], bw[0x0153]); }
  // (Not while a $C3 program or the warp owns the machine: the field's C0/ECCC never runs there. C0/260E's waits before
  // entry 5's JML are the field's frames. The jump's own frame (ffPro 2: C0/3FD3's C0/0B4E and the JML land before line
  // 211) and a stage's reboot frame (`JML $C0:0000` -> C0/005D's C0/0B4E) have none either. field_bg_anim.md.)
  const int irqStage = (fm->seqOpen > 0 && fm->e5TickFrame != fm->frameNo) || fm->gwPhase == 3 || fm->ffPro == 2 || fm->stageExit;
  if (!dbg.noAnim && !irqLoad && !fm->fieldIrqLoadWas && !irqStage)
    fm->bgDirty |= fieldIrqTiles(fm->f.sd, bw, fm->frameNo);                  // C0/ECDB-ED08: the IRQ's `LDA $0153 / AND #01 / BNE`
  else if (dbg.noAnim && !irqLoad && !fm->fieldIrqLoadWas && !(bw[0x010F] & 0x80) && !(bw[0x0153] & 0x01))
    fm->bgDirty |= fieldIrqMapJobs(fm->f.sd, bw);                         // (CT_NOANIM stills the tiles, not the doors)
  if (fm->fieldIrqPreFlip) bw[0x0153] ^= 0x01;
  fm->bgDirty |= CtFieldSceneSetCgram(fm->f.sd, g_fieldCgram);
  fm->bgDirty |= fieldTileDmaFlush(fm->f.sd);                           // (a fight's last step, if the fight ended on it)
}

// main()'s frame loop, the block under `if (fm->battlePhase)`: moved out unchanged (D8).
static void fieldBattleFrame(FieldMain* fm) {
  // A battle frame: the field is frozen above, the compose still runs below. Advance the live host one module frame;
  // battleEndReq = F8 (C1/8357, controller 2's debug instant-end). A is the command edge; a route's raw pad (the
  // walkscript's `H` token) reaches the fight too, the letter tokens stay field-only.
  const uint16_t bkp = (uint16_t)(fieldKeyPad() | fm->wsMask);
  int aHeld = (bkp & PAD_A) ? 1 : 0;
  int uHeld = (bkp & PAD_UP) ? 1 : 0, dHeld = (bkp & PAD_DOWN) ? 1 : 0;
  int lHeld = (bkp & PAD_LEFT) ? 1 : 0, rHeld = (bkp & PAD_RIGHT) ? 1 : 0;   // T3.1 target nav
  int bHeld = (bkp & PAD_B) ? 1 : 0;   // B (target-select cancel)
  // L and R held: the run-away counter (battle.c battleFleeCounterFrame, CF/E70B `LDA $4218 / AND #30 /
  // CMP #30`). Interactive: the pad's L and R (fieldKeyPad: D and C) held together. The
  // headless hook is CT_HOLDBTN (L = 0x20, R = 0x10 in the $00F2 layout), read inside the tick.
  int lrHeld = ((bkp & (PAD_L | PAD_R)) == (PAD_L | PAD_R)) ? 1 : 0;
  // A/Up/Down are read as level state (GetKeyboardState), so SDL key-repeat cannot inject extra edges;
  // the rising-edge detect below is the only edge source. The A that triggered the battle can still be
  // down as combat opens, so the command edge waits until A has been released once since entry (else
  // the held confirm would pick the first command at once). The ROM's $00F6 also fires on a fresh press.
  if (!aHeld) fm->battleAReleased = 1;
  int aEdge = aHeld && !fm->prevBattleA && fm->battleAReleased; fm->prevBattleA = aHeld;   // A command edge (gated)
  int uEdge = uHeld && !fm->prevBattleU; fm->prevBattleU = uHeld;   // Up/Down menu-nav edges (sec. B); the field input
  int dEdge = dHeld && !fm->prevBattleD; fm->prevBattleD = dHeld;   //   pipeline is frozen in battle (no double-use).
  int lEdge = lHeld && !fm->prevBattleL; fm->prevBattleL = lHeld;   // Left/Right target-select nav edges (T3.1;
  int rEdge = rHeld && !fm->prevBattleR; fm->prevBattleR = rHeld;   //   battle.c consumes these only in target-select)
  int bEdge = bHeld && !fm->prevBattleB; fm->prevBattleB = bHeld;   // B edge -> target-select cancel (P5.1)
  int binp = (aEdge ? CT_BIN_A : 0) | (bEdge ? CT_BIN_B : 0) | (uEdge ? CT_BIN_UP : 0) | (dEdge ? CT_BIN_DOWN : 0)
           | (uHeld ? CT_BIN_UPH : 0) | (dHeld ? CT_BIN_DNH : 0)
           | (lEdge ? CT_BIN_LEFT : 0) | (rEdge ? CT_BIN_RIGHT : 0)
           // A held (level, not gated by battleAReleased): the victory results dwell reads the ROM's
           // held copy $00F8 bit 7 (CD/01F2 `LDA $F8 / BPL`), not the $00F6 edge. It is the one battle
           // input taken from the level state; every command still comes off aEdge.
           | (aHeld ? CT_BIN_AH : 0)
           | (lrHeld ? CT_BIN_LRH : 0);                  // L+R level: the run-away counter's only input
  { static int wsLead = -1; if (wsLead < 0) { const char* e = getenv("CT_WS_BATTLE_LEAD"); wsLead = (e && *e == '1'); }
    fm->liveHost.joyAutoRead = (wsLead && fm->walkScript) ? g_padNow : g_padAutoRead; }   // CF/E6E0 reads $4218/$4219 itself
  // CD/0900 in the battle's NMI, which runs before this frame's main loop: `LDA $CD02 / BEQ ->0922` -- with $CD02
  // set, `LDA $CD:3FFF` (a ROM zero) `BEQ ->0912 / LDA $BB00 / LSR A`; else `LDA $BB00` -- `STA $2100`.
  { const uint8_t* bm = CtSceneMem7E(fm->f.vm);
    fm->battleInidisp = bm[0xCD02] ? (uint8_t)(bm[0xBB00] >> 1) : bm[0xBB00]; }
  // The strip's image the NMI at this frame's head uploads is the one the last frame left (CF/E334-E3C0).
  if (fm->liveHost.frames <= 1) g_bStripOn = 0;          // (a new fight: nothing of it uploaded yet)
  if (CtBattleNmiUploads(&fm->liveHost)) { memcpy(g_bStripShown, fm->liveHost.stripVram, sizeof g_bStripShown); g_bStripOn = 1; }
  if (fm->battleTailLeft > 0) {
    // The exit tail. CD/043E `JSL C0/000B` (C0/1BE6's chain, posted on the frame the module ended, below) and
    // CD/0444 run inside the battle: its main loop sits in the SPC handshake while its NMI keeps coming, C0/2C41
    // drifting the field's layers on the stash, and C0/18B9's ack and C0/0283's restore come after the last of it.
    CtBattleTailFrame(&fm->liveHost, fm->battleTailLeft > 1);   // C7's uploads (DB = 0); the last, CD/0444's CD/044A wait (DB = $7E)
    if (--fm->battleTailLeft == 0) {
      fieldBattleFinish(fm->f.vm, &fm->liveHost, &fm->gameOver);   // ack + C0/0283 dispatch AT THIS SITE (same frame),
      fm->battlePhase = 0;                                 //   so the parked op-0xD8 sees $0118 next tick
      { const uint8_t* lw = CtSceneMem7E(fm->f.vm); int lo = fm->pObj * 2;   // the lead's words C0/08A1 just stored
        if (lw && fm->pObj >= 0) { fm->px = (lw[0x1800 + lo] | (lw[0x1801 + lo] << 8)) / 16.0;
                               fm->py = (lw[0x1880 + lo] | (lw[0x1881 + lo] << 8)) / 16.0; } }
      { const uint8_t* bs = CtSceneMem7E(fm->f.vm);        // C0/08CB handed the lead the fight's last pose ($0F01,Y)
        if (bs) { fm->pLeadShown = bs[0x0F01 + (bs[0x0197] & 0x7E)]; fm->pLeadHold = 1; fm->pLeadHoldAf = -1; fm->pPlay.delay = 0; } }   //   and C0/08FA STZ $1601,Y
      // C0/0304-038C: under the rule its legs run on the chain's waits (the hold below, battleReturnWait 1..4);
      // the ack's frame takes C0/A33B. The old clock runs the tail at once.
      fieldBattleResume(fm->f.vm, &fm->liveHost, fieldRuleNmiOnHold() ? 0 : -1);
      // ...and the reload is not free (sequence_table.md 11.10): C0/18C1 -> C0/0283 -> C0/0304 (C0/A33B, C0/09DD,
      // C0/0A14, C0/56D4, C0/0330, C0/A712 and three C0/00EB). The work is priced on the load's clock
      // (ct_lz_return_cost) plus four counted frames. Not ported on this (non-rule) path: the camera steps of the
      // C0/00EB ticks inside it.
      { long rl = 0; const uint8_t* rimg = CtBattleRom(&rl); uint8_t* bs = CtSceneMem7E(fm->f.vm);
        int loc = bs ? (bs[0x0100] | (bs[0x0101] << 8)) : -1;
        long cyc = (rimg && loc >= 0) ? ct_lz_return_cost(rimg, (size_t)rl, loc) : 0;
        int work = (int)((cyc + CT_LOAD_FRAME_CYCLES - 1) / CT_LOAD_FRAME_CYCLES);
        fm->battleReturnHold = work + 4;
        // Under the rule (NMI-on work never costs frames; docs/DECISIONS.md) what is left of the return is the
        // chain's own waits: C0/0304 calls C0/00EB four times (C0/0319, C0/0327, C0/0340 and the gate's C0/0365 /
        // C0/038C) and C0/18C1's tail a fifth (C0/18CA). The ack's frame carries the first and the VM stands still
        // four frames. C0/0283's other arms (C0/0298, C0/02CD) do not reach C0/0304 and keep the count above.
        // battle_end.md.
        int ruleReturn = fieldRuleNmiOnHold() &&
                         (fm->liveHost.glb[0x1EC] == 1 ? (bs && (bs[0x2A1F] & 0x20)) : fm->liveHost.glb[0x1EC] != 2);
        // ...and the field's IRQ (C0/ECCC at line 211: FD/E022's tile step when $0153 bit 0 is set) lands before a
        // wait's C0/00DE flip in the three segments that carry the reload's heavy work and after it in the gate's and
        // C0/18CA's (fieldIrqPreFlip); under the infinitely fast CPU every flip lands before line 211. The ack
        // frame's C0/00EB ends in `BRL C0/EC60`, so it counts the idle counter $0158 too. battle_end.md.
        if (ruleReturn) { fm->battleReturnHold = 5 - 1; fm->battleReturnWait = 0; fm->fieldIrqPreFlip = !fieldRuleIfast();
                          if (fm->f.vm) { CtSceneReturnWaitFrame(fm->f.vm); fieldWaitEC60(CtSceneMem7E(fm->f.vm)); } }
        // ...and a defeat owes none of it: C0/0289's dispatch sends `$7F01EC = 1` with `$2A1F` bit 5 clear straight to
        // C0/02A0 (no C0/0304 reload), whose first pass is C0/00EB on the next frame (the gameOver branch below).
        if (fm->gameOver) fm->battleReturnHold = 0;
        if ((fm->selftest || getenv("CT_LOADCOST") || getenv("CT_BATTLE_TRACE")) && ruleReturn)
          printf("battle-return: loc %03X -- acked at f%d after %ld of C0/1BE6's upload + 1 in the battle's tail; C0/0304's reload held, its five C0/00EB waits = the ack's frame + %d frame(s) held\n",
                 loc, fm->frameNo, g_battleSndFrames, fm->battleReturnHold);
        else if (fm->selftest || getenv("CT_LOADCOST") || getenv("CT_BATTLE_TRACE"))
          printf("battle-return: loc %03X -- acked at f%d after %ld of C0/1BE6's upload + 1 in the battle's tail; %ld cycles of C0/0304's reload = %d frame(s) + 4 counted = %d frame(s) held\n",
                 loc, fm->frameNo, g_battleSndFrames, cyc, work, fm->battleReturnHold); }
      if (!fm->battleResolved) fm->battleResolveFrame = fm->frameNo;
      fm->battleResolved = 1;                              // post-victory return probe marker (STEP 6 check)
    }
  } else if (fm->battleExitPoll ? (CtBattleTailFrame(&fm->liveHost, 0), CtBattleExitPoll(&fm->liveHost))   // CD/042B-0438 (DB = $7E)
                            : (CtBattleTick(&fm->liveHost, fm->battleEndReq, binp) && (fm->battleExitPoll = 1) && 0)) {
    // The module's last frame (CD/0418-0428) hands over to CD/044A's waits: from the next frame D1/F4C0 is the NMI
    // (CtBattleTailFrame) and the poll runs after it; on the frame it lets go, CD/043E `JSL C0/000B` -- the chain.
    fm->battleExitPoll = 0;
    g_battleSndFrames = 0;
    // The driver mode back to field, C0/1BE6's three arms (C0/1BF2): `$7F01EC` == 1 with `$2A1F` bit 5 clear ->
    // C0/1C90; else `$2A1F` bit 6 -> only `70 00` (C0/1C7F, the attract's demo battle); otherwise the restore chain
    // C0/1C11 (`81 00 00 FF` ... `81 40 FF FF`). audio_driver_mode.md.
    { uint8_t* bs = CtSceneMem7E(fm->f.vm);
      // The tail's HDMA: D1/F4C0 clears HDMA (`STA $00420C`) and, after C0/0005, writes `$0128` with an absolute `STA
      // $420C` through the interrupted code's bank -- WRAM $7E:420C while the exit poll runs (DB = $7E), the register
      // while the CPU is inside C7 (DB = 0); the fight's V-IRQ D1/FE97 turns the channels off at line 211.
      // battle_ai_interp.md sec. 25.3.
      if (g_ruleAudio) CtAudioSetRuleHdma(fm->audio, bs, 1, 0, 1, FIGHT_IRQ_LINE);
      int arm1C90 = bs[0x101EC] == 0x01 && !(bs[0x2A1F] & 0x20);                // C0/1BF2-1C06
      if (arm1C90) {
        bs[0x1E10] = 0x00;                                                        // C0/1C92
        bs[0x1E01] = 0x00; bs[0x1E02] = 0x00; bs[0x1E03] = 0xFF; bs[0x1E00] = 0x81; // C0/1C95-1CA6
        fieldBattleSndPost(fm->audio, bs, "C0/1CA9", 0);                                     // C0/1CA9
        bs[0x1E01] = 0x26; bs[0x1E00] = 0x14;                                     // C0/1CAD-1CB4
        fieldBattleSndPost(fm->audio, bs, "C0/1CB7", 0);
        bs[0x1E01] = 0x80; bs[0x1E02] = 0xFF; bs[0x1E03] = 0xFF; bs[0x1E00] = 0x81; // C0/1CBB-1CCC
        fieldBattleSndPost(fm->audio, bs, "C0/1CCF", 0);
        bs[0x1E01] = 0x00; bs[0x1E02] = 0xFF; bs[0x1E00] = 0x82;                  // C0/1CD3-1CDF
        fieldBattleSndPost(fm->audio, bs, "C0/1CE2", 0);
        bs[0x1E01] = 0x00; bs[0x1E02] = 0xFF; bs[0x1E00] = 0x83;                  // C0/1CE6-1CF2
        fieldBattleSndPost(fm->audio, bs, "C0/1CF5", 0);
      } else if (bs[0x2A1F] & 0x40) {                                             // C0/1C09-1C0F
        bs[0x1E01] = 0x00; bs[0x1E00] = 0x70;                                     // C0/1C7F-1C86
        fieldBattleSndPost(fm->audio, bs, "C0/1C89", 0);                                     // C0/1C89
      } else {
      bs[0x1E10] = 0x00;                                                          // C0/1C11
      bs[0x1E01] = 0x00; bs[0x1E02] = 0x00; bs[0x1E03] = 0xFF; bs[0x1E00] = 0x81; // C0/1C16-1C27
      fieldBattleSndPost(fm->audio, bs, "C0/1C2A", 0);                                       // C0/1C2A
      bs[0x1E01] = bs[0x29AE]; bs[0x1E00] = 0x11;                                 // C0/1C2E-1C37
      fieldBattleSndPost(fm->audio, bs, "C0/1C3A", 0);
      bs[0x1E01] = 0x40; bs[0x1E02] = 0xFF; bs[0x1E03] = 0xFF; bs[0x1E00] = 0x81; // C0/1C3E-1C4F
      fieldBattleSndPost(fm->audio, bs, "C0/1C52", 0);
      bs[0x1E01] = 0x00; bs[0x1E02] = 0xFF; bs[0x1E00] = 0x82;                    // C0/1C56-1C62
      fieldBattleSndPost(fm->audio, bs, "C0/1C65", 0);
      // ...and the fifth link, C0/1C69-1C78 `LDA #00 / STA $1E01 / LDA #FF / STA $1E02 / LDA #83 / STA $1E00 /
      // JSL $C7:0004` (CtAudioService routes cmd >= 0x80 straight to the driver).
      bs[0x1E01] = 0x00; bs[0x1E02] = 0xFF; bs[0x1E00] = 0x83;                    // C0/1C69-1C75
      fieldBattleSndPost(fm->audio, bs, "C0/1C78", 0);
      }
      if (g_ruleAudio) CtAudioSetRuleHdma(fm->audio, NULL, 0, 0, 0, -1); }        // (the chain's end: back to the mean)
    // The upload is the battle's tail, not the field's hold: CD/043E `JSL C0/000B` = C0/1BE6's chain, whose JSL
    // C7:0004 uploads the field's sample set, then CD/0444's CD/044A (1); the field acks on the frame after (the
    // tail above).
    fm->battleTailLeft = (int)g_battleSndFrames + 1;
  }
  if (fm->liveHost.resetReq) {
    // CF/E702 `JML C0:FF00` -> `JML FD:C000` (the hardware registers) -> `JML C0:000E`, the cold init the power-on
    // runs: C0/2DF1's three clears ($7E:0000 x $0500, $7E:0700 x $E900, $7F:5080 x $5080), `JSL C7:0000` (C0/0053),
    // the SRAM scan (C0/0057 `LDA #09 / JSL C2:8004`, $7F0061) and the location load from $0100, now 0 (C0/0066).
    // reset.md.
    fm->battlePhase = 0; fm->liveHost.resetReq = 0;
    fm->coldResetReq = 1; fm->coldResetWhy = "CF/E702 JML C0:FF00";
  }
}

// main()'s frame loop, the block under `if (fm->tbActive && fm->f.vm && fm->tbStr && fm->tbReveal <= fm->tbLimit && fm->mlBody)`: moved out unchanged (D8).
static void fieldTextRevealFrame(FieldMain* fm) {
  uint8_t* tw = CtSceneMem7E(fm->f.vm);
  if (tw && tw[0x0129] == 6 && !CtSceneTextboxResumeArmed(fm->f.vm)) {   // (a pause's end, 2096, types from the next frame)
    int pos = fm->isChoice ? fm->tbPageStart[fm->tbPage] : fm->tbLS[fm->tbLine], seen = 0;   // the source position of the
    int end = fm->isChoice ? fm->tbPageEnd : fm->tbWinEnd;                            // next character to reveal
    while (pos < end && seen < fm->tbReveal) {                            // TB_IND is the break
      if (fm->tbStr[pos] != '\n' && !TB_PGBRK(fm->tbStr[pos]) && fm->tbStr[pos] != TB_IND) seen++;   // token's own
      pos++; }                                                        // indent -- not a character
    while (pos < end && (TB_PGBRK(fm->tbStr[pos]) || fm->tbStr[pos] == TB_IND)) pos++;
    // A pause (`03 n`) costs its own iteration, as a break does: C0/216D's render stops on the code and C0/2176 -> 21A8
    // takes the machine to state 7 for n * 15 frames. It is met where it stands in the text -- before a break that
    // follows it, after one that precedes it (then 2126's head steps the line in the same iteration, below).
    int tbPz = (fm->tbPauseNext < fm->tbNPause) ? fm->tbPausePos[fm->tbPauseNext] : 0x7FFFFFFF;
    if (tbPz <= pos) {
      CtSceneTextboxPause(fm->f.vm, fm->tbPauseArg[fm->tbPauseNext++]);
    } else if (fm->tbReveal >= fm->tbLimit && !fm->tbMore && fm->tbAutoEnd) {
      CtSceneTextboxPause(fm->f.vm, 0);                                  // `03 00`: 21AB -> 21D8, $0134 kept (2096 closes)
    } else if (fm->tbReveal >= fm->tbLimit) {
      // $0215 = the code the engine stopped on: non-zero while another page/line follows (C0/2024 reads exactly
      // this to keep a decision's cursor from arming on a page that is not the last one -- which is why a two-page
      // decision costs two presses). A window that ends on a page code says which one (0x0B waits for A; 0x0A,
      // TB_AUTOPG, turns itself); one that ends full on a line code is 05 met on line 3 (21CB).
      CtSceneTextboxRevealDone(fm->f.vm, !fm->tbMore ? 0x00 : fm->isChoice ? 0x0B
                                    : fm->tbLB[fm->tbLast + 1] == 2 ? 0x0A : fm->tbLB[fm->tbLast + 1] ? 0x0B : 0x05);   // 21D8
    } else if (pos < end && fm->tbStr[pos] == '\n' && fm->tbBreakAt != pos) {
      fm->tbBreakAt = pos; fm->tbLineStepDue = 1;                             // the break's own iteration: no character
      tw[0x0136] = 1;                                                // 21CB -> 21A3
    } else {
      if (fm->tbLineStepDue) {                                           // 2126's head, 215B: step the line cursor
        CtSceneTextboxLineStep(fm->f.vm, 0x05);                          // (3 wraps to 0) and JSR C0/20B2 -- a fresh
        fm->tbBufPos = -1; fm->tbBufN = 0; fm->tbLineStepDue = 0;                // line buffer
      }
      int cp = pos;                                                  // the character this iteration types
      while (cp < end && (fm->tbStr[cp] == '\n' || TB_PGBRK(fm->tbStr[cp]) || fm->tbStr[cp] == TB_IND)) cp++;   // (past a paid break)
      if (tbPz <= cp) {
        CtSceneTextboxPause(fm->f.vm, fm->tbPauseArg[fm->tbPauseNext++]);        // a pause right after the break: no character
      } else {
        int ls = cp, lo = fm->isChoice ? fm->tbPageStart[fm->tbPage] : fm->tbLS[fm->tbLine], nv = 0;   // the buffer = this line so far
        while (ls > lo && fm->tbStr[ls - 1] != '\n' && !TB_PGBRK(fm->tbStr[ls - 1])) ls--;
        for (int q = ls; q <= cp && q < fm->tbStrLen; q++) if (fm->tbStr[q] != TB_IND) nv++;
        fm->tbBufPos = ls; fm->tbBufN = nv;
        tw[0x0136] = 1;                                              // 21A3
        fm->tbReveal += 1;
      }
    }
  }
}

// main()'s frame loop, the block under `if (fm->f.sd)`: moved out unchanged (D8).
static void fieldPictureFrame(FieldMain* fm) {
  int ringOn = fm->f.vm && !fm->inWorld && (!fm->menuPhase || fm->fieldHeld) && !fm->gameOver && fm->wideW <= CAMW;
  if (fm->inWorld) { fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget(); fieldLowKnown(0x1000, 0x1000, 0); }   // (another program's VRAM; the field menu's is the image's
                                                         //  own: fieldRingMenuOpen, the menu block's FC4C mark)
  int rb[3] = { 0x6000, 0x6800, 0x7000 }, rs[6] = { 0, 0, 0, 0, 0, 0 };
  if (ringOn) {
    const uint8_t* pg = CtSceneMem7E(fm->f.vm);
    if (fm->battlePhase && g_battleObjSaved) pg = pg + 0x12000 - 0x0920;
    for (int L = 0; L < 3; L++) {
      rb[L] = pg[0x1D7C + L * 2] | (pg[0x1D7D + L * 2] << 8);
      rs[L * 2] = (int16_t)(pg[0x1D87 + L * 4] | (pg[0x1D88 + L * 4] << 8)) - fm->sprDX;
      rs[L * 2 + 1] = (int16_t)(pg[0x1D89 + L * 4] | (pg[0x1D8A + L * 4] << 8)) - fm->sprDY + 1 - fm->fillHold;
      // (BG2 / BG3 by their OWN shown words where the HDMA set is the picture: a layer that did not step has no lag)
      if (L && !fm->battlePhase) { int sw;
        if (CtSceneShownCounter(fm->f.vm, pg, L, 0, &sw)) rs[L * 2] = sw;
        if (CtSceneShownCounter(fm->f.vm, pg, L, 1, &sw)) rs[L * 2 + 1] = sw + 1 - fm->fillHold; }
      if (fm->battlePhase && L) { rs[L * 2] += g_bDriftAdj[(L - 1) * 2]; rs[L * 2 + 1] += g_bDriftAdj[(L - 1) * 2 + 1]; }   // (the
    }                                                                //   records' counters in a fight: above)
  }
  // ...and past the screen's edges as far as this frame's line records move a layer from its staged scroll (a fight's
  // wave or shake, CtBattleArenaScrollDelta): those lines show the tilemap's cells there (scene.c RingOv mx / my).
  int ringMargin = fm->battlePhase ? 0 : -1;                    // (-1: no fight -- scene.c's ringPad ends)
  int ringL = 0, ringR = 0;                                  // (across, each side's own reach: x + d shows x)
  if (ringOn && fm->battlePhase) {
    static int16_t rd[CAMH * 4]; static uint8_t rr[CAMH];
    CtBattleArenaScrollDelta(CtSceneMem7E(fm->f.vm), CAMH, rd, rr);
    for (int y = 0; y < CAMH; y++)
      for (int k = 0; k < 4; k++) {
        if (!rr[y]) continue;                                // (not the HUD band's lines: the port draws those itself)
        int a = rd[y * 4 + k] < 0 ? -rd[y * 4 + k] : rd[y * 4 + k];
        if (a > ringMargin) ringMargin = a;
        if (!(k & 1) && rd[y * 4 + k] > ringR) ringR = rd[y * 4 + k];
        if (!(k & 1) && -rd[y * 4 + k] > ringL) ringL = -rd[y * 4 + k];
      }
  }
  // The widescreen's fight (a mod): its sides draw the arena from the same canvas, so the margin past the view is kept
  // only on the side a line moves the view towards -- the other side's cells are not on the screen, and there the
  // tilemap holds columns it has not streamed for this camera (the bridge's far end at 087's shake, the Ice Sword's).
  const int ringSides = fm->battlePhase && hostWideW() > CAMW;
  if (getenv("CT_RINGDBG") && atoi(getenv("CT_RINGDBG")) >= 4) {   // (every frame: what the ring is handed)
    printf("ringin: f%d on %d battle %d scroll %d,%d %d,%d %d,%d cam %d,%d margin %d canvas %dx%d\n", fm->frameNo, ringOn,
           fm->battlePhase, rs[0], rs[1], rs[2], rs[3], rs[4], rs[5], fm->camx, fm->camy, ringMargin, fm->f.W, fm->f.H); fflush(stdout); }
  g_ctRingLowKnown = g_lowKnown;
  if (CtFieldSceneSetRing(fm->f.sd, g_fieldVram, g_ringKnown, rb, rs, fm->camx, fm->camy, ringOn, ringMargin,
                          ringSides ? ringL : -1, ringSides ? ringR : -1)) {
    fm->bgDirty = 1;
    if (getenv("CT_RINGDBG")) { int rn[3]; CtFieldSceneRingCells(fm->f.sd, rn);
      printf("ringov: f%d cells BG1 %d BG2 %d BG3 %d scroll %d,%d %d,%d %d,%d cam %d,%d\n", fm->frameNo, rn[0], rn[1], rn[2],
             rs[0], rs[1], rs[2], rs[3], rs[4], rs[5], fm->camx, fm->camy);
      if (atoi(getenv("CT_RINGDBG")) >= 2) {                     // ...and the first cells of each layer (3: all): col,row=word
        const int kmax = atoi(getenv("CT_RINGDBG")) >= 3 ? 64 * 32 : 8;
        for (int L = 0; L < 3; L++) { int c, r, wv;
          for (int k = 0; k < kmax && CtFieldSceneRingCell(fm->f.sd, L, k, &c, &r, &wv); k++)
            printf("%sBG%d %d,%d=%04X%s", k ? " " : "ringov:   ", L + 1, c, r, wv, (k == kmax - 1 || k == rn[L] - 1) ? "\n" : ""); } }
      fflush(stdout); }                                          // (a pipe's buffer: the host may end before it fills)
  }
}

// main()'s frame loop, the block under `if (fm->f.sd && fm->f.vm)`: moved out unchanged (D8).
static void fieldBattleDriftFrame(FieldMain* fm) {
  // Under a battle the field's page is the copy C0/0918 left at $7F:2000, which C0/2C41 drifts every frame (the
  // arena's BG2 is the field's -- 0AD's starfield behind Flea); the live $0920-$1DFF is the battle's own.
  const uint8_t* pg = CtSceneMem7E(fm->f.vm);
  if (fm->battlePhase && g_battleObjSaved) pg = pg + 0x12000 - 0x0920;
  int o2x, o2y, o3x, o3y; CtSceneLayerOffsetsOf(fm->f.vm, pg, &o2x, &o2y, &o3x, &o3y);
  // ...and the picture's counters are the ones the fight's scroll records were filled from (CD/06B4), a step behind
  // the live ones: the drift runs after the fill in the same NMI (battle_effects.c CtBattleArenaFillWords).
  g_bDriftAdj[0] = g_bDriftAdj[1] = g_bDriftAdj[2] = g_bDriftAdj[3] = 0;
  if (fm->battlePhase && g_battleObjSaved) {
    const uint8_t* m7 = CtSceneMem7E(fm->f.vm); const uint8_t* fw = CtBattleArenaFillWords(m7);
    if (fw) for (int k = 0; k < 4; k++)                              // BG2 x, y, BG3 x, y
      g_bDriftAdj[k] = (int16_t)((fw[4 + k * 2] | (fw[5 + k * 2] << 8)) - (m7[0x2C74 + k * 2] | (m7[0x2C75 + k * 2] << 8)));
    o2x += g_bDriftAdj[0]; o2y += g_bDriftAdj[1]; o3x += g_bDriftAdj[2]; o3y += g_bDriftAdj[3];
  }
  if (!fm->battlePhase) o2y += fieldWideBg2Dy();     // (the widescreen's sky offset, a mod: fieldWideBg2Dy)
  // BG3's scroll is HDMA channel 3's, a line at a time (FD/C1EE: DMAP 43 on $2111, the table $7F:1085 or $7F:133D by
  // $0153; FD/C2C1 builds it). A room with the window wave ($1DF9: loc 0F6, loc 1D0) gives each line its own scroll:
  // picture row r shows transfer r - 1, and an open text box's lines ($14FC / $1504) take no shift.
  // field_bg3_wave_and_obj_under_bg.md.
  g_bg3RowOn = 0;
  // Under a fight's boot the tables are still the field's: the fight's NMI and IRQ come on the module's third tick
  // (battle.c battleFightNmiOn; D1/F1B0), and until then the field's NMI C0/EA63 runs FD/C1EE on the set $0153 names.
  // The page ($1D87-$1D92) is C0/0918's copy. field_bg3_wave_and_obj_under_bg.md.
  const uint8_t* rw = CtSceneMem7E(fm->f.vm);
  if ((!fm->battlePhase || !CtBattleFightNmiOn(&fm->liveHost)) && (rw[0x0128] & 0x08)) {
    static HdmaHeld ch3[CAMH];
    fieldHdmaWalk(rw + 0x10000, (rw[0x0153] & 0x0F) ? 0x133D : 0x1085, 4, ch3, CAMH);
    int h0 = ch3[0].b[0] | (ch3[0].b[1] << 8), v0 = ch3[0].b[2] | (ch3[0].b[3] << 8), wave = 0;
    for (int r = 0; r < CAMH; r++) {
      int rr = r ? r - 1 : 0;                          // picture row r shows the transfer before it (above)
      int hr = ch3[rr].b[0] | (ch3[rr].b[1] << 8), vr = ch3[rr].b[2] | (ch3[rr].b[3] << 8);
      g_bg3RowDx[r] = (int16_t)(vr == v0 ? hr - h0 : 0);
      if (vr == v0 && hr != h0) wave = 1;
    }
    if (wave) {
      // (the counters' offsets as the page has them: a fight's fill-word step, g_bDriftAdj, is not the camera's)
      int cxp = (int16_t)(pg[0x1D8F] | (pg[0x1D90] << 8)) - (o3x - g_bDriftAdj[2]), cyp = (int16_t)(pg[0x1D91] | (pg[0x1D92] << 8)) - (o3y - g_bDriftAdj[3]);
      // ...that camera as the picture shows it: BG1's word in the set on screen ($7F:1508 / 150A, set B +4), as the
      // crop below takes it -- a main loop parked before C0/00C7 keeps the last set while the live camera stepped.
      // MEASURED on the rule's cartridge, playthrough leg 122 (f69967-f69986, `$0153` held 00): `$1D89` = 0011
      // live against `$7F:150A` = 0010 shown; the port's BG3 sat on the live camera, a line off the crop (12512 px).
      if (!(rw[0x0153] & 0x80)) {
        unsigned t = (rw[0x0153] & 0x01) ? 4 : 0;
        cxp -= (int16_t)((pg[0x1D87] | (pg[0x1D88] << 8)) - (rw[0x11508 + t] | (rw[0x11509 + t] << 8)));
        cyp -= (int16_t)((pg[0x1D89] | (pg[0x1D8A] << 8)) - (rw[0x1150A + t] | (rw[0x1150B + t] << 8)));
      }
      o3x = (int16_t)h0 - cxp; o3y = (int16_t)v0 - cyp;   // (the camera in the canvas's pixels, as the counters' offsets had it)
      g_bg3RowOn = 1; g_bg3RowY0 = cyp;
    }
  }
  fm->layerMoved = CtFieldSceneSetLayerOffsets(fm->f.sd, o2x, o2y, o3x, o3y, pg[0x1D35]);
  // (the display's taller picture, a mod: its extra lines take the nearest line's scroll -- R4 -- so the table runs over
  //  them too, from the line above the view's first; the view's own lines are the same)
  { static int16_t tallDx[CT_TALL_HMAX]; const int H = hostPicH();
    if (g_bg3RowOn && fieldTallOn(fm) && H > CAMH && H <= CT_TALL_HMAX && !tallNoFx()) {
      const int vy = fieldTallViewY(&fm->f, H, fm->camy);
      for (int r = 0; r < H; r++) { int q = r - vy; tallDx[r] = g_bg3RowDx[q < 0 ? 0 : q >= CAMH ? CAMH - 1 : q]; }
      if (CtFieldSceneSetBg3Rows(fm->f.sd, tallDx, H, g_bg3RowY0 - vy)) fm->layerMoved = 1;
    } else if (CtFieldSceneSetBg3Rows(fm->f.sd, g_bg3RowOn ? g_bg3RowDx : NULL, g_bg3RowOn ? CAMH : 0, g_bg3RowY0)) fm->layerMoved = 1; }
  // BG2's scroll is HDMA channel 2's (FD/C1EE: DMAP 43 on $210F, the table $7F:102E or $7F:12E6 by `$0153`). With
  // `$1DFD` set (C0/21E1's entry 0C alone, C0/2675) FD/C2C1 gives it the window wave's runs and each line has its own
  // scroll (scene.c CtFieldSceneSetBg2Lines): picture row r shows the table's line r, the tilemap's line VOFS + 1 + r.
  // NOT DRAWN: the same table over a tilemap 64 rows tall (BG2SC bit 1), a limit of the drawer. field_hdma_tables.md.
  { static int16_t l2h[CAMH], l2v[CAMH]; int lines = 0;
    const int bg2sc = fm->battlePhase ? 0x01 : CtVmHdmaAhead(pg, 0x14F1);   // (ct_vm.c: BG2SC as this picture's lines read it; a fight's `pg` is its own page: no $7F there)
    if (!fm->battlePhase && (pg[0x0128] & 0x04)) {
      static HdmaHeld ch2[CAMH];
      fieldHdmaWalk(pg + 0x10000, (pg[0x0153] & 0x0F) ? 0x12E6 : 0x102E, 4, ch2, CAMH);
      for (int r = 0; r < CAMH; r++) {
        l2h[r] = (int16_t)(ch2[r].b[0] | (ch2[r].b[1] << 8));
        l2v[r] = (int16_t)((ch2[r].b[2] | (ch2[r].b[3] << 8)) + 1);
        if (l2h[r] != l2h[0] || l2v[r] != l2v[0]) lines = 1;
      }
      if (lines && (bg2sc & 0x02)) {
        static int said = 0;
        if (!said) { said = 1; fprintf(stderr, "bg2lines: BG2SC=%02X with a per-line BG2 scroll -- a tilemap 64 rows tall, drawn with one scroll\n", bg2sc); }
        lines = 0;
      }
    }
    if (CtFieldSceneSetBg2Lines(fm->f.sd, lines ? l2h : NULL, lines ? l2v : NULL, (bg2sc & 0x03) == 0)) fm->layerMoved = 1;
  }
}

// main()'s frame loop, the block under `if (!fm->selftest && !fm->f.vm)`: moved out unchanged (D8).
static void fieldDebugMenuKeys(FieldMain* fm) {
  const Uint8* dks2 = SDL_GetKeyboardState(NULL);
  int f5b = dks2[SDL_SCANCODE_F5];
  if (f5b && !fm->prevF5) {
    uint8_t* hs = CtWramSys(fieldWram());
    uint8_t* hg = CtWramGlb(fieldWram());
    int n = fieldDebugNextCapture();
    char nw[64], ns[64]; snprintf(nw, sizeof nw, "ct_debug_%03d.wram", n); snprintf(ns, sizeof ns, "ct_debug_%03d.srm", n);
    const char* wpaths[2] = { nw, "ct_debug.wram" };                // numbered, then the latest
    const char* spaths[2] = { ns, "ct_debug.srm" };
    for (int k = 0; k < 2; k++) {
      FILE* wf = fopen(wpaths[k], "wb");
      if (wf) { uint8_t* z = (uint8_t*)calloc(1, 0x10000);
        fwrite(hs, 1, 0x10000, wf);
        if (z) { memcpy(z, hg, 0x200); fwrite(z, 1, 0x10000, wf); free(z); }
        fclose(wf); }
      FILE* sf = fopen(spaths[k], "wb");
      if (sf) { fwrite(fieldSram(), 1, CT_SRAM_BYTES, sf); fclose(sf); }
    }
    fieldDebugLogCapture(n, "world", fm->frameNo, hs, 0, 0);
    fprintf(stderr, "[debug] F5: no scene (overworld/menu) -> wrote %s (128K) + %s (8K), and ct_debug.wram/.srm; "
                    "logged in ct_debug_log.txt; replay with --menutest %s\n", nw, ns, nw);
  }
  // F9 from the world: ct_debug.state is a scene's, so enter its location the way an overworld entry does (at once,
  // the destination's own spawn) and restore it when the entry ends -- the field's F9 above, pendStateLoc.
  int f9b = dks2[SDL_SCANCODE_F9];
  if (f9b && !fm->prevF9) {
    int sl = CtSceneStateLoc("ct_debug.state", NULL);
    if (sl < 0) fprintf(stderr, "[debug] F9: no/invalid ct_debug.state\n");
    else if (!fm->inWorld || fm->menuPhase || fm->fade || fm->pendKind)
      fprintf(stderr, "[debug] F9: ct_debug.state is loc %03X -- only from the open overworld, press again\n", sl);
    else {
      fm->pendKind = 3; fm->pendDest = sl; fm->pendX = -1; fm->pendY = -1; fm->pendTileX = fm->pendTileY = -1; fm->pendFac = 0; fm->pendHasFlags = 0;
      fm->fade = 1; fm->fadeBri = 0; g_arrivalFromSpawn = 1; fm->pendStateLoc = sl;
      fprintf(stderr, "[debug] F9: ct_debug.state is loc %03X (scene %d) -- entering it, then restoring\n", sl, sl);
    }
  }
  fm->prevF5 = f5b; fm->prevF9 = f9b;
}

// main()'s frame loop, the block under `if (fm->gwPhase && !fm->rebootReq)`: moved out unchanged (D8).
static void fieldGateWarpFrame(FieldMain* fm) {
  uint8_t* gw = CtWramSys(fieldWram());
  fm->fade = 0;                                   // the field's own transition machine is not running
  // C0/3FBB-3FD1, the op's own fade before the jump, is the block above (ffPro): the warp starts on the frame after
  // the jump's, like a $C3 sequence.
  if (fm->gwPhase == 1) {
    if (fm->ffGo) {
      fm->fadeBri = 0;
      fm->gwPhase = 2; fm->gwCtr = 0;
      // The warp runs native (src/seq_gwarp.c, gate_warp_fd_family.md sec. 11) from C0/3FD3's quiesce to the `JML
      // $C0:0000` that ends it, over a copy of the field's WRAM (its image is what the reboot gets), its picture
      // through g_stagePic. It never talks to the SPC. CT_GWARP_FLOWONLY=1 keeps the flow-only machine below.
      long xrl = 0; const uint8_t* xrb = CtBattleRom(&xrl);
      if (xrb && gw && !getenv("CT_GWARP_FLOWONLY")) {
        memcpy(g_gwWram, gw, sizeof g_gwWram);
        stagePicOpen();
        for (int ci = 0; ci < 0x100; ci++)
          g_stagePic.p.cgram[ci] = (uint16_t)(gw[0x2200 + 2 * ci] | (gw[0x2201 + 2 * ci] << 8));
        if (CtGwarpOpen(&g_gwarp, g_gwWram, (uint8_t)fm->gwOp, &g_stagePic, xrb, xrl) == 0) {
          fm->gwN = &g_gwarp;
          printf("gatewarp: the native program takes over at f%d (JML $FD:%04X)\n", fm->frameNo,
                 fm->gwOp == 0x80 ? 0xFFF1 : fm->gwOp == 0x81 ? 0xFFEB : fm->gwOp == 0x82 ? 0xFFE8 : 0xFFE5);
          fm->gwPhase = 3; fm->gwNState = 0; fm->gwOpenF = fm->frameNo;
        }
      }
      if (!fm->gwN && gw) memcpy(gw + 0x10000 + 0x74B3, gw + 0x10000, 0x200);   // FD/EAA6, inside DB97's setup
    }
  } else if (fm->gwPhase == 3) {                  // the native warp: its exit (`JML $C0:0000`) is taken in its own frame,
    fm->fadeBri = 0;                              //   after the picture (below, with the native stages' END)
  } else {                                    // the setup, then the effect's own NMI loop
    fm->fadeBri = 0;
    fm->gwCtr++;
    int c = fm->gwCtr - fm->GW_SETUP;                 // < 0 = still in FD/DB97; >= 0 = the counter $051B
    if (c >= 0 && gw) { gw[0x051B] = (uint8_t)c; gw[0x051C] = (uint8_t)(c >> 8); }   // (flow only: black)
    if (c >= fm->gwLoop) {                        // FD/EAC8 blank, FD/EAB7 restore, JML $C0:0000
      if (gw) memcpy(gw + 0x10000, gw + 0x10000 + 0x74B3, 0x200);
      CtSceneGateWarpDone(fm->f.vm); fm->gwPhase = 0; fm->rebootReq = 1; fm->stageExit = 1;
      printf("gatewarp: op-0xFF %02X ran %d frames -> JML C0:0000\n", fm->gwOp, fm->gwCtr);
    }
  }
}

// main()'s frame loop, the block under `if (fm->playScript)`: moved out unchanged (D8).
static void fieldPlayScriptFrame(FieldMain* fm) {
  static const char* pp = NULL;        // cursor into the script
  static int st = -1;                  // -1 = not started
  static int tgx = 0, tgy = 0, argn = 0, stepFrames = 0, stall = 0, bestD = 1 << 30, done = 0;
  static char op = 0;
  if (st < 0) { pp = fm->playScript; st = 0; }
  if (!done && st == 0) {                                   // ---- parse the next step
    while (*pp == ' ' || *pp == ';' || *pp == ',') pp++;
    if (!*pp) { done = 1; fprintf(stderr, "play: script complete at f%d\n", fm->frameNo); }
    else {
      op = *pp++;
      if (op == 'g') {                                      // goto:TX,TY
        while (*pp && *pp != ':') pp++; if (*pp == ':') pp++;
        tgx = (int)strtol(pp, (char**)&pp, 10); if (*pp == ',') pp++;
        tgy = (int)strtol(pp, (char**)&pp, 10);
      } else {
        while (*pp && *pp != ':' && *pp != ';' && *pp != ',') pp++;   // skip the rest of the word
        argn = (*pp == ':') ? (pp++, (int)strtol(pp, (char**)&pp, 10)) : 1;
      }
      stepFrames = 0; stall = 0; bestD = 1 << 30; st = 1;
      if (op == 'g') fprintf(stderr, "play: f%d goto (%d,%d) from (%d,%d)%s\n",
                             fm->frameNo, tgx, tgy, fm->drvCx, fm->drvCy, fm->inWorld ? " [ow 8px cells]" : "");
    }
  }
  if (!done && st == 1) {                                   // ---- run the current step
    stepFrames++;
    if (op == 'g') {
      int cx = fm->drvCx, cy = fm->drvCy;
      int ddx = tgx - cx, ddy = tgy - cy, d = (ddx < 0 ? -ddx : ddx) + (ddy < 0 ? -ddy : ddy);
      if (d == 0) { fprintf(stderr, "play: f%d goto (%d,%d) OK in %df\n", fm->frameNo, tgx, tgy, stepFrames); st = 0; }
      else {
        if (d < bestD) { bestD = d; stall = 0; } else stall++;
        // dominant axis first, and swap when this axis has been refused for a while
        int useX = (ddx ? ((ddy == 0) || ((stall / 12) & 1) == 0) : 0);
        if (useX) fm->wsDx = ddx > 0 ? 1 : -1; else if (ddy) fm->wsDy = ddy > 0 ? 1 : -1; else fm->wsDx = ddx > 0 ? 1 : -1;
        if (stall > 90) {
          fprintf(stderr, "play: f%d goto (%d,%d) FAILED -- stuck at (%d,%d), %d tiles away, %df with no "
                          "progress. Run with CT_DRIVEDBG=1 to see whether the move is refused by the "
                          "gate or by collision.\n", fm->frameNo, tgx, tgy, cx, cy, d, stall);
          done = 1;
        }
      }
    } else if (op == 'a') {
      if ((stepFrames % 8) == 1) fm->talkPressed = 1;
      if (stepFrames >= argn * 8) { fprintf(stderr, "play: f%d a x%d done\n", fm->frameNo, argn); st = 0; }
    } else if (op == 'w') {
      if (stepFrames >= argn) { st = 0; }
    } else if (op == 'u' || op == 'd' || op == 'l' || op == 'r') {
      if (op == 'u') fm->wsDy = -1; else if (op == 'd') fm->wsDy = 1;
      else if (op == 'l') fm->wsDx = -1; else fm->wsDx = 1;
      if (stepFrames >= argn) st = 0;
    } else if (op == 'b' || op == 's' || op == 'm') {
      // b = B (backspace/cancel), s = Start (accept), m = X (open the menu). One press, on the step's first
      // frame; the step then burns its remaining frames, so `b:1; b:1; b:1` is three presses on three
      // consecutive frames, as a throttle test needs ('a' spaces its presses by 8).
      if (stepFrames == 1) { if (op == 'b') fm->wsB = 1; else if (op == 's') fm->wsStart = 1; else fm->wsMenu = 1; }
      if (stepFrames >= argn) st = 0;
    } else { fprintf(stderr, "play: f%d UNKNOWN step '%c' -- script stopped\n", fm->frameNo, op); done = 1; }
  }
}

// main()'s frame loop, the block under `if (!fm->selftest && fm->f.vm)`: moved out unchanged (D8).
static void fieldDebugSaveKeys(FieldMain* fm) {
  const Uint8* dks = SDL_GetKeyboardState(NULL);
  int f5 = dks[SDL_SCANCODE_F5], f9 = dks[SDL_SCANCODE_F9];
  { const char* dk = getenv("CT_DEBUG_KEYS");                       // (test) "f5@N,f9@M": the key held on frame N
    for (const char* q = dk; q && *q; ) {
      int key = 0, at = -1;
      if (sscanf(q, "f%d@%d", &key, &at) == 2 && at == fm->frameNo) { if (key == 5) f5 = 1; else if (key == 9) f9 = 1; }
      q = strchr(q, ','); if (q) q++; } }
  if (f5 && !fm->prevF5) {
    double plr[4] = { fm->px, fm->py, (double)fm->pz, (double)fm->pfac };
    int n = fieldDebugNextCapture();
    char np[64]; snprintf(np, sizeof np, "ct_debug_%03d.state", n);
    int ok = fieldStateSave(fm->f.vm, np, plr);
    fieldStateSave(fm->f.vm, "ct_debug.state", plr);                  // the latest, for F9
    if (ok) { fieldDebugLogCapture(n, "scene", fm->frameNo, CtSceneMem7E(fm->f.vm), fm->px, fm->py); hostDebugPictures(n); }
    if (ok && g_fieldAudio) {                                       // ...and the SPC of the same moment (F9's music)
      char na[72]; snprintf(na, sizeof na, "%s.apu", np);
      CtAudioSaveState(g_fieldAudio, na); CtAudioSaveState(g_fieldAudio, "ct_debug.state.apu"); }
    fprintf(stderr, ok ? "[debug] F5: saved %s (+ _frame/_screen.ppm; and ct_debug.state); logged in ct_debug_log.txt\n"
                       : "[debug] F5: SAVE FAILED (%s)\n", np);
  }
  // A snapshot from another scene: the restore is same-scene only (the VM's static scene data must be the one it was
  // taken over), so F9 first walks to the snapshot's location ($0100 of its image) through the door path -- at black,
  // the destination's own spawn -- and restores once that entry has finished, as if F9 were pressed there.
  int f9Now = f9 && !fm->prevF9;
  if (f9Now) {
    int sl = CtSceneStateLoc("ct_debug.state", NULL);
    if (sl >= 0 && sl != fm->scene) {
      f9Now = 0;
      if (!fm->fade && !fm->pendKind) {
        fm->pendKind = 1; fm->pendDest = sl; fm->pendX = -1; fm->pendY = -1; fm->pendTileX = fm->pendTileY = -1; fm->pendFac = 0; fm->pendHasFlags = 0;
        fm->fade = 1; fm->fadeBri = 0; g_arrivalFromSpawn = 1; fm->pendStateLoc = sl;
        fprintf(stderr, "[debug] F9: ct_debug.state is loc %03X (scene %d) -- entering it, then restoring\n", sl, sl);
      } else fprintf(stderr, "[debug] F9: ct_debug.state is loc %03X -- not during a transition, press again\n", sl);
    }
  }
  if (fm->pendStateLoc >= 0 && !fm->fade && !fm->pendKind) {
    if (fm->scene == fm->pendStateLoc) f9Now = 1;
    else fprintf(stderr, "[debug] F9: the entry ended in scene %d, not loc %03X -- nothing restored\n", fm->scene, fm->pendStateLoc);
    fm->pendStateLoc = -1;
  }
  if (f9Now) {
    double plr[4]; int r = fieldStateLoad(fm->f.vm, "ct_debug.state", plr);
    if (r) fieldMapFromWram(&fm->f, CtSceneMem7E(fm->f.vm), "F9");
    // The sound processor goes back with the WRAM: the restored WRAM holds the CPU's side of the APU protocol (the
    // token it echoes, the song it believes is loaded), so against an SPC that kept running every later handshake
    // would be out of step. A snapshot without the .apu sidecar restores without it.
    if (r && g_fieldAudio && !CtAudioLoadState(g_fieldAudio, "ct_debug.state.apu"))
      fprintf(stderr, "[debug] F9: no ct_debug.state.apu -- the SPC keeps running as it was (the music may break)\n");
    if (r == 2) { fm->px = plr[0]; fm->py = plr[1]; fm->pz = (int)plr[2]; fm->pfac = (int)plr[3];
      fprintf(stderr, "[debug] F9: loaded ct_debug.state -> (%.0f,%.0f)\n", fm->px, fm->py); }
    else if (r == 1) {                                    // old snapshot (VM only): resync + derive Z
      int pl, sp, ax, ay, fa;                                   // (the lead object, resolved here:
      CtSceneActor(fm->f.vm, CtScenePlayerObj(fm->f.vm), &pl, &sp, &ax, &ay, &fa);   //  this block runs
                                                                //  ahead of the field path's pObj)
      fm->px = ax; fm->py = ay; fm->pfac = fa;
      fm->pz = CtSceneMem7E(fm->f.vm)[0x0155] & 3;               // the snapshot's own $0155, not the tile's `zb & 3`
      fprintf(stderr, "[debug] F9: loaded ct_debug.state (VM only) -> (%d,%d)\n", ax, ay);
    } else fprintf(stderr, "[debug] F9: no/invalid ct_debug.state\n");
  }
  fm->prevF5 = f5; fm->prevF9 = f9;
}

// The field's extra lines (a mod: the display's picture, settings.h CT_WIDE_DISPLAY; docs/ROADMAP.md R2): a picture
// taller than the 224 lines (hostPicH) shows the field's map above and below the game's view, as the widescreen's sides
// show it beside the view. Only the field draws them (not a fight, the world map, a menu or a stage: black, R5-R6), and
// with them its lines 211-223 too (the V-IRQ's blank would cut a black band through the picture; "Fill the bottom lines"'
// hold keeps a room's last row on the view's last line).
static int fieldTallOn(const FieldMain* fm) {
  return hostPicH() > CAMH && !fm->battlePhase && !fm->battleTest && !fm->inWorld && !fm->gameOver;
}
// The field's taller picture is presented this frame (the frame's own picture: no gate warp, sequence, loader, naming or
// ATB gate over it).
// ...and a fight's (R6): the arena is the room's map, the fight's camera inside it; its HUD strip and message window are
// boxes (R5's). CT_TALL_NOBATTLE (measurement): black bands, as before.
static int tallNoBattle(void) { static int v = -1; if (v < 0) v = getenv("CT_TALL_NOBATTLE") ? 1 : 0; return v; }
static int fieldTallBattle(const FieldMain* fm) {
  return hostPicH() > CAMH && fm->battlePhase && !fm->battleTest && !fm->inWorld && !fm->gameOver && fm->f.vm &&
         !fm->gwN && !(fm->seqId >= 0 && fm->seqOpen != 0) && !tallNoBattle();
}
static int fieldTallPresented(const FieldMain* fm) { return fieldTallShown(fm) || fieldTallBattle(fm); }
static int fieldTallViewYOf(const FieldMain* fm, int H) {
  return fieldTallViewY(&fm->f, H, fm->battlePhase ? fm->camy : fm->mot->camY);
}
static int fieldTallBright(const FieldMain* fm) {    // (the frame's brightness: a fight's is its $2100)
  if (!fm->battlePhase) return fm->motBright;
  return (fm->battleInidisp & 0x80) ? 0 : (fm->battleInidisp & 0x0F);
}
static int fieldTallShown(const FieldMain* fm) {
  return fieldTallOn(fm) && !fm->gwN && !(fm->seqId >= 0 && fm->seqOpen != 0) && fm->ldrCur < 0 && fm->nameId < 0 && !fm->atbGate;
}
// CT_TALL_NOBOX (measurement): the taller picture's boxes left in the view, at the SNES's lines (before R5).
static int tallNoBox(void) { static int v = -1; if (v < 0) v = getenv("CT_TALL_NOBOX") ? 1 : 0; return v; }
// CT_TALL_NOWORLD (measurement): the world map's extra lines black (before R6).
static int tallNoWorld(void) { static int v = -1; if (v < 0) v = getenv("CT_TALL_NOWORLD") ? 1 : 0; return v; }
// The boxes in the taller picture (a mod, R5): a screen-fixed box (the dialogue window, the choice box), taken out of the
// view as it was drawn (fillBoxEnd: g_tallBoxPx / g_tallBoxM), stands in proportion of the H lines as "Fill the bottom
// lines" places it in 224 (fillBoxDyOf): the SNES's box at `top` of the 211 lines a box shares, h lines tall, goes to
// row top + (H - 211) * top / (211 - h) -- the top window (line 8) near the picture's top, the bottom one (131, its last
// line 210) on the picture's last line. Its pixels go over the view's lines it reaches (band 0: before the motion settle,
// so the frames between keep them) and over the extra lines (band 1: fieldTallRows), at the screen's middle, with the
// frame's brightness. A frame whose taller picture is not shown puts the box back at its own lines.
static void fieldTallBoxPlace(FieldMain* fm, uint8_t* shown, int w, int band) {
  if (!g_tallBoxOn || !g_tallBoxN || !shown) return;
  const int H = hostPicH();
  const int tall = H > CAMH && fm->mot && fieldTallPresented(fm) && w == hostWideW();
  if (band && !tall) return;
  const int vy = tall ? fieldTallViewYOf(fm, H) : 0;
  const int xc = w > CAMW ? (fm->battlePhase ? g_bwXc : fm->wideXc) : 0, bright = fieldTallBright(fm);
  for (int k = 0; k < g_tallBoxN; k++) {
    if (g_tallBoxTop[k] < 0) continue;
    const int top = g_tallBoxAt[k], h = g_tallBoxAtH[k], room = 211 - h;
    int dy = 0;
    if (tall) {
      if (room > 0 && top >= 0) dy = ((H - 211) * top + room / 2) / room;
      if (top + dy + h > H) dy = H - h - top;
    }
    for (int y = g_tallBoxTop[k]; y < g_tallBoxTop[k] + g_tallBoxH[k] && y < CAMH; y++) {
      const int r = y + dy;                            // (its row in the taller picture; the view's is r - vy)
      if (r < 0 || r >= (tall ? H : CAMH)) continue;
      const int inView = r >= vy && r < vy + CAMH;
      if (inView == band) continue;
      uint8_t* o = band ? g_tallPic + (size_t)r * w * 3 : shown + (size_t)(r - vy) * w * 3;
      for (int x = 0; x < CAMW; x++) {
        if (g_tallBoxM[y * CAMW + x] != k + 1) continue;
        const uint8_t* q = g_tallBoxPx + ((size_t)y * CAMW + x) * 3;
        uint8_t* d = o + (size_t)(xc + x) * 3;
        for (int c = 0; c < 3; c++) d[c] = (uint8_t)(bright >= 15 ? q[c] : bright <= 0 ? 0 : q[c] * bright / 15);
      }
    }
  }
}
// The world's extra lines (a mod, R6): the map's rows above and below the view, composed by the world's own pass with
// the picture moved by the band's lines (host_world.c g_owY0: the map's rows from a tilemap built round the moved
// camera, each per-line table at its nearest view line, the objects from their uncut pieces), with the frame's
// brightness and its nearest line's curtain. The world wraps: the view stands in the picture's middle. Not under the
// mode-7 pictures (the time gauge, the world map) nor the menu's shell: black there.
extern int g_owY0, g_owBand;
static int fieldTallWorldOn(const FieldMain* fm) {
  return g_hostInteractive && hostPicH() > CAMH && fm->wd.wram && fm->inWorld && !fm->battlePhase && !fm->gameOver &&
         fm->menuPhase != 2 && !fm->owGaugePh && !fm->owMapPh && !tallNoWorld();
}
// A stage's taller picture (the race, the endings: seq_pic.c drew its extra lines into g_seqTall).
static int fieldTallStageRows(const uint8_t* shown, int w) {
  const int H = CAMH + g_seqTallTop + g_seqTallBottom;
  if (H != hostPicH()) return 0;
  const size_t n = (size_t)w * H * 3;
  if (g_tallN < n) { free(g_tallPic); g_tallPic = (uint8_t*)malloc(n); g_tallN = g_tallPic ? n : 0; }
  if (!g_tallPic) return 0;
  g_tallW = w; g_tallH = H; g_tallVy = g_seqTallTop;
  memcpy(g_tallPic, g_seqTall, (size_t)w * g_seqTallTop * 3);
  memcpy(g_tallPic + (size_t)g_seqTallTop * w * 3, shown, (size_t)w * CAMH * 3);
  memcpy(g_tallPic + (size_t)(g_seqTallTop + CAMH) * w * 3, g_seqTall + (size_t)g_seqTallTop * w * 3, (size_t)w * g_seqTallBottom * 3);
  return 1;
}
static int fieldTallWorldRows(FieldMain* fm, const uint8_t* shown, int w, int X0, int bright) {
  const int H = hostPicH();
  if (w > FIELD_WMAX || !fieldTallWorldOn(fm)) return 0;
  const size_t n = (size_t)w * H * 3;
  if (g_tallN < n) { free(g_tallPic); g_tallPic = (uint8_t*)malloc(n); g_tallN = g_tallPic ? n : 0; }
  if (!g_tallPic) return 0;
  const int vy = (H - CAMH) / 2, nb = H - CAMH - vy;
  g_tallW = w; g_tallH = H; g_tallVy = vy;
  memcpy(g_tallPic + (size_t)vy * w * 3, shown, (size_t)w * CAMH * 3);
  static uint8_t band[FIELD_WMAX * CAMH * 3];
  static uint16_t viewMap[2][CT_WORLD_VIEW_W * 32];
  static CtWorldStream stm;
  const CtWorldCam* cs = fm->wd.haveShow ? &fm->wd.camShow : &fm->wd.cam;
  const uint8_t* eg[2] = { NULL, NULL };
  if (CtSettingsGet()->sceneAdjust && fm->wd.extOn && w > CAMW) owExtGrids(&fm->wd, eg);
  uint8_t bd[3]; for (int c = 0; c < 3; c++) bd[c] = (uint8_t)(bright >= 15 ? g_wipeBd[c] : bright <= 0 ? 0 : g_wipeBd[c] * bright / 15);
  for (int side = 0; side < 2; side++) {
    const int rows = side ? nb : vy, y0 = side ? -(CAMH - nb) : 0;   // (the band's rows; the moved picture's first row)
    if (rows <= 0) continue;
    const int shift = side ? nb : -vy;                 // (row y of the moved picture shows the view's line y + shift)
    CtWorldCam c2 = *cs; c2.bg1v = (uint16_t)(c2.bg1v + shift); c2.bg2v = (uint16_t)(c2.bg2v + shift);
    memset(&stm, 0, sizeof stm); stm.ext[0] = eg[0]; stm.ext[1] = eg[1];
    CtWorldTilemapViewInto(&stm, fm->wd.wram, &c2, viewMap);
    uint8_t wipeSave[CAMH]; memcpy(wipeSave, g_wipeOn, sizeof wipeSave);
    g_owY0 = shift; g_owBand = 1;
    worldComposeAt(&fm->wd, band, w, X0, &stm);
    g_owY0 = 0; g_owBand = 0;
    memcpy(g_wipeOn, wipeSave, sizeof wipeSave);
    for (int r = 0; r < rows; r++) {                   // (the band's row r: the moved picture's row r - y0)
      const int my = r - y0, ty = side ? vy + CAMH + r : r;
      uint8_t* o = g_tallPic + (size_t)ty * w * 3;
      const uint8_t* q = band + (size_t)my * w * 3;
      if (bright <= 0) { memset(o, 0, (size_t)w * 3); continue; }
      if (bright >= 15) memcpy(o, q, (size_t)w * 3);
      else for (int i = 0; i < w * 3; i++) o[i] = (uint8_t)(q[i] * bright / 15);
      const int ny = side ? CAMH - 1 : 0;              // (the curtain: its nearest line's, across the width)
      if (g_wipeOn[ny]) {
        int L0 = wideWipeEdge(g_wipeL[ny], w), R0 = wideWipeEdge(g_wipeR[ny], w);
        if (w == CAMW) { L0 = g_wipeL[ny]; R0 = g_wipeR[ny]; }
        for (int x = L0 < 0 ? 0 : L0; x <= R0 && x < w; x++) memcpy(o + (size_t)x * 3, bd, 3);
      }
    }
  }
  return 1;
}
// Where the game's 224 lines stand in the H-line picture: the vertical twin of fieldWideViewX (the Steam release's clamp,
// turned vertical). The view is centred on the ROM's camera and the picture is held inside the room's vertical scroll
// mask, so a room's top and bottom stand at the screen's edges; a room shorter than the picture is held at its middle
// (the bands past its top and bottom: fieldTallRows). A room as tall as its map wraps: centred. The ROM's camera is
// untouched: only the view moves in the picture.
static int fieldTallViewY(const Field* f, int H, int camy) {
  const int m0 = (H - CAMH) / 2, m1 = H - CAMH - m0;
  if (f->my1 - f->my0 > f->H) return m0;
  const int lo = f->my0 + m0, hi = f->my1 - CAMH - m1;
  const int shown = lo > hi ? (lo + hi) >> 1 : camy < lo ? lo : camy > hi ? hi : camy;
  const int vy = camy - shown + m0;
  return vy < 0 ? 0 : vy > H - CAMH ? H - CAMH : vy;
}
// The objects in the extra lines (a mod, R3): the band of `rows` picture lines from row `top` (above the view, or below
// it), drawn over the band's map the way the sides draw the objects past the view (fieldWideLatchFrame): from the sprite
// sheets, picture only. An object the ROM draws this frame (its draw gate, actorAf; the lead's $0F01) shows the frame
// the view shows, so a sprite crossing the view's edge goes on whole; one outside the ROM's window ($1B00 bit 7 clear:
// C0/A88D latches only near the view) is animated by its own playback (tallPlay), as the sides' are, and nothing is
// written. Its colours are its OBJ palette row ($0F81,X), its halves' priorities the stored pair $0C00 / $0C01: a
// priority-0/1 half loses to BG1/BG2 where the bake's level says so (the stencil), and BG1/BG2's priority tiles and
// BG3's priority-1 pixels go back over a sprite after (the foreground pass) unless a priority-3 half is in front. The
// order: the OAM priority group, then Y (the draw list of the view is the ROM's; past it this is the sheet drawer's).
static void fieldTallSprites(FieldMain* fm, int w, int vy, int top, int rows) {
  if (rows <= 0 || !fm->f.vm || !fm->f.prio) return;
  if (rows > CAMH) rows = CAMH;
  static uint8_t band[FIELD_WMAX * CAMH * 3], front[FIELD_WMAX * CAMH], drawn[FIELD_WMAX * CAMH];
  const int cx = fm->mot->camX, by = fm->mot->camY + top - vy;   // (the band's row 0 in the map)
  memset(band, 0, (size_t)w * CAMH * 3);
  memcpy(band, g_tallPic + (size_t)top * w * 3, (size_t)w * rows * 3);
  memset(front, 0, (size_t)w * CAMH); memset(drawn, 0, (size_t)w * CAMH);
  const uint8_t* w7 = CtSceneMem7E(fm->f.vm);
  int ord[64], key[64], n = 0;
  for (int o = 0; o < fm->nact && o < 64; o++) {
    int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);
    if (!pl || sp < 0) continue;
    if (o != fm->pObj) {
      int cls = w7[0x1100 + o * 2], vis = w7[0x1A81 + o * 2];
      if (cls == 7 || cls == 8 || (cls & 0x80) || !vis || (vis & 0x80)) continue;
    } else if (CtSceneActorCount(fm->f.vm) > 1 && CtSceneActorHidden(fm->f.vm, o)) continue;
    const int sx = ax - cx, sy = ay - by;
    if (sx < -48 || sx >= w + 48 || sy < -8 || sy >= rows + CT_SPR_H) continue;   // (its sprite cannot reach the band)
    int k = fieldPrioLayer(CtSceneActorPrio(fm->f.vm, o)) * 0x10000 + (ay & 0xFFFF), j = n++;
    for (; j > 0 && key[j - 1] > k; j--) { ord[j] = ord[j - 1]; key[j] = key[j - 1]; }
    ord[j] = o; key[j] = k;
  }
  if (!n) return;
  const int fw0 = g_fw; CtMotFrame* mot0 = g_mot; uint8_t* palMask0 = g_bObjPalMask;
  const int subOn0 = g_objSubOn, noScr0 = g_objNoScreen, win0 = g_bgWinOn, win30 = g_bg3WinOn;
  uint8_t* const pal = g_tallPal + (size_t)top * w;   // (the band's rows of the palette record)
  g_fw = w; g_mot = NULL; g_bObjPalMask = pal; g_objSubOn = 0; g_objNoScreen = 0;
  g_bgWinOn = 0; g_bg3WinOn = 0;                     // (the windows' lines are the view's: the band's map took its nearest)
  int lw = 0, lh = 0; const uint8_t* ml = NULL; const uint8_t* sl = NULL;
  const uint8_t* lc = fm->f.sd ? CtFieldSceneCoverage(fm->f.sd, &lw, &lh) : NULL;
  if (!(lc && lw == fm->f.W && lh == fm->f.H && CtFieldSceneObjLevels(fm->f.sd, &ml, &sl))) ml = NULL;
  CtStencilSrc st = { fm->f.base, fm->f.W, fm->f.H, cx, by, w, rows, ml };
  for (int q = 0; q < n; q++) {
    const int o = ord[q];
    int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);
    int af = o == fm->pObj ? (w7[0x0F01 + o * 2] != 0xFF ? w7[0x0F01 + o * 2] : 0) : fm->actorAf[o];
    if (af < 0) {                                    // (outside the ROM's window: picture only)
      int am, ai, ail, alp, ast, agen = CtSceneActorAnim(fm->f.vm, o, &am, &ai, &ail, &alp, &ast);
      uint32_t al = 0; const uint8_t* an = CtAssetGet(&fm->assets, CT_ASSET_SPRITEANIM, (uint32_t)sp, &al);
      af = an ? animTickActor(&fm->tallPlay[o], an, al, am, ai, ail, alp, ast, agen, CtSceneActorMoving(fm->f.vm, o), 0,
                              CtSceneActorMoveAnim(fm->f.vm, o), fa, NULL) : 0;
    } else memset(&fm->tallPlay[o], 0, sizeof fm->tallPlay[o]);
    const int tp = (w7[0x0C00 + o * 2] >> 4) & 3, bp = (w7[0x0C01 + o * 2] >> 4) & 3;
    const uint8_t* shadow = g_fieldCgram + 0x100 + ((w7[0x0F81 + o * 2] >> 1) & 7) * 32;
    drawSprite(&fm->assets, band, fm->sidx, fm->spal, sp, af, ax - cx, ay - by, front, tp, bp, 0, 0, 0, 0, 0, NULL, 0,
               drawn, shadow, &st);
  }
  g_fw = fw0; g_mot = mot0; g_bObjPalMask = palMask0; g_objSubOn = subOn0; g_objNoScreen = noScr0;
  g_bgWinOn = win0; g_bg3WinOn = win30;
  int wm0, wm1; fieldWideMask(&fm->f, w, &wm0, &wm1);
  for (int y = 0; y < rows; y++)                     // the foreground pass over the sprites, then the band back
    for (int x = 0; x < w; x++) {
      const size_t i = (size_t)y * w + x;
      if (!drawn[i]) continue;
      const int ux = cx + x, uy = by + y;
      if (uy < fm->f.my0 || uy >= fm->f.my1) continue;   // (past the room's edge: no map there)
      if (wm0 > -(1 << 29) && (ux < wm0 || ux >= wm1)) continue;
      const size_t bo = fieldBaseAt(&fm->f, ux, uy);
      if ((fm->f.prio[bo] && !front[i]) || (ml && ml[bo] == 4)) { memcpy(band + i * 3, fm->f.base + bo * 3, 3); pal[i] = 0xFF; }
    }
  memcpy(g_tallPic + (size_t)top * w * 3, band, (size_t)w * rows * 3);
}
// The extra lines of this frame's picture (`shown`, w wide: the widescreen's assembly or the 256 view), into g_tallPic:
// the room's map rows above and below the view from the baked canvas (the layers as composed) and the objects over them
// (fieldTallSprites);
// past the room's left or right edge what the sides show there (fieldWideSides: a background going on, the Steam
// margins, else black); past its top or bottom the same rule, or black (settings.h tallEdgeBlack). Under the frame's
// brightness. The per-line effects (R4) take the nearest line's entry, as the sides take the nearest column's: window 1
// on BG1/BG2 (the iris) or on BG3 -- inside it the compose without those layers, g_tallWinPic --, the colour window's
// math, the wipe's curtain (its columns scaled to the width, as fieldWideAssemble does), BG3's line scroll (the bake's
// rows run over the extra lines, fieldPictureFrame). Returns 1 when the lines were drawn (the frame's g_tallNext).
static int fieldTallRows(FieldMain* fm, const uint8_t* shown, int w) {
  const int H = hostPicH();
  if (H <= CAMH || w > FIELD_WMAX || !fm->f.base || !fm->f.sd || !fm->mot || fm->f.W <= 0 || fm->f.H <= 0) return 0;
  const size_t n = (size_t)w * H * 3;
  if (g_tallN < n) { free(g_tallPic); g_tallPic = (uint8_t*)malloc(n); g_tallN = g_tallPic ? n : 0; }
  if (!g_tallPic) return 0;
  const int bt = fm->battlePhase;                    // (a fight, R6: its arena is the room's map at the fight's camera)
  const int cx = bt ? fm->camx - (w > CAMW && w == g_bwW ? g_bwX : 0) : fm->mot->camX;   // (the picture's column 0 and
  const int cy = bt ? fm->camy : fm->mot->camY;                                          //  the view's row 0, in the map)
  const int vy = fieldTallViewYOf(fm, H);
  g_tallW = w; g_tallH = H; g_tallVy = vy;
  memcpy(g_tallPic + (size_t)vy * w * 3, shown, (size_t)w * CAMH * 3);
  const int bright = fieldTallBright(fm);
  const int winOn = !bt && (g_bgWinOn || g_bg3WinOn) && g_tallWinPic && !tallNoFx();   // (window 1 on BG1/BG2 or on BG3: its nearest line)
  int shk[2][2] = { { 0, 0 }, { 0, 0 } };            // (a fight's shake: the nearest arena row's scroll, each band its own)
  if (bt && fm->arenaShift)
    for (int side = 0; side < 2; side++)
      for (int k = 0; k < CAMH; k++) { const int y = side ? CAMH - 1 - k : k;
        if (arenaRow[y] == 3) { shk[side][0] = arenaD[y * 4]; shk[side][1] = arenaD[y * 4 + 1]; break; } }
  int wm0, wm1; fieldWideMask(&fm->f, w, &wm0, &wm1);
  const int wrapX = wm0 < -(1 << 29), wrapY = fm->f.my1 - fm->f.my0 > fm->f.H;
  const FieldWideExtPic* wext = w > CAMW ? fieldWideExtPic(&fm->f) : NULL;
  if (wext) { wm0 = fm->f.mx0; wm1 = fm->f.mx1; }
  static CtSceneLayers L; int det = fieldBeyondLayers();   // (past an edge: the layers scrolling on their own)
  if (!CtFieldSceneLayers(fm->f.sd, &L)) { det = 0; wext = NULL; }
  int detL = det, detR = det;
  if (!wext) { int cv = fieldSteamCovers(fm->f.loc); if (cv & 1) detL = 0; if (cv & 2) detR = 0; }
  const int detV = CtSettingsGet()->tallEdgeBlack ? 0 : det;
  uint8_t bd[3]; fieldBackdropRgb(bd);
  for (int c = 0; c < 3; c++) bd[c] = (uint8_t)(bright >= 15 ? bd[c] : bright <= 0 ? 0 : bd[c] * bright / 15);
  int bcvW = 0, bcvH = 0; const uint8_t* bcvs = bt ? CtFieldSceneCoverage(fm->f.sd, &bcvW, &bcvH) : NULL;   // (a fight's: the
  if (bcvs && (bcvW <= 0 || bcvH <= 0)) bcvs = NULL;                                                          //  arena's layers)
  for (int r = 0; r < H; r++) {
    if (r == vy) { r += CAMH - 1; continue; }
    uint8_t* o = g_tallPic + (size_t)r * w * 3;
    memset(g_tallPal + (size_t)r * w, 0xFF, (size_t)w);
    memset(g_tallMap + (size_t)r * w, 0, (size_t)w);
    if (bright <= 0) { memset(o, 0, (size_t)w * 3); continue; }
    const int sd = r > vy, uy = cy + r - vy + shk[sd][1], inY = wrapY || (uy >= fm->f.my0 && uy < fm->f.my1), ny = r < vy ? 0 : CAMH - 1;
    for (int x = 0; x < w; x++) {
      const int ux = cx + x + shk[sd][0], inX = wrapX || (ux >= wm0 && ux < wm1);
      uint8_t* d = o + (size_t)x * 3;
      if (bt) g_tallCov[(size_t)r * w + x] = (inX && inY && bcvs) ? bcvs[(size_t)((uy % bcvH + bcvH) % bcvH) * bcvW + (size_t)((ux % bcvW + bcvW) % bcvW)] : 0;
      if (inX && inY) { const size_t bo = fieldBaseAt(&fm->f, ux, uy); g_tallMap[(size_t)r * w + x] = 1;
                        memcpy(d, (winOn && bgWinIn(x, ny) ? g_tallWinPic : fm->f.base) + bo * 3, 3); }
      else {
        const int dS = !inY ? detV : ux < wm0 ? detL : detR;
        uint8_t ext[3]; int el = 0;
        if (wext && inY) el = fieldWideExtPixel(wext, ux, uy, fm->mot->o2x, fm->mot->o2y, !(det & 2), ext);
        if (el) memcpy(d, ext, 3);
        else if (dS) fieldBeyondPixel(&L, dS, ux, uy, fm->mot->o2x, fm->mot->o2y, fm->mot->o3x, fm->mot->o3y, d);
        else if (wext && inY && fieldWideExtInCols(wext, ux)) fieldBackdropRgb(d);
        else memset(d, 0, 3);
      }
    }
  }
  if (bt && bcvs && bright > 0 && !tallNoFx() && w == g_bwW) {   // a fight's own effects (a spell's window, its colour math, BG3):
    for (int r = 0; r < H; r++) {                    //  the arena row nearest the band's edge, as the sides beside the HUD take it
      if (r == vy) { r += CAMH - 1; continue; }
      uint8_t* row = g_tallPic + (size_t)r * w * 3;
      CtBattleFxBandRow(row, w, g_tallCov + (size_t)r * w, &fm->liveHost, g_bwX, r - vy, r > vy);
      battleCritFlashRenderN(row, (size_t)w, &fm->liveHost);
    }
  }
  static int noObj = -1; if (noObj < 0) noObj = getenv("CT_TALL_NOOBJ") ? 1 : 0;   // (measurement: the lines without them)
  if (bright > 0 && !noObj && !bt) {                // the objects over them (R3), before the brightness (a fight's: not yet)
    fieldTallSprites(fm, w, vy, 0, vy);
    fieldTallSprites(fm, w, vy, vy + CAMH, H - vy - CAMH);
  }
  int cvW = 0, cvH = 0; const uint8_t* cvs = fieldColPassOn() ? CtFieldSceneCoverage(fm->f.sd, &cvW, &cvH) : NULL;
  if (cvs && cvW > 0 && cvH > 0 && bright > 0 && !tallNoFx() && !bt) {   // the colour math, a line at a time on its nearest
                                                    //   line's window, on the map's pixels and the objects over them
    const int16_t l0 = g_colWinL[0], r0 = g_colWinR[0]; const int subOn0 = g_objSubOn, layOn0 = g_bgWinLayOn, fw0 = g_fw;
    g_objSubOn = 0; g_bgWinLayOn = 0; g_fw = w;
    for (int r = 0; r < H; r++) {
      if (r == vy) { r += CAMH - 1; continue; }
      const int ny = r < vy ? 0 : CAMH - 1;
      g_colWinL[0] = g_colWinL[ny]; g_colWinR[0] = g_colWinR[ny];
      static uint8_t keep[CT_MOT_W * 3]; uint8_t* row = g_tallPic + (size_t)r * w * 3;
      memcpy(keep, row, (size_t)w * 3);
      fieldColWindowApply(row, w, 1, g_tallPal + (size_t)r * w, cvs, cvW, cvH, cx, cy + r - vy, fm->f.sd);
      for (int x = 0; x < w; x++)                    // (past an edge: no map, so none of its math)
        if (!g_tallMap[(size_t)r * w + x] && g_tallPal[(size_t)r * w + x] == 0xFF) memcpy(row + (size_t)x * 3, keep + (size_t)x * 3, 3);
      g_colWinL[0] = l0; g_colWinR[0] = r0;
    }
    g_objSubOn = subOn0; g_bgWinLayOn = layOn0; g_fw = fw0;
  }
  for (int r = 0; r < H; r++) {
    if (r == vy) { r += CAMH - 1; continue; }
    uint8_t* o = g_tallPic + (size_t)r * w * 3;
    if (bright <= 0) continue;
    if (bright < 15) for (int i = 0; i < w * 3; i++) o[i] = (uint8_t)(o[i] * bright / 15);
    const int ny = r < vy ? 0 : CAMH - 1;           // (the wipe: its nearest line's window, across the width)
    if (g_wipeOn[ny]) {
      int L0 = wideWipeEdge(g_wipeL[ny], w), R0 = wideWipeEdge(g_wipeR[ny], w);
      if (w == CAMW) { L0 = g_wipeL[ny]; R0 = g_wipeR[ny]; }
      for (int x = L0 < 0 ? 0 : L0; x <= R0 && x < w; x++) memcpy(o + (size_t)x * 3, bd, 3);
    }
  }
  fieldTallBoxPlace(fm, g_tallPic, w, 1);           // (a box's lines that stand in the extra lines, R5)
  return 1;
}

// main()'s frame loop, the block under `if (fm->wideW > CAMW)`: moved out unchanged (D8).
static void fieldWideSides(FieldMain* fm) {
  int wm0, wm1; fieldWideMask(&fm->f, fm->wideW, &wm0, &wm1);
  const FieldWideExtPic* wext = fieldWideExtPic(&fm->f);   // (the Steam margins, a mod: they take the room's edge back)
  // A room as wide as its map (fieldWideMask: it wraps) keeps the map going where the margins draw nothing: their
  // pixels go over it, as over the black of a room inside a larger map.
  const int wrapRoom = wm0 < -(1 << 29);
  if (wext) { wm0 = fm->f.mx0; wm1 = fm->f.mx1; }
  static CtSceneLayers beyondL; int det = 0;     // (past the edge: the layers scrolling on their own -- fieldBeyondPixel)
  if (wm0 > -(1 << 29) && fm->f.sd && (det = fieldBeyondLayers()) != 0 &&
      !CtFieldSceneLayers(fm->f.sd, &beyondL)) det = 0;
  int haveL = wext && fm->f.sd && CtFieldSceneLayers(fm->f.sd, &beyondL);   // (the room's layers under / over the margins)
  int wextL = haveL && (fieldBeyondLayers() & 4);   // (the room's BG3 over the margins when it scrolls on its own: fieldWideExtBg3)
  // (each side's: without the margins drawn, a side the Steam release draws over has none -- fieldSteamCovers)
  int detL = det, detR = det;
  if (!wext) { int cv = fieldSteamCovers(fm->f.loc); if (cv & 1) detL = 0; if (cv & 2) detR = 0; }
  // (...and with them drawn, such a side has none past their own columns: a 16:9 side ends inside them, a 21:9 one
  //  goes past them)
  int cutL = -(1 << 30), cutR = 1 << 30; g_wideCut = 0;
  if (wext) { int cv = fieldSteamCovers(fm->f.loc), lo, hi; fieldWideExtCols(wext, &lo, &hi);
              if (cv & 1) { g_wideCut |= 1; cutL = lo; }
              if (cv & 2) { g_wideCut |= 2; cutR = hi; } }
  g_wideCutL = cutL; g_wideCutR = cutR;
  g_wideBeyond = detL | (detR << 8);
  for (int y = 0; y < fm->ch; y++)
    for (int x = 0; x < fm->wideW; x++) {
      if (x == fm->wideX) x += CAMW;
      if (x >= fm->wideW) break;
      int ux = fm->camx + x;
      if (ux >= wm0 && ux < wm1) continue;
      uint8_t* d = fm->fb + ((size_t)y * fm->wideW + x) * 3;
      uint8_t ext[3]; int el = wext ? fieldWideExtPixel(wext, ux, fm->camy + y, fm->mot->o2x, fm->mot->o2y, !(det & 2), ext) : 0;
      if (el && wext->fill) {                      // a fill: the room's own continuation first (FieldWideExtPic)
        if (wrapRoom) continue;
        if (det) { uint8_t bp[3]; int b = fieldBeyondPixel(&beyondL, det, ux, fm->camy + y, fm->mot->o2x, fm->mot->o2y, fm->mot->o3x, fm->mot->o3y, bp);
                   if (b) { memcpy(d, bp, 3); fm->mot->own[y * fm->wideW + x] = (uint8_t)(b == 2 ? CT_MOT_BG2 : b == 4 ? CT_MOT_BG3 : CT_MOT_BG1); continue; } }
      }
      if (el) {                                    // a sprite stands over the margins' low layer, under the high one
        int own = fm->mot->own[y * fm->wideW + x];
        if ((own & 0x7F) >= CT_MOT_SPR && ((el & 9) || (own & CT_MOT_FRONT))) continue;
        memcpy(d, ext, 3);
        if (wextL) fieldWideExtBg3(&beyondL, ux, fm->camy + y, fm->mot->o3x, fm->mot->o3y, d);
        fm->mot->own[y * fm->wideW + x] = CT_MOT_FIXED; fm->mot->world[y * fm->wideW + x] = (el & 8) ? 2 : 1; continue;
      }
      if (wrapRoom) continue;                      // (the map wrapping, as the composition drew it)
      const int detS = ux < wm0 ? (ux < cutL ? 0 : detL) : (ux >= cutR ? 0 : detR);
      if (detS) { int b = fieldBeyondPixel(&beyondL, detS, ux, fm->camy + y, fm->mot->o2x, fm->mot->o2y, fm->mot->o3x, fm->mot->o3y, d);
                 fm->mot->own[y * fm->wideW + x] = (uint8_t)(b == 2 ? CT_MOT_BG2 : b == 4 ? CT_MOT_BG3 : CT_MOT_BG1); }
      // (past the margins' own columns, the room's end: black, since the room's BG2 going on there would show the
      //  room's other end)
      else if (wext && fieldWideExtInCols(wext, ux)) {   // (under the margins where they draw nothing: the room's BG2 going on,
        int b = haveL ? fieldBeyondPixel(&beyondL, 2, ux, fm->camy + y, fm->mot->o2x, fm->mot->o2y, fm->mot->o3x, fm->mot->o3y, d) : 0;   //  else
        if (!b) fieldBackdropRgb(d);                //  the backdrop. The frames between take the BG2 pixel at BG2's
        //  place at t and the backdrop where it is)
        fm->mot->own[y * fm->wideW + x] = CT_MOT_FIXED; fm->mot->world[y * fm->wideW + x] = b ? 2 : 0;
      }
      else { memset(d, 0, 3); fm->mot->own[y * fm->wideW + x] = CT_MOT_BG1; }
    }
  fm->mot->mx0 = wrapRoom ? -(1 << 30) : wm0; fm->mot->mx1 = wrapRoom ? 1 << 30 : wm1;   // (the frames between: no edge in a
                                                                                    //  wrapping room, the margins fixed)
  for (int y = 0; y < fm->ch; y++) memcpy(fm->fbView + (size_t)y * CAMW * 3, fm->fb + ((size_t)y * fm->wideW + fm->wideX) * 3, (size_t)CAMW * 3);
  fm->fb = fm->fbView; fm->camx += fm->wideX;
}

// main()'s frame loop, the block under `if (fm->selftest && !fm->worldTest && fm->frameNo >= fm->selftestFrames)`: moved out unchanged (D8).
static void fieldSelftestEnd(FieldMain* fm) {
  if (getenv("CT_MENUSFX_COUNT")) {                  // one summary, at the end -- see the tallies' note
    printf("menusfx-count: %d post(s) from %d row change(s)\n", g_menuSfxPosts, g_menuSfxMoves);
    if (g_nameSfxSeen) {                             // the naming screen's own tally, on its own line:
      printf("namesfx-count: %d post(s) from %d event(s), %d silent\n",   // posts / sounding events /
             g_nameSfxPosts, g_nameSfxEvents, g_nameSfxSilent);           // deliberate ROM silences
      // A reject does not close the screen (C2/E231 BNE ->E22B RTS), so whether the modal is still
      // up at the last frame is the reject's other half, pinned with the sound.
      if (fm->nameId >= 0)
        printf("namesfx-open: screen STILL OPEN at the last frame, committed name '%s'\n",
               CtGetName(fm->nameId));
    }
    if (g_mnSfxSeen)                                   // a run that closed the menu ends here instead
      printf("menusfx-menu-count: %d post(s) from %d event(s), %d silent\n",
             g_mnSfxPosts, g_mnSfxEvents, g_mnSfxSilent);
  }
  uint32_t fnv = 2166136261u; for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fnv = (fnv ^ fm->fb[i]) * 16777619u;
  { // The V-IRQ blank's own signature (field_irq_blank.md): lines 211..223 black, line 210 not, so a
    // check can pin the line, which a whole-frame hash cannot name.
    int blk = 1, nb210 = 0;
    for (size_t k = (size_t)211 * CAMW * 3; k < (size_t)CAMH * CAMW * 3; k++) if (fm->fb[k]) { blk = 0; break; }
    for (size_t k = (size_t)210 * CAMW * 3; k < (size_t)211 * CAMW * 3; k++) if (fm->fb[k]) { nb210 = 1; break; }
    printf("selftest: irqblank rows211-223=%s row210=%s\n", blk ? "black" : "DRAWN", nb210 ? "drawn" : "BLACK");
  }
  { const uint8_t* iw = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;   // the iris: its bytes and the window the host clips with
    int t = -1, b = -1, wl = 0, wr = -1;
    for (int y = 0; g_bgWinOn && y < CAMH; y++) if (g_bgWinL[y] <= g_bgWinR[y]) { if (t < 0) t = y; b = y;
      if (g_bgWinR[y] - g_bgWinL[y] > wr - wl) { wl = g_bgWinL[y]; wr = g_bgWinR[y]; } }
    printf("selftest: iris on=%d state=%d $013A-$013D=%02X %02X %02X %02X rows %d..%d widest %d..%d\n", g_bgWinOn,
           iw ? iw[0x0139] : -1, iw ? iw[0x013A] : 0, iw ? iw[0x013B] : 0, iw ? iw[0x013C] : 0, iw ? iw[0x013D] : 0, t, b, wl, wr);
  }
  // `textbox=` reports what is on screen, so a dismissed box still parking the VM through its close
  // ramp (CtSceneAdvance) reads 0 here, the same adjustment the render path makes.
  int tbT = 0, tbI = 0, tb = fm->f.vm ? CtSceneTextbox(fm->f.vm, &tbT, &tbI) : 0;
  if (tb && CtSceneTextboxUnparking(fm->f.vm)) tb = 0;
  int tbc = fm->f.vm ? CtSceneTextboxChoice(fm->f.vm) : 0;
  int prc = 0; if (fm->f.prio) for (size_t i = 0; i < (size_t)fm->f.W * fm->f.H; i++) prc += fm->f.prio[i];
  // The lead's OAM priority as the player render draws it: its stored pair $0C00/$0C01 (the foot-tile rule is the
  // fallback without a scene).
  int tf0, bf0; footPrio(&fm->f.C, (int)fm->px, (int)fm->py, &tf0, &bf0);
  if (fm->f.vm && CtSceneActorCount(fm->f.vm) > 1) { const uint8_t* w7 = CtSceneMem7E(fm->f.vm);
    tf0 = (w7[0x0C00 + fm->pObj * 2] & 0x30) == 0x30; bf0 = (w7[0x0C01 + fm->pObj * 2] & 0x30) == 0x30; }
  // CT_SOLIDLIVE: is the object-solid path still reached? --sweepsolid grades the decision;
  // this pins that the engine gets there at all (see the liveness note in ct_vm.c).
  if (fm->f.vm && getenv("CT_SOLIDLIVE")) { int g = 0, d = 0, n = CtSceneSolidLive(&g, &d);
    printf("solidlive: scene %d entered=%d gated=%d reached=%d deflected=%d\n", fm->scene, n, g, n - g, d); }
  int nmId = fm->f.vm ? CtSceneNaming(fm->f.vm) : -1;
  printf("selftest: scene %d naming=%d name='%s'%s, %d NPCs, player (%d,%d) cam(%d,%d) f%d topF=%d botF=%d, textbox=%d idx=%d choice=%d sel=%d page=%d/%d reveal=%d fgpx=%d fgskip=%d -> %dx%d fnv32=%08X\n",
         fm->scene, nmId, nmId >= 0 ? CtGetName(nmId) : "",
         fm->haveFlags ? " [flags]" : "", fm->n - 1, (int)fm->px, (int)fm->py, fm->camx, fm->lastCamY, fm->pfac, tf0, bf0, tb, tbI, tbc, fm->choiceSel, fm->tbPage, fm->tbN, fm->tbReveal, prc, fm->fgSkipped, CAMW, CAMH, fnv);
  // The lead's anim state at capture: the tile-mode side-channel $1D34 that C0/9E84's first arm
  // reads (bit 2 = ladder, C0/9BDD), the $1680 mode it chose, and the assembly frame that reached
  // the compositor, so the ladder climb ($1D34=04 -> mode $1B -> frames 68-6B) is gradable headlessly.
  { int po_ = fm->f.vm ? CtScenePlayerObj(fm->f.vm) : -1; int f16 = (po_ >= 0) ? CtSceneMem7E(fm->f.vm)[0x1600 + po_ * 2] : -1;
    printf("selftest: playeranim $1D34=%02X mode=%02X af=%d lead$1600=%02X\n", g_collRam[0x1D34], fm->pAnimMode, fm->pLastAf, f16 & 0xFF); }
    // The party, read back: each follower's position/facing and the velocity ring's head + cursors
    // ($01AB/$01AC/$01AD), which a whole-frame hash names neither of (party_follower_ring.md; op 0xDA's
    // ring reset in ct_vm.c).
    if (fm->f.vm) { const uint8_t* pw = CtSceneMem7E(fm->f.vm);
      printf("selftest-party: ring=%02X/%02X/%02X", pw[0x01AB], pw[0x01AC], pw[0x01AD]);
      for (int o = 0; o < CtSceneActorCount(fm->f.vm); o++) {
        int md = CtSceneActorMode(fm->f.vm, o);
        if (md != 1 && md != 2) continue;
        int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);
        printf(" fol%d=obj%d(%d,%d)f%d", md, o, ax, ay, fa);
      }
      printf("\n"); }
  // CT_BAGDUMP: the shared inventory + the purse ($7E:2400 ids, $7E:2500 counts, C1/D005; $7E:2C53 the 24-bit LE gold,
  // C1/D0A2): the output of the seven script opcodes that call $C1:8003 (0xC7/0xC9/0xCA/0xCB items, 0xCC/0xCD/0xCE
  // gold; move.c CtVmItemFamily); famops counts the ops that ran.
  // CT_OBJDUMP=<n>: per object, $7E:1600,X (facing) and $7E:1801,X / $7E:1881,X (tile x/y), obj*2 strided: what the
  // face-toward ops 0xA8/0xA9 and the party-slot table $0197 produce.
  if (fm->f.vm && getenv("CT_OBJDUMP")) {
    const uint8_t* s7 = CtSceneMem7E(fm->f.vm);
    int nobj = atoi(getenv("CT_OBJDUMP")); if (nobj <= 0 || nobj > 64) nobj = 8;
    printf("objs:");
    for (int k = 0; k < nobj; k++)
      printf(" %d=f%d(%d,%d)", k, s7[0x1600 + k * 2], s7[0x1801 + k * 2], s7[0x1881 + k * 2]);
    printf("  slots=%02X/%02X/%02X\n", s7[0x0197], s7[0x0199], s7[0x019B]);
  }
  costSig("end", fm->frameNo, 0);                    // (CT_COSTSIG: the run's last state, for a drive with no load)
  if (fm->f.vm && getenv("CT_BAGDUMP")) {
    extern int g_ctVmItemOps, g_ctVmPartyOps;  // src/ct_vm.c -- how many family ops actually ran
    const uint8_t* s7 = CtSceneMem7E(fm->f.vm);
    int nslot = atoi(getenv("CT_BAGDUMP")); if (nslot <= 0 || nslot > 32) nslot = 8;
    printf("bag:");
    for (int k = 0; k < nslot; k++) printf(" %02X:%02X", s7[0x2400 + k], s7[0x2500 + k]);
    printf("  gold=%ld famops=%d\n", (long)(s7[0x2C53] | (s7[0x2C54] << 8) | ((long)s7[0x2C55] << 16)),
           g_ctVmItemOps);
    // ...and the other family's stores: the active roster $7E:2980-82, the reserve roster $7E:2983-88,
    // and each active member's live HP/MP out of its $2600 sheet (+3/+0x3F = cur/max HP, +7/+9 = cur/max
    // MP, 0x50 stride): what ops 0xF8/0xF9/0xFA (heal), 0xD0/0xD1 (roster) and 0xCF (has-character)
    // move. partyops counts the ops that ran, as famops does for the bag.
    printf("party: %02X%02X%02X res=%02X%02X%02X%02X%02X%02X",
           s7[0x2980], s7[0x2981], s7[0x2982],
           s7[0x2983], s7[0x2984], s7[0x2985], s7[0x2986], s7[0x2987], s7[0x2988]);
    for (int q = 0; q < 3; q++) {
      int pid = s7[0x2980 + q]; if (pid & 0x80) continue;
      const uint8_t* sh = s7 + 0x2600 + (size_t)(pid & 7) * 0x50;
      printf(" %d:%d/%d,%d/%d", pid & 7, sh[3] | (sh[4] << 8), sh[0x3F] | (sh[0x40] << 8),
             sh[7] | (sh[8] << 8), sh[9] | (sh[10] << 8));
    }
    printf("  partyops=%d\n", g_ctVmPartyOps);
  }
  if (fm->shot) { FILE* fp = fopen(fm->shot, "wb"); if (fp) { uint32_t w = CAMW, h = CAMH; fwrite(&w, 4, 1, fp); fwrite(&h, 4, 1, fp); fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); } }
  if (dbg.tbTrace)
    printf("tbtrace-sum: boxes=%d windows=%d reopen=%d\n", g_tbBoxes, g_tbWindows, g_tbReopen);
  fm->running = 0;
}

// main()'s frame loop, the block under `if (fm->seqId >= 0 && fm->seqOpen != 0)`: moved out unchanged (D8).
static void fieldSeqFrame(FieldMain* fm, Field* fq, uint8_t* fb) {
  memset(fb, 0, (size_t)CAMW * CAMH * 3);
  // The title is an animation: sequence 2 runs the overlay's own machine (the mode-7 pendulum swing, the clock
  // spiralling out of its bob, the letters sliding out, the switch to mode 2, the TRIGGER logo scrolling in on an
  // offset-per-tile ripple and the copyright fading up: about 1990 frames; title_intro.md). Start skips out at any
  // point: $7F0060 on the next frame and the done flag $7E:0000 sixteen frames later (boot_loader.md sec. 3.2).
  int drewSwing = 0;
  if (fm->seqId == 2) {
    if (fm->seqHold > 0) {
      // still inside $7E:5978's own run: the tasks are installed but the NMI is not enabled,
      // so nothing ticks and the screen stays black (the fb was cleared just above).
      fm->seqHold--;
      drewSwing = 1;
    } else {
      drewSwing = 1;
      // One NMI, in the ROM's order: the vblank hooks latch the shadows this frame renders with,
      // and only then do the tasks run (leaving the next frame's cells behind). So the tick comes
      // before the render, and the render draws the latch.
      seqNmiCount();                                   // C3/090F INC $08, inside the NMI
      CtTitleIntroTick(&titleIntro);
      CtTitleIntroRender(&titleIntro, fb, CAMW, CAMH);
      hostTitleDrew(&titleIntro);
      { static int bt = -1, lastBri = -1; if (bt < 0) bt = getenv("CT_SEQBRITRACE") ? 1 : 0;   // (CT_SEQBRITRACE, the title's)
        if (bt && titleIntro.bri != lastBri) { lastBri = titleIntro.bri; printf("seqbri: f%d $038D=%02X\n", fm->frameNo, lastBri); } }
      if (fm->selftest && fm->introShot != titleIntro.frame &&
          (titleIntro.frame == 0 || titleIntro.frame == 100 || titleIntro.frame == 400 ||
           titleIntro.frame == CtTitleIntroFrames() - 1)) {
        fm->introShot = titleIntro.frame;
        uint32_t af = 2166136261u;
        for (size_t k = 0; k < (size_t)CAMW * CAMH * 3; k++) af = (af ^ fb[k]) * 16777619u;
        printf("title-intro: swing frame %d drawn %dx%d fnv32=%08X\n",
               titleIntro.frame, CAMW, CAMH, af); }
      // CT_INTROSHOT=<path> [+ CT_INTROSHOT_AT=<swing frame>]: dump the composed swing frame to diff it
      // against the oracle's framebuffer at the same frame of the swing (the mode-7 render,
      // title_intro.md sec. 3).
      { const char* ip = getenv("CT_INTROSHOT");
        if (ip) { const char* iat = getenv("CT_INTROSHOT_AT");
          if (!iat || atoi(iat) == titleIntro.frame) {
            FILE* io = fopen(ip, "wb");
            if (io) { uint32_t wh[2] = { (uint32_t)CAMW, (uint32_t)CAMH };
                      fwrite(wh, 4, 2, io); fwrite(fb, (size_t)CAMW * CAMH * 3, 1, io); fclose(io); }
            printf("introshot: swing frame %d -> %s\n", titleIntro.frame, ip);
            if (iat) fm->running = 0; } } }
    }
  } else if (fm->seqOpen > 0 && fm->raceOn) {
    // The race: one NMI of its stage (seq_race.c) with the frame's pad as C3/0A8E reads it ($4218: LakeSnes' serial
    // order turned into the register's word), then its picture as that NMI left the PPU (seq_racepic.c; black while
    // the opening holds).
    drewSwing = 1;
    stageWideBegin(0, 0, NULL);
    if (fm->seqHold > 0) { if (--fm->seqHold == 0) raceSndDeferredFlush(CtWramSys(fieldWram())); }   // still inside C3:0000's opening: no NMI
    else if (!fm->raceEnded) {
      raceSndDeferredFlush(CtWramSys(fieldWram()));   // (an opening with no hold: before the first NMI)
      static const uint16_t map[12] = { 0x8000, 0x4000, 0x2000, 0x1000, 0x0800, 0x0400, 0x0200, 0x0100,
                                        0x0080, 0x0040, 0x0020, 0x0010 };
      uint16_t joy = 0;
      for (int b = 0; b < 12; b++) if (fm->padSerial & (1u << b)) joy |= map[b];
      CtRaceIo rio = raceIoFor(CtWramSys(fieldWram())); rio.pic = &g_stagePic;
      // A post this NMI makes meets the race's own HDMA on the beam (the win's fanfare crosses twenty frames of it).
      if (g_ruleAudio && g_fieldAudio) {
        uint8_t dm[8], bk[8]; uint16_t ad[8];
        for (int c = 0; c < 8; c++) { dm[c] = g_stagePic.ch[c].dmap; ad[c] = g_stagePic.ch[c].aAdr; bk[c] = g_stagePic.ch[c].aBank; }
        CtAudioSetRuleHdmaStage(g_fieldAudio, CtWramSys(fieldWram()), g_stagePic.hdmaen, dm, ad, bk);
      }
      int st = CtRaceStageFrame(CtWramSys(fieldWram()), joy, &rio);
      if (g_ruleAudio && g_fieldAudio) CtAudioSetRuleHdma(g_fieldAudio, NULL, 0, 0, 0, -1);   // (back to the mean)
      if (st) fm->raceEnded = st;
      else CtSeqStagePicFrame(&g_stagePic, CtWramSys(fieldWram()), fb);
    }
    stageWideEnd();
  } else if (fm->seqOpen > 0 && fm->endOn) {
    // The ending: one NMI of its stage (seq_ending.c) with the frame's pad, and its picture (entry 10's: black).
    drewSwing = 1;
    // (The widescreen sides leave out each stage's one-screen layers: entry 3's BG1 (or the stage's art draws it);
    //  entry 7's BG1 planet and its sub-screen text sprites (the sides are space); entry 6's BG1 dashboard (the
    //  Steam cockpit walls with the margins); the endings' mode-4 planet (BG1) and credits (BG2). The world
    //  (mode 7) and the clouds (mode 1) go on.)
    stageWideBegin(fm->endOn == 2 ? 1 : fm->endOn == 4 ? 0x11 : fm->endOn == 1 ? 0x03 : 0, fm->endOn == 1 ? 1 << 4 : 0,
                   fm->endOn == 2 ? CtSceneArtEntry3 : fm->endOn == 5 ? CtSceneArtEntry6 : NULL);
    if (fm->seqHold > 0) { if (--fm->seqHold == 0) raceSndDeferredFlush(CtWramSys(fieldWram()));    // still inside C3:0000's opening: no NMI
                       if (fm->endOn == 6) memcpy(fb, g_e5Hold, sizeof g_e5Hold); }   // (entry 5's: the room stays on)
    else if (!fm->endEnded) {
      raceSndDeferredFlush(CtWramSys(fieldWram()));   // (an opening with no hold: before the first NMI)
      static const uint16_t map[12] = { 0x8000, 0x4000, 0x2000, 0x1000, 0x0800, 0x0400, 0x0200, 0x0100,
                                        0x0080, 0x0040, 0x0020, 0x0010 };
      uint16_t joy = 0;
      for (int b = 0; b < 12; b++) if (fm->padSerial & (1u << b)) joy |= map[b];
      CtRaceIo rio = raceIoFor(CtWramSys(fieldWram()));
      int stagePic = (fm->endOn >= 2 && fm->endOn <= 6) || (fm->endOn == 1 && CtEndingPicHas(CtWramSys(fieldWram())[0x0384]));
      if (stagePic) rio.pic = &g_stagePic;                      // entries 3, 4, 7, 6, 5 and the ending's 11 / 14 / 15
      int st = fm->endOn == 2 ? CtEntry3StageFrame(CtWramSys(fieldWram()), joy, &rio)
             : fm->endOn == 3 ? CtEntry4StageFrame(CtWramSys(fieldWram()), joy, &rio)
             : fm->endOn == 4 ? CtEntry7StageFrame(CtWramSys(fieldWram()), joy, &rio)
             : fm->endOn == 5 ? CtEntry6StageFrame(CtWramSys(fieldWram()), joy, &rio)
             : fm->endOn == 6 ? CtEntry5StageFrame(CtWramSys(fieldWram()), joy, &rio)
                          : CtEndingStageFrame(CtWramSys(fieldWram()), joy, &rio);
      if (st) fm->endEnded = st;
      else if (stagePic) { CtSeqStagePicFrame(&g_stagePic, CtWramSys(fieldWram()), fb);
                           if (fm->endOn == 6) { CtEntry5PicIrq(&g_stagePic, fb);   // (its blank runs on below the picture)
                             if (g_seqTallW) memset(g_seqTall + (size_t)g_seqTallTop * g_seqTallW * 3, 0, (size_t)g_seqTallBottom * g_seqTallW * 3); } }   // (entry 5: the field's V-IRQ, line 211)
      else g_seqWideW = g_seqTallW = 0;                 // (a stage without a picture: no sides, no extra lines)
      if (getenv("CT_STAGEPIC_TRACE")) { long sum = 0; for (int i = 0; i < CAMW * CAMH * 3; i++) sum += fb[i];
        fprintf(stderr, "stagepic: f%d end=%d st=%d INIDISP=%02X TM=%02X hdmaen=%02X sum=%ld cg1=%04X\n", fm->frameNo, fm->endOn, st,
                g_stagePic.p.r[0], g_stagePic.p.r[0x2C], g_stagePic.hdmaen, sum, g_stagePic.p.cgram[1]); }
    }
    stageWideEnd();                                     // (entry 3's skip must not reach the gate warp's sides)
  } else if (fm->seqOpen > 0) {
    // Any other ported table entry, on the same engine and in the same order: tick first (the
    // vblank hooks latch what this frame renders with), then draw the latch.
    drewSwing = 1;
    if (fm->seqHold > 0) fm->seqHold--;                         // still inside C3:0000's opening: no NMI, black (fb cleared above)
    else {
      seqNmiCount();                                   // C3/090F INC $08, inside the NMI
      CtTitleIntroTick(&titleIntro);
      CtTitleIntroRender(&titleIntro, fb, CAMW, CAMH);
      hostTitleDrew(&titleIntro);
      // CT_SEQBRITRACE=1: `seqbri: f<N> $038D=<v>` on every change of the entry's brightness (the INIDISP it writes),
      // the like-for-like counterpart of the oracle's `--monitor 7E038D:1 --diff`.
      { static int bt = -1, lastBri = -1; if (bt < 0) bt = getenv("CT_SEQBRITRACE") ? 1 : 0;
        if (bt && titleIntro.bri != lastBri) { lastBri = titleIntro.bri; printf("seqbri: f%d $038D=%02X\n", fm->frameNo, lastBri); } }
    }
  }
  // Event-anchored signature, printed on the first settled frame this stage draws (not at a fixed
  // frame number, which would break when the boot's timing moves): the composed frame's own hash.
  // During the swing this stage draws a different picture every frame, so it is skipped there.
  if (!fm->seqShot && !drewSwing) { fm->seqShot = 1;
    uint32_t sf = 2166136261u;
    for (size_t k = 0; k < (size_t)CAMW * CAMH * 3; k++) sf = (sf ^ fb[k]) * 16777619u;
    printf("sequence: %d drawn %dx%d fnv32=%08X\n", fm->seqId, CAMW, CAMH, sf); }
}

// main()'s frame loop, the block under `if (fm->audio)`: moved out unchanged (D8).
static void fieldAudioFrame(FieldMain* fm, Field* fq) {
  // The mailbox is serviced unconditionally, scene or no scene: $7E belongs to the host for the whole run (fieldWram),
  // and a location change never wipes the page (wram_lifetime.md 1-2). The overworld's own song change (C2/2F25 ->
  // $02AE, C2/3009's region compare) is world.c's (overworld_music.md). CT_MAILTRACE: the mailbox at the moment it is
  // serviced.
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) { uint8_t* mm = CtWramSys(fieldWram());
      static uint32_t last = 0xFFFFFFFFu;         // print on change: a mailbox that reads 00 with its
      uint32_t now = (uint32_t)mm[0x1E00] << 24 | (uint32_t)mm[0x1E01] << 16   // operands still staged is
                   | (uint32_t)mm[0x1E02] << 8  | (uint32_t)mm[0x1E03];        // the eaten-command
      if (now != last) {                                                        // signature, so 00 must be
        last = now;                                                             // printable, not filtered.
        fprintf(stderr, "mailtrace f%d SERVICE inWorld=%d $1E00=%02X %02X %02X %02X buf=%p\n",
                fm->frameNo, fm->inWorld, mm[0x1E00], mm[0x1E01], mm[0x1E02], mm[0x1E03], (void*)mm);
      } } }
  // C2/0454: the overworld post is gated on $1BEC (C2/0458 `LDA $1BEC / BEQ`, C2/045D `LDA #FF / STA $1BEC`, C2/0462
  // `JSL C7/0004`, C2/0466 `STZ $1BEC`; CtWorldSoundRequest, C2/2ED9, sets it to 1), so the gate applies only while
  // inWorld. Not while a stage program owns the SPC (gwN), nor while the menu program runs: its posts are inline
  // (C2/EB03, C2/EB1A) and a throttled one (C2/EB0E BNE) ships nothing. audio_commands.md.
  if (!fm->gwN && !fm->menuPhase)
  { uint8_t* mm = CtWramSys(fieldWram());
    int gated = fm->inWorld;
    // the main loop's C2/0454 does not run while the world's NMI is held in its pass's JSL (owPassHold / owPassResume)
    if (gated && (fm->owPassHold > 0 || fm->owPassResume)) gated = 2;
    // ...nor while the main loop is still inside an earlier post's JSL (owMainStall), nor in its state 3, whose
    // eighteen waits are C2/0346's alone (a request staged then is never posted: the exit's `82` overwrites it)
    if (gated && fm->owMainStall > 0) { gated = 2; if (--fm->owMainStall == 0) mm[0x1BEC] = 0x00; }   // 20466, the JSL back
    else if (gated && (mm[0x027C] == 3 || fm->owExitWait || fm->owExit3Pend)) gated = 2;
    // ...nor after the world's first NMI when the loader turned the NMI on inside a vblank (owEntryEarly, above)
    if (gated == 1 && fm->owEntryEarly && fm->fade != 3) { fm->owEntryEarly = 0; gated = 2; }
    if (gated == 2) {}
    else if (!gated || mm[0x1BEC]) {
      if (gated) mm[0x1BEC] = 0xFF;                 // 2045D
      CtAudioService(fm->audio, mm);                    // 20462
      int fr = 0;
      if (gated && fm->audio && g_ruleAudio) CtAudioLastPostRaster(fm->audio, &fr, NULL, NULL);
      if (gated && fr > 0 && !hostSoundInstant()) fm->owMainStall = fr;   // the JSL crossed `fr` vblanks: the loop is in it
      else if (gated) mm[0x1BEC] = 0x00;            // 20466
    } }
  // CT_AUDIO_VOICETRACE=1: the DSP voice count every frame. A post only writes the APU ports; the key-on happens
  // when the driver next runs (CtAudioFrame, below), so this trace against the `battlesfxout` frames shows whether
  // a staged effect turned into sound.
  if (getenv("CT_AUDIO_VOICETRACE"))
    fprintf(stderr, "voices f%d n=%d\n", fm->frameNo, CtAudioVoicesSounding(fm->audio));
  // CT_AUDIO_SILENCE=<from>:<to> (debug, meant with CT_AUDIO_LOCKSTEP): over that frame window, how many
  // frames had a voice sounding and the longest stretch with none -- "the music starts and stops" as a number.
  { static int silFrom = -2, silTo = -1, silN = 0, silRun = 0, silMax = 0;
    if (silFrom == -2) { const char* e = getenv("CT_AUDIO_SILENCE"); silFrom = -1;
                         if (e && sscanf(e, "%d:%d", &silFrom, &silTo) != 2) silFrom = -1; }
    if (silFrom >= 0 && fm->frameNo >= silFrom && fm->frameNo <= silTo) {
      if (CtAudioVoicesSounding(fm->audio)) { silN++; silRun = 0; }
      else if (++silRun > silMax) silMax = silRun;
      if (fm->frameNo == silTo) { printf("audiosilence: f%d-%d sounding %d/%d frames, longest silent run %d\n",
                                     silFrom, silTo, silN, silTo - silFrom + 1, silMax); fflush(stdout); } } }
  // ---- how many SPC frames this pass runs ----
  // A host mechanism, not a ROM one: the SPC runs one frame per engine frame, paced (hostPace) or not, so the picture
  // and the song are one counter; the level gate below bounds the queue. audio_output_pacing.md.
  { static long paceTicks = 0, paceQueued = 0, paceSkipped = 0, paceMaxQ = 0, paceIrregular = 0;
    int ticks = 1;
    // The load's sound posts come before this frame's SPC (field_load_cost.md sec. 11): the iteration that loads a
    // location runs its slice after the load, so the posts (C0/1B73's `JSL C7/0004`, the $81, then C0/1B8B's $10) start
    // where the cartridge's do, and the slice is owed to the next iteration. LOAD_SPC_LEAD for a change C0/0C9A commits
    // ($0117 bit 7) and a load from the world (pendKind 3), REBOOT_SPC_LEAD for ops DF / E1's reboot; C3's `JML
    // C0:0000` and a world-to-world exit (pendKind 2) keep the plain order.
    { static int owed = 0;
      uint8_t* rw = CtWramSys(fieldWram());
      int rf = rw && (rw[0x0117] & 0x80) && !fm->inWorld && fq->vm && !fm->gwPhase;
      int fb = rf ? rw[0x0119] : fm->fadeBri - FADE_STEP;
      int owLoad = g_owExitPosted && !rf && fm->fade == 1 && fb <= 0 && fm->pendKind == 3;
      int stLoad = g_stageRebootLoad && !rf && fm->fade == 1 && fb <= 0 && fm->pendKind == 1;
      int dfLoad = g_dfRebootLoad && !rf && fm->fade == 1 && fb <= 0 && fm->pendKind == 1;
      // The title's opening the same way: the iteration that opens `FF 02` (the op's own fade over -- ffPro 2 -- or it
      // jumped in its own frame) posts the driver reset and the song inside the NMI-off stretch that starts after the
      // vblank (TITLE_OPEN_AT, below at the open), so its slice is owed like a load's.
      int tlOpen = fq->vm && CtSceneSequence(fq->vm) == 2 && !fm->seqOpen &&
                   (fm->ffPro == 2 || (fm->ffPro == 0 && !CtSceneFfFading(fq->vm)));
      const int stKind = g_stageRebootLoad;     // 1 an overlay machine's END, 2 its teardown's, 3 the Gate warp's
      g_loadSpcLead = 0; g_owExitPosted = 0; g_stageRebootLoad = 0; g_dfRebootLoad = 0; g_titleOpenSpc = 0;
      // (A teardown's END -- kind 2 -- takes the plain END's lead: STAGE_TEARDOWN_SPC_LEAD was never applied -- the flag
      // was read here after it had been cleared -- and with it the demo's last scenes come a frame off the cartridge's
      // (attract-1b0-cockpit, the two 1F0 Epoch checks: measured 2026-11-20), so the measured figure is not the whole
      // of that stretch. Left as it ran.)
      if (fm->audio && ((rf && fb <= 0 && fm->pendKind == 1) || owLoad || stLoad || dfLoad) && !hostSyncFree()) {
        owed += ticks; ticks = 0; g_loadSpcLead = owLoad ? 2 : stLoad ? (stKind == 3 ? 6 : 3) : dfLoad ? 4 : 1; }
      else if (fm->audio && g_ruleAudio && tlOpen && !hostSyncFree()) { owed += ticks; ticks = 0; g_titleOpenSpc = 1; }
      else if (owed) { ticks += owed; owed = 0; } }
    if (ticks != 1) paceIrregular++;
    for (int t = 0; t < ticks; t++) {
      // (the rule, an SPC seeded from the lockstep oracle's state: the state stands at a vblank and the first frame's
      // posts belong to that slice, so the first slice runs after them -- one pass later, as --vmdiff runs it)
      static int ruleSeededFirst = 1;
      if (fm->ruleSeeded && ruleSeededFirst) { ruleSeededFirst = 0; continue; }
      CtAudioSetInstant(fm->audio, hostSoundInstant());   // (the mod: the next frames' uploads cost none)
      CtAudioFrame(fm->audio);
      if (fm->audioDev && fm->audioBuf) {
        // The level gate, from the vendored LakeSnes reference (_vendor_LakeSnes/main.c:323
        // `if (SDL_GetQueuedAudioSize(dev) <= wantedSamples * 4 * 6)`): queue only while the device holds at
        // most 6 frames (100 ms). The device drains at 48000 Hz, so the queue self-levels and never needs a
        // clear; the dropped block is one 1/60 s at a 100 ms backlog.
        Uint32 q = SDL_GetQueuedAudioSize(fm->audioDev);
        if ((long)q > paceMaxQ) paceMaxQ = (long)q;
        // The frame's samples are taken every tick and only queued under the gate -- the reference's own order
        // (it generates a frame of audio whether or not it hands it over), so the output stream a probe reads
        // (CT_AUDIO_PCM) does not depend on how fast the device drains.
        CtAudioSamples(fm->audio, fm->audioBuf, fm->audioSamplesPerFrame);
        g_paceQueueB = (long)q;
        if (g_dispSyncOn) { hostSyncSound(fm->audioDev, fm->audioBuf, fm->audioSamplesPerFrame, q, fm->frameNo); paceQueued++; }
        else if (q <= (Uint32)fm->audioSamplesPerFrame * 4 * 6) {
          { const CtSettings* st = CtSettingsGet();           // the player's volume (settings.h), on the output only
            if (st->mute || st->volume < 100) {
              int g = st->mute ? 0 : st->volume;
              for (int i = 0; i < fm->audioSamplesPerFrame * 2; i++) fm->audioBuf[i] = (int16_t)(fm->audioBuf[i] * g / 100);
            } }
          SDL_QueueAudio(fm->audioDev, fm->audioBuf, (Uint32)fm->audioSamplesPerFrame * 4);
          paceQueued++;
        } else { paceSkipped++;
                 if (hostTrace()) fprintf(stderr, "host: frame %d audio block dropped by the level gate (queue %u B)\n", fm->frameNo, (unsigned)q); }
      }
      paceTicks++;
    }
    // CT_AUDIO_PACE=<iterations>: the pacing signature over the window from pass 60 (past the boot's loads) to
    // <iterations>: engine frames against the wall clock's 1/60 s, SPC ticks against frames. verdict=OK iff |frames -
    // expect| < 2, ticks == frames and irregular == 0. audio_output_pacing.md.
    { static int paceAt = -2, paceDone = 0, paceWarm = 0;
      static double w0Ms = -1.0, w0Drop = 0.0; static long w0Frame = 0, w0Ticks = 0, w0Irr = 0, w0Skips = 0, w0Re = 0;
      if (paceAt == -2) { const char* e = getenv("CT_AUDIO_PACE"); paceAt = e ? atoi(e) : -1;
                          paceWarm = paceAt > 120 ? 60 : 0; }
      if (paceAt > 0 && w0Ms < 0 && fm->frameNo >= paceWarm) {
        w0Ms = hostNowMs(); w0Drop = g_hostDroppedMs; w0Frame = fm->frameNo; w0Ticks = paceTicks;
        w0Irr = paceIrregular; w0Skips = g_hostPresentSkips; w0Re = g_hostReanchors;
      }
      if (paceAt > 0 && !paceDone && fm->frameNo >= paceAt) {
        paceDone = 1;
        double elapsed = hostNowMs() - w0Ms, dropped = g_hostDroppedMs - w0Drop;
        double expect = (elapsed - dropped) * 60.0 / 1000.0;
        long frames = fm->frameNo - w0Frame, ticks = paceTicks - w0Ticks, irregular = paceIrregular - w0Irr;
        double drift = (double)frames - expect;
        printf("audiopace: iters=%d frames=%ld ticks=%ld irregular=%ld queued=%ld skipped=%ld maxq=%ld"
               " elapsedMs=%.0f expect=%.1f drift=%+.1f presentskips=%ld reanchors=%ld droppedMs=%.0f verdict=%s\n",
               fm->frameNo, frames, ticks, irregular, paceQueued, paceSkipped, paceMaxQ, elapsed, expect, drift,
               g_hostPresentSkips - w0Skips, g_hostReanchors - w0Re, dropped,
               (drift > -2.0 && drift < 2.0 && ticks == frames && irregular == 0) ? "OK" : "DRIFT");
        fflush(stdout); fm->running = 0;
      } }
  }
  // CT_AUDIO_PROBE=<frame>: the end-to-end audio signature: the song shadow the engine committed, the live
  // command channel and how many DSP voices are sounding, so a check can pin that the scene's music plays, not
  // merely that the upload matched.
  { static int probeAt = -2;
    if (probeAt == -2) { const char* e = getenv("CT_AUDIO_PROBE"); probeAt = e ? atoi(e) : -1; }
    if (probeAt >= 0 && fm->frameNo == probeAt) {
      uint8_t pin[4], pout[4]; CtAudioPorts(fm->audio, pin, pout);
      printf("audioprobe: f%d scene=%d inWorld=%d vm=%d song$29AE=%02X ports in=%02X %02X %02X %02X out=%02X %02X %02X %02X voices=%d aramfnv=%08X\n",
             fm->frameNo, fm->scene, fm->inWorld, fq->vm ? 1 : 0, fq->vm ? CtSceneMem7E(fq->vm)[0x29AE] : 0xFF, pin[0], pin[1], pin[2], pin[3],
             pout[0], pout[1], pout[2], pout[3], CtAudioVoicesSounding(fm->audio), CtAudioAramFnv(fm->audio));
      { const char* ap = getenv("CT_AUDIO_PROBE_ARAM");      // ...and the 64 KB ARAM itself, beside an oracle APU
        if (ap && *ap && CtAudioAram(fm->audio)) { FILE* fo = fopen(ap, "wb");
          if (fo) { fwrite(CtAudioAram(fm->audio), 1, 0x10000, fo); fclose(fo); } } }
      fflush(stdout);
      fm->running = 0;                                 // env-gated probe: print and exit, like the
    } }                                            //   return probe (interactive mode has no frame cap)
}

// main()'s frame loop, the block under `if (fm->battleCompose)`: moved out unchanged (D8).
static void fieldBattleCompose(FieldMain* fm, Field* fq, uint8_t* fb, int cw, int ch) {
  static uint8_t fxFrontFb[CAMW * CAMH * 3]; int fxFrontOn = 0;
  static uint8_t cvwin[CAMW * CAMH];               // the arena composite's main-screen layer under the camera window
  const uint8_t* bmem = CtSceneMem7E(fq->vm);
  // The picture held a line lower (the bottom lines drawn, a mod: fillHold above). The arena is drawn at the held
  // origin; what the fight places on the screen (the combatants, the effects' sprites and BG3, the cursors, the
  // numbers) is drawn over the arena raised by bRaise, as the SNES has it, and the whole is lowered back before the
  // screen-fixed boxes: the fight moves with its arena, as the field's objects do.
  static uint8_t bRaiseTop[CAMW * 16 * 3];
  const size_t bRow = (size_t)CAMW * 3;
  if (fm->bRaise) { memcpy(bRaiseTop, fb, bRow * (size_t)fm->bRaise); memmove(fb, fb + bRow * (size_t)fm->bRaise, bRow * (size_t)(CAMH - fm->bRaise)); }
  const int bcamy = fm->camy + fm->bRaise;                 // (the SNES's origin, for what is drawn raised)
  // The run-off's mosaic (battleMosaicApply), before the effect layer and the sprites. The line above the picture is
  // the arena's own, as the rows below were drawn: the canvas at the row's scroll, under the frame's brightness.
  static uint8_t mosFb[CAMW * CAMH * 3];           // (the mosaic's picture: the foreground pass puts its blocks back)
  g_bMosOn = !fm->defeatHold && CtBattleMosaicRows(bmem, CAMH, g_bMosSize, g_bMosSrc) > 0;
  if (g_bMosOn) {
    static uint8_t mosPre[CAMW * CAMH * 3]; uint8_t mosAbove[CAMW * 3];
    if (fm->bRaise) memcpy(mosAbove, bRaiseTop + bRow * (size_t)(fm->bRaise - 1), bRow);
    else if (!fq->base) memcpy(mosAbove, fb, bRow);
    else
      for (int x = 0; x < CAMW; x++) {
        const uint8_t* c = fq->base + fieldBaseAt(fq, fm->camx + x + arenaD[0], fm->camy - 1 + arenaD[1]) * 3;
        for (int k = 0; k < 3; k++) mosAbove[x * 3 + k] = (uint8_t)(fm->defeatBr <= 0 ? 0 : fm->defeatBr < 15 ? c[k] * fm->defeatBr / 15 : c[k]);
      }
    battleMosaicApply(fb, CAMW, 0, mosAbove, mosPre);
    memcpy(mosFb, fb, sizeof mosFb);
    // ...and the BG pixel a sprite is the sub pixel of (g_objSubMask, built above from each pixel's own place) is the
    // block's too: the PPU applies the mosaic per BG before priority, so the pixel on top of a block's every column is
    // its first column's on the anchored row -- its layer, its priority, its colour. battle_flee.md.
    if (g_objSubOn && fq->sd) {
      int be = 0, so = 0, hf = 0, both = 0, mw = 0, mh = 0;
      const uint8_t* mainPre = CtFieldSceneMainScreen(fq->sd, &be, &so, &hf, &both);
      const uint8_t* mcov = CtFieldSceneCoverage(fq->sd, &mw, &mh);
      const uint8_t* mlvl = NULL; const uint8_t* slvl = NULL;
      if (mainPre && mcov && mw == fq->W && mh == fq->H && (!both || CtFieldSceneObjLevels(fq->sd, &mlvl, &slvl)))
        for (int y = 0; y < CAMH; y++) {
          const int mz = g_bMosSize[y];
          if (mz <= 1) continue;
          const int ry = y + fm->bRaise < CAMH ? y + fm->bRaise : CAMH - 1;
          for (int x = 0; x < CAMW; x++) {
            size_t bi = fieldBaseAt(fq, fm->camx + x - x % mz + arenaD[ry * 4], bcamy + g_bMosSrc[y] + arenaD[ry * 4 + 1]);
            size_t i = (size_t)y * g_fw + x;
            g_objSubMask[i] = 0; g_objSubTop[i] = 0;
            if (!(mcov[bi] & be)) continue;
            if (both) { if (mlvl[bi] < 1) continue; g_objSubMask[i] = mlvl[bi]; g_objSubTop[i] = slvl[bi]; }
            else g_objSubMask[i] = 4;
            memcpy(g_objSubRgb + i * 3, mainPre + bi * 3, 3);
          }
        }
    }
  }
  // An arena layer's own picture under the view, at its own line records' place, with what the main screen has
  // there (battle_effects.c CtBattleFxLayerAlone): the layer the sub screen carries and the main screen does not -- the
  // sub pixel a BG3 pixel of the effect's layer adds (battleFxSubMore) -- and the one left where a window takes
  // the other of the two away (W12SEL as CD/08B8 latched it). One layer's bake a frame, only while it is so.
  static uint8_t bAlone[2][CAMW * CAMH * 4]; int bAloneOn = 0;
  { int mt = 0, st = 0, me = 0;
    if (fq->sd && !fm->defeatHold && CtFieldSceneScreenLayers(fq->sd, &mt, &st, &me)) {
      int need = st & 0x03 & ~mt;
      if (need == 3) need = 0;
      { const int w1 = (fm->liveHost.fxWinSel[0] & 0x0A) != 0, w2 = (fm->liveHost.fxWinSel[0] & 0xA0) != 0;
        if ((mt & 0x03) == 0x03 && w1 != w2) need |= w1 ? 2 : 1; }
      for (int ex = 1; ex <= 2; ex++) {
        if (!(need & ex)) continue;
        int ew = 0, eh = 0, mw = 0, mh = 0; uint8_t* eprio = NULL; uint8_t* ecov = NULL;
        uint8_t* e = CtFieldSceneBakeLayerAlone(fq->sd, ex, &ew, &eh, &eprio, &ecov);
        const uint8_t* mcov = CtFieldSceneCoverage(fq->sd, &mw, &mh);
        if (e && eprio && ecov && mcov && ew == fq->W && eh == fq->H && mw == fq->W && mh == fq->H) {
          const int k = ex == 2 ? 2 : 0;
          for (int y = 0; y < CAMH; y++) {
            const int ry = y + fm->bRaise < CAMH ? y + fm->bRaise : CAMH - 1;
            for (int x = 0; x < CAMW; x++) {
              size_t pm = fieldBaseAt(fq, fm->camx + x + arenaD[ry * 4], bcamy + y + arenaD[ry * 4 + 1]);
              size_t pe = fieldBaseAt(fq, fm->camx + x + arenaD[ry * 4 + k], bcamy + y + arenaD[ry * 4 + k + 1]);
              uint8_t* o = bAlone[ex - 1] + ((size_t)y * CAMW + x) * 4;
              memcpy(o, e + pe * 3, 3);
              o[3] = (uint8_t)(((ecov[pe] & ex) ? 1 : 0) | (eprio[pe] ? 2 : 0) | ((mcov[pm] & 3) ? 4 : 0)
                               | ((fq->prio && fq->prio[pm]) ? 8 : 0) | (ex == 1 ? 16 : 0));
            }
          }
          bAloneOn |= ex;
        }
        free(e); free(eprio); free(ecov);
      }
    } }
  CtBattleFxLayerAlone(1, (bAloneOn & 1) ? bAlone[0] : NULL); CtBattleFxLayerAlone(2, (bAloneOn & 2) ? bAlone[1] : NULL);
  CtBattleFxObjPrio(NULL);
  { int cvW = 0, cvH = 0; const uint8_t* cvs = fq->sd ? CtFieldSceneCoverage(fq->sd, &cvW, &cvH) : NULL;
    if (cvs && !fm->defeatHold) {
      for (int y = 0; y < CAMH; y++) {                         // (the row's battle scroll, as the arena is drawn below)
        const int ry = y + fm->bRaise < CAMH ? y + fm->bRaise : CAMH - 1;
        for (int x = 0; x < CAMW; x++) {
          int sx = fm->camx + x + arenaD[ry * 4], sy = bcamy + y + arenaD[ry * 4 + 1];
          if (cvW == fq->W && cvH == fq->H) { cvwin[y * CAMW + x] = cvs[fieldBaseAt(fq, sx, sy)]; continue; }
          cvwin[y * CAMW + x] = (sx >= 0 && sy >= 0 && sx < cvW && sy < cvH) ? cvs[(size_t)sy * cvW + sx] : 0;
        }
      }
      CtBattleFxLayerCompose(fb, CAMW, CAMH, cvwin, bmem, &fm->liveHost);   // BG3 through the windows + colour math
      memcpy(fxFrontFb, fb, sizeof fxFrontFb); fxFrontOn = 1;   // BG3's priority pixels come back after the sprites
    } }
  if (!fm->defeatHold) battleCritFlashRender(fb, &fm->liveHost);          // battle_crit.md sec. C: BG->white crit flash (before sprites)
  { int bwW = fm->battlePhase ? hostWideW() : CAMW;   // the widescreen's arena (g_bwFb above)
    int cvW = 0, cvH = 0; const uint8_t* cvs = fq->sd ? CtFieldSceneCoverage(fq->sd, &cvW, &cvH) : NULL;
    if (bwW > CAMW && bwW <= FIELD_WMAX && fq->base) {
      int bx0 = (bwW - CAMW) / 2;
      int bwm0, bwm1; fieldWideMask(fq, bwW, &bwm0, &bwm1);
      g_bwXc = bx0;
      bx0 = fieldWideViewX(fq, bwW, fm->camx);          // (the widescreen's camera, as the field's: inside the room)
      static uint8_t bcov[FIELD_WMAX * CAMH];
      static CtSceneLayers bBeyondL; int bdet = 0;
      const FieldWideExtPic* bext = fieldWideExtPic(fq);   // (the Steam margins, a mod: the fight's sides as the field's)
      if (bwm0 > -(1 << 29) && fq->sd && (bdet = fieldBeyondLayers()) != 0 &&
          !CtFieldSceneLayers(fq->sd, &bBeyondL)) bdet = 0;
      // The row's battle scroll (the shake, a line wave). The HUD band's rows carry no arena records (arenaRow != 3: the
      // view's HUD covers them), but their sides are the arena: they take the nearest arena row's, towards the screen's
      // middle first -- as their colour math does (btFxCompose's band rows) -- so the sides beside the HUD shake with the rest.
      static int16_t bwD[CAMH * 2];
      for (int y = 0; y < CAMH; y++) {
        int src = y, dir = y < CAMH / 2 ? 1 : -1;
        for (int d = 1; fm->arenaShift && arenaRow[src] != 3 && d < CAMH; d++) {
          int a = y + dir * d, b = y - dir * d;
          if (a >= 0 && a < CAMH && arenaRow[a] == 3) src = a;
          else if (b >= 0 && b < CAMH && arenaRow[b] == 3) src = b;
        }
        bwD[y * 2] = arenaD[src * 4]; bwD[y * 2 + 1] = arenaD[src * 4 + 1];
        g_bwBand[y] = (uint8_t)(src != y);
      }
      for (int y = 0; y < CAMH; y++)
        for (int x = 0; x < bwW; x++) {
          int ux = fm->camx - bx0 + x, sy = fm->camy + y; size_t i = (size_t)y * bwW + x;
          int ax = ux + bwD[y * 2], ay = sy + bwD[y * 2 + 1];   // (the map moves under the room's edge with the shake)
          if (bext && (ax < fq->mx0 || ax >= fq->mx1) && !(bext->fill && bwm0 < -(1 << 29))) {   // (the Steam margins
            uint8_t bp[3]; int b = (bdet & 2) ?                                               //  past the room's edge:
              fieldBeyondPixel(&bBeyondL, bdet & 2, ax, ay, fm->mot->o2x, fm->mot->o2y, fm->mot->o3x, fm->mot->o3y, bp) : 0;   // a BG2 background
            if (b) { memcpy(g_bwFb + i * 3, bp, 3); bcov[i] = (uint8_t)b; continue; }   // first -- its layer takes the fight's
            int bel = fieldWideExtPixel(bext, ax, ay, fm->mot->o2x, fm->mot->o2y, !(bdet & 2), g_bwFb + i * 3);
            if (bel && (bdet & 4))                   // (the room's BG3 over them as the field's bake composes it,
              fieldWideExtBg3(&bBeyondL, ax, ay, fm->mot->o3x, fm->mot->o3y, g_bwFb + i * 3);   //  the arena's fq->base)
            if (bel) {
                                                     // (its layer for the fight's colour math: the room's own at its
              int ex = ax < fq->mx0 ? fq->mx0 : fq->mx1 - 1;   //  edge on that row -- the margins go on from it)
              bcov[i] = (cvs && cvW > 0 && cvH > 0)
                ? cvs[(size_t)((sy % cvH + cvH) % cvH) * cvW + (size_t)((ex % cvW + cvW) % cvW)] : (uint8_t)(bel == 8 ? 2 : 1);
              continue; } }
            // (colour math as in the view)
          if (ax < bwm0 || ax >= bwm1) {             // the room's end (its self-scrolling layers go on: fieldBeyondPixel)
            // ...and its coverage is the layer drawn there (1 BG1, 2 BG2, 4 BG3, 0 the backdrop), so the fight's colour
            // math reaches it as it reaches that layer in the view.
            if (bdet) bcov[i] = (uint8_t)fieldBeyondPixel(&bBeyondL, bdet, ax, ay, fm->mot->o2x, fm->mot->o2y, fm->mot->o3x, fm->mot->o3y, g_bwFb + i * 3);
            else if (bext) { fieldBackdropRgb(g_bwFb + i * 3); bcov[i] = 0; }   // (the backdrop under
            else { memset(g_bwFb + i * 3, 0, 3); bcov[i] = 0; }                                       //  the margins)
            continue; }
          memcpy(g_bwFb + i * 3, fq->base + fieldBaseAt(fq, ax, ay) * 3, 3);
          // (the arena's layer there, wrapping as the map does -- past a room as wide as its map is the map again)
          //  (unshifted by the row's battle scroll, as the view's own lookup above)
          bcov[i] = (cvs && cvW > 0 && cvH > 0) ? cvs[(size_t)((sy % cvH + cvH) % cvH) * cvW + (size_t)((ux % cvW + cvW) % cvW)] : 0;
        }
      static uint8_t bwRaiseTop[FIELD_WMAX * 16 * 3];   // (the held picture, a mod: the effects on the SNES's lines --
      const size_t bwRow = (size_t)bwW * 3;              //  raised as the view is above, lowered back below)
      if (fm->bRaise) {
        memcpy(bwRaiseTop, g_bwFb, bwRow * (size_t)fm->bRaise);
        memmove(g_bwFb, g_bwFb + bwRow * (size_t)fm->bRaise, bwRow * (size_t)(CAMH - fm->bRaise));
        memmove(bcov, bcov + (size_t)bwW * fm->bRaise, (size_t)bwW * (CAMH - fm->bRaise));
      }
      if (g_bMosOn)                                // the flee's mosaic, on the view's own block grid
        battleMosaicApply(g_bwFb, bwW, bx0, fm->bRaise ? bwRaiseTop + bwRow * (size_t)(fm->bRaise - 1) : NULL, g_bwPre);
      if (cvs) CtBattleFxLayerComposeWide(g_bwFb, bwW, CAMH, bcov, bmem, &fm->liveHost, bx0);
      battleCritFlashRenderN(g_bwFb, (size_t)bwW * CAMH, &fm->liveHost);
      if (fm->bRaise) {
        memmove(g_bwFb + bwRow * (size_t)fm->bRaise, g_bwFb, bwRow * (size_t)(CAMH - fm->bRaise));
        memcpy(g_bwFb, bwRaiseTop, bwRow * (size_t)fm->bRaise);
      }
      memcpy(g_bwPre, g_bwFb, (size_t)bwW * CAMH * 3);
      g_bwW = bwW; g_bwX = bx0;
    } }
  // Z-order: the combatants are drawn in the ROM's own OAM order, a per-frame descending sort by
  // screen Y ($1D23+cmb), PCs and enemies interleaved (battleObjOrder/battleCombatantsRender, the
  // CF/E83F derivation).
  static uint8_t objPrio[CAMW * CAMH];
  memset(objPrio, 0xFF, sizeof objPrio); g_bObjPrioMask = objPrio;
  static uint8_t objPal[CAMW * CAMH];              // the OBJ palette of the sprite on top, per pixel (plot stamps it)
  memset(objPal, 0xFF, sizeof objPal); g_bObjPalMask = objPal; g_bObjPalCur = -1;
  // The frames between (a mod): the battle's picture records its owners like the field's -- the arena as it stands
  // before the combatants is the canvas (what a combatant moving off a pixel uncovers), each combatant's pixels move
  // with its live foot (battleMotOwn), and whatever is drawn after them (the foreground tiles, the popups, the cursor,
  // BG3's front tiles, the HUD) is screen-fixed (CtMotSettle). The camera does not move in a fight.
  uint8_t* bMotCanvas = g_bMotCanvas;
  int bMot = fm->battlePhase && fq->vm;
  if (bMot) {
    memcpy(bMotCanvas, fb, sizeof g_bMotCanvas);
    CtMotBegin(fm->mot, CAMW); memset(fm->mot->own, CT_MOT_BG1, (size_t)CAMW * CAMH);
    fm->mot->scene = 0x20000; fm->mot->camX = fm->mot->camY = 0; fm->mot->canvas = bMotCanvas; fm->mot->cW = CAMW; fm->mot->cH = CAMH;
    fm->mot->canvasX0 = fm->mot->canvasY0 = 0;
    g_mot = fm->mot;
  }
  // (the combatants as the NMI uploaded them: the last compose's -- until a fight's first upload, the live ones)
  const uint8_t* bOamMem = bmem;
  const int bOam = fm->battlePhase && CtBattleOamShown(&fm->liveHost, &g_bOamHost, &bOamMem);
  // (the arena as it stands under the sprites -- its tiles under the rows' colour math, the mosaic, a flash: what a
  //  BG1 / BG2 priority tile shows where it covers a sprite, below)
  static uint8_t bArenaFb[CAMW * CAMH * 3];
  memcpy(bArenaFb, fb, sizeof bArenaFb);
  // (the rising numbers are OAM too, each in its combatant's entry: CF/E781 animates them in the frame service,
  //  ahead of the compose -- the mirror's)
  g_bNoPopups = fm->defeatHold;
  // (...and before the fight's first compose is uploaded, the field's OAM: battleFieldOamOrder. The compose shown is
  //  the one of the frame before the picture's; the first is the band's arm frame's.)
  g_bFieldOam = (fm->battlePhase && g_battleObjSaved
                 && (bOam ? g_bOamHost.frames : fm->liveHost.frames) < CtBattleBootArmFrame(&fm->liveHost)) ? bmem : NULL;
  g_bCellMode = 0; g_bCellN = 0;
  if (fm->battlePhase && g_fw == CAMW && !(g_bFieldOam && g_bootHave && fieldOamRenderOn() && fq->vm)) {
    void* const km = g_mot; uint8_t* const kp = g_bObjPrioMask;   // (THE LINE LIMITS: the entries' list, plot's note)
    g_mot = NULL; g_bObjPrioMask = NULL; g_bCellMode = 1;
    battleCombatantsRender(fb, bOam ? bOamMem : bmem, bOam ? &g_bOamHost : &fm->liveHost);
    if (!fm->defeatHold) { battleFxCloudRender(fb, &fm->liveHost); battleBracketRender(fb, bmem, &fm->liveHost); battleTargetCursorRender(fb, bmem, &fm->liveHost); }
    g_mot = km; g_bObjPrioMask = kp; g_motOwn = CT_MOT_FIXED; g_bObjPalCur = -1; g_bObjSubPrio = -1;
    battleObjCellLimits(); g_bCellMode = 2; g_bCellSeq = 0;
  }
  // (CC/E1B0's sheet is in VRAM from the NMI at the head of the frame before the arm, and a fight's picture is the
  //  cartridge's of the frame after: the boot's last two pictures)
  if (fm->battlePhase && g_bootHave && fm->liveHost.frames >= CtBattleBootSheetFrame(&fm->liveHost) - 1) fieldBootObjSheet(bmem);   // (- 1: the fight picture is P + 1)
  if (g_bFieldOam && g_bootHave && fieldOamRenderOn() && fq->vm && g_fw == CAMW) {   // (fieldOamDraw: the boot's pictures)
    // (the field's last OAM and VRAM, which no NMI of the boot ships again -- but one CGRAM, the page every NMI ships:
    //  the field's C0/712E on ticks 1-2, the fight's CD/08B4 -> CF/E3C0 from tick 3, the arena's own colours)
    g_oamOvOam = g_bootOam; g_oamOvVram = g_bootVram; g_oamOvCgram = fm->liveHost.fxCgram; g_oamOvBattle = 1;
    fieldOamDraw(fq->vm, fb, NULL, 0, -1, 0, NULL, bMot ? fm->mot : NULL);
    g_oamOvOam = NULL; g_oamOvVram = NULL; g_oamOvCgram = NULL; g_oamOvBattle = 0;
  } else
  battleCombatantsRender(fb, bOam ? bOamMem : bmem, bOam ? &g_bOamHost : &fm->liveHost);
  g_bFieldOam = NULL;
  g_bNoPopups = 0;
  if (bMot) { g_mot = NULL; g_motOwn = CT_MOT_FIXED; memcpy(g_motPic, fb, (size_t)CAMW * CAMH * 3); fm->mot->valid = 1; }
  g_bObjPrioMask = NULL;
  // Foliage occlusion (battle_scenario2.md T1): the field foreground (prio-2/foot-tile) tiles draw over the
  // combatant OBJs, over the whole combatant pass: PC and enemy cells carry the same OBJ priority (the fight's
  // $A5E3, below), so whatever a BG prio-1 foreground tile does to one it does to the other. Being uniform inside
  // a fight it cannot order combatants against each other; the Y sort does that.
  int prioKept = 0, prioCovered = 0;               // CT_BATTLE_PRIOTRACE: cell pixels over a priority tile
  if (fq->prio && !dbg.noFg)
    for (int y = 0; y < ch; y++)
      for (int x = 0; x < cw; x++) {
        const int ry = y + fm->bRaise < CAMH ? y + fm->bRaise : CAMH - 1;   // (raised: the SNES's line y is the held row y + bRaise)
        // (under the mosaic the tile on top of a block is its first pixel's, on the anchored row: battleMosaicApply)
        const int mz = g_bMosOn ? g_bMosSize[y] : 1;
        size_t bo = mz > 1 ? fieldBaseAt(fq, fm->camx + x - x % mz + arenaD[ry * 4], bcamy + g_bMosSrc[y] + arenaD[ry * 4 + 1])
                           : fieldBaseAt(fq, fm->camx + x + arenaD[ry * 4], bcamy + y + arenaD[ry * 4 + 1]);   // the row's battle scroll
        if (!fq->prio[bo]) continue;
        if (objPrio[y * CAMW + x] != 0xFF) { if (objPrio[y * CAMW + x] == 3) prioKept++; else prioCovered++; }
        // ...but only over a cell of OBJ priority 0-2. Mode 1's order is OBJ3 > BG1H > BG2H > OBJ2 > ...: a
        // priority-3 cell is in front of every BG1/BG2 priority tile. The battle's priority is one byte per fight,
        // $A5E3 = ($2989 & 10) | 20 (CF/FBAE), copied to every combatant (CC/E3F9): 2 in the forest ($2989 bit 4
        // clear: the canopy covers the fighters), 3 at GATO and in Manoria's cathedral.
        if (objPrio[y * CAMW + x] == 3) continue;
        if (bgWinAt(x, y)) continue;
        if (fxFrontOn && y < 256 && x < 256 && gBattleFxArenaOff[y * 256 + x]) continue;   // the effect's windows took BG1 / BG2 away
        // (the sprite under it is its sub pixel, mixed -- with OBJ on BOTH screens: the tile is the main screen's and
        //  the sprite showed through it. With OBJ on the sub screen ALONE the tile is on the sub screen with the sprite
        //  and beats it there like anywhere: the sub pixel is the tile's. battle_sprite_zorder.md.)
        if (g_objSubBoth && g_objSubDone[(size_t)y * g_fw + x]) continue;
        // The tile's pixel is the arena's as composed, not the raw tile: a priority tile is a BG1 / BG2 pixel like any
        // other to the rows' colour math (e.g. GATO's song: the beam, BG3 on the sub screen added to BG1 / BG2, CGADSUB
        // 03, tints the tree's canopy). battle_sprite_zorder.md.
        memcpy(fb + ((size_t)y * CAMW + x) * 3, bArenaFb + ((size_t)y * CAMW + x) * 3, 3);
        objPal[y * CAMW + x] = 0xFF;                 // the BG tile is on top here, not the sprite
      }
  // ...and a cell of OBJ priority 0 or 1 is behind EVERY BG1 / BG2 pixel, the low-priority tiles' too (mode 1: OBJ3 >
  // BG1H > BG2H > OBJ2 > BG1L > BG2L > OBJ1 > BG3H > OBJ0 > BG3L): it shows only where the main screen has neither.
  // With OBJ on the sub screen ALONE (TM without OBJ, the math on) it is the SUB screen's BG pixel that beats it: an
  // OBJ of priority p loses where the sub screen's top BG pixel is above it (CtFieldSceneObjLevels' level > p).
  // battle_sprite_zorder.md.
  { int lw = 0, lh = 0; const uint8_t* lcov = (fq->sd && !dbg.noFg) ? CtFieldSceneCoverage(fq->sd, &lw, &lh) : NULL;
    const uint8_t* oml = NULL; const uint8_t* osl = NULL;
    const int objSubAlone = lcov && g_objSubOn && !g_objSubBoth && CtFieldSceneObjLevels(fq->sd, &oml, &osl);
    if (lcov && lw == fq->W && lh == fq->H)
      for (int y = 0; y < ch; y++)
        for (int x = 0; x < cw; x++) {
          if (objPrio[y * CAMW + x] > 1) continue;         // (0xFF: no sprite; 2, 3: before the low tiles)
          const int ry = y + fm->bRaise < CAMH ? y + fm->bRaise : CAMH - 1;
          const int mz = g_bMosOn ? g_bMosSize[y] : 1;
          size_t bo = mz > 1 ? fieldBaseAt(fq, fm->camx + x - x % mz + arenaD[ry * 4], bcamy + g_bMosSrc[y] + arenaD[ry * 4 + 1])
                             : fieldBaseAt(fq, fm->camx + x + arenaD[ry * 4], bcamy + y + arenaD[ry * 4 + 1]);
          if (objSubAlone ? objPrio[y * CAMW + x] >= osl[bo] : !(lcov[bo] & 0x03)) continue;   // (the backdrop or BG3 there)
          if (bgWinAt(x, y)) continue;
          if (fxFrontOn && y < 256 && x < 256 && gBattleFxArenaOff[y * 256 + x]) continue;
          if (g_objSubBoth && g_objSubDone[(size_t)y * g_fw + x]) continue;
          memcpy(fb + ((size_t)y * CAMW + x) * 3, bArenaFb + ((size_t)y * CAMW + x) * 3, 3);
          objPal[y * CAMW + x] = 0xFF; objPrio[y * CAMW + x] = 0xFF;
        }
  }
  if ((prioKept || prioCovered) && getenv("CT_BATTLE_PRIOTRACE"))
    fprintf(stderr, "battleprio f%d $A5E3=%02X cells over priority tiles: %d in front (OBJ 3), %d covered\n",
            fm->liveHost.frames, bmem[0xA5E3], prioKept, prioCovered);
  // (their own priorities on the pixels they draw: the effect layer's BG3 pass below reads them, CtBattleFxObjPrio.
  //  MEASURED on the rule's cartridge, playthrough leg 159 (the Core's fight, f53550): the target hand, OAM 0 attribute
  //  32 (priority 3), over an enemy of attribute 08 (priority 0) -- plain on the picture; with the enemy's 0 under it the
  //  port's BG3 pass took the hand's pixels for an OBJ 0 sprite and added BG3 to them (45 px).)
  g_bObjPrioMask = objPrio;
  if (!fm->defeatHold) battleFxCloudRender(fb, &fm->liveHost);            // a program's sprite cloud (CD/2BFC), OAM 4-19
  if (!fm->defeatHold) battleBracketRender(fb, bmem, &fm->liveHost);      // active-PC selection bracket ($9609==0; battle_stance.md ADD6)
  if (!fm->defeatHold) battleTargetCursorRender(fb, bmem, &fm->liveHost); // target hand over the enemy (replaces bracket, $9609==1, P5/A6.4)
  g_bObjPrioMask = NULL;
  g_bCellMode = 0; g_bCellKeep = NULL;
  CtBattleFxObjPrio(objPrio);                     // (the sprites' priorities, now that they are drawn)
  if (fxFrontOn)                                  // mode 1 + $2105 bit 3 (ppu.c actMode 8): BG3's priority tiles are
    CtBattleFxFrontApply(fb, CAMW, CAMH, fxFrontFb, cvwin, objPal);   // in front of every OBJ and BG1/BG2 priority tile --
                                                   // and the Ice crystal's are added to what is under them
  if (fxFrontOn) {                                 // ...and the sprites' own share of the rows' colour math: the clip,
    long nm = CtBattleFxObjMath(fb, CAMW, CAMH, objPal, &fm->liveHost);   // and CGADSUB bit 4 on OBJ palettes 4-7
    if (nm && getenv("CT_BATTLE_OBJMATHTRACE")) fprintf(stderr, "battleobjmath f%d %ld px\n", fm->liveHost.frames, nm);
  }
  g_bObjPalMask = NULL; g_bObjPalCur = -1;
  if (fm->bRaise) {                                    // (lowered back: the held picture, its top rows the arena's as drawn)
    const size_t up = bRow * (size_t)fm->bRaise, keep = bRow * (size_t)(CAMH - fm->bRaise);
    memmove(fb + up, fb, keep); memcpy(fb, bRaiseTop, up);
    if (bMot) {                                    // ...and the frames between's record of it, the same
      memmove(bMotCanvas + up, bMotCanvas, keep); memcpy(bMotCanvas, bRaiseTop, up);
      memmove(g_motPic + up, g_motPic, keep); memcpy(g_motPic, bRaiseTop, up);
      memmove(fm->mot->own + CAMW * fm->bRaise, fm->mot->own, (size_t)CAMW * (CAMH - fm->bRaise)); memset(fm->mot->own, CT_MOT_BG1, (size_t)CAMW * fm->bRaise);
      memmove(fm->mot->world + CAMW * fm->bRaise, fm->mot->world, (size_t)CAMW * (CAMH - fm->bRaise)); memset(fm->mot->world, 0, (size_t)CAMW * fm->bRaise);
      for (int i = 0; i < fm->mot->nspx; i++) fm->mot->spx[i].y = (int16_t)(fm->mot->spx[i].y + fm->bRaise);
      for (int i = 0; i < fm->mot->nspr; i++) fm->mot->sprY[i] += fm->bRaise;
    }
  }
  memcpy(g_bWorld, fb, sizeof g_bWorld);           // (the widescreen: what the screen-fixed boxes below cover)
  memset(g_bBoxRow, 0, sizeof g_bBoxRow);
  { long rl = 0; const uint8_t* rr = CtBattleRom(&rl);
    int fdy = fm->defeatHold ? 0 : fillBoxBegin(fb, battleWindowsBottom(bmem) ? CT_BRESULT_Y_TOP : CT_BRESULT_Y_BOTTOM, CT_BRESULT_H);
    if (!fm->defeatHold) battleResultsRender(fb, &fm->liveHost, fm->font, rr, rl);   // battle_results_window.md sec. V: victory results box (top)
    fillBoxEnd(fb, fdy); }
}

// The frame loop's world branch (inWorld, no menu phase 2/4/5): moved out of main() unchanged (D8); main() goes on
// to the next frame after it, as the branch's own `continue` did.
// The overworld map stash (moved out of main() with the branch that uses it).
static uint8_t owMapStash[0xF0 + 0x1000];
static void fieldWorldFrame(FieldMain* fm, uint8_t* fb, CtPresenter* pr, uint8_t* s7) {
  // The oracle runs here too, first, as on the field: its input comes from the same fieldLockInputBits and the
  // same parsed drive, so both machines get the same buttons on the same frame. Nothing here needs a scene: the
  // projections read the host's $7E, which worldInit adopts rather than replaces (`w->wram = keepWram`).
  if (g_lockOracle) {
    fieldLockFrame(fm->padSerial,
                   fm->frameNo, fm->tframes, 1, fm->wd.mv.posX, fm->wd.mv.posY);
    CtVmWmaskFramePreW(fieldWram());             // no injection on this side -- see the note below
  }
  // The world's frame is its NMI (C2/0318-0344): the pad latch (C2/031B), INIDISP = `$1C | $1D` (C2/031F), the draw
  // list and the object pass (C2/032B-0333), the OAM build (C2/0336). None of it runs while the loader's window is held
  // (fade 3, NMITIMEN = 0), nor while its pass stands in an inline JSL (world.c obNative, C2/2F0F: every NMI is
  // C2/0178's `INC $4B / RTI`); the frame the JSL returns runs the rest of that pass (owPassResume; the lead's visit
  // only if the pass had not reached its slot, owLeadSlotVisit).
  int owPassFrozen = 0;
  if (fm->owPassHold > 0) { fm->owPassHold--; owPassFrozen = 1; }
  // The gauge's two NMI-off stretches are frames without an NMI: no pad, no pass, the picture held (black: $1C = 80).
  int owGaugeBlack = 0;
  if (fm->owGaugePh == 2 || fm->owGaugePh == 5) {
    if (fm->owGaugeT > 0) { fm->owGaugeT--; owGaugeBlack = 1; }
    else if (fm->owGaugePh == 2) { fm->owGaugePh = 3; fm->owGaugeN = -fm->owGaugeEarly; }   // C2/6A91 NMI on: the gauge's first pass
    else if (fm->owGaugeTrip) {                                        // C2/2681 `TSB $4C` #03, NMI on: the trip goes on
      fm->wd.wram[0x4C] |= 0x03;
      fm->owGaugePh = 0; fm->owGaugeTrip = 0;
    } else {                                                       // C2/2671 / 2683: the world's fade-in, NMI on
      CtWorldSpawnVm(fm->wd.wram, 0xC2, 0x2EC4);
      fm->wd.wram[0x4C] |= 0x03;
      fm->owGaugePh = 6; fm->owGaugeT = 0x11 + fm->owGaugeEarly;
    }
  }
  // ...and the world map's (C2/631F's set-up, C2/2C93's rebuild): its NMI comes back on with the work done (C2/63B7 / 260C).
  if (fm->owMapPh == 2 || fm->owMapPh == 5) {
    if (fm->owMapT > 0) { fm->owMapT--; owGaugeBlack = 1; }
    else if (fm->owMapPh == 2) fm->owMapPh = 3;
    else { fm->owMapPh = 6; fm->owMapT = 0x29 + fm->owMapEarly; }
  }
  const int owLoading = (fm->fade == 3) || owPassFrozen || owGaugeBlack;
  CtWorldTraceFrame(fm->frameNo);
  { static int at = -2; if (at == -2) { const char* e = getenv("CT_OWDUMPWRAM_AT"); at = e ? atoi(e) : -1; }   // CT_OWDUMPWRAM(_AT):
    if (at >= 0 && fm->frameNo == at && fm->wd.wram) {                    //   the world's 128 KB at the START of that frame
      const char* pth = getenv("CT_OWDUMPWRAM"); FILE* df = fopen(pth ? pth : "ct_owdump.wram", "wb");
      if (df) { fwrite(fm->wd.wram, 1, 0x20000, df); fclose(df); printf("owdumpwram: f%d\n", fm->frameNo); } } }
  const int owResumeFrame = !owLoading && fm->owPassResume;
  const uint8_t owIni = fm->wd.wram ? (uint8_t)(fm->wd.wram[0x1C] | fm->wd.wram[0x1D]) : 0x0F;
  // The NMI's CGRAM half, in the same order: C2/0172 `LDA $4C / BIT #01` takes the full path, where C2/01A6 `BIT #02`
  // DMAs the shadow $7E:0920 to CGRAM (world.c obPalRow) and C2/01CC `STZ $4C`; C2/033B `LDA #01 / TSB $4C` closes the
  // pass below. Its scroll half comes first (C2/01DA-0211, the shadows from $20 on to $210D-$2112), so the picture's
  // camera is one pass behind the WRAM camera, like its brightness, its OAM and its palette (tools/attract_bg_cmp.py).
  if (!owLoading && fm->wd.wram) {
    fm->wd.camShow = fm->wd.cam; fm->wd.posShowX = fm->wd.mv.posX; fm->wd.posShowY = fm->wd.mv.posY; fm->wd.haveShow = 1;
    memcpy(g_owZpShow, fm->wd.wram, sizeof g_owZpShow); g_owZpHave = 1;   // (the shadows the NMI pushes: owZp)
  }
  if (!owLoading && fm->wd.wram && (fm->wd.wram[0x4C] & 0x01)) {
    if (fm->wd.wram[0x4C] & 0x02) {
      static int pt = -1; if (pt < 0) { const char* e = getenv("CT_OWPALTRACE"); pt = (e && *e) ? 1 : 0; }
      for (int r = 0; pt && r < 16; r++) {          // CT_OWPALTRACE: each CGRAM row the upload changes
        const uint8_t* S = fm->wd.wram + 0x0920 + r * 32;
        int ch = 0;
        for (int c = 0; c < 16; c++) ch |= fm->wd.cgw[r * 16 + c] != (uint16_t)(S[c * 2] | (S[c * 2 + 1] << 8));
        if (!ch) continue;
        printf("owpal: f%d row %X =", fm->frameNo, r);
        for (int c = 0; c < 16; c++) printf(" %02X%02X", S[c * 2 + 1], S[c * 2]);
        printf("\n");
      }
      for (int c = 0; c < 256; c++) fm->wd.cgw[c] = (uint16_t)(fm->wd.wram[0x0920 + c * 2] | (fm->wd.wram[0x0921 + c * 2] << 8));
      worldPalRefresh(&fm->wd, 0, 256);
    }
    fm->wd.wram[0x4C] = 0;
  }
  if (!owLoading) {
    fieldWorldPassFrame(fm, owLoading, owResumeFrame);
  }   // !owLoading
  // The picture (and, for the options, its owners and the widescreen's sides). The view is the ROM's, composed as
  // always into fb; the widescreen composes a wider picture first, from a picture-only tilemap around the camera,
  // and its middle is replaced by the view at the present.
  int owWideW = hostWideW(), owWideX = (owWideW - CAMW) / 2;
  g_owWide = owWideW > CAMW;
  memset(g_wipeOn, 0, sizeof g_wipeOn);
  g_owPlacardDx = 0; g_owPlacardDy = 0; g_owPlacardN = 0;
  const int owTall = fieldTallWorldOn(fm);           // (the display's taller picture's world, R6)
  if ((g_owWide || owTall) && fm->wd.wram)                     // the placard's pieces: the descriptor its own script parked on
    for (int b = OWOBJ_BASE; b < OWOBJ_END && !g_owPlacardN; b += OWOBJ_STRIDE) {
      const uint8_t* B = fm->wd.wram + b;
      if ((B[0] | (B[1] << 8)) != OWOBJ_CLASS_VM || B[OWOBJ_ATTR] != 0x31 || B[OWOBJ_ANIMBK] != 0xC3) continue;
      if (CtWorldAnimIdForPtr(B[OWOBJ_ANIM] | (B[OWOBJ_ANIM + 1] << 8), 0x75, 0x7B) < 0) continue;
      int dx, dy, nm, fl, n = CtWorldAnimPiece(B, 0, &dx, &dy, &nm, &fl);
      for (int q = 0; q < n && q < 8; q++) { CtWorldAnimPiece(B, q, &dx, &dy, &nm, &fl); g_owPlacardName[g_owPlacardN++] = nm; }
      g_owPlacardDx = g_owWide ? -owWideX : 0;
      g_owPlacardDy = owTall ? hostPicH() - CAMH - (hostPicH() - CAMH) / 2 : 0;   // (the bottom band's lines)
    }
  CtMotFrame* owMot = &g_motBuf[g_motIdx];
  CtMotBegin(owMot, owWideW); g_motViewX = owWideX;
  { const CtWorldCam* cs = fm->wd.haveShow ? &fm->wd.camShow : &fm->wd.cam;
    owMot->scene = 0x10000 | CtWramSys(fieldWram())[0x100]; owMot->camX = cs->bg1h; owMot->camY = cs->bg1v;
    owMot->o2x = cs->bg2h - cs->bg1h; owMot->o2y = cs->bg2v - cs->bg1v;
    owMot->o3x = cs->bg3h - cs->bg1h; owMot->o3y = cs->bg3v - cs->bg1v; owMot->bg3X = cs->bg3h; owMot->bg3Y = cs->bg3v;
    static CtWorldStream owViewStm;
    OwNat* nat = &g_owNat[g_motIdx];                 // (what the native frames between draw this frame from)
    nat->n = 0; nat->w = &fm->wd; nat->cs = *cs; nat->W = owWideW; nat->X0 = owWideX;
    if (cs->bg3hLineOn) for (int y = 0; y < 240; y++) nat->cs.bg3hLine[y] = (uint16_t)owBg3HLine(cs, &fm->wd.cam, y);   // (row y's word, owBg3HLine)
    nat->stm = owWideW > CAMW ? &owViewStm : &fm->wd.stm;
    if (owWideW > CAMW) {
      const int ext = CtSettingsGet()->sceneAdjust && fm->wd.extOn;   // (past 1999's patch: another era's map, a mod)
      const uint8_t* eg[2] = { NULL, NULL };
      if (ext) owExtGrids(&fm->wd, eg);
      owViewStm.ext[0] = eg[0]; owViewStm.ext[1] = eg[1];
      CtWorldTilemapView(&owViewStm, fm->wd.wram, cs);
      g_mot = owMot; g_owNatRec = nat; worldComposeAt(&fm->wd, g_wfb, owWideW, owWideX, &owViewStm); g_mot = NULL; g_owNatRec = NULL;
      memcpy(g_motPic, g_wfb, (size_t)owWideW * CAMH * 3);
    } }
  if (owWideW == CAMW) { g_mot = owMot; g_owNatRec = &g_owNat[g_motIdx]; }
  CtWorldTraceEnd(fm->wd.wram);                       // (CT_OWVEHTRACE: the frame as it ends, the main thread included)
  worldCompose(&fm->wd, fb);
  if (fm->owGaugePh == 3 || fm->owGaugePh == 4) worldComposeGauge(&fm->wd, fb);   // the time gauge's own picture (mode 7)
  else if (fm->owMapPh == 3 || fm->owMapPh == 4) worldComposeMap(&fm->wd, fb);    // the world map's (mode 7)
  else if (fm->owGaugePh == 2 || fm->owGaugePh == 5 || fm->owMapPh == 2 || fm->owMapPh == 5) {   // the NMI-off stretches: black ($1C = 80)
    static int said = 0;
    if (!said) { said = 1; printf("owgauge: the NMI-off stretches draw black\n"); }
    memset(fb, 0, (size_t)CAMW * CAMH * 3);
  }
  g_mot = NULL; g_owNatRec = NULL;
  if (owWideW == CAMW) memcpy(g_motPic, fb, (size_t)CAMW * CAMH * 3);
  owMot->valid = fm->wd.wram != NULL && !owLoading;
  if (owMot->valid && (hostInterp(pr) || getenv("CT_NATIVECHECK"))) owMot->owNative = &g_owNat[g_motIdx];
  // ---- The era placard (disasm/notes/ow_era_placard.md) ----
  // An ordinary ambient-VM object (class $0F63, attr $31) at (8,192) in screen space whose per-world script does `op
  // 0x30 <era id>`; op 0x30 indexes $C3:E000, whose entry points at a one-op `04 <descriptor> 00` anim script, the
  // piece list. The port reads the id out of the object's anim pointer, through the ROM's table.
  {
    g_placardEra = -1; g_placardX = g_placardW = g_placardPx = 0;   // per frame, not sticky: the
                                   // placard is re-earned from the draw list on every single frame
    for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE) {
      const uint8_t* B = fm->wd.wram + b;
      if ((B[0] | (B[1] << 8)) != OWOBJ_CLASS_VM || B[OWOBJ_ATTR] != 0x31) continue;
      int ptr = B[OWOBJ_ANIM] | (B[OWOBJ_ANIM + 1] << 8);
      if (!ptr || B[OWOBJ_ANIMBK] != 0xC3) continue;
      int era = CtWorldAnimIdForPtr(ptr, 0x75, 0x7B);   // pointer -> era id through the ROM's own
                                                        // $C3:E000 table (world.c owns the blob)
      if (era < 0) continue;                         // some other animated object, not a placard
      int row = -1;
      for (int k = 0; k < CT_PLACARD_N; k++) if (ctPlacardEra[k][0] == era) { row = k; break; }
      if (row < 0) break;                            // id $77 (world 2's era): never observed, so there
                                                     // are no pixels for it, and nothing is drawn rather
                                                     // than invented (ow_era_placard.md, open).
      if (getenv("CT_PLACARDDBG")) fprintf(stderr, "[placard] f%d blk=$%04X ptr=$%04X era=$%02X row=%d x0=%d w=%d | $1BAD=%02X $1BF7=%02X $1BA6=%02X pc=$%04X shown=%d\n", fm->frameNo, b, ptr, era, row, ctPlacardEra[row][1], ctPlacardEra[row][2], fm->wd.wram[0x1BAD], fm->wd.wram[0x1BF7], fm->wd.wram[0x1BA6], B[OWOBJ_PC] | (B[OWOBJ_PC + 1] << 8), CtWorldObjShown(b));
      // The show gate is the placard script's counter, not the anim pointer: the script (world 0, $7F:0699; world 1's
      // at $06DF) takes its show arm (`39 01`, with the C2/0E1D tick) only once $1BF7 >= $78, its hide arm INCs $1BF7,
      // and C2/36E7 zeroes it on every player move. Only the show arm enqueues the object onto the draw list (C2/0B53).
      // ow_placard_draw_list.md.
      if (!CtWorldObjShown(b)) continue;
      // Note: the baked stamp (CT_OW_ATLAS, below) draws after worldCompose, outside the world's colour math
      // (ow_era_placard.md). Geometry from the ROM: the span the descriptor's piece list covers, from the object's own
      // X ($0008 = 8, screen space); every shipped piece has dY = 0, and the left edge is clamped as the PPU clips it
      // (a piece at dX -12 starts at screen -4). The baked row carries the same numbers and is checked against these
      // below.
      int lo = 9999, hi = -9999, np = 0, pdx, pdy, pnm, pfl;
      for (int q2 = 0; q2 < 8; q2++) {
        int n = CtWorldAnimPiece(B, q2, &pdx, &pdy, &pnm, &pfl);
        if (n <= 0 || q2 >= n) { np = n > 0 ? n : 0; break; }
        if (pdx < lo) lo = pdx;
        if (pdx + 16 > hi) hi = pdx + 16;
      }
      if (np < 1 || lo > hi) break;
      int base = B[OWOBJ_XPOS] | (B[OWOBJ_XPOS + 1] << 8);   // the op-0x2C teleport target, screen space
      int px0 = base + lo, pw;
      if (px0 < 0) { pw = base + hi; px0 = 0; } else pw = hi - lo;
      if (px0 != ctPlacardEra[row][1] || pw != ctPlacardEra[row][2]) break;   // bake vs ROM disagree
      g_placardEra = era; g_placardX = px0; g_placardW = pw; g_placardPx = 0;
      // The placard is an OBJ like any other: worldCompose's OBJ layer draws it from the OAM C2/0CEA built, out of
      // the VRAM the world loader filled, inside the priority stack, for every era id ($77 included). The baked strip
      // is stamped only on the CT_OW_ATLAS path; its pixels are still counted, so the geometry check above covers it.
      static int plAtlas = -1; if (plAtlas < 0) plAtlas = getenv("CT_OW_ATLAS") != NULL;
      for (int j = 0; j < CT_PLACARD_H; j++)
        for (int i = 0; i < pw; i++) {
          const unsigned char* q = ctPlacardPx[row] + (size_t)(j * CT_PLACARD_MAXW + i) * 4;
          if (q[3]) { if (plAtlas) plot(fb, px0 + i, 192 + j, q[0], q[1], q[2]); g_placardPx++; }
        }
      break;
    }
    { int shown = g_placardEra >= 0;                 // the draw list's verdict for THIS frame
      uint8_t cur = fm->wd.wram ? fm->wd.wram[0x1BF7] : 0;   // the counter the placard's own script gates on
      if (g_placardFirstShown < 0) g_placardFirstShown = shown;
      else if (shown != g_placardPrevShown && g_placardFlipN < 8) {
        g_placardFlipF[g_placardFlipN] = fm->frameNo; g_placardFlipTo[g_placardFlipN++] = (uint8_t)shown;
        if (shown && g_placardShowAt < 0) g_placardShowAt = cur;   // must be the op-0x4C operand, $78
      }
      g_placardPrevShown = shown; }
    // The place name is the banner object's own (class $5628, world.c obNameBanner: $1B58's string from $C6:F400 through
    // vwf.c into $7E:8621, the NMI's queue to VRAM $1E00/$1F00, its frame on the draw list) -- an OBJ like the placard.
  }
  { const char* os = dbg.owIdleShot;             // headless idle-fidget capture (pre-fire + the fidget poses)
    if (os && fm->worldTest) {
      if (dbg.owDbg && fm->wd.wram) { int lb2 = CtWorldLeadBlock(fm->wd.wram);
        fprintf(stderr, "owidle f%d $02B1=%02X lead=%04X +0B=%02X%02X +0E=%02X +28=%02X\n", fm->worldTick, fm->wd.wram[0x02B1], lb2,
                fm->wd.wram[lb2 + 0x0C], fm->wd.wram[lb2 + 0x0B], fm->wd.wram[lb2 + 0x0E], fm->wd.wram[lb2 + 0x28]); }
      int marks[6] = { 200, 244, 252, 260, 268, 276 };
      for (int mi = 0; mi < 6; mi++) if (fm->worldTick == marks[mi]) {
        char bp[512]; snprintf(bp, sizeof bp, "%s.t%d.raw", os, fm->worldTick);
        FILE* fp = fopen(bp, "wb");
        if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp); fwrite(fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
      }
    } }
  if (fm->worldTest && fm->worldTick == 30 && fm->shot) {   // capture mid-walk (birds in view)
    char bp[512]; snprintf(bp, sizeof(bp), "%s.birds.raw", fm->shot);
    FILE* fp = fopen(bp, "wb");
    if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp); fwrite(fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
  }
  if (fm->worldTest && fm->worldTick == 100 && fm->shot) {  // capture the name banner while ON the door
    char bp[512]; snprintf(bp, sizeof(bp), "%s.banner.raw", fm->shot);
    FILE* fp = fopen(bp, "wb");
    if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp); fwrite(fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
  }
  int owBri = fm->fadeBri;                          // scene-transition fade dims the overworld too
  { int ib = (owIni & 0x80) ? 0 : (owIni & 0x0F);   // ...and the world's own INIDISP ($1C force blank, $1D level)
    if (ib < owBri) owBri = ib; }
  if (fm->menuPhase == 1 || fm->menuPhase == 3) {
    // The two fade objects. Entry = script C2/2EC1 (`28 01 52`) -> op 0x28 -> C2/20A2: it claims $1BF6 bit 1, DECs
    // $001D one step a frame from 0x0F and at 0 sets $001C = 0x80 (C2/20FA). Exit = C2/2EC4 (`29 01 52`) -> op 0x29 ->
    // C2/2105: it clears $001C, sets $001D = 1 (C2/2152) and INCs it to 0x0F (C2/216F). Inside the 17-frame wait
    // (menu2_overworld_entry.md sec. 4.4) the entry shows 16 - menuT and the exit menuT - 1.
    owBri = (fm->menuPhase == 1) ? (16 - fm->menuT) : (fm->menuT - 1);
    if (owBri < 0) owBri = 0; if (owBri > 15) owBri = 15;
    s7[0x001D] = (uint8_t)owBri;                // the ROM's bytes, so a probe can read them
    s7[0x001C] = (uint8_t)(owBri == 0 ? 0x80 : 0x00);
  }
  if (owBri < 15) {
    if (owBri <= 0) memset(fb, 0, (size_t)CAMW * CAMH * 3);
    else for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fb[i] = (uint8_t)(fb[i] * owBri / 15);
  }
  presentShot(fb, CAMW, CAMH, fm->frameNo, (CtWramSys(fieldWram())[0x100] | (CtWramSys(fieldWram())[0x101] << 8)), "ow");
  // CT_OWDUMP=<path> + CT_OWDUMP_AT=<frame> (or <a>-<b>: every frame, each to <path>_f<frame>): the world's own state
  // at that presented frame -- 128 KB wram, 64 KB vram, both 64x32 streamed tilemaps and the eight scroll words ($20
  // $22 $26 $28 $24 $2A order) -- to set beside an oracle --peek. (CT_DUMPWRAM reads the field's view, where the world
  // tables are 0.)
  { static const char* od = (const char*)1; static int odAt, odTo;
    if (od == (const char*)1) { od = getenv("CT_OWDUMP"); const char* at = getenv("CT_OWDUMP_AT");
                                odAt = at ? atoi(at) : -1; odTo = odAt;
                                if (at && strchr(at, '-')) odTo = atoi(strchr(at, '-') + 1); }
    if (od && fm->frameNo >= odAt && fm->frameNo <= odTo && fm->wd.wram && fm->wd.vram) {
      char odPath[600];
      if (odTo != odAt) snprintf(odPath, sizeof odPath, "%s_f%d", od, fm->frameNo); else snprintf(odPath, sizeof odPath, "%s", od);
      FILE* df = fopen(odPath, "wb");
      if (df) { uint16_t cw[6] = { fm->wd.cam.bg1h, fm->wd.cam.bg2h, fm->wd.cam.bg1v, fm->wd.cam.bg2v, fm->wd.cam.bg3h, fm->wd.cam.bg3v };
                fwrite(fm->wd.wram, 1, 0x20000, df); fwrite(fm->wd.vram, 1, 0x10000, df);
                fwrite(fm->wd.stm.tilemap, sizeof(fm->wd.stm.tilemap[0][0]), sizeof(fm->wd.stm.tilemap) / sizeof(fm->wd.stm.tilemap[0][0]), df);
                fwrite(cw, sizeof cw[0], 6, df); fclose(df);
                printf("owdump: f%d -> %s (tilemap words %u)\n", fm->frameNo, odPath, (unsigned)(sizeof(fm->wd.stm.tilemap) / sizeof(fm->wd.stm.tilemap[0][0]))); } } }
  // CT_DUMPWRAM + CT_DUMPWRAM_AT on a world frame: the world's own 128 KB (the field's view has the world's
  // tables at 0 and a stale story/bag), the image tools/playthrough_triage.py grades a leg's end by.
  if (fm->wd.wram && getenv("CT_DUMPWRAM") && getenv("CT_DUMPWRAM_AT") && fm->frameNo == fieldDumpAt(fm->frameNo)) {
    FILE* wf = fopen(getenv("CT_DUMPWRAM"), "wb");
    if (wf) { fwrite(fm->wd.wram, 1, 0x20000, wf); fclose(wf); fprintf(stderr, "[dumpwram@f%d world] wrote\n", fm->frameNo); } }
  { const uint8_t* shown = fb; int shownW = CAMW;
    if (owWideW > CAMW) {                        // the widescreen's sides around the finished view
      fieldWideAssemble(g_wide, g_wfb, fb, owWideW, owWideX, owWideX, owBri, 0, owMot);
      shown = g_wide; shownW = owWideW;
    }
    if (owMot->valid) CtMotSettle(owMot, g_motPic, shown, owBri);
    if (shownW == hostWideW()) g_tallNext = fieldTallWorldRows(fm, shown, shownW, owWideW > CAMW ? owWideX : 0, owBri);   // (R6)
    hostPresentMot(pr, shown, shownW, owMot->valid); }
  if (!fm->selftest && !g_noPace) hostPace();       // the host clock (top of file): frame k due at T0 + k/60 s
  if (fm->menuPhase == 1 || fm->menuPhase == 3) {       // the overworld's own 17-frame menu fade clock
    fm->menuT++;                                     // (C2/252F / C2/257F `LDX #0011`)
    if (fm->menuT >= 17 && fm->menuPhase == 1 && fm->menuOwStashT != 0) {   // C2/2535 / C2/2E23: the stash's black frames
      if (fm->menuOwStashT < 0) {
        long cyc = 0; for (int k = 0; k < 6; k++) cyc += (long)kOwStash[k].len * 46;
        fm->menuOwStashT = (int)(cyc / CT_LOAD_FRAME_CYCLES) + 1;   // (+1: this frame, the fade's last)
      }
      fm->menuOwStashT--;
    }
    if (fm->menuT >= 17 && !(fm->menuPhase == 1 && fm->menuOwStashT > 0)) {
      fm->menuOwStashT = -1;
      if (fm->menuPhase == 1) {                      // black -> the mode-3 shell comes up (C2/8000)
        fm->menuPhase = 2; fm->menuT = 0; fm->menuSprBuiltAtP = 0;
        fm->menuShellF = -1; fm->menuBri = 0; fm->menuBriPic = 0; fm->menuRngCur = 0;  // the same shell (see menuShellF); -1: the
                                                 // menu block below advances it this frame (the field's switch
                                                 // runs after that increment), so C = this frame = 0 there too
        fm->menuShellS0 = 16;                                   // (the overworld's stretch is its own: not priced here)
        fm->menuShellP = 16 + ((fm->menuOpt == 2 || fm->menuOpt == 3) ? 1 : 2);
        fm->prevBBtn = fm->prevLBtn = fm->prevRBtn = fm->prevABtn = 1;   // same fresh-press edge guard as the field
        mSave.valid = 0;                         // C0/011B is field-only: there are no PC objects to
                                                 // restore out here, and a stale save from an earlier
                                                 // field open must never be replayed on the way out.
        { size_t o = 0; for (int k = 0; k < 6; k++) {   // C2/2E23, before C2/2552 `JSL $C2:8000`
            memcpy(fm->menuStash + o, s7 + kOwStash[k].at, kOwStash[k].len); o += kOwStash[k].len; }
          fm->menuStashOw = 1; }
        // (C2/8133 / C2/8139 run inside the shell, at C+15 -- the shared menu block)
        menuShellPrelude(s7, "menu");            // C2/8068 JSR C2/8096 -- the same five-command
                                                 // prelude the field open posts (one C2/8000).
      } else {                                   // the fade-in is done: C2/2585 STA $027C = 1
        fm->menuPhase = 0; fm->menuT = 0;
        s7[0x027C] = 1;
      }
    }
  }
  // C2/031B's latch met C2/851B's combo this frame: the cold init, then location 0 as on the field (below).
  if (g_padSoftReset) {
    g_padSoftReset = 0;
    if (!fm->coldResetHold && fm->fade != 3 && !fm->loadAtTop) {
      uint8_t* cw = fieldColdInit(fm->audio, "C2/851B L+R+Select+Start JML C0:FF00", fm->frameNo, &fm->coldResetCyc, &fm->coldResetWall);
      fm->coldResetHold = 1; fm->fadeBri = 0;
      int rl = cw[0x0100] | (cw[0x0101] << 8), rtx = cw[0x0102], rty = cw[0x0103], rb = cw[0x0104];
      fm->pendKind = 1; fm->pendDest = rl;
      fm->pendX = (rtx * 256 + ((rb & 0x04) ? 0x00 : 0x80)) / 16.0;
      fm->pendY = (rty * 256 + ((rb & 0x08) ? 0x7F : 0xFF)) / 16.0;
      fm->pendTileX = rtx; fm->pendTileY = rty; fm->pendFac = rb & 3;
      fm->pendHasFlags = 1; memcpy(fm->pendFlags, cw + 0x10000, 0x200);
      fm->fade = 1;
      printf("reboot: JML C0:0000 -> loc %03X tile(%d,%d) bits%02X\n", rl, rtx, rty, rb);
    }
  }
  fieldLockGrade(fm->frameNo);                       // same close-the-window grading as the field path
  fieldByteWatch(fm->frameNo); fm->frameNo++; g_sndTraceFrame = g_ctAudioTraceFrame = fm->frameNo;
  if (fm->worldTest && fm->wtStage == 3) {               // returned to the overworld: the loop is closed
    // CtAnimDrawPass bails after 128 links rather than hang on a malformed $0E81 chain. Reporting how often it
    // did shows the guard is not hiding a broken draw list (the !inWorld gate keeps the overworld off $0E00).
    extern int gCtDrawRunaway;   // src/move.h -- field.c does not include it, so declare it here
    printf("worldtest: draw-pass runaway trips: %d (0 = the $0E00 draw list stayed well-formed)\n", gCtDrawRunaway);
    printf("worldtest: PASS -- house -> overworld -> Truce market -> overworld; player (%d,%d) cam (%d,%d)\n",
           fm->wd.mv.posX, fm->wd.mv.posY, fm->wd.cam.bg1h, fm->wd.cam.bg1v);
    if (fm->shot) { FILE* fp = fopen(fm->shot, "wb"); if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp); fwrite(fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); } }
    fm->running = 0;
  }
  if (fm->worldTest && fm->frameNo > 1200) { printf("worldtest: FAIL (timeout at stage %d)\n", fm->wtStage); fm->running = 0; }
  if (fm->ngIntro && fm->selftest && fm->shot && fm->worldTick == (dbg.panShot ? atoi(dbg.panShot) : 800)) {  // mid-pan verification shot (CT_PANSHOT=N)
    char mp[600]; snprintf(mp, sizeof mp, "%s.pan.raw", fm->shot);
    FILE* fp = fopen(mp, "wb"); if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp); fwrite(fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
    printf("ngintro: mid-pan render at worldTick %d, cam(%d,%d) bg3(%d,%d)\n", fm->worldTick, fm->wd.cam.bg1h, fm->wd.cam.bg1v, fm->wd.cam.bg3h, fm->wd.cam.bg3v);
  }
  if (fm->ngIntro && dbg.bg3Dbg && (fm->ngIntroT % 256) == 1)   // debug: confirm the cloud layer scrolls
    fprintf(stderr, "  pan f%d cam(%d,%d) bg3(%d,%d)\n", fm->ngIntroT, fm->wd.cam.bg1h, fm->wd.cam.bg1v, fm->wd.cam.bg3h, fm->wd.cam.bg3v);
  if (fm->selftest && !fm->worldTest && !fm->ngIntro && fm->frameNo >= fm->selftestFrames) {  // interactive overworld selftest: capture
    if (fm->shot) { FILE* fp = fopen(fm->shot, "wb"); if (fp) { uint32_t w = CAMW, h = CAMH; fwrite(&w, 4, 1, fp); fwrite(&h, 4, 1, fp); fwrite(fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); } }
    // cgadsub + a whole-frame fnv: the world colour math is per-world state ($0046, blob fmt 5). menu/$027C: the byte
    // the menu poll gates on (C2/356A) and C2/2585 restores to 1 after the menu. Fields are appended, never inserted,
    // so the older `selftest-ow: world 0 ...` substring checks keep matching. The era placard is named, not hashed: the
    // era id, where the descriptor put it, how many pixels it plotted.
    printf("selftest-ow-placard: era=$%02X x=%d w=%d px=%d\n", g_placardEra & 0xFF, g_placardX, g_placardW, g_placardPx);
    // The gate itself: `start` is the placard state on the first composed frame and every `fN=` is
    // a transition, so a drive that walks and then stands still prints the whole mechanism: the
    // placard goes away on the step that zeroes $1BF7 (C2/36E7) and comes back once the script
    // leaves its `38 01` arm for `39 01` and the op-4 enqueue (C2/0B53) puts it back on the list.
    { printf("selftest-ow-placard-gate: start=%s flips:", g_placardFirstShown > 0 ? "show" : "hide");
      for (int k = 0; k < g_placardFlipN; k++) printf(" f%d=%s", g_placardFlipF[k], g_placardFlipTo[k] ? "show" : "hide");
      if (g_placardShowAt >= 0) printf(" showAt$1BF7=$%02X", g_placardShowAt);
      printf("%s\n", g_placardFlipN ? "" : " none"); }
    printf("selftest-ow: world %d cam(%d,%d) mover(%d,%d) f%d cgadsub=%02X fnv32=%08X menu=%d $027C=%02X\n",
           fm->wd.world, fm->wd.cam.bg1h, fm->wd.cam.bg1v, fm->wd.mv.posX, fm->wd.mv.posY, fm->frameNo,
           fm->wd.wram ? fm->wd.wram[0x0046] : 0, ctFnv32(fb, (size_t)CAMW * CAMH * 3),
           fm->menuPhase, fm->wd.wram ? fm->wd.wram[0x027C] : 0);
    { printf("selftest-ow-anim: lead block %04X, visible pose flips:", fm->wd.wram ? CtWorldLeadBlock(fm->wd.wram) : -1);
      for (int k = 0; k < fm->wd.owFlipN; k++) printf(" f%d=%04X", fm->wd.owFlipF[k], fm->wd.owFlipD[k] & 0xFFFF);
      printf("\n"); }
    fm->running = 0;                                                          // + exit (as the field path does; else it loops forever)
  }
}

// fieldWorldFrame's pass while no load holds the overworld (`!owLoading`): moved out unchanged (D8).
static void fieldWorldPassFrame(FieldMain* fm, int owLoading, int owResumeFrame) {
if (!owResumeFrame) {
fieldPadNmi(fm->padSerial);                        // C2/031B's pad latch: after the compare, before the world's tick
CtMenuClockTick(CtWramSys(fieldWram()));       // ...and its third routine, C2/85AE, the play clock (see the field's)
}
int wUp = 0, wDown = 0, wLeft = 0, wRight = 0;
// The pad is read by the lead's handler alone, and only in free roam: C2/3567 `LDA $027C / CMP #01 / BNE C2/35E0`
// (the tick only) guards both the d-pad and the A that enters a location (C2/35E5), and the handler is the
// class-$3404 block the bootstrap spawns on its interactive branch. A cutscene world (the ferry, the attract's
// flyover) has neither, so nothing reads the pad.
int owPad = fm->wd.wram && (owBootstrapObjects() ? CtWorldHasLead(fm->wd.wram) : 1) && fm->wd.wram[0x027C] == 1;
// (--worldtest's walk is timed from the first frame the pad is read -- the bootstrap spawns the lead and its `13 7C 02
//  01` opens free roam some frames after the entry, and a drive keyed on the entry pressed into nothing)
static int wtPad0 = -1;
if (fm->worldTick == 0) wtPad0 = -1;
if (owPad && wtPad0 < 0) wtPad0 = fm->worldTick;
int wtT = wtPad0 < 0 ? -1 : fm->worldTick - wtPad0;
if (fm->worldTest && dbg.owIdleShot) {
  // headless idle-fidget test: enter the OW then stand still; the $02B1 timer fires at 240.
} else if (fm->worldTest) {                          // scripted: spawn -> the Truce-market door, then enter
  if (wtT < 0) {}
  else if (wtT < 72) wLeft = 1;
  else if (wtT < 80) wDown = 1;
  else if (wtT < 88) wLeft = 1;
  if (wtT >= 110 && wtT < 118 && fm->wd.wram) fm->wd.wram[0x00F8] |= 0x80;   // A held, as the pad latch would leave it (C2/3572 reads the level)
} else if (fm->walkScript || fm->playScript) {           // the headless drive, parsed above the mode split
  wUp = fm->wsDy < 0; wDown = fm->wsDy > 0; wLeft = fm->wsDx < 0; wRight = fm->wsDx > 0;
} else {
  uint16_t kp = fieldKeyPad();
  wUp = (kp & PAD_UP) != 0; wDown = (kp & PAD_DOWN) != 0;
  wLeft = (kp & PAD_LEFT) != 0; wRight = (kp & PAD_RIGHT) != 0;
}
// The lead's visit (owLeadSlotVisit, called in its slot of the pass) takes the iteration's pad as latched and the
// host's states as they stand; a resumed pass keeps the pad its first half latched.
g_owLead.wd = &fm->wd; g_owLead.eventModule = &fm->owEventModule; g_owLead.vehicleModule = &fm->owVehicleModule;
if (!owResumeFrame) { g_owLead.up = wUp; g_owLead.down = wDown; g_owLead.left = wLeft; g_owLead.right = wRight; }
g_owLead.fade = fm->fade != 0; g_owLead.menuPhase = fm->menuPhase != 0; g_owLead.exitWait = fm->owExitWait != 0;
g_owLead.hostRan = 0; g_owLead.enterReq = 0; g_owLead.gate = 0; g_owLead.enterOk = (fm->owEnterCd == 0);
if (fm->fade || !owPad || fm->menuPhase || fm->owExitWait || fm->owExit3Pend) { wUp = wDown = wLeft = wRight = 0; }   // frozen during a scene-transition
                                            // fade, and under the menu's two fades: C2/356C
                                            // `$027C != 1 -> JSR C2/0E1D / CLC / RTS` = anim only, no input.
                                            // The ambient object VM, camera and streamer below keep running,
                                            // as in the 17-frame window.
// The era indicator hides while walking and re-surfaces after the player has been still ~84
// frames (oracle: walk then idle N -> the "1000 A.D." box returns at N~84). Reset on any input.
static int owIdle = 0;
owIdle = (wUp | wDown | wLeft | wRight) ? 0 : owIdle + 1;
// (the idle-fidget timer $02B1 and the fidget itself live where the ROM keeps them: the lead
//  block's anim sub-VM, installed and ticked by CtWorldLeadAnimFrame below)
// The NMI's VRAM queue (C2/0405): what the objects' anim op 6 queued last frame lands in VRAM before this one's pass.
if (owResumeFrame) { wUp = wDown = wLeft = wRight = 0; }   // the resumed pass reads no pad (see owPassResume)
if (!owResumeFrame) CtWorldNmiVramQueue(fm->wd.wram, fm->wd.vram);
// C2/032B `JSR C2/0C4D`: the draw list is emptied before the whole object pass -- the lead block's tick below
// is part of that pass and enqueues too. (A resumed pass keeps what its first half enqueued.)
if (!owResumeFrame) CtWorldDrawListReset(fm->wd.wram);
if (owResumeFrame) {
  // the rest of a suspended pass: the blocks before the suspension already ran in its first half
} else if (fm->ngIntro) {                           // new-game 1000 A.D. intro pan: no player mover, no input.
  g_owNoMarker = 1;
  // The cutscene's own scripts move the camera (the C2/066C / C2/0568 steppers, op 0x32, world.c obScroll) and ask
  // for loc $10F at the pan's frame 1533 (C2/1100: `$0100 = 010F` C2:1150, `$027C = 02` C2:1163), the frame
  // NG_PAN_END names. This branch does the NMI's part: CtWorldStreamFrame flushes the staged columns/rows and runs
  // the BG3 tick (C2/75C3).
  CtWorldStreamFrame(&fm->wd.stm, &fm->wd.cam, fm->wd.wram, 0, 0);
  if (++fm->ngIntroT >= NG_PAN_END && !fm->fade && !owBootstrapObjects()) {   // pan complete -> loc 271 (the snapshot path)
    fm->ngIntro = 0;                                 // (oracle: 496->271 auto @f1533). 271 plays the 3-page "Crono...
    // Note: g_owNoMarker stays 1 here. The ROM suppresses the era OBJ whenever the overworld is in cutscene mode
    // ($027C=0), which includes the post-pan fade-out to loc 271, not just the pan. It is cleared on the next
    // interactive overworld entry.
    fm->pendKind = 1; fm->pendDest = 271; fm->pendX = 31 * 16 + 8; fm->pendY = (31 * 256 + 0xFF) / 16.0; fm->pendTileX = fm->pendTileY = 31; fm->pendFac = 1;  // Crono! Good morning,
    // ^ lead PC parked off-screen (tile 31,31 = the direct --scene 271 default; cam stays 0,31) so 271
    //   renders black + textbox only -- the ROM's 271 has no visible PC (obj10 is sprite-less). (8,8 = on-screen.)
    fm->pendHasFlags = fm->haveFlagsBuf; if (fm->haveFlagsBuf) memcpy(fm->pendFlags, fm->flagsBuf, 0x200);   // Crono!" text (str 0x05,
    fm->fade = 1;                                    // gated storyline<3) over a black screen, then self-routes to
    if (fm->selftest) printf("ngintro: pan complete (%d f) -> loc 271 (wake-up intro)\n", NG_PAN_END);  // loc 2 (op-0xE0).
  }
} else if (fm->wd.wram && (fm->wd.wram[0x0280] != 0 || fm->wd.wram[0x0281] != 0) && fm->wd.wram[0x027E] == 0
           && (owBootstrapObjects() ? CtWorldHasLead(fm->wd.wram) : 1)) {
  // An event cell's script ($0280 = 1, world.c obEntryScan): the lead walks its sub-script in its own slot of the pass
  // (C2:345D's second row), and the frame it ends, C2/34F8 there too. The host only flushes what the steppers staged.
  CtWorldStreamFrame(&fm->wd.stm, &fm->wd.cam, fm->wd.wram, 0, 0);
  fm->owEventModule = 1;
} else if (fm->wd.wram && fm->wd.wram[0x027E] != 0 && (owBootstrapObjects() ? CtWorldHasLead(fm->wd.wram) : 1)) {
  // A vehicle's module ($027E 2-5: boarding, riding, stepping out). The lead's handler is then the ROM's own and runs in
  // its slot of the object pass (world.c obLeadModule); so does the Epoch, which scrolls the camera itself (C2/4675).
  // What the host does here is the NMI's half: flush what the steppers staged.
  CtWorldStreamFrame(&fm->wd.stm, &fm->wd.cam, fm->wd.wram, 0, 0);
  fm->owVehicleModule = 1;
} else if (fm->wd.wram && CtWorldHasLead(fm->wd.wram)) {
  // Free roam with a lead block: its visit is the pass's, in its slot (owLeadSlotVisit) -- the mover, the camera
  // apply, the pose machine, the trail ring. Here, the NMI's half: flush what the steppers staged.
  CtWorldStreamNmi(&fm->wd.stm);
} else {
  int wdx = 0, wdy = 0;
  // (No lead block: a cutscene world, the frame before the bootstrap spawns the lead, or a replayed snapshot.)
  // Stepping out of a vehicle: the frame `$027E` comes back to 0 the lead's phase is 0 (C2/34AD, and C2/340E's
  // compare against `$027F`), so its handler runs the init C2/34F8 from the spot C2/34AD left in `$0283` / `$0285`;
  // the host's mover, that handler's module 0, restarts there at rest.
  if (fm->owEventModule && fm->wd.wram) {              // ...and after an event the mover restarts where its script left the lead
    fm->owEventModule = 0;
    fm->wd.mv.posX = fm->wd.mv.probeX = (uint16_t)(fm->wd.wram[0x0283] | (fm->wd.wram[0x0284] << 8));
    fm->wd.mv.posY = fm->wd.mv.probeY = (uint16_t)(fm->wd.wram[0x0285] | (fm->wd.wram[0x0286] << 8));
    fm->wd.mv.velX = fm->wd.mv.velY = 0; fm->wd.mv.phase = 1; fm->wd.mv.moving = 0;
  }
  if (fm->owVehicleModule && fm->wd.wram) {
    fm->owVehicleModule = 0;
    fm->wd.mv.posX = fm->wd.mv.probeX = (uint16_t)(fm->wd.wram[0x0283] | (fm->wd.wram[0x0284] << 8));
    fm->wd.mv.posY = fm->wd.mv.probeY = (uint16_t)(fm->wd.wram[0x0285] | (fm->wd.wram[0x0286] << 8));
    fm->wd.mv.velX = fm->wd.mv.velY = 0; fm->wd.mv.phase = 1; fm->wd.mv.moving = 0;
    if (owBootstrapObjects() ? CtWorldHasLead(fm->wd.wram) : 1) {
      uint8_t* LB = fm->wd.wram + CtWorldLeadBlock(fm->wd.wram);
      LB[OWOBJ_XPOS] = fm->wd.wram[0x0283]; LB[OWOBJ_XPOS + 1] = fm->wd.wram[0x0284];
      LB[OWOBJ_YPOS] = fm->wd.wram[0x0285]; LB[OWOBJ_YPOS + 1] = fm->wd.wram[0x0286];
      CtWorldLeadReinit(fm->wd.wram);
    }
  }
  uint8_t ph0 = fm->wd.mv.phase;
  // C2/3567's other arms (disasm/notes/menu2_overworld_entry.md sec. 2.3): on the input frame (phase 1) of free roam
  // the lead reads the held word $00F8: A (0x0080, unless `$1B32` is negative: C2/35E5) and X (0x0040, C2/35F3)
  // first, then Y (0x0001, storyline >= 0x49 -> `$027C = 9`, C2/3605-3614), Select (0x0004 -> `$027C = 6`, C2/35FC),
  // then the d-pad. Both stores branch to the idle path C2/35B3: no step that frame.
  if (ph0 == 1 && fm->wd.wram[0x027C] == 1 && !fm->fade && !fm->menuPhase && !fm->owExitWait) {
    uint16_t f8 = (uint16_t)(fm->wd.wram[0x00F8] | (fm->wd.wram[0x00F9] << 8));
    int aArm = (f8 & 0x0080) && !(fm->wd.entryLatch & 0x8000);     // 3577 BIT #0080 / 35E5 LDA $1B32 / BMI
    // C2/35EA-35F1 `LDA #03 / STA $027C`: the entrance is taken here, on the lead's input frame, with A held in $00F8
    // (the level, not a fresh press). Measured on playthrough leg 105: menu2_overworld_entry.md.
    if (aArm) fm->owEnterReq = 1;
    if (f8 && !aArm && !(f8 & 0x0040)) {
      uint8_t to = ((f8 & 0x0001) && CtWramGlb(fieldWram())[0x0000] >= 0x49) ? 0x09   // 3584 / 3607 CMP #49
                 : (f8 & 0x0004) ? 0x06 : 0;                                          // 358E BIT #0004
      if (to) { fm->wd.wram[0x027C] = to; wUp = wDown = wLeft = wRight = 0; }
    }
  }
  CtWorldMoverFrame(&fm->wd.mv, fm->wd.wram, wUp, wDown, wLeft, wRight, &wdx, &wdy);
  CtWorldStreamFrame(&fm->wd.stm, &fm->wd.cam, fm->wd.wram, wdx, wdy);
  // Mirror the camera back into $7E:00E3..$00EA. The ROM keeps the two BGs' tile scrolls there
  // (CtWorldStreamSeed reads them from those cells), and the overworld's object scripts read them too:
  // C2/09C5 takes `$E3,X`/`$E7,X` and scales them by eight, and op $05's return position is
  // `($E5 + $10) % $C0` / `(($E9 + $10) & $7F)` (C2/1100; sequence_table.md 9.12).
  for (int bg = 0; bg < 2; bg++) {
    uint16_t h = fm->wd.stm.e3[bg], v = fm->wd.stm.e7[bg];
    fm->wd.wram[0xE3 + bg * 2] = (uint8_t)h; fm->wd.wram[0xE4 + bg * 2] = (uint8_t)(h >> 8);
    fm->wd.wram[0xE7 + bg * 2] = (uint8_t)v; fm->wd.wram[0xE8 + bg * 2] = (uint8_t)(v >> 8);
  }
  // The lead's animation, in the handler's own order: the press installs the walk id, the blocked
  // press the stand id, an idle frame the stand id (or the fidget at $02B1 == $F0), and every path
  // ends in the C2/0E1D tick. `dir` is the ROM's d-pad priority Up > Down > Left > Right (C2/3593-35B0);
  // a fade / menu / ride is $027C != 1 and only ticks (C2/356A).
  { int dir = wUp ? 0 : wDown ? 1 : wLeft ? 2 : wRight ? 3 : -1;
    if (fm->fade || fm->menuPhase || fm->owExitWait) dir = -2;
    int blocked = (ph0 == 1 && dir >= 0 && fm->wd.mv.phase == 1 && fm->wd.mv.velX == 0 && fm->wd.mv.velY == 0);
    // The lead is an object (the handler C2/3404 of a block the world's bootstrap spawns on its interactive
    // branch), and a scene world spawns none (world.c CtWorldHasLead). With no $3404 block there is neither a
    // position to write nor a pose machine to run; running it anyway would fall back to $0D70, the scene's own
    // script object ($0F63), and tick that a second time a frame.
    if (fm->wd.wram && (owBootstrapObjects() ? CtWorldHasLead(fm->wd.wram) : 1)) {
      // The lead's position lives in its block (+14/+18: C2/0F38 moves them, and the mover seed reads $0D84/$0D88)
      // and that is what C2/0B53 copies into the draw list. This port moves it in CtWorldMover instead, so the
      // block is given the mover's pixel before the tick that enqueues it -- the ROM's C2/3731 order.
      uint8_t* LB = fm->wd.wram + CtWorldLeadBlock(fm->wd.wram);
      LB[OWOBJ_XPOS] = (uint8_t)fm->wd.mv.posX; LB[OWOBJ_XPOS + 1] = (uint8_t)(fm->wd.mv.posX >> 8);
      LB[OWOBJ_YPOS] = (uint8_t)fm->wd.mv.posY; LB[OWOBJ_YPOS + 1] = (uint8_t)(fm->wd.mv.posY >> 8);
      // ...and its phase byte +02 with them: the mover's phase is that byte (1 = the input frame C2/3567, 2 = the
      // step C2/36ED; C2/36EA's INC, C2/3757's return). A lead's block alone -- the fallback $0D70 is another
      // object's. Phase 0, the init, is the block's own in the pass (world.c, the lead's slot).
      if ((LB[0] | (LB[1] << 8)) == 0x3404) LB[2] = (uint8_t)fm->wd.mv.phase;
      g_owLead.hostRan = 1;
      CtWorldLeadAnimFrame(fm->wd.wram, dir, ph0, blocked, fm->wd.pfac);
      // C2/3745-3757: the frame the step arrives (the mover's phase 2 -> 1), the handler pushes the lead's
      // position onto its trail ring -- after its tick (3731), before the followers' blocks read it in the pass.
      if (ph0 == 2 && fm->wd.mv.phase == 1) { CtWorldLeadRingPush(fm->wd.wram); CtWorldLeadArrive(fm->wd.wram); }
      fm->wd.pfac = fm->wd.wram[CtWorldLeadBlock(fm->wd.wram) + 0x28] & 3; }   // the facing IS +28 & 3
  }
  fm->wd.prevPhase = fm->wd.mv.phase;
}
// ---- Feed the music-zone object (C2/2F94) the state it reads, then run the object array ----
// $0283/$0285 mirror the player's world position (they track $0D84/$0D88), written after the mover so the position is
// this frame's. $027C = 0 (C2/2C20, the world load) and 1 (the init script's op $13, C2/12C8) are both inside the
// handler's {0,1,7} gate.
{ uint8_t* wr = fm->wd.wram;
  if (!fm->owVehicleModule && !fm->owEventModule && !CtWorldHasLead(wr)) {   // (a lead block's handler writes them: its visit, a vehicle's module, an event)
  wr[0x0283] = (uint8_t)fm->wd.mv.posX; wr[0x0284] = (uint8_t)(fm->wd.mv.posX >> 8);
  wr[0x0285] = (uint8_t)fm->wd.mv.posY; wr[0x0286] = (uint8_t)(fm->wd.mv.posY >> 8);
  // ...and C2/3ACB, the other half of that mirror, which the save reads: the mover's five commit arms (C2/34F3, 352D,
  // 3742, 384F, 38EF) store $0283/$0285 and `JSR C2/3ACB`, which writes the position in 8-pixel cells (`LDA $0283 /
  // LSR x3 / STA $0102`, `LDA $0285 / LSR x3 / STA $0103`). $0102/$0103 are in the save record {$0100, bank 00, 16
  // bytes} (menu.c CT_SAVE_RECS); the load's overworld arm is the inverse (`pendWX = rtx * 8`).
  wr[0x0102] = (uint8_t)(fm->wd.mv.posX >> 3);
  wr[0x0103] = (uint8_t)(fm->wd.mv.posY >> 3);
  }
  // ...but not $0104: walking writes none on the cartridge (its thirteen C2 writers are all transitions), and it is
  // the arrival byte C2/3533 reads at the lead's init.
  // $027C is the overworld module state (the menu's entry gate, C2/356A CMP #01). Under the bootstrap the world load
  // zeroes it (C2/2C1D) and the world's own script raises it with op $13 (`13 7C 02 01`, the store at C2/12C8); a
  // replayed snapshot would never raise it, so this writes the settled value: 1 = free roam, 0 = cutscene
  // (g_owNoMarker). Not while the menu owns the module (C2/35F3 set it to 5). Both values are inside the music
  // object's {0,1,7} gate (C2/2FDA). overworld.md.
  if (!fm->menuPhase && !owBootstrapObjects()) wr[0x027C] = (uint8_t)(g_owNoMarker ? 0 : 1);
  // The same bridge for the brightness: a replayed snapshot never runs the bootstrap's op 0x29, so nothing would
  // ever light $1C/$1D. It holds the value that fade object settles on (C2/2183: $1D = 0F, $1C = 0).
  if (!fm->menuPhase && !owBootstrapObjects()) { wr[0x001C] = 0x00; wr[0x001D] = 0x0F; }
  // ($027E is the lead's module -- C2/3404's table -- and the boarding manager $309E moves it: no pin.)
  // The mailbox is not cleared here: the ROM gates the overworld post on $1BEC (C2/0454), which makes a stale $1E00
  // harmless, while a clear would eat a command staged after this frame's service (worldEnterSong).
  { static uint8_t f1c = 0xFF, f1d = 0xFF, fb6 = 0xFF;   // CT_OWFADETRACE: the fade objects' three bytes, on change
    static int ft = -1; if (ft < 0) { const char* e = getenv("CT_OWFADETRACE"); ft = (e && *e) ? 1 : 0; }
    if (ft) { CtWorldAmbientFrame(fm->wd.wram, &fm->wd.cam, &fm->wd.stm);
              if (wr[0x1C] != f1c || wr[0x1D] != f1d || wr[0x1BF6] != fb6) {
                f1c = wr[0x1C]; f1d = wr[0x1D]; fb6 = wr[0x1BF6];
                printf("owfade: f%d $1C=%02X $1D=%02X $1BF6=%02X\n", fm->frameNo, f1c, f1d, fb6); } }
    else
  CtWorldAmbientFrame(fm->wd.wram, &fm->wd.cam, &fm->wd.stm); }      // birds & co: the ambient script VM
  // C2/0184 then C2/0336: this frame's NMI DMAs last frame's shadow to OAM, and only after the object pass is
  // the next one built -- so what is composed below is the copy taken here.
  // A pass its inline JSL suspended (world.c obNative) ends neither its OAM build nor its C2/033B here: they run on the
  // frame the JSL returns, after the rest of the pass -- and that frame takes no new OAM DMA (no NMI began on it).
  { int sn = CtWorldTakePassSuspend(), wasResume = owResumeFrame;
    fm->owPassResume = 0;
    if (sn > 0) { fm->owPassHold = sn - 1; fm->owPassResume = 1; }
    if (!wasResume) owLatchShow(&fm->wd);
    if (sn <= 0) {
  if (fm->owGaugePh == 3 || fm->owGaugePh == 4 || fm->owMapPh == 3 || fm->owMapPh == 4)   // (the gauge's and the map's OBJ: the shadows $22 / $28)
    CtWorldOamBuild(fm->wd.wram, (uint16_t)(wr[0x22] | (wr[0x23] << 8)), (uint16_t)(wr[0x28] | (wr[0x29] << 8)));
  else
  CtWorldOamBuild(fm->wd.wram, fm->wd.cam.bg2h, fm->wd.cam.bg2v);
  wr[0x4C] |= 0x01;                             // C2/033B: the pass is complete, the next NMI may upload
    } }
  // The main thread after this NMI (C2/23CF: `JSR C2/046E` then the module of `$027C`), for the time gauge.
  if (fm->owGaugePh == 0 && wr[0x027C] == 0x08) {                        // C2/261D: the fade object, then 18 NMIs
    CtWorldSpawnVm(wr, 0xC2, 0x2EC1);
    fm->owGaugePh = 1; fm->owGaugeT = 0x12;
  } else if (fm->owGaugePh == 1 && --fm->owGaugeT == 0) {
    // C2/2634-2658, NMI off: the song's stop (`$1E00 = 82`, JSL C7/0004), C2/2E23's stash, C2/6A34 up to its NMI on.
    // Priced as the ROM's (the rule's NMI-off stretch from phase 0): the stash's 0x60F8 bytes at 46 master cycles, then
    // C2/26A8 524,674 and C2/7389 2,248,948 (measured with `--callrom` from the gauge's own state, saves/epoch_re: f28,
    // refresh excluded): 3,915,526 cycles, 11 frames.
    wr[0x1E00] = 0x82; wr[0x1E01] = 0x00; wr[0x1E02] = 0xFF;
    fieldSoundFlush(wr);
    { size_t o = 0; for (int k = 0; k < 6; k++) { memcpy(fm->menuStash + o, wr + kOwStash[k].at, kOwStash[k].len); o += kOwStash[k].len; } }
    CtWorldGaugeEnter(wr, fm->wd.vram);
    long cyc = 0; for (int k = 0; k < 6; k++) cyc += (long)kOwStash[k].len * 46;
    cyc += 524674L + 2248948L;
    fm->owGaugePh = 2; fm->owGaugeT = owNmiOffFrames(cyc, &fm->owGaugeEarly);
    if (getenv("CT_OWGAUGETRACE")) printf("owgauge: f%d load, %ld cycles = %d frame(s)\n", fm->frameNo, cyc, fm->owGaugeT);
  } else if (fm->owGaugePh == 3) {
    // C2/6A96 `LDX #0012 / JSR C2/0454`, then C2/6A9C `JSR C2/046E / LDA $027C / CMP #08`: the first look is after the
    // 19th NMI; once `$027C` has moved, C2/6AA6's fade-out script and 18 NMIs.
    if (++fm->owGaugeN >= 19 && wr[0x027C] != 0x08) { CtWorldGaugeLeave(wr); fm->owGaugePh = 4; fm->owGaugeT = 0x12; }
  } else if (fm->owGaugePh == 4 && --fm->owGaugeT == 0) {
    // C2/6AB4 `$1E = 09`, NMI off; C2/2665 -> C2/2E72 (the six blocks back), C2/03EF; unless the trip set `$7F01F4 & 0A`
    // or `$7F01F5 & 02`, C2/2C93 rebuilds the world: the stash's bytes at 46 cycles, then owRebuildCycles.
    wr[0x1E] = 0x09;
    { size_t o = 0; for (int k = 0; k < 6; k++) { memcpy(wr + kOwStash[k].at, fm->menuStash + o, kOwStash[k].len); o += kOwStash[k].len; } }
    wr[0x5E] = 0; wr[0x5F] = 0; wr[0xE0] = 0x00; wr[0xE1] = 0xF0; wr[0xE2] = 0x7E; memset(wr + 0x60, 0, 0x80);
    // C2/265E-266C: with `$7F01F4 & 0A` or `$7F01F5 & 02` (the Epoch's trip: $7F01F5 bit 1 is set by the time the gauge
    // returns on another era) the ROM branches to C2/2681 -- no C2/2C93, no C2:2EC4 fade-in, no 0x11 NMIs, no
    // `$027C = 1`: only `LDA #03 / TSB $4C` and the NMI back on, the trip's `$027C = 7` kept for the Epoch's state 6.
    fm->owGaugeTrip = (wr[0x101F4] & 0x0A) || (wr[0x101F5] & 0x02);
    if (fm->haveWorld && !fm->owGaugeTrip) { worldReloadMenuScratch(&fm->assets, &fm->wd); worldReloadVram(&fm->assets, &fm->wd); }
    long cyc = fm->owGaugeTrip ? 0 : (owRebuildCycles(fm->haveWorld ? fm->wd.world : 0) + owBlackOmenCyc(&fm->wd));
    for (int k = 0; k < 6; k++) cyc += (long)kOwStash[k].len * 46;
    fm->owGaugePh = 5; fm->owGaugeT = owNmiOffFrames(cyc, &fm->owGaugeEarly);
    if (getenv("CT_OWGAUGETRACE")) printf("owgauge: f%d return, %ld cycles = %d frame(s)\n", fm->frameNo, cyc, fm->owGaugeT);
  } else if (fm->owGaugePh == 6 && --fm->owGaugeT == 0) {
    wr[0x027C] = 0x01; fm->owGaugePh = 0;                               // C2/26A0 `LDA #01 / STA $027C`
  }
  // ...and for the world map (C2/258D).
  if (fm->owGaugePh == 0 && fm->owMapPh == 0 && wr[0x027C] == 0x06) {        // C2/2591: the mosaic and fade object, 34 NMIs
    CtWorldSpawnVm(wr, 0xC2, 0x2EC7);
    fm->owMapPh = 1; fm->owMapT = 0x22;
  } else if (fm->owMapPh == 1 && --fm->owMapT == 0) {
    // C2/25A4-25CF, NMI off: HDMA off (`$4A = 0`), $0000-00EF and the object array $0B30-1B2F stashed in $7F (MVN),
    // C2/631F up to its NMI on. Priced as the ROM's: the MVNs' 0x10F0 bytes at 46 master cycles, C2/27DE's seven
    // decompressions (owMapLzCycles) and the rest of C2/631F as measured (ow_world_map.md).
    #ifndef CT_OW_631F_REST
    #define CT_OW_631F_REST 20366238L
    #endif
    wr[0x4A] = 0;
    memcpy(owMapStash, wr, 0xF0); memcpy(owMapStash + 0xF0, wr + 0x0B30, 0x1000);
    CtWorldMapEnter(wr, fm->wd.vram);
    long rl0 = 0; const uint8_t* rom0 = CtBattleRom(&rl0);
    long cyc = (long)sizeof owMapStash * 46 + owMapLzCycles(rom0, (size_t)rl0, fm->haveWorld ? fm->wd.world : 0) + CT_OW_631F_REST;
    fm->owMapPh = 2; fm->owMapT = owNmiOffFrames(cyc, &fm->owMapEarly);
    if (getenv("CT_OWGAUGETRACE")) printf("owmap: f%d load, %ld cycles = %d frame(s)\n", fm->frameNo, cyc, fm->owMapT);
  } else if (fm->owMapPh == 3) {
    if (wr[0x027C] != 0x06) { fm->owMapPh = 4; fm->owMapT = 0x11; }          // C2/63BA-63C7: a look after every NMI, then 17
  } else if (fm->owMapPh == 4 && --fm->owMapT == 0) {
    // C2/63CA `$1E = 09`, `$2101 = 60`, NMI and HDMA off; C2/25D2-25F3: the two blocks back, C2/03EF, C2/2C93 (the world
    // rebuilt); C2:2ED0 the way back, `$1B58` -> `INC $1B59`, `TSB $4C #03`, the NMI on. Priced: the MVNs, owRebuildCycles.
    wr[0x1E] = 0x09; wr[0x4A] = 0;
    memcpy(wr, owMapStash, 0xF0); memcpy(wr + 0x0B30, owMapStash + 0xF0, 0x1000);
    wr[0x5E] = 0; wr[0x5F] = 0; wr[0xE0] = 0x00; wr[0xE1] = 0xF0; wr[0xE2] = 0x7E; memset(wr + 0x60, 0, 0x80);
    if (fm->haveWorld) { worldReloadMenuScratch(&fm->assets, &fm->wd); worldReloadVram(&fm->assets, &fm->wd); }
    CtWorldSpawnVm(wr, 0xC2, 0x2ED0);
    if (wr[0x1B58]) wr[0x1B59]++;
    wr[0x4C] |= 0x03;
    long cyc = (long)sizeof owMapStash * 46 + (owRebuildCycles(fm->haveWorld ? fm->wd.world : 0) + owBlackOmenCyc(&fm->wd));
    fm->owMapPh = 5; fm->owMapT = owNmiOffFrames(cyc, &fm->owMapEarly);
    if (getenv("CT_OWGAUGETRACE")) printf("owmap: f%d return, %ld cycles = %d frame(s)\n", fm->frameNo, cyc, fm->owMapT);
  } else if (fm->owMapPh == 6 && --fm->owMapT == 0) {
    wr[0x027C] = 0x01; fm->owMapPh = 0;                                 // C2/2615 `LDA #01 / STA $027C`
  }
  // (The ambient pass includes the spawner -- natives 754D/7598 + RNG -- and the music object.)
  // One of its opcodes can ask to leave: C2/1100 (object-VM op $05) writes the destination into $0100-$0104 and then
  // `LDA #02 / STA $027C` (how the attract advances; sequence_table.md 9). Polled below, right after the VM ran.
  // A script can also move the camera through $00E3/$00E7 (a plain `13 E3 00 60`, stored at C2/12C8): read back here,
  // on change only and only the tile part.
  if (owBootstrapObjects()) {
    uint16_t sh = (uint16_t)(fm->wd.wram[0xE3] | (fm->wd.wram[0xE4] << 8));
    uint16_t sv = (uint16_t)(fm->wd.wram[0xE7] | (fm->wd.wram[0xE8] << 8));
    if (sh != fm->wd.stm.e3[0] || sv != fm->wd.stm.e7[0]) {
      fm->wd.cam.bg1h = fm->wd.cam.bg2h = (uint16_t)(sh * 8);
      fm->wd.cam.bg1v = fm->wd.cam.bg2v = (uint16_t)(sv * 8);
      CtWorldTilemapBuild(&fm->wd.stm, fm->wd.wram, &fm->wd.cam);   // the whole map moved: rebuild
      printf("ow-script-cam: a script moved the camera to tile (%d,%d)\n", sh, sv);
    }
  }
  { static int ct = -1; if (ct < 0) { const char* e = getenv("CT_OWCAMTRACE"); ct = (e && *e) ? 1 : 0; }
    if (ct) printf("owcam t%d $24=%04X $2A=%04X $20=%04X $26=%04X $E3=%04X $E7=%04X ng=%d f%d loc%03X\n", fm->worldTick, fm->wd.cam.bg3h, fm->wd.cam.bg3v, fm->wd.cam.bg1h, fm->wd.cam.bg1v,
                   fm->wd.wram[0xE3] | (fm->wd.wram[0xE4] << 8), fm->wd.wram[0xE7] | (fm->wd.wram[0xE8] << 8), fm->ngIntroT, fm->frameNo,
                   fm->wd.wram[0x0100] | (fm->wd.wram[0x0101] << 8));
    { static int bt = -2; if (bt == -2) { const char* e = getenv("CT_OWBLKTRACE"); bt = e && *e ? (int)strtol(e, NULL, 16) : -1; }
      if (bt >= 0 && fm->wd.wram) printf("owblk t%d ng=%d $%04X=%04X x=%04X y=%04X $22=%04X $28=%04X\n", fm->worldTick, fm->ngIntroT, bt,
                                      fm->wd.wram[bt] | (fm->wd.wram[bt + 1] << 8), fm->wd.wram[bt + 0x14] | (fm->wd.wram[bt + 0x15] << 8),
                                      fm->wd.wram[bt + 0x18] | (fm->wd.wram[bt + 0x19] << 8), fm->wd.cam.bg2h, fm->wd.cam.bg2v); }   // (probe) one block a frame
    if (ct && fm->wd.cam.bg3hLineOn) {                   // the per-line BG3 H table (world.c owBg3WaveTick): phase + lines 0-7
      printf("owbg3line t%d phase=%04X", fm->worldTick, fm->wd.cam.wavePhase);
      for (int l = 0; l < 8; l++) printf(" %04X", fm->wd.cam.bg3hLine[l]);
      unsigned hsum = 0; for (int l = 0; l < 224; l++) hsum = hsum * 31u + fm->wd.cam.bg3hLine[l];
      printf(" sum=%08X top=%04X\n", hsum, fm->wd.cam.waveTop); } }
  // State 3's eighteenth NMI has run: C2/246C-24D2 make the location change (op $05's stores, without its $027C
  // request) and fall into state 2's code -- the same transition the poll below takes for op $05.
  int owExitGo = 0;
  if (fm->owExitWait > 0 && --fm->owExitWait == 0) { CtWorldLocationStores(fm->wd.wram, fm->wd.wram + 0x7E00 + fm->owExitOff + 2); owExitGo = 1; }
  if ((fm->wd.wram[0x027C] == 2 || owExitGo) && !fm->fade) {
    int dl = fm->wd.wram[0x0100] | (fm->wd.wram[0x0101] << 8);
    if (dl < 0x1F0) {
      // C2/24E0 JSR C2/26F0 (state 2, every exit into a location, op $05's and an entrance's alike): `LDX #1BA7 /
      // LDY #01F0 / LDA #000F / MVN $7F,$00`, the world's flag block back to the story page, the reverse of the
      // load's C2/26D6. The world's scripts write the block, not the page (the ferry's crossing clears its
      // direction bit at $1BA7, C2:12FC), and only this copy takes it to $7F:01F0.
      memcpy(fm->wd.wram + 0x101F0, fm->wd.wram + 0x1BA7, 16);
      // C2/24E3-2501, the same state 2: `LDA #82 / STA $1E00 / STZ $1E01 / LDA #FF / STA $1E02 / JSL C7/0004`, then the
      // same with $83 ($1E03 as it stands), before the JML.
      owExitSoundPosts(fm->wd.wram);
      fm->pendKind = 3; fm->pendDest = dl;
      // C0/42B8's arrival law, as at every other location change here: the location loader places the lead from
      // $0102-$0104 (bit 2 of $0104: $1800 = 00 else 80; bit 3: $1880 = 7F else FF).
      { int ra = fm->wd.wram[0x0104];
        fm->pendX = (fm->wd.wram[0x0102] * 256 + ((ra & 0x04) ? 0x00 : 0x80)) / 16.0;
        fm->pendY = (fm->wd.wram[0x0103] * 256 + ((ra & 0x08) ? 0x7F : 0xFF)) / 16.0; }
      fm->pendTileX = fm->wd.wram[0x0102]; fm->pendTileY = fm->wd.wram[0x0103];
      fm->pendFac = fm->wd.wram[0x0104] & 3;
      // No fade-out of the host's own. The main loop's state 2 (C2/24D5) is `SEI / NMITIMEN 0 / ... / JML $C0:0000` on its
      // next pass: whatever darkening there is, the script did before op $05 with its own op 0x28 (the attract's
      // `28 01 / 38 12 / 15 A9 1B 80 / 05`). So the transition runs at once, on the next frame.
      fm->fade = 1; fm->fadeBri = 0;
      printf(owExitGo ? "ow-entry: C2/2470 -> loc %03X tile(%d,%d) flags=%X ret=%03X/(%d,%d) $027C=%02X\n"
                      : "ow-op05: C2/1100 -> loc %03X tile(%d,%d) flags=%X ret=%03X/(%d,%d)\n",
             dl, fm->wd.wram[0x0102], fm->wd.wram[0x0103], fm->wd.wram[0x0104],
             fm->wd.wram[0x0105] | (fm->wd.wram[0x0106] << 8), fm->wd.wram[0x0107], fm->wd.wram[0x0108], fm->wd.wram[0x027C]);
      printf("ow-op05-cam: $20=%04X $22=%04X $26=%04X $28=%04X\n",   // the scroll words the ROM holds at
             fm->wd.cam.bg1h, fm->wd.cam.bg2h, fm->wd.cam.bg1v, fm->wd.cam.bg2v);  // $0020/$0022/$0026/$0028
    } else {
      // ...and into another world. State 2 does not look at the destination (`SEI / NMITIMEN 0 / JSR C2/26F0 /
      // $1E00 = 82, 83 / JML $C0:0000`), and the reset's C0/006B `CPX #01F0 / BMI` sends a $0100 of $1F0 or more to
      // the overworld loader again. Lavos's rising is one: 1F4's script ends `05 F5 01 08 08` (C2/1100 -> 1F5,
      // Zeal's sky), and the cartridge goes 1F4 -> 1F5 -> 1EE -> 1F5.
      memcpy(fm->wd.wram + 0x101F0, fm->wd.wram + 0x1BA7, 16);            // C2/24E0 JSR C2/26F0
      owExitSoundPosts(fm->wd.wram);                                  // C2/24E3-2501: $82, $83
      memcpy(fm->flagsBuf, fm->wd.wram + 0x10000, 0x200); fm->haveFlagsBuf = 1;
      fm->pendKind = 2; fm->pendWorld = dl - 0x1F0; fm->ngIntro = 0;
      fm->pendWX = fm->wd.wram[0x0102] * 8; fm->pendWY = fm->wd.wram[0x0103] * 8;
      fm->fade = 1; fm->fadeBri = 0;
      printf("ow-op05: C2/1100 -> world %03X tile(%d,%d) flags=%X ret=%03X\n", dl, fm->wd.wram[0x0102], fm->wd.wram[0x0103],
             fm->wd.wram[0x0104], fm->wd.wram[0x0105] | (fm->wd.wram[0x0106] << 8));
    }
  }
  if (wr[0x1E00] && getenv("CT_OWSONG"))
    printf("owsong: switch cmd=%02X p=%02X region=%02X shadow=%02X req=%02X %02X %02X %02X f%d\n",
           wr[0x1E00], wr[0x1E01], wr[0x00EB], wr[0x02AE], wr[0x1BE8], wr[0x1BE9], wr[0x1BEA], wr[0x1BEB], fm->frameNo);
}
if (dbg.worldDbg && fm->worldTick % 30 == 0) {
  printf("t%d cam(%d,%d):", fm->worldTick, fm->wd.cam.bg1h, fm->wd.cam.bg1v);
  for (int bb = OWOBJ_BASE; bb < OWOBJ_END; bb += OWOBJ_STRIDE) {
    const uint8_t* B = fm->wd.wram + bb;
    if ((B[0] | (B[1] << 8)) != OWOBJ_CLASS_VM) continue;
    printf(" [%04X pc=%04X a=%02X pos=(%d,%d) v=(%04X,%04X)]", bb, B[OWOBJ_PC] | (B[OWOBJ_PC + 1] << 8), B[OWOBJ_ATTR],
           B[OWOBJ_XPOS] | (B[OWOBJ_XPOS + 1] << 8), B[OWOBJ_YPOS] | (B[OWOBJ_YPOS + 1] << 8),
           B[OWOBJ_VELXI] | (B[OWOBJ_VELXI + 1] << 8), B[OWOBJ_VELYI] | (B[OWOBJ_VELYI + 1] << 8));
  }
  printf("\n");
}
// $1B32 has one per-frame writer, the entrance scanner (class $3264, C2/3264: the cell of $0283/$0285 through
// C2/32CD, forced to $FFFF while $0282 bit 1 is clear), spawned on the interactive branch only. With no scanner the
// latch keeps the world load's value (C2/2C44 `LDX #FFFF / STX $1B32`; $1B58 likewise, C2/2C32 `STZ $1B58`, C2/3349
// -> C2/6263 its only writer); with one, C2/35E5 reads what it wrote. The scanner only looks when `$0282` bit 0 says
// the lead arrived (C2/3550, C2/375F: CtWorldLeadArrive). overworld.md.
if (!(fm->wd.wram && CtWorldHasObjClass(fm->wd.wram, OWOBJ_CLASS_ENTRYSCAN))) fm->wd.entryLatch = 0xFFFF;
else fm->wd.entryLatch = (uint16_t)(fm->wd.wram[0x1B32] | (fm->wd.wram[0x1B33] << 8));
if (!fm->fade) fm->worldTick++;                        // the overworld is paused while a transition fades
// (The sea's colour cycle is the world script's own op 0x04 rows, uploaded by the NMI above, not the host's.)
if (fm->owEnterCd > 0) fm->owEnterCd--;
else if ((fm->owEnterReq || g_owLead.enterReq) && !fm->owVehicleModule && !fm->owEventModule && fm->wd.entryLatch != 0xFFFF && !fm->fade && !fm->owExitWait && !fm->owExit3Pend) {   // enter the location (C2/35E5)
  // The request is the lead's alone (C2/3577 -> C2/35E5, on his input frame, phase 1); C2/35EC is the only `LDA #03 /
  // STA $027C` of bank C2, and the step C2/36ED reads no pad. The main loop's state 3 is the whole exit (C2/2402):
  // C2/2452 a VM object on $C2:2EC1 (`28 01 52`, fade out), C2/245C eighteen NMIs (`LDX #0012 / JSR C2/0346`),
  // C2/246C-24D2 the return and the destination from the entrance record (C2/1100's body over `$7E:7E03,X`), then
  // state 2 (C2/24D5, JML $C0:0000). Measured on playthrough leg 107: playthrough_leg_ledger.md.
  CtWorldEntry en;
  if (CtWorldEntryDecode(fm->wd.wram, fm->wd.entryLatch, &en) && en.destLoc < 0x1F0) {
    fm->wd.wram[0x027C] = 3;
    if (fm->owMainStall > 0) fm->owExit3Pend = fm->wd.entryLatch + 1;        // (the main loop is in a post's JSL: state 3 waits)
    else { CtWorldSpawnVm(fm->wd.wram, 0xC2, 0x2EC1); fm->owExitWait = 18; fm->owExitOff = fm->wd.entryLatch; }
  }
}
if (fm->owExit3Pend && fm->owMainStall == 0 && fm->wd.wram) {                // the JSL is back: state 3's body (C2/2452-245C)
  CtWorldSpawnVm(fm->wd.wram, 0xC2, 0x2EC1); fm->owExitWait = 18; fm->owExitOff = fm->owExit3Pend - 1; fm->owExit3Pend = 0;
}
}
