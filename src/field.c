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
#ifdef __SWITCH__
#include "nx.h"          // the Switch's data folder on the SD card (docs/SWITCH.md)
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
#include "title_pic.h"          // the title's drawer
#include "audio.h"       // sound: driver upload, $2140-43 ports
#include "seq_xlat.h"    // $C3 stages translated from the ROM
#include "wipe.h"        // window wipe C3/01E4, C3/02DD; overworld window object C6/E241
#include "seq_gwarp.h"   // the gate warp (op 0xFF $80-$8F, bank $FD)
#include "seq_race.h"    // the race (entry 0, `FF 00` / `FF 09`): logic
#include "seq_pic.h"     // the race's picture (src/seq_racepic.c)
#include "obj_limits.h"  // the PPU's sprite limits of a line (a mod drops them)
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
#include "world_pic.h"
#include "field_canvas.h"  // the compositor's surface the other drawers plot through
#include "battle_draw.h"   // the battle's picture (src/battle_draw.c)
#include "scene_art.h"     // scene adjustments' art past a stage's edge (a mod)
#include "tables/ct_charbase.h" // $CC:0000 character base stats (new game)
#include "collision.h"   // CtCollisionShapeSolid (C0/9AD3)
#include "player.h"      // CtPlayerControl, input -> velocity (C0/881E)
#include "move.h"        // CtPlayerAnimSelect, the lead's facing/anim (C0/9E84)
#include "draw_list.h"   // CtDrawListClear, CtFieldDrawn
#include "tables/ct_ng_pan.h"      // new-game pan: start camera and length
#include "world.h"       // the overworld engine
#include "ct_owobj.h"    // overworld object block layout (shared with world.c)
#include "tables/ow_era_placard.h"   // the era placard, captured per era from the oracle
#include "ct_owobj.h"        // (the placard is an overworld object)
#include "artmap.h"
#include "artpack.h"        // CtArtData: the data the packs' export reads (a mod)
#include "field_modes.h"
#include "field_treasure.h"
#include "field_window.h"
#include "field_hd.h"
#include "field_sfx.h"
#include "field_caption.h"
#include "field_winrom.h"
#include "field_collide.h"
#include "field_wide.h"
#include "field_wide_rooms.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "field_load.h"
#include "field_battle.h"
#include "field_pad.h"
#include "field_menubuf.h"
#include "field_lock.h"
#include "field_main.h"
#include "field_menu.h"
#include "field_setup.h"
#include "field_tests.h"
#include "field_menuloop.h"
#include "field_worldloop.h"
#include "field_audioloop.h"
#include "field_bcompose.h"
#include "field_tall.h"
#include "field_frameloop.h"   // (the field_*.c files: field.c split up, docs/ROADMAP.md D8)
#include "field_flow.h"
#include "field_wide_scenes.h"
#include "field_nmi.h"
#include "field_sound.h"
#include "field_scene.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "world_ram.h"
#include "field_state.h"
#include "field_maphd.h"
#include "field_frames.h"
#include "map_layers.h"
#include "tile_ids_check.h"
#include "crash_report.h"
#include "ct_need.h"


HostDbg dbg;   // the debug env vars, read once at main() entry (field_host.h)
int g_noPace = 0;            // CT_NOPACE: no 60fps governor / vsync (headless drives)
int g_ruleAudio = 0;         // the rule (CtAudioRuleOn) applies to this run's SPC: it stands for the cartridge's
                                    //   (not a WRAM-seeded run without the oracle's SPC); set in main()
static int g_vmTickedFrame;         // this frame ran the event VM's tick (CtSceneTick): the look-ahead follows it
int g_fieldIrqLine = -1;     // the field's V-IRQ line this frame (211, or -1): the line a field script's JSL meets
int g_sndPaced = 0;          // a paced real-time host (not --selftest, not CT_NOPACE): the SPC runs one frame per
                                    //   engine frame (hostPace), so the driver answers a post as the console's does

// ---- Host clock: one clock for the picture and the sound ----
// A host mechanism, shaped like the vendored LakeSnes loop: frame k is due at T0 + k/60 s and the SPC runs one frame
// (17088 APU cycles) per engine frame. Behind -> no sleep and no present until caught up; a stall over HOST_STALL_MS is
// dropped for both at once. disasm/notes/audio_output_pacing.md.
#define HOST_FRAME_MS (1000.0 / 60.0)   // the frame the SPC's 17088 cycles are defined at (32040*32/60)
#define HOST_STALL_MS 250.0             // behind by more than this = a stall: drop it instead of fast-forwarding
static double g_hostT0 = -1.0;          // ms (performance counter), the anchor frame k is counted from
static long   g_hostFrames = 0;         // engine frames paced since the anchor
// The pacing starts again from the next frame: a pause is not a stall to catch up on (Android's return to the
// foreground, src/field_nmi.c).
void CtHostPaceReanchor(void) { g_hostT0 = -1.0; g_hostFrames = 0; }
static int    g_hostSkipPresent = 0;    // a whole frame behind: this pass's present is skipped
static double g_hostSkipLate = 0.0;     // ...how late the pass that chose the skip ended
long   g_hostPresentSkips = 0, g_hostReanchors = 0;   // CT_AUDIO_PACE reports these
double g_hostDroppedMs = 0.0;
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
double hostNowMs(void) {
  if (hostSimHz() > 0) return g_simNow;
  return (double)SDL_GetPerformanceCounter() * 1000.0 / (double)SDL_GetPerformanceFrequency();
}
static void hostSleepMs(Uint32 d) { if (hostSimHz() > 0) g_simNow += d ? (double)d : 0.05; else SDL_Delay(d); }
// CT_HOST_TRACE=1 (debug): a stderr line per pass that ends a whole frame or more behind, per re-anchor, and per
// audio block the level gate drops.
int hostTrace(void) {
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
int g_dispSyncOn = 0;            // the mod holds the clock this frame
static double g_dispSyncPeriod = HOST_FRAME_MS;   // ...and the screen's refresh period as the presents measure it (ms)
long g_paceQueueB = 0; static double g_paceRatio = 1.0;   // (the log's: the sound queue, the ratio)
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
void hostPace(void) {             // called once per engine frame, after its present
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
void hostSyncSound(SDL_AudioDeviceID dev, int16_t* in, int n, Uint32 q, int frameNo) {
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
// Free sync mode (a mod: settings.h `sync`, the F1 overlay's SNES limits tab): waits that exist only because the SNES's CPU,
// SPC or DMA was busy (song uploads that park the field's scripts or the battle's boot and exit, a location load, the
// reload after the menu, the overworld's inline sound JSL) cost no frames. The scripts, fades and designed waits are
// unchanged. Frame-perfect (the default, and always headless) keeps the waits.
int hostSyncFree(void) { return g_hostInteractive && CtSettingsGet()->sync == CT_SYNC_FREE; }
// CT_COSTBIAS (a MEASUREMENT switch, ROADMAP D6 -- never the game's): move one class of priced stretch by whole frames and
// see what else moves. `load:1,reload:1,menu:1,stage:1,snd:1` (a class absent = 0; negatives allowed, a hold never goes
// below its floor). Each application prints `costbias: <class> f<frame> <was> -> <is>`. Unset: nothing is touched.
// tools/cost_bias_cmp.py runs the scenarios and compares the `costsig:` lines (CT_COSTSIG) that anchor state on events.
int CtCostBias(const char* cls);   // (audio.c: every target that links the sound has it)
int costBiased(const char* cls, int frame, int v, int floor) {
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
void costSig(const char* what, int frame, int arg) {
  static int on = -1; if (on < 0) on = getenv("CT_COSTSIG") ? 1 : 0;
  if (!on) return;
  const uint8_t* w = CtWramSys(fieldWram()); if (!w) return;
  printf("costsig: %s %03X f%d clock=%02X%02X%02X%02X rng=%02X party=%08X story=%08X\n", what, arg, frame,
         w[MR_PLAY_CLOCK_MINUTE_TENS], w[MR_PLAY_CLOCK_MINUTE_UNITS], w[BR_PLAY_CLOCK_SECONDS], w[FR_PLAY_CLOCK_FRAMES], w[FR_RANDOM_CURSOR], costFnv(w + 0x2400, 0x900), costFnv(w + 0x10000, 0x400));
}
// The music keeps its voices under a sound effect (a mod: settings.h keepMusic, sound/keep_music.h). CT_KEEP_MUSIC=1/0 says
// so for a headless run, which never reads the option.
int hostKeepMusic(void) {
  static int env = -2;
  if (env == -2) { const char* e = getenv("CT_KEEP_MUSIC"); env = e && *e ? atoi(e) != 0 : -1; }
  return env >= 0 ? env : g_hostInteractive && CtSettingsGet()->keepMusic;
}
// The PPU's sprite limits of a line (obj_limits.h): dropped by the mod "No sprite limits"; headless only by CT_NO_SPRITE_LIMITS
// (tools/sprite_limits_check.py).
static void hostObjLimits(void) {
  static int env = -1; if (env < 0) { const char* e = getenv("CT_NO_SPRITE_LIMITS"); env = e && *e && *e != '0'; }
  g_objNoLimits = env || (g_hostInteractive && CtSettingsGet()->noSpriteLimits);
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
int g_touchOn = 0; static int g_hostInOptions = 0; int g_padUsed = 0;
// A few lines over the picture for ten seconds, from the first picture that shows them (an interactive run).
static char g_notice[400]; static double g_noticeFrom, g_noticeMs = 10000.0;
void hostNotice(const char* text) { snprintf(g_notice, sizeof g_notice, "%s", text); g_noticeFrom = 0.0; g_noticeMs = 10000.0; }
// Three seconds, and never over a longer one still up (a save that was not written says so there).
void hostNoticeBrief(const char* text) {
  if (g_notice[0] && g_noticeMs > 3000.0) return;
  hostNotice(text); g_noticeMs = 3000.0;
}
static const char* hostNoticeText(void) {
  if (!g_notice[0] || g_hostInOptions) return NULL;
  const double now = hostNowMs();
  if (g_noticeFrom <= 0.0) g_noticeFrom = now;
  if (now - g_noticeFrom > g_noticeMs) g_notice[0] = 0;
  return g_notice;
}
// The Steam margins are asked for and their file is there, but not one this version reads: without a word the sides just
// stay as they are without them. Said once a run, and never over another notice (the save's).
static void hostMarginsNotice(void) {
  static int said;
  const CtSettings* s = CtSettingsGet();
  if (said || !g_hostInteractive || g_notice[0] || !s->wideSteamMargins || s->widescreen == CT_WIDE_OFF) return;
  said = 1;
  const char* why = CtWideExtProblem();
  if (!why) return;
  char t[sizeof g_notice];
#ifdef __ANDROID__
  snprintf(t, sizeof t, "The Steam margins are off: ct_wide.dat %s.\nMake it again on the computer with this version. To put it on this device,\npress and hold the app's icon and choose \"Choose files\".", why);
#else
  snprintf(t, sizeof t, "The Steam margins are off: ct_wide.dat %s.\nWith Steam's copy installed, delete ct_assets.dat and start Belthasar:\nit makes both files again from your ROM.", why);
#endif
  printf("steam margins: ct_wide.dat %s\n", why);
  hostNotice(t);
}
static void hostDrawPicture(CtPresenter* pr) {
  if (g_hostInteractive) { SDL_Rect d; hostDstRect(pr, &d); CtPresentDraw(pr, &d, CtSettingsGet()->linearFilter);
    CtTouchDraw td; const int pad = g_touchOn && !g_hostInOptions;
    if (pad) {
      int ow = 0, oh = 0; CtPresentOutputSize(pr, &ow, &oh); CtTouchPadSetOutput(ow, oh);
      CtTouchPadBuild(&td); }
    CtOverlayDraw(pad ? &td : NULL, hostNoticeText()); }
  else CtPresentDraw(pr, NULL, 0);
}
// The window's size for the options: the picture at `windowScale` (4:3 widens it).
void hostWindowSize(int* w, int* h) {
  const CtSettings* st = CtSettingsGet();
  int k = st->windowScale < 1 ? 1 : st->windowScale;
  *h = CAMH * k;
  *w = (int)(hostWideW() * k * (st->aspect == CT_ASPECT_4_3 ? 7.0 / 6.0 : 1.0) + 0.5);
}
// Apply the picture options to a live window (the overlay changed them).
void hostApplyVideo(CtPresenter* pr) {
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
void hostCursorEvent(const SDL_Event* e) {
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
  dbg.noSten = getenv("CT_NOSTEN");
  dbg.noFg = getenv("CT_NOFG");
  dbg.atbSel = getenv("CT_ATBSEL"); dbg.atbSelShot = getenv("CT_ATBSELSHOT");
  dbg.atbSelShotAt = getenv("CT_ATBSELSHOT_AT");
}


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
void fieldWaitEC60(uint8_t* w) {
  if (!w) return;
  int c = ((w[BR_FIELD_IDLE_COUNTER] | (w[BR_FIELD_IDLE_COUNTER + 1] << 8)) + 1) & 0x83FF;
  w[BR_FIELD_IDLE_COUNTER] = (uint8_t)c; w[BR_FIELD_IDLE_COUNTER + 1] = (uint8_t)(c >> 8);
}
// CT_DRAW_NEAR=<n>: a frame is painted only when a CT_SHOTS_AT frame is at most n frames ahead (1 always without it).
static int fieldShotNear(int frameNo) {
  static const char* at = (const char*)1; static int near;
  if (at == (const char*)1) { near = getenv("CT_DRAW_NEAR") ? atoi(getenv("CT_DRAW_NEAR")) : 0; at = near > 0 ? getenv("CT_SHOTS_AT") : NULL; }
  if (!at) return 1;
  for (const char* q = at; *q; ) { char* e; const long f = strtol(q, &e, 10); if (f >= frameNo && f - frameNo <= near) return 1; if (e == q) break; q = *e == ',' ? e + 1 : e; }
  return 0;
}
void presentShot(const uint8_t* fb, int w, int h, int frameNo, int loc, const char* mode) {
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
        for (int i = 0; i < 48; i++) printf("%02X", wr ? wr[BR_CHAR_NAME + i] : 0);
        printf(" $2C53=%02X%02X%02X\n", wr ? wr[BR_GOLD] : 0, wr ? wr[BR_GOLD + 1] : 0, wr ? wr[BR_GOLD + 2] : 0); } } }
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
void seqCommonInitWram(uint8_t* w, uint8_t seq) {
  if (!w) return;
  static const uint16_t Z[] = { 0x0380, 0x0381, 0x0390, 0x0392, 0x0394, 0x0391, 0x0393, 0x0395, 0x0396, 0x0388, 0x038D, 0x038C, 0x0366 };
  w[FR_SEQUENCE_FADE_PERIOD] = 0x04; w[FR_SEQUENCE_FADE_TIMER] = 0x04;
  for (size_t i = 0; i < sizeof Z / sizeof Z[0]; i++) w[Z[i]] = 0;
  memset(w + 0x0000, 0, 0x0100);
  CtDrawListClear();                    // (either clear below takes the field's list page $0E00)
  if (seq & 0x80) { memset(w + 0x0920, 0, 0x14E0); return; }
  memset(w + 0x0900, 0, 0x1500);
  if (!(seq & 0x20)) w[FR_SEQUENCE_SONG] = 0;
  memset(w + 0x0700, 0xE0, 0x0200);
  w[0x0013] = 0x00; w[0x0014] = 0x09;
}

// The $C3 overlay NMI's direct-page counter: C3/08D0 sets D = 0 and every NMI does `REP #20 / INC $08` (C3/090F), a
// 16-bit frame count the native title/credits machine (title_intro.c) does not keep and the sequences never read. The
// field does: C3/02DD (the seed) folds $0008 into $0386, so the field's window wipes depend on what the last sequence
// left there (sequence_table.md sec. 11.13). seqCommonInitWram clears the direct page first, so the count starts at 0.
void seqNmiCount(void) {
  uint8_t* w = CtWramSys(fieldWram());
  unsigned v = ((unsigned)(w[0x08] | (w[0x09] << 8)) + 1u) & 0xFFFF;
  w[0x08] = (uint8_t)v; w[0x09] = (uint8_t)(v >> 8);
}

// The new-game 1000 A.D. overworld intro pan. It starts from the capture instant of saves/field_re/start_scene.state (the intro object
// snapshot and NG_PAN_START); the cutscene's own object scripts then move the camera (C2/066C, C2/0568 -> world.c
// obScroll): up (Y 331->187), up-left (X 376->312, Y ->112), settle, down-left (X ->264, Y ->192), and at frame
// NG_PAN_FRAMES the script asks for loc $10F (271).
int g_itemDemo = 0;       // --itemdemo / CT_ITEMDEMO: seed a testable item-menu scenario at char-init

// The character sheet ($7E2600, 8 records x 0x50), seeded once per session. The ROM seeds it at new game (C2/956E) and
// it then lives in $2600 across scenes and battles (the battle writes HP/MP back at its end, C1/B442). The sheet is
// seeded on the first fieldLoad only and afterwards lives in $7E. A --loadwram or state load still overwrites $2600
// after fieldLoad. Mirrors g_carryParty/g_carryConfig2990 (ct_vm.c); gold, pendant and inventory keep their own seed.
int g_sheetSeeded = 0;    // the base sheets are seeded once; $2600 then lives in $7E

// A window's rows for the widescreen's assembly (fieldWideAssemble): the field's curtain and the overworld's window 1, its
// edges in the view's columns, scaled across the wide picture there; and the colour it shows.
// (g_frameWin.wipeOn / .wipeL / .wipeR / .wipeBd, frame.h)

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
uint8_t* g_bObjPalMask = NULL;
int g_bObjPalCur = -1;
// The picture's owners (motion.h): while the field compositor draws, g_mot is this frame's record and every pixel it puts
// down says what it moves with -- g_motOwn for what plot() draws (the object being drawn), the map's own passes tag theirs.
CtMotFrame* g_mot;
int g_motOwn;
CtMotFrame g_motBuf[2];                   // this frame's record and the previous one's (hostPresent swaps them)
static CtFrameMap g_frameMap;             // the frame's map part (frame.h): fieldFrameMapFill, once a frame
CtFrameFight g_frameFight;                // a fight's picture line by line (frame.h): fieldFightLinesFill, once a frame
int g_motIdx;
int g_motViewX;                           // the 256-wide view's left in this frame's picture (the widescreen's sides)
// The widescreen field (settings.h widescreen): the field's compositor draws a picture wider than 256 -- the same passes,
// the camera FIELD_WX pixels further left -- and the 256-wide view in its middle is what the text box, the wipe and the
// rest draw on, as always. g_fw / g_fx are the picture being composed: its width and the view's left (256 / 0 outside
// the compositor, and always without the option).
// (FIELD_WMAX, the widest picture: field_host.h)
int g_fw = CAMW, g_fx = 0;
uint8_t g_wfb[FIELD_WMAX * CAMH * 3];     // the wide picture (the compositor's target while it is wide)
uint8_t g_wide[FIELD_WMAX * CAMH * 3];    // the frame shown: the wide picture's sides around the finished view
// The widescreen battle (a mod): the arena composed wide -- the field map at the battle's row scroll, the room's end black,
// the flee mosaic, the effect layer's BG3 and colour math (CtBattleFxLayerComposeWide), the crit flash, the brightness --
// whose sides go round the battle's own 256 view (its combatants, HUD and popups stay the view's). 0 = not this frame.
uint8_t g_bwFb[FIELD_WMAX * CAMH * 3], g_bwPre[FIELD_WMAX * CAMH * 3];   // (Pre: before the brightness)
int g_bwW, g_bwX, g_bwXc;                  // (X: where the battle's 256 view stands in it; Xc: the middle)
uint8_t g_bWorld[CAMW * CAMH * 3];         // the battle's view before its screen-fixed boxes (the results, the HUD)
uint8_t g_bBoxRow[CAMH];                   // (the view's rows those boxes drew, whole: 256 columns each)
uint8_t g_bMotCanvas[CAMW * CAMH * 3];     // the battle's frames between: the arena before the combatants
uint8_t g_bwBand[CAMH];                    // (the rows whose wide arena borrows an arena row's scroll: the HUD band's)
uint8_t g_seqWide[FIELD_WMAX * CAMH * 3];  // a translated stage's picture, wide (its PPU's side columns); 0 = none
int g_seqWideW;
uint8_t g_seqTall[FIELD_WMAX * CAMH * 3];  // ...its extra lines in the taller picture (seq_pic.h g_seqPicTallOut, R6)
int g_seqTallW, g_seqTallTop, g_seqTallBottom;   // (this frame's: 0 = none)
uint8_t g_motPic[FIELD_WMAX * CAMH * 3];  // the picture as the compositor left it, before the overlays
// The picture's width under the option: 224 lines at the aspect, with the pixel the picture options give (square, or the
// 4:3 television's 7:6). 256 = off, and always headless.
// "The display's" (settings.h CT_WIDE_DISPLAY; docs/ROADMAP.md R1): the picture's size in SNES pixels from the output's
// (the window's or the screen's, as the last draw found it) -- the largest whole factor k that fits 224 lines, then W = width
// / k (even, the 256 the least, FIELD_WMAX the most) and H = height / k lines (CT_TALL_HMAX the most). Returns k, or 0 when the option
// is off, the run is headless or the output is smaller than the SNES's picture.
static int hostDisplayPic(int* W, int* H) {
  const CtSettings* st = CtSettingsGet();
  if (!g_hostInteractive || st->widescreen != CT_WIDE_DISPLAY || g_hostOutH < CAMH || g_hostOutW < CAMW) return 0;
  int k = g_hostOutH / CAMH;
  while (k > 1 && g_hostOutW / k < CAMW) k--;
  int w = (g_hostOutW / k) & ~1, h = g_hostOutH / k;
  if (w > FIELD_WMAX) w = FIELD_WMAX;
  if (h > CT_TALL_HMAX) h = CT_TALL_HMAX;           // (a window taller than wide: k is the width's, black above and below)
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
uint8_t* g_tallPic; size_t g_tallN; int g_tallW, g_tallH, g_tallVy; static int g_tallCur;
int g_tallNext;
uint8_t g_tallPal[CT_MOT_W * 448];   // (per extra-line pixel: the OBJ palette on top, 0xFF = the map; the colour math)
uint8_t g_tallCov[CT_MOT_W * 448];   // (...a fight's: the arena's layer under each pixel, for its effects)
uint8_t g_tallMap[CT_MOT_W * 448];   // (...and 1 where it is the room's map: the colour math's operand; 0 past an edge)
// CT_TALL_NOFX (measurement): the extra lines without the per-line effects' rules (R4) -- the windows, the colour math,
// BG3's line scroll run over them -- for tools/display_tall_cmp.py's count of what they change.
int tallNoFx(void) { static int v = -1; if (v < 0) v = getenv("CT_TALL_NOFX") ? 1 : 0; return v; }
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
  const int above = (int)(top / k); int y;
  #pragma omp parallel for schedule(static)
  for (y = 0; y < H; y++) {                        // (the extra lines at k x k, nearest)
    uint8_t* d = tall + (size_t)y * k * row; const uint8_t* s = g_tallPic + (size_t)y * g_tallW * 3;
    if (y >= above && y < above + CAMH) { memcpy(d, pic + (size_t)(y - above) * k * row, (size_t)k * row); continue; }
    if (!rows) { memset(d, 0, (size_t)k * row); continue; }
    if (k == 1) memcpy(d, s, row);
    else { for (int x = 0; x < g_tallW; x++) for (int i = 0; i < k; i++) memcpy(d + ((size_t)x * k + i) * 3, s + (size_t)x * 3, 3);
           for (int i = 1; i < k; i++) memcpy(d + (size_t)i * row, d, row); }
  }
  const CtMotFrame* const m = &g_motBuf[g_motIdx];
  for (int side = 0; rows && m->map && m->valid && side < 2; side++) {   // (...an art pack's scenery on them)
    const CtMapHdPic* const p = &m->map->part[1 + side];
    const size_t at = (size_t)(side ? g_tallVy + CAMH : 0) * g_tallW;
    if (p->w * k == w) CtMapHdDraw(p, g_tallPic + at * 3, NULL, g_tallPal + at, m->bright, k, tall + (side ? top + (size_t)*h : 0) * row);
    if (m->hd && m->hd->extra[side]) m->hd->extra[side]->map = p->w * k == w ? p : NULL;
  }
  for (int side = 0; rows && m->hd && side < 2; side++) {   // (...and an art pack's figures on them)
    CtHdFrame* const e = m->hd->extra[side];
    if (e && e->live && e->w * k == w) CtHdDraw(e, e->own, e->world, m->bright, k, tall + (side ? top + (size_t)*h : 0) * row);
  }
  *h = H * k;
  return tall;
}
static void hostUploadWhole(CtPresenter* pr, const uint8_t* pic, int w, int h) {   // (a picture of all its lines already)
  CtPresentSetPicSize(pr, w, h); CtPresentUpload(pr, pic);
  g_hostLastUp = pic; g_hostLastUpW = w; g_hostLastUpH = h;
}
static void hostUpload(CtPresenter* pr, const uint8_t* pic, int w, int h) {   // (the game's 224 lines, h / 224 times larger)
  pic = hostPadH(pic, w, &h);
  hostUploadWhole(pr, pic, w, h);
}
// The title sequence's own picture (title_pic.h CtTitleIntroRenderEx): when a frame was the $C3 machine's, the host
// draws it itself at the options -- the mode-7 pendulum past the 256 columns (the widescreen), at k x, and between two
// frames with the matrix interpolated. g_hostTi is that frame's part; g_hostTiPrev the places the frame before it had.
static const CtFrameTitle* g_hostTi;
// A sequence stage's picture between two frames (the frames between, a mod; seq_pic.h CtSeqPicBetween): the records of this
// frame and the one before, the stage's memories, and whether this frame's picture is one the drawer reproduces (it redrew
// it at t = 256 and got the frame, byte for byte -- else the frame is shown still, as before).
static CtSeqPicRec g_seqRecs[2]; static int g_seqRecIdx;
const CtSeqPic* g_hostSeqMem; static int g_hostSeqOk;
static uint8_t g_hostSeqBuf[FIELD_WMAX * CAMH * 3];
static uint8_t* g_hostSeqK; static size_t g_hostSeqKN;   // (the picture at k x, CtSeqPicBetweenK)
static const CtSeqPicRec* hostSeqPrev(void) { return &g_seqRecs[g_seqRecIdx ^ 1]; }   // (not valid when that present drew no stage)
static CtFrameTitleMove g_hostTiPrev; static int g_hostTiPrevOk, g_hostTiChain;
// CT_TALL_NOTITLE (measurement): the title's taller picture with black bands, as before R6.
static int tallNoTitle(void) { static int v = -1; if (v < 0) v = getenv("CT_TALL_NOTITLE") ? 1 : 0; return v; }
static void hostUploadPictureAt(CtPresenter* pr, const uint8_t* fb, int w, int t, int interp) {
  int k = g_hostInteractive ? CtSettingsGet()->renderScale : 1;
  if (k < 1) k = 1; if (k > 4) k = 4;
  if (interp && k == 1) k = 4;                     // (between two frames a whole pixel is too coarse a step)
  if (CtHdScale() > k) k = CtHdScale();            // (an art pack, a mod: a picture that can show its art)
  const int tallH = hostPicH() > CAMH && hostPicH() - CAMH <= CAMH && !tallNoTitle() ? hostPicH() : CAMH;
  if (g_hostTi && (k > 1 || hostWideW() > CAMW || t < 256 || tallH > CAMH)) {
    int W = hostWideW();
    size_t n = (size_t)W * k * tallH * k * 3;
    if (g_hostPicN < n) { free(g_hostPic); g_hostPic = (uint8_t*)malloc(n); g_hostPicN = g_hostPic ? n : 0; }
    if (g_hostPic) {                               // (the taller picture: the pendulum's plane past the top and bottom, R6)
      const int top = (tallH - CAMH) / 2;
      CtTitleIntroRenderTall(g_hostTi, g_hostTiPrevOk ? &g_hostTiPrev : NULL, t, g_hostPic, W, (W - CAMW) / 2, k, top, tallH - CAMH - top);
      if (tallH > CAMH) hostUploadWhole(pr, g_hostPic, W * k, tallH * k);   // (tallH k can be a multiple of 224: 448 lines)
      else hostUpload(pr, g_hostPic, W * k, CAMH * k);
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
  CtMotFrame* const mcur = &g_motBuf[g_motIdx];
  if (mcur->hd && !mcur->hd->live) mcur->hd = NULL;                // (another pack since: its art is gone)
  const int hd = (mcur->hd || (mcur->map && mcur->valid)) && w == mcur->w;
  if (k == 1 && !hd) { hostUpload(pr, fb, w, CAMH); return; }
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
// CT_UPSHOTS=<prefix> (probe): the picture as uploaded, at the internal scale -- every CT_UPSHOTS_EVERY (60) presented
// frames a line `f<n> <w>x<h> <FNV-1a>` in <prefix>.txt, and the picture itself (raw like CT_SHOTS) at CT_UPSHOTS_AT's
// frames. At 4x a picture is 2.7 MB, so the hash is what a whole run is compared by (tools/port_ab.py --uploaded).
static void hostUpShot(int frameNo) {
  static const char* pre = (const char*)1; static const char* at; static int every; static FILE* out;
  if (pre == (const char*)1) {
    pre = getenv("CT_UPSHOTS"); at = getenv("CT_UPSHOTS_AT");
    every = getenv("CT_UPSHOTS_EVERY") ? atoi(getenv("CT_UPSHOTS_EVERY")) : 60;
    if (pre) { char p[600]; snprintf(p, sizeof p, "%s.txt", pre); out = fopen(p, "w"); }
  }
  if (!out || !g_hostLastUp) return;
  const size_t n = (size_t)g_hostLastUpW * g_hostLastUpH * 3;
  if (every > 0 && frameNo % every == 0) { fprintf(out, "f%d %dx%d %08X\n", frameNo, g_hostLastUpW, g_hostLastUpH, ctFnv32(g_hostLastUp, n)); fflush(out); }
  for (const char* q = at; q && *q; q = strchr(q, ','), q = q ? q + 1 : NULL)
    if (atoi(q) == frameNo) {
      char p[600]; snprintf(p, sizeof p, "%s_f%d.raw", pre, frameNo);
      FILE* f = fopen(p, "wb");
      if (f) { uint32_t wh[2] = { (uint32_t)g_hostLastUpW, (uint32_t)g_hostLastUpH }; fwrite(wh, 4, 2, f); fwrite(g_hostLastUp, 1, n, f); fclose(f); }
    }
}
// This frame's picture is the title machine's: the part it was drawn from, and the places of the one before it (if that
// frame drew it too).
void hostTitleDrew(const CtFrameTitle* ti) {
  static CtFrameTitleMove last; static int lastOk;
  if (!g_hostTiChain) lastOk = 0;                  // (the chain broke: the frame before drew no title)
  { static int lastMode = -1;                      // ...or another BG mode: the pendulum's mode 7 -> the logo's mode 2 --
    if (ti->mode != lastMode) lastOk = 0;          //   its BG1 scroll is another layer's, and a frame between drew the
    lastMode = ti->mode; }                         //   parked TRIGGER halfway onto the screen (a flash)
  g_hostTiPrev = last; g_hostTiPrevOk = lastOk;
  last = ti->at; lastOk = 1;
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
    printf("titletrace: %d mode %d bg1h %d bg1v %d tm %02X moved %ld half-odd %ld\n", n++, ti->mode, ti->at.bg1h, ti->at.bg1v, ti->tm, moved, odd); }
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
int hostInterp(CtPresenter* pr) {
  const CtSettings* st = CtSettingsGet();
  if (!g_hostInteractive || g_noPace || !st->interpolate || getenv("CT_OVERLAY_SHOT")) return 0;
  return !st->vsync || hostRefreshHz(pr) > 61;
}
// CT_UPSHOTS_T=<0..256> (probe): each frame's picture is the one between it and the last at that moment, in a run with no
// frames between; -1: not asked for.
static int hostProbeAt(void) {
  static int t = -2;
  if (t == -2) { const char* v = getenv("CT_UPSHOTS_T"); t = v && *v ? atoi(v) : -1; if (t > 256) t = 256; }
  return t;
}
// Will frames between be asked of the frame being composed? (What draws them is kept only then.)
int hostBetween(CtPresenter* pr) { return hostInterp(pr) || hostProbeAt() >= 0 || getenv("CT_NATIVECHECK"); }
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
            ownRgb[i * 3 + 1] = (uint8_t)(o == CT_MOT_BG1 ? 90 : o == CT_MOT_BG2 ? 150 : o == CT_MOT_BG3 ? 220 : (o == CT_MOT_BG1F || o == CT_MOT_BG2F || o == CT_MOT_BG3F || o == CT_MOT_BG3T) ? 255 : 0);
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
// CT_MOTSTILL=1 (probe): each frame redrawn from its own owners with nothing moved must be the frame itself -- a sprite put
// back over what covers it, or the reverse, shows here. Printed: the frames and pixels that differ, and of the sprites'
// covered pixels how many lie under BG3's front levels. And of the pixels a sprite is seen through (mixed under the map's own,
// OBJ on both screens), how many are at a level that would hide it as it moves: none.
// And an object the frame's list holds at two places (motion.h CtMotSprite): none.
static struct { long frames, off, px, whole, under[2], sprites, veil[2], two; int first; } g_motStill;
static void motStillReport(void) {
  printf("motstill: %ld frames, %ld differ (first %d), %ld pixels (%ld by the whole loop); sprite pixels %ld, under BG3's front %ld, under BG3 over all %ld\n",
         g_motStill.frames, g_motStill.off, g_motStill.first, g_motStill.px, g_motStill.whole, g_motStill.sprites, g_motStill.under[0], g_motStill.under[1]);
  printf("motstill: %ld of %ld pixels a sprite is seen through would hide it\n", g_motStill.veil[0], g_motStill.veil[1]);
  printf("motstill: %ld frames hold an object at two places\n", g_motStill.two);
}
static void motStillCheck(const CtMotFrame* cur, const uint8_t* fb, int w, int frameNo) {
  static int on = -1;
  if (on < 0 && (on = getenv("CT_MOTSTILL") != NULL) != 0) { g_motStill.first = -1; atexit(motStillReport); }
  if (!on || !cur->valid || cur->w != w) return;
  static uint8_t out[FIELD_WMAX * CAMH * 3];
  long off[2] = { 0, 0 };
  for (int e = 0; e < 2; e++) {
    g_ctMotNoFrac = 1; g_ctMotAll = e + 1; CtMotRaster(cur, cur, fb, w, 0, 1, out); g_ctMotNoFrac = g_ctMotAll = 0;
    for (size_t i = 0; i < (size_t)w * CAMH; i++) off[e] += memcmp(out + i * 3, fb + i * 3, 3) != 0;
  }
  if (g_objSubBoth && cur->scene < 0x10000)      // (a room: neither the overworld nor a fight leaves the field's levels)
    for (size_t i = 0; i < (size_t)w * CAMH; i++) {
      if (!g_objSubMask[i] || g_objSubTop[i] > 2 || cur->own[i] == CT_MOT_FIXED || (cur->own[i] & 0x7F) >= CT_MOT_SPR) continue;
      const int o = cur->own[i];
      g_motStill.veil[1]++; g_motStill.veil[0] += o == CT_MOT_BG1F || o == CT_MOT_BG2F || o == CT_MOT_BG3F || o == CT_MOT_BG3T;
    }
  for (int i = 1, two = 0; i < cur->nspr && !two; i++) {
    int j = 0; while (cur->sprKey[j] != cur->sprKey[i]) j++;
    two = cur->sprX[j] != cur->sprX[i] || cur->sprY[j] != cur->sprY[i];
    if (two && g_motStill.two++ < 8) printf("motstill: f%d scene %X object %X at %d,%d and at %d,%d\n", frameNo, cur->scene, cur->sprKey[i],
                                            cur->sprX[j], cur->sprY[j], cur->sprX[i], cur->sprY[i]);
  }
  g_motStill.frames++; g_motStill.px += off[0]; g_motStill.whole += off[1]; g_motStill.sprites += cur->nspx;
  static int said = -1;
  if (off[0] || off[1]) {
    if (!g_motStill.off++) g_motStill.first = frameNo;
    if (said != cur->scene) printf("motstill: f%d scene %X differs, %ld pixels\n", frameNo, said = cur->scene, off[0]);
  }
  for (int n = 0; n < cur->nspx; n++) {
    const int o = cur->own[(size_t)cur->spx[n].y * w + cur->spx[n].x];
    if (o == CT_MOT_BG3F) g_motStill.under[0]++; else if (o == CT_MOT_BG3T) g_motStill.under[1]++;
  }
}
// Present this frame's picture (`w` wide: 256, or the widescreen field's), `motion` = its owners were recorded.
static const uint8_t* g_lastShown; static int g_lastShownW = CAMW;   // the frame last presented (the probe redraws it)
// F5's pictures (debug): ct_debug_NNN_frame.ppm = the frame the game composed (1x), ct_debug_NNN_screen.ppm = what was on
// the screen (the internal scale's picture or a frame between, when a mod draws one), and one line in ct_debug_log.txt with
// the two motion frames the screen's picture was drawn from -- so a picture the F5 state does not bring back (the
// presenter's, outside the WRAM and the VM) can still be read.
void hostDebugPictures(int n) {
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
int g_presentFrame0 = 0;                   // the first present's number: the main loop's first frame (the attract
                                                  //   vehicle's -27), so the probes below name the frames as CT_SHOTS does
// This present's frame as a stage's picture: is it the one the stage's compositor recorded (CtSeqPicBetween at t = 256 gives
// the frame shown)? CT_SEQBETWEENCHECK=1 (check; =2 lists the frames): the same question on every stage frame of a headless
// run, and what the drawer does between -- at exit, `seqbetween: N stage frames, D differ at t=256; M moved between (K of
// them back on the previous frame at t=0); lines still S, moved V, past the reach C`.
static int g_seqChk = -1; static long g_seqChkN, g_seqChkBad, g_seqChkMoved, g_seqChkBack;
static long g_seqChkKBad, g_seqChkKFiner, g_seqChkKPics;   // (the same at 4x: CtSeqPicBetweenK)
static long g_seqChkM7Finer;                               // (mode 7's centre and scroll finer than a step at t = 128)
static long g_seqChkFix;                                   // (the fixed colour part of the way at t = 128)
static void hostSeqReport(void) {
  printf("seqbetween: %ld stage frames, %ld differ at t=256; %ld moved between (%ld of them back on the previous frame at t=0); "
         "lines still %ld, moved %ld, past the reach %ld\n", g_seqChkN, g_seqChkBad, g_seqChkMoved, g_seqChkBack,
         g_seqPicBetweenStat[0], g_seqPicBetweenStat[1], g_seqPicBetweenStat[2]);
  printf("seqbetween at 4x: %ld differ at t=256 from the frame's pixels 4 x 4; %ld of the moved finer than a pixel at t=128 "
         "(%ld whole-pixel pictures drawn for them)\n", g_seqChkKBad, g_seqChkKFiner, g_seqChkKPics);
  printf("seqbetween mode 7: %ld of the moved drawn otherwise at t=128 with the centre and scroll finer than a step\n", g_seqChkM7Finer);
  printf("seqbetween fixed colour: %ld of the moved drawn otherwise at t=128 with the fixed colour part of the way\n", g_seqChkFix);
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
        g_seqPicBetweenFixStill = 1;
        if (CtSeqPicBetween(g_hostSeqMem, rc, hostSeqPrev(), 128, whole) && memcmp(whole, half, (size_t)w * CAMH * 3)) g_seqChkFix++;
        g_seqPicBetweenFixStill = 0;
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
// The frame is presented: the next one records into the other buffers. (This one's replaced figures stay until then: the
// F1 overlay shows the same picture again.)
static void hostFrameDone(int interp) {
  g_motIdx ^= 1;
  hostSeqNext(interp);
}
// The Start pause and the frames between (a mod): the continuous places trail the drawn ones and would go on to them for a few
// frames. From the pause's second frame on they stay where its first had them; CtMotFit goes on from there after it.
int g_hostPaused;
static int hostPauseHold(CtMotFrame* cur, const CtMotFrame* prev) {
  static int was; const int hold = g_hostPaused && was && cur->valid && prev->valid && cur->nspr == prev->nspr && cur->scene == prev->scene;
  was = g_hostPaused;
  if (!hold) return 0;
  cur->qFrac = prev->qFrac;
  cur->q2x = prev->q2x; cur->q2y = prev->q2y; cur->q3x = prev->q3x; cur->q3y = prev->q3y; cur->qbx = prev->qbx; cur->qby = prev->qby;
  cur->qcx = prev->qcx; cur->qcy = prev->qcy;
  memcpy(cur->qsx, prev->qsx, sizeof cur->qsx); memcpy(cur->qsy, prev->qsy, sizeof cur->qsy);
  return 1;
}
void hostPresentMot(CtPresenter* pr, const uint8_t* fb, int w, int motion) {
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
  if (!hostPauseHold(cur, &g_motBuf[g_motIdx ^ 1])) CtMotFit(cur);   // the self-scrolling layers' continuous offsets
  CtMotKeep(cur, fb);
  { static int nc = -1; static long ncFrames, ncBad, ncPx; static int ncDumped;   // CT_NATIVECHECK=1 (check): the native
    static int ncFrom;                                                         //   drawer at t = 256, 1x == the frame
    if (nc < 0) { const char* e = getenv("CT_NATIVECHECK"); nc = e != NULL; e = e ? strchr(e, '@') : NULL; ncFrom = e ? atoi(e + 1) : 0; }
    const int ncOn = nc && frameNo >= ncFrom;      // (1@N: from the present N on)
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
      static uint8_t* big; static double ms[4]; static long n[4];
      if (!big) big = (uint8_t*)malloc((size_t)FIELD_WMAX * 4 * CAMH * 4 * 3);
      double t0 = hostNowMs(); int kind = -1;
      if (big && cur->native && CtFieldRasterNative(cur, &g_motBuf[g_motIdx ^ 1], fb, w, 128, 4, big)) kind = 0;
      else if (big && cur->owNative && owRasterNative(cur, &g_motBuf[g_motIdx ^ 1], fb, w, 128, 4, big)) kind = 1;
      else if (big && cur->scene == CT_MOT_FIGHT) { kind = cur->arena.row ? 3 : 2; CtMotRaster(cur, &g_motBuf[g_motIdx ^ 1], fb, w, 128, 4, big); }
      if (kind >= 0) { ms[kind] += hostNowMs() - t0;
        if (++n[kind] % 200 == 0) printf("native-bench: %s %d wide, %.2f ms a draw (%ld draws)\n", ((const char*[]){ "field", "overworld", "fight, its arena still", "fight, its arena's layers" })[kind], w, ms[kind] / n[kind], n[kind]); }
    }
    if (ncOn) g_ctMotNoFrac = 1;                    // (the drawers' own fidelity: the frame's whole places, no continuous ones)
    if (ncOn && cur->valid && !cur->native && cur->owNative && owRasterNative(cur, &g_motBuf[g_motIdx ^ 1], fb, w, 256, 1, nb)) {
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
    if (ncOn && cur->valid && cur->scene == CT_MOT_FIGHT) {   // (a fight: its arena drawn from the layers at their own places)
      static long fights, drawn, bad, off; long d = 0; const int o[4] = { cur->o2x, cur->o2y, cur->o3x, cur->o3y };
      fights++; drawn += cur->arena.row != NULL;
      for (int y = 0; y < CAMH && cur->arena.row; y++) {
        cur->arena.row(cur->arena.from, cur->arena.x, cur->arena.y + y, w, o, nb);
        for (int x = 0, i = y * w; x < w; x++, i++)
          if ((cur->own[i] == CT_MOT_BG1 || cur->own[i] == CT_MOT_BG1F) && memcmp(nb + x * 3, fb + i * 3, 3)) d++;
      }
      bad += d != 0; off += d;
      if (d && getenv("CT_NATIVECHECK")[0] == '2') printf("nativediff-fight: f%d px %ld\n", frameNo, d);
      if (fights % 100 == 0) printf("nativecheck-fight: %ld frames, %ld with the arena's layers, %ld differ, %ld px\n", fights, drawn, bad, off);
    }
    if (ncOn && cur->valid && cur->native && CtFieldRasterNative(cur, &g_motBuf[g_motIdx ^ 1], fb, w, 256, 1, nb)) {
      long d = 0; for (int i = 0; i < w * CAMH; i++) if (memcmp(nb + i * 3, fb + i * 3, 3)) d++;
      ncFrames++; if (d) { ncBad++; ncPx += d; }
      if (cur->nativeFx) {                             // (the frames with the iris / colour window / caption plane, apart too)
        static long fxFrames, fxBad, fxPx; const CtFieldNativeFx* fx = (const CtFieldNativeFx*)cur->nativeFx;
        fxFrames++; if (d) { fxBad++; fxPx += d; }
        if (fxFrames % 100 == 0) printf("nativecheck-fx: %ld frames (iris %d bg3 %d colour %d caption %d sprites %d now), %ld differ, %ld px\n",
                                        fxFrames, fx->irisOn, fx->bg3M != NULL, fx->colOn, fx->capOn, fx->objMath, fxBad, fxPx); }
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
    if (ncOn) g_ctMotNoFrac = 0; }
  motStillCheck(cur, fb, w, frameNo);
  motCheck(cur, &g_motBuf[g_motIdx ^ 1], fb, w, frameNo++);
  { CtHdFrame* hd = CtHdGet(); cur->hd = hd && hd->on && !hd->ref && cur->valid ? hd : NULL; if (hd) hd->on = 0; }
  int interp = hostInterp(pr), presents = 0;
  hostSeqFrame(cur, fb, w, interp, frameNo - 1);
  if (g_hostSkipPresent) { g_hostPresentSkips++; { const int at = hostProbeAt(); hostUploadPictureAt(pr, fb, w, at < 0 ? 256 : at, at >= 0); } hostUpShot(frameNo - 1); hostFrameDone(interp); return; }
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
  if (!presents) { const int at = hostProbeAt();
    hostUploadPictureAt(pr, fb, w, at < 0 ? 256 : at, at < 0 ? interp : 1); hostDrawPicture(pr); hostSwap(pr); presents = 1; }
  g_interpPresents += presents;
  if (++g_interpFrames % 300 == 0 && getenv("CT_INTERP_TRACE")) {
    fprintf(stderr, "interp: %.2f presents/frame, redraw %.2f ms/present (%d Hz, interp %d)\n",
            (double)g_interpPresents / 300.0, g_interpMs / (double)g_interpPresents, hostRefreshHz(pr), interp);
    g_interpPresents = 0; g_interpMs = 0; }
  hostUpShot(frameNo - 1);
  hostFrameDone(interp);
}
// A sprite on the sub screen alone (scene.c CtFieldSceneMainScreen): per screen pixel, set each frame from the bake, 1 where
// the main screen's top layer there has colour math, and that layer's colour before the math. drawSprite adds (subtracts,
// halves) the sprite's colour to it in 5 bits, as ppu_handlePixel does with the sub pixel the sprite is. Example: the
// Manoria cathedral (loc 081, header $B4: TM BG3, TS BG1 BG2 OBJ, CGADSUB $24), whose sunbeams brighten the sprites under them.
uint8_t g_objSubOn, g_objSubSub, g_objSubHalf;
// ...and OBJ on NO screen that reaches the picture: TM without OBJ (bit 4) and no sub-screen OBJ the math can show (TS
// without OBJ, CGWSEL not adding the sub screen, or CGADSUB with no layer in the math): the sprites draw nothing. Kept
// per line (g_frameWin.objOffRow), as TM / TS are channel 4's data and CGADSUB channel 6's; g_frameWin.objOff = some line has
// it. disasm/notes/field_hdma_tables.md.
// (g_frameWin.objOff / .objOffRow, frame.h)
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
// their 8-pixel slivers fetched from the last kept entry back, at most 34. The pieces' backend (battle_pieces.c
// CtFramePiecesLimits) lists the entries the painter recorded (mode 1: the list's last is OAM's first),
// battleObjCellLimits works out the slivers each keeps, and the drawing walk (mode 2) plots those.
// disasm/notes/battle_enemy_cells.md, battle_oam_build.md sec. 6.
static struct { int16_t x, y; uint8_t size; } g_bCell[256];
static uint8_t g_bCellKeepTab[256][16];          // per listed entry and sprite row: the slivers drawn (bit per 8 px)
int g_bCellN, g_bCellSeq;
int g_bCellMode;                               // mode 0 = off, 1 = list, 2 = draw
const uint8_t* g_bCellKeep; static int g_bCellX, g_bCellY;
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
void battleObjCellLimits(void) {
  memset(g_bCellKeepTab, g_objNoLimits ? 0xFF : 0, sizeof g_bCellKeepTab);   // (the mod: every sliver kept)
  for (int p = 0; p < 224 && !g_objNoLimits; p++) {        // the picture's rows = the PPU's lines 1-224
    int found[CT_OBJ_LINE], nf = 0;
    for (int k = g_bCellN - 1; k >= 0; k--) {              // range: the first 32 in range, OAM index 0 up
      const int row = p - g_bCell[k].y, size = g_bCell[k].size, x = g_bCell[k].x;
      if (row < 0 || row >= size || x <= -size || x > 255) continue;
      if (nf == CT_OBJ_LINE) break;                                 // range over
      found[nf++] = k;
    }
    int tiles = 0;
    for (int q = nf - 1; q >= 0 && tiles <= CT_OBJ_SLIVERS; q--) {     // time: the slivers, last found first, at most 34
      const int k = found[q], row = p - g_bCell[k].y, size = g_bCell[k].size, x = g_bCell[k].x;
      for (int col = 0; col < size; col += 8)
        if (col + x > -8 && col + x < 256) { if (++tiles > CT_OBJ_SLIVERS) break; g_bCellKeepTab[k][row] |= (uint8_t)(1 << (col >> 3)); }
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
                 if (g_mot->nspx > n0) { g_mot->spx[n0].pal = (uint8_t)(g_bObjPalCur < 0 || sub ? 0xFF : g_bObjPalCur & 7);
                                         g_mot->spx[n0].prio = (uint8_t)(g_bObjSubPrio < 0 ? 0xFF : g_bObjSubPrio); } } }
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
void footPrio(const Coll* c, int wx, int wy, int* topF, int* botF) {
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
// (MENU_PRELUDE_SPC_LEAD: field_sound.h)
void menuShellPrelude(uint8_t* m, const char* who) {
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
    m[BR_SOUND_CMD] = P[i].cmd;
    if (P[i].wid)  m[BR_SOUND_CMD + 1] = P[i].id;
    if (P[i].wpan) m[BR_SOUND_CMD + 2] = P[i].pan;
    fieldSoundFlush(m);
    g_mnSfxPosts++; g_mnSfxEvents++; g_mnSfxSeen = 1;
  }
  menuPreludeSpc(1);
  if (getenv("CT_MENUSFX"))
    printf("menusfx-menu: %s prelude 5 -> 70/00, 18/FF, 19/FF, 82/01, 83/01 (C2/8096, unthrottled)\n", who);
}

// ---- scene state (rebuilt on a door transition) ----
// (Field, the scene state: field_collide.h)

extern int g_ctLogicalHoldApu;                   // snes/snes.c: the APU through a logical-frame hold
// The F1 overlay, modal: draws the paused picture and the options until the player closes them; 1 = leave the game.
static int fieldOptionsModal(CtPresenter* pr, SDL_AudioDeviceID dev) {
  if (dev) SDL_PauseAudioDevice(dev, 1);
  int open = 1, quit = 0;
  g_hostInOptions = 1; CtTouchPadReset();            // the overlay takes the fingers (no button stays held)
  SDL_ShowCursor(SDL_ENABLE);                        // the overlay is clicked
  while (open) {
    SDL_Event e;
    fieldPadTest(1);
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) { quit = 1; open = 0; }
      else if (fieldPadEvent(&e)) continue;          // a controller came or went, or it is controller 2's button
      if (CtOverlayProcessEvent(&e)) continue;       // a binding being captured, a widget typing
      if (e.type == SDL_KEYDOWN && !e.key.repeat && (e.key.keysym.sym == SDLK_F1 || e.key.keysym.sym == SDLK_ESCAPE)) open = 0;
#ifdef __ANDROID__
      if (e.type == SDL_KEYDOWN && !e.key.repeat && e.key.keysym.sym == SDLK_AC_BACK) open = 0;   // the Back button
#endif
      if (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == CT_PAD_OPTIONS_BUTTON) open = 0;
    }
    int ch = CtOverlayFrame();
    hostObjLimits();
    if (ch & CT_OVL_VIDEO) hostApplyVideo(pr);
    if (ch & CT_OVL_CLOSE) open = 0;
    if (ch & CT_OVL_QUIT) { quit = 1; open = 0; }
    if (ch & CT_OVL_RESET) { fieldResetAsk(); open = 0; }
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
FieldSaveBlock mSave;                   // the C0/011B save block (FieldSaveBlock: field_main.h)
void fieldMSaveClear(void) { memset(&mSave, 0, sizeof mSave); }   // (main()'s clear at its start, from fieldStateInit)
const FieldOwStash kOwStash[6] = {
  { 0x0000, 0x00F0 }, { 0x0700, 0x1700 }, { 0xB000, 0x0508 }, { 0x4000, 0x3000 }, { 0x7200, 0x0C00 }, { 0x7E00, 0x0800 } };
int16_t arenaD[CAMH * 4]; uint8_t arenaRow[CAMH];   // main() frame loop: the fight's per-row scroll records (D8)
const int FADE_STEP = 1;   // main(): brightness levels per frame of the fade (see fadeBri there)
CtTitleIntro titleIntro;   // main(): the title's intro stage (file scope since the loop's blocks moved out, D8)
int g_bDriftAdj[4];   // a fight's drifting layers: the records' counter less the live one
CtMenuShop menuShop;   // the shop (screen $0C), menu.c
CtMenuHost menuExchMh;   // the exchange's last host (its close's fade redraws with it)
void fieldMenuTestFrame(FieldMain* fm, CtMenuHost* mhp, int* closeReqp);

// main()'s frame loop's own statics, at file scope so the loop's blocks can move into functions (D8).
static int wsEv = -1;
static int pkAt = -1;
int arenaApartOk = 0;
uint8_t fillArena[CAMH];                    // (...and the lines a lowered box of the fight's leaves: the arena's)
static uint8_t colObjPal[FIELD_WMAX * CAMH];
// Whose level a front pixel of the map stands at between two frames (motion.h). A sprite seen through it, mixed in as its
// sub pixel (g_objSub*, above), must stay in sight as it moves: the plain owner, behind every sprite. `bg3`: BG3's
// priority 1, over every sprite where nothing is mixed, and at the foreground's level where the sub screen's own
// foreground hides the sprite from the mix.
static int fieldFrontOwner(const CtFrameMap* map, size_t bo, size_t i, int bg3) {
  const int cov = map->motCov ? map->motCov[bo] : 1, math = g_objSubOn && g_objSubMask[i];
  if (!bg3) return CtMotMapOwner(cov, !(math && g_objSubBoth && g_objSubTop[i] <= 2));
  if (!math) return CT_MOT_BG3T;
  return CtMotMapOwner(4, g_objSubBoth ? g_objSubTop[i] == 3 : map->fgPrio && map->fgPrio[bo]);
}
// What the PPU draws over the sprites, and the colour window's math, on fm->fb. `cover` (NULL: not kept) takes
// what lies over a sprite there (hdraster.h).
static void fieldOverSprites(FieldMain* fm, const CtFrameMap* map, uint8_t* cover) {
    if (g_picUnseen) return;
    // (In a fight the pixel under a screen position is the map's at that row's scroll records -- arenaD, the shake: the
    //  map above is drawn through it, and the priority tiles are the same layers' on the same lines.
    //  battle_fx_streamer.md.)
    fm->fgSkipped = 0;
    if (map->fgPrio && !dbg.noFg)
      for (int y = 0; y < map->ch; y++)
        for (int x = 0; x < map->cw; x++) {
          size_t bo = ctFrameMapAt(map, x, y);
          // (inside a window that leaves one of BG1 / BG2, bgWinPart: that layer's priority tiles, from its compose)
          const int part = bgWinPart(&g_frameWin, x, y, map->W, map->H);
          CtMapPixel wp; if (part) bgWinPixel(&g_frameWin, bo, &wp);
          if (!(part ? wp.fgPrio : map->fgPrio[bo])) continue;
          if (fm->front[(size_t)y * g_fw + x]) { fm->fgSkipped++; continue; }  // a prio-3 sprite half is in front here
          if (bgWinAt(&g_frameWin, x, y)) continue;                     // inside the iris -> BG1/BG2 windowed off
          if (g_objSubBoth && g_objSubDone[(size_t)y * g_fw + x]) continue;   // the sprite under it is its sub pixel: mixed
          if (cover) cover[(size_t)y * g_fw + x] = CT_HDC_FG;
          uint8_t* d = fm->fb + ((size_t)y * g_fw + x) * 3;
          if (fm->showPrio) { d[0] = 255; d[1] = 0; d[2] = 0; } else memcpy(d, part ? wp.rgb : map->rgb + bo * 3, 3);
          fm->mot->own[(size_t)y * g_fw + x] = (uint8_t)fieldFrontOwner(map, bo, (size_t)y * g_fw + x, 0);   // the map's foreground
          if (fieldColPassOn(&g_frameWin)) colObjPal[(size_t)y * g_fw + x] = 0xFF;   // a BG pixel again (the colour math)
        }
    // BG3's priority-1 pixels are above EVERY sprite: the field's BGMODE is 09 on every frame (the NMI's C0/EA7D `LDA #09
    // / STA $2105`, the only BGMODE write in bank C0), so BG3.1 > OBJ3. They are re-drawn from the base over the sprites
    // -- but for a pixel a sprite was mixed into as its sub pixel (g_objSubDone): OBJ on both screens, or on the sub
    // screen alone (TM 04 / TS 13 / CGADSUB 44). field_bg3_wave_and_obj_under_bg.md.
    { const uint8_t* ml = map->mainLvl;
      if (map->cov && !dbg.noFg && map->covW == map->W && map->covH == map->H && ml)
        for (int y = 0; y < map->ch; y++)
          for (int x = 0; x < map->cw; x++) {
            size_t bo = ctFrameMapAt(map, x, y), i = (size_t)y * g_fw + x;
            if (ml[bo] != 4) continue;
            if (g_frameWin.bg3On && bgWinIn(&g_frameWin, x, y)) continue;   // (BG3 windowed off the main screen here: fieldBg3WindowRows)
            if (g_objSubOn && g_objSubDone[i]) continue;
            if (cover) cover[i] = (uint8_t)(CT_HDC_BG3 | (cover[i] ? CT_HDC_FG_UNDER : 0));
            memcpy(fm->fb + i * 3, map->rgb + bo * 3, 3);
            fm->mot->own[i] = (uint8_t)fieldFrontOwner(map, bo, i, 1);   // the map's foreground
            if (fieldColPassOn(&g_frameWin)) colObjPal[i] = 0xFF;
          }
    }
    // (what a letter covers, kept: with OBJ on the sub screen the sprite there is the letter's sub pixel, below)
    const int capObj = g_frameCaption.on && fieldColPassOn(&g_frameWin) && g_frameWin.colAddSub && g_frameWin.colObjSub;
    if (capObj) memcpy(g_capUnder, fm->fb, (size_t)g_fw * fm->ch * 3);
    if (g_frameCaption.on)                                 // the caption plane's priority-1 cells: the front layer
      for (int y = 0; y < fm->ch; y++) fieldBg3PlaneRow(fm->fb, y, 1, &g_frameCaption, &g_framePalette, NULL, 0, 0);
    if (g_frameCaption.on && fieldColPassOn(&g_frameWin))  // ...a pixel of BG3 for the colour math, as the priority-0 ones
      for (size_t i = 0; i < (size_t)g_fw * fm->ch; i++)
        if (fm->mot->own[i] == CT_MOT_CAPF || (fm->mot->own[i] == CT_MOT_CAPB && colObjPal[i] == 0xFF))
          colObjPal[i] = capObj && colObjPal[i] != 0xFF ? FIELD_COL_CAPTION_OBJ : FIELD_COL_CAPTION;
    if (cover && g_frameCaption.on)
      for (int i = 0; i < g_fw * CAMH; i++) if (fm->mot->own[i] == CT_MOT_CAPF) cover[i] = CT_HDC_TOP;
    if (fm->f.vm && fieldBg3WindowBare(&g_frameWin, CtWramSys(fieldWram())))   // (the backdrop alone: over every sprite)
      for (int y = 0; y < map->ch && y < CAMH; y++)
        for (int x = 0; x < map->cw && x < g_fw; x++) {
          if (!g_bg3WinM[(size_t)y * g_fw + x]) continue;
          CtMapPixel wp; bgWinPixel(&g_frameWin, ctFrameMapWrap(map, map->camX + x, map->camY + y), &wp);
          if (wp.cov) continue;
          if (cover) cover[(size_t)y * g_fw + x] = CT_HDC_TOP;
          memcpy(fm->fb + ((size_t)y * g_fw + x) * 3, wp.rgb, 3);
          if (fieldColPassOn(&g_frameWin)) colObjPal[(size_t)y * g_fw + x] = 0xFF;
        }
    if (fieldColPassOn(&g_frameWin)) {
      if (map->cov && map->covW > 0 && map->covH > 0)
        fieldColWindowApply(&g_frameWin, fm->fb, map->cw, map->ch, colObjPal, map, map->camX, map->camY, &g_framePalette);
    }
}

// The replaced figures of this frame (hdraster.h, a mod), before a sprite is drawn: which they are, and the picture with no
// sprite, through the passes that come after them. What those mark in the frame's record is put back.
static void fieldHdFrame(FieldMain* fm, const CtFrameMap* map, CtHdFrame* hd, const CtFrameObjs* fo, int viewX) {
  // (not with a caption under the colour window's math: field_caption_plane.md sec. 7, the map's pixel covers it there)
  const int plain = fm->f.sd && fm->f.base && !fm->arenaShift && !(g_frameCaption.on && fieldColPassOn(&g_frameWin));
  const uint8_t* kept[64];
  for (int o = 0; o < 64; o++) kept[o] = fieldWideObjRow(o);
  fieldHdDecide(hd, fo, fieldWideObjs(), g_tallLines, kept, &fm->assets, map, &g_frameWin, viewX, fm->fillHold - 1, fm->n, plain);
  if (!hd->on || hd->ref) return;
  const size_t n = (size_t)g_fw * CAMH;
  uint8_t* const fb = fm->fb, * const own = hd->plainOwn, * const world = hd->plainWorld;   // (free until CtHdWithout)
  memcpy(own, fm->mot->own, n); memcpy(world, fm->mot->world, n);
  memcpy(hd->under, fb, n * 3); memset(hd->cover, 0, n);
  fm->fb = hd->under;
  fieldOverSprites(fm, map, hd->cover);
  if (fm->wideW > CAMW) fieldWideSides(fm, map, hd->cover);
  fm->fb = fb;
  memcpy(hd->own, fm->mot->own, n); memcpy(hd->world, fm->mot->world, n);
  memcpy(fm->mot->own, own, n); memcpy(fm->mot->world, world, n);
}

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
  CtCrashSetContext(fm->frameNo, w ? (w[MR_FIELD_LOCATION] | (w[MR_FIELD_LOCATION + 1] << 8)) : -1,
                    fm->inWorld ? "world" : fm->battlePhase ? "battle" : fm->menuPhase ? "menu" : "field");
  if (selftest >= 0 && fm->frameNo == selftest) { volatile int* volatile nowhere = NULL; *nowhere = 0; }
}

// The game cannot go on (no memory left, a room that is not in the data): the report, a message, and out with an error
// code. No save is being written here -- the menu writes one whole, and asks for none of this memory while it does. The
// reserve gives back what the message itself needs.
enum { STOP_RESERVE = 1 << 20, STOP_EXIT = 5 };
static void* s_stopReserve;
void fieldStop(const char* what) {
  free(s_stopReserve); s_stopReserve = NULL;
  CtCrashStop(what);
  printf("FAIL: the game stopped: %s\n", what); fflush(stdout); fflush(stderr);
  // (g_hostInteractive's own test: this may come before the options are read)
  const char* vd = getenv("SDL_VIDEODRIVER");
  if (!g_fieldMain.selftest && !g_noPace && !getenv("CT_NOPACE") && !(vd && !strcmp(vd, "dummy"))) {
    static char msg[512];
    snprintf(msg, sizeof msg, "The game had to stop: %s.\n\nYour saved games were not touched. Close other programs before you "
             "start it again.\nThe details are in ct_crash.txt.", what);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Belthasar", msg, NULL);
  }
  _Exit(STOP_EXIT);
}
static void fieldNoMemory(size_t bytes) {
  static char what[96];
  snprintf(what, sizeof what, "the system has no memory left (%lu bytes were refused)", (unsigned long)bytes);
  fieldStop(what);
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
#ifdef __SWITCH__
  int nxStatus = CtSwitchConfigure(&argc, &argv);
  if (nxStatus) return nxStatus;
#endif
#if !defined(__APPLE__) && !defined(__ANDROID__) && !defined(__SWITCH__)
  // The player's start (launcher.h): with no arguments (or a dropped file) the game runs from the player's data
  // folder, and the ROM screen first makes that folder's data from their dump. Any '-' argument skips it.
  { int launcherStatus = CtLauncherConfigure(&argc, &argv);
    if (launcherStatus) return launcherStatus == 2 ? 0 : launcherStatus; }
#endif
  dbgInit();                                     // cache the debug env flags (hot loops read dbg.*)
  CtCrashInstall();                               // the player's crash report (ct_crash.txt): host only
  s_stopReserve = malloc(STOP_RESERVE); if (s_stopReserve) memset(s_stopReserve, 1, STOP_RESERVE);
  CtNeedOnFail(fieldNoMemory);
  CtMapVerifyStart();
  { const int art = fieldModeArt(argc, argv); if (art >= 0) return art; }   // (an art pack's files: they need no tables)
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
  fm->returnTest = 0;  // --returntest: a fight's return at once against its legs, on the 512 locations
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
  CtArtData(fm->datpath);
  fieldLoadUiAssets(fm);                          // the font, windows, naming and menu sprites (D8: fieldLoadUiAssets)
  if (fm->sprTest) {
    return fieldModeSprTest(fm);   // the --sprtest headless mode (moved out of main() unchanged, D8)
  }
  if (fm->descTest) return fieldModeDescTest(fm);   // the --desctest headless mode (D8)
  if (fm->returnTest) return fieldModeReturnTest(&fm->assets);   // --returntest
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
      w[BR_PARTY_CHAR_ID] = (uint8_t)a; w[BR_PARTY_CHAR_ID + 1] = (uint8_t)b; w[BR_PARTY_CHAR_ID + 2] = (uint8_t)c; } }
  // A cold `--scene N` start has no previous location to have written the arrival bytes, and the lead's
  // load op runs the C0/42B8 arm on $0104 during the init pass below. Convention (shared with the --vm
  // resolver): the facing the loader tail leaves, 1 -- a real transition overwrites all five bytes at
  // its commit and the arm then reads the real ones (measured: an upward door arrives facing 0).
  { uint8_t* w0 = CtWramSys(fieldWram()); if (w0) w0[MR_FIELD_LEAD_FACING] = 1; g_arrivalFromSpawn = 1; }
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
    w0[MR_FIELD_LOCATION] = (uint8_t)(fm->scene & 0xFF); w0[MR_FIELD_LOCATION + 1] = (uint8_t)((fm->scene >> 8) & 0xFF);
    w0[MR_FIELD_LEAD_TILE_X] = (uint8_t)(((int)fm->px / 16) & 0xFF);         // C0/0CB8's arrival tile pair, from the
    w0[MR_FIELD_LEAD_TILE_Y] = (uint8_t)(((int)fm->py / 16) & 0xFF);         //   spawn this load actually used
    w0[MR_FIELD_LEAD_FACING] = (uint8_t)(fm->pfac & 3); }                     // C0/0CBC's arrival byte: bits 0-1 = facing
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
  if (getenv("CT_OWEDGE_TEST") && fm->haveWorld) return fieldModeOwEdgeTest(fm);   // the camera over the map's edges, every world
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
  int noScreen;                                        // the dummy video driver: a test's run
  { const char* vd = SDL_GetCurrentVideoDriver();
    noScreen = vd && !strcmp(vd, "dummy");
    g_hostInteractive = !fm->selftest && !g_noPace && !noScreen;
    if (getenv("CT_OVERLAY_SHOT")) g_hostInteractive = 1; }   // (the probe below: the overlay without a visible window)
  CtSettingsLoad(g_hostInteractive);
  hostObjLimits();
#if defined(__ANDROID__) || defined(__SWITCH__)
  { CtSettings* st = CtSettingsGet(); st->fullscreen = 1; st->backend = CT_BACKEND_SDL; }   // the screen; OpenGL ES
#endif
  // The machine's controllers are the player's: a test's run leaves them alone even when CT_OVERLAY_SHOT makes it interactive
  // (a button held on one would reach the test's game).
  if (g_hostInteractive && !noScreen && SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0) fieldPadOpen();
  if (getenv("CT_OVERLAY_SHOT")) printf("overlay-shot: the machine's controllers: %s\n", SDL_WasInit(SDL_INIT_GAMECONTROLLER) ? "open" : "left alone");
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
  // TEST SURFACE: a WRAM seed carries no VRAM, and the OAM pass draws its
  // sprites' tiles from it. The state the harness names for the SPC holds the PPU's: its VRAM into the field's image,
  // unless the harness gave one itself (CT_SEED_VRAM). No word is marked known (the BG's picture is unchanged).
  if (fm->seedSpc && fm->wramSeeded && !getenv("CT_SEED_VRAM") && fm->seedSpc->ppu) {
    memcpy(g_fieldVram, fm->seedSpc->ppu->vram, sizeof g_fieldVram); fieldCharsKnown(1);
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
  fieldStateInit(fm);                             // the frame loop's state, before the first frame (D8: fieldStateInit)
  CtCrashSetSaver(fieldCrashSave, fm);
  while (fm->running && !g_shotsExit) {
    g_picUnseen = !fieldShotNear(fm->frameNo);
    fieldCrashContext(fm);
    fm->fieldIrqPreFlip = 0;                             // set by this frame's return-chain wait, if any (the battle's ack)
    fm->fieldIrqCommit = 0;
    // C0/000E, the cold init, reached from a running game this frame (the demo battle's CF/E702, the defeat's C0/02CA):
    // requested where the ROM jumps, performed once below the battle block.
    fm->coldResetReq = 0; fm->coldResetWhy = "";
    fm->loadAtTop = (fm->fade == 3);                     // the frame began inside a load (the NMI off: C2/851B's reset gate)
    fm->padTap = 0;                                  // the pad buttons this frame's events pressed (field_nmi.c)
    fm->owEnterReq = 0;                              // C2/3577 -> C2/35E5 this frame: the lead's input frame read A held
    fm->battleEndReq = 0;                            // F8 this frame = the C1/8357 controller-2 debug instant-end
    fm->loadFadeEntry = 0;                           // this frame is C0/2848's `JSR C0/286C` entry frame (a
                                                     // pipeline frame with no C0/00BF in it -> no VM tick)
    fm->optionsReq = 0;                              // F1 (or the controller's Guide): the options overlay, this pass
    g_touchOn = g_hostInteractive && CtTouchPadEnabled(g_padUsed);
    CtTouchPadNewFrame(); CtTouchPadTest(fm->frameNo);
    if (fm->frameNo == 0 && getenv("CT_NOTICE")) hostNotice(getenv("CT_NOTICE"));   // (harness: a notice of its own)
    hostMarginsNotice();
    fieldPollEvents(fm);   // the window's events (moved out of main() unchanged, D8)
    hostCursorUpdate(fm->pr);
    // The stick has no button event that says the controller is in use: a push of it does.
    { static uint16_t stickPrev = 0; uint16_t sp = fieldStickPad(), se = (uint16_t)(sp & ~stickPrev); stickPrev = sp;
      if (se && !g_padUsed) { g_padUsed = 1; CtTouchPadReset(); } }
    // The options overlay (F1): the game stands still -- no tick, no sound -- while the player edits settings.h's options
    // over the last picture; they are saved on close, and the host clock re-anchors so the pause costs no catch-up.
#ifdef __APPLE__
    if (CtMacTakeSettingsRequest() && CtOverlayAvailable()) fm->optionsReq = 1;
#endif
    if (fm->optionsReq && fieldOptionsModal(fm->pr, fm->audioDev)) fm->running = 0;
    fieldResetAskFrame(fm);
    // CT_ART_EXPORT_AT=<frame>:<folder> (probe): the options' Export the scenery, as the game runs.
    { static const char* ex; static int asked; if (!asked) { asked = 1; ex = getenv("CT_ART_EXPORT_AT"); }
      const char* to = ex ? strchr(ex, ':') : NULL; int kept = 0;
      if (to && fm->frameNo == atoi(ex)) { const int n = CtMapArtExport(to + 1, 0, 0, 255, 0, -1, &kept); printf("art-export: f%d %d written, %d kept\n", fm->frameNo, n, kept); } }
    // CT_SETTINGS_AT=<frame>:<section>.<key>=<value>[,...] (probe): an option changed as the game runs, as the overlay does.
    { static const char* sa; static int asked; if (!asked) { asked = 1; sa = getenv("CT_SETTINGS_AT"); }
      for (const char* q = sa; q && *q; ) {
        char one[320] = ""; int at = -1;
        if (sscanf(q, "%d:%319[^,]", &at, one) == 2 && at == fm->frameNo) printf("settings: f%d %s%s\n", at, one, CtSettingsSet(one) ? "" : " NOT READ");
        q = strchr(q, ','); if (q) q++; } }
    // CT_OVERLAY_SHOT=<out.bmp>[@frame][:tab] (probe): at that frame (default 60) draw the overlay over the picture on
    // tab 0..3, save the window as a BMP and leave -- how the overlay is checked headless (SDL_VIDEODRIVER=dummy).
    { const char* os = getenv("CT_OVERLAY_SHOT");
      if (os && CtOverlayAvailable()) {
        char path[512]; snprintf(path, sizeof path, "%s", os);
        int at = 60, tab = 0; char* q = strrchr(path, ':'); if (q && q > path + 1) { tab = atoi(q + 1); *q = 0; }
        q = strrchr(path, '@'); if (q) { at = atoi(q + 1); *q = 0; }
        if (fm->frameNo == at) {
          if (g_lastShown) {                                 // (with its own record: hostFrameDone went on to the next one's)
            g_motIdx ^= 1; hostUploadPictureAt(fm->pr, g_lastShown, g_lastShownW, 256, 0); g_motIdx ^= 1;
          } else hostUploadPicture(fm->pr, fm->fb);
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
      { uint8_t* dw = CtWramSys(fieldWram()); if (dw) dw[MR_FIELD_LEAD_FACING] = (uint8_t)((dw[MR_FIELD_LEAD_FACING] & ~3) | (fm->pendFac & 3)); }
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
      if (rw && (rw[FR_TRANSFER_REQ] & 0x80) && !fm->inWorld && fm->f.vm && !fm->gwPhase && fm->menuPhase != MENU_PHASE_PAUSE) { fm->romFade = 1; fm->fade = 1; fm->fadeBri = rw[FR_INIDISP_SHADOW]; } }
    // (the exit's commit, C0/0C91 on a black screen, comes after the Start poll of the same pass, C0/00A1: below)
    const int exitDue = fm->fade == 1 && fm->fadeBri <= 0 && (fm->romFade || fm->menuPhase == MENU_PHASE_PAUSE);
    if (fm->menuPhase != MENU_PHASE_PAUSE && !exitDue) fieldFadeFrame(fm);   // the location change's fade out, load and fade in (D8: fieldFadeFrame)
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
    fm->fieldHeld = fm->fieldResume || fm->fieldEntry || fm->menuPhase == MENU_PHASE_PAUSE;
    fm->pauseEnd = 0;
    fm->fieldHeldPre = fm->fieldHeld;                    // ...before the edge frame joins: the loop's later iterations
    if (dbg.fadeTrace && (fm->fade || fm->fadeBri < 15))
      fprintf(stderr, "fade=%d bri=%2d inWorld=%d kind=%d f%d\n", fm->fade, fm->fadeBri, fm->inWorld, fm->pendKind, fm->frameNo);

    // ---- The headless drive, parsed before the mode split ----
    // One direction per frame feeds the field mover, the world mover and the oracle alike. It is parsed here because
    // the overworld path never reaches the field-only half of the loop (it ends in `continue`).
    fm->wsDx = 0; fm->wsDy = 0;
    // The buttons the drive holds down this frame: physical ones, joined to the keys' in padSerial below.
    fm->wsA = 0; fm->wsB = 0; fm->wsX = 0; fm->wsStart = 0;
    // 'H<hex>:N' = the raw pad for N frames, in the oracle's --btnscript order (B=1 Y=2 Sel=4 Start=8 Up=10 Down=20
    // Left=40 Right=80 A=100 X=200 L=400 R=800): the controller word holds exactly that mask, so a route written for the
    // cartridge (tools/playthrough.py) drives the port with the same bytes -- combinations, Y/L/R/Select included.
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
    // stepper (C2/3404; its place is $0283 / $0285), so `goto` counts 8 px cells there.
    fm->drvCx = fm->inWorld ? (CtWorldScrollAt(fm->wd.wram, WR_PARTY_X) >> 3) : ((int)fm->px / 16);
    fm->drvCy = fm->inWorld ? (CtWorldScrollAt(fm->wd.wram, WR_PARTY_Y) >> 3) : ((int)fm->py / 16);
    if (fm->playScript) {
      fieldPlayScriptFrame(fm);   // the --play script's frame (moved out of main() unchanged, D8)
    }
    // Scripted per-frame input (--walkscript): u/d/l/r walk, a = talk; not gated on --selftest. An event-anchored script
    // (tools/playthrough_events.py): `W<addr>=<val>` / `W<addr>!<val>` (hex; a $7F byte as 1xxxx) holds the script until
    // the byte reads (or no longer reads) the value, and the tokens after it run from that frame. A script with no `W`
    // keeps the absolute frames below.
    if (fm->walkScript && wsEv < 0) wsEv = strchr(fm->walkScript, 'W') != NULL;
    if (fm->walkScript && wsEv) {
      static const char* wp; static int wleft, wlast = -1; static char wc; static unsigned whm;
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
          wleft = (int)strtol(wp, (char**)&wp, 10); wc = c;
          if (*wp == ',') wp++;
        }
        if (!*wp && wleft == 0 && g_wsEndAt < 0) {          // the script is spent: CT_DUMPWRAM_AT=end dumps here
          g_wsEndAt = fm->frameNo; printf("walkscript-end f%d" CT_NL, fm->frameNo); }
        if (wleft > 0) {
          if (wc == 'H') {
            fm->wsMask = (uint16_t)whm;
            if (whm & 0x080) fm->wsDx = 1; else if (whm & 0x040) fm->wsDx = -1;
            if (whm & 0x020) fm->wsDy = 1; else if (whm & 0x010) fm->wsDy = -1;
          }
          wleft--;
        }
      }
    } else
    if (fm->walkPipe) {
      fieldWalkPipeFrame(fm);   // the --walkpipe drive's frame (moved out of main() unchanged, D8)
    } else
    if (fm->walkScript) {
      fieldWalkScriptFrame(fm);   // the --walk script's frame (moved out of main() unchanged, D8)
    }
    // The frame's controller word, the physical buttons that are down -- the one the oracle is handed below, on either
    // side of the hop -- and the NMI's pad latch is made from it (fieldPadNmi: C2/84D2, one frame behind, as on the
    // console). Nothing past this line asks for a button: the game's readers take the latch's words, decoded through the
    // button map ($2993-$299A) or raw where the ROM reads them raw (pad_readers.md has the table).
    fm->padSerial = (uint16_t)(fieldLockInputBits(fm->walkScript || fm->playScript, fm->wsDx, fm->wsDy, fm->wsA, fm->wsB, fm->wsStart, fm->wsX, fm->frameNo)
                                          | fm->wsMask | fm->padTap);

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
    fieldPauseInput(fm);                             // C0/18D9's own head: Start, ahead of the Party and Menu polls
    if (exitDue && fm->menuPhase != MENU_PHASE_PAUSE) {   // ...and C0/0C76 after it: the exit held back above
      fm->romFade = 1; fieldFadeFrame(fm); fieldLoadPostsWalked(fm); fieldLoadPostsFrame(fm);
      fm->inLoadFade = fm->fade == 3 && !fm->inWorld && fm->f.vm != NULL;
    }
    // ---- The Party button (Y): the party exchange (C0/18D9's C0/1916 `LDA $00F6 / BIT #01` -> C0/1985) ----
    // With a message window up C0/1985 only moves it to the other side; with none, C0/198E-19A5's gates (the storyline
    // $7F0000 >= 0x49, $011F != 0, $0162 == 0, $0110 == 0), the X path's own fade (C0/19A7-19BF), C0/0B4E, C0/011B and
    // C0/19C7-19CE `LDA #05 / JSL C2/8000`: mode 5, screen $07. On the overworld the lead's poll writes `$027C = 9`
    // (C2/3605-3614) and the dispatch C2/23DB sends 9 to C2/251E, whose C2/2545-2552 picks mode 5 for it: the overworld's
    // fade and stash, no C0/011B and no $0407 (menuExchOn 3). menu2_form_screen.md.
    if (fm->inWorld && fm->s7[MR_WORLD_LOOP_STATE] == 9 && !fm->owMainBusy && fm->menuPhase == 0 && !fm->battlePhase && !fm->gameOver && fm->menuFb && !fm->fade && !fm->pendKind) {
      fm->menuPhase = 1; fm->menuT = 1; fm->menuScreen = 0x07; fm->menuExchOn = 3; fm->menuExch68 = 0;   // (1: the pass before stored the 9)
      CtWorldSpawnVm(fm->s7, 0xC2, 0x2EC1);                    // C2/2522-2527, after that pass
      if (getenv("CT_SHOPTRACE")) printf("exchange: f%d overworld Y ($027C = 9) -> mode 5, screen $07\n", fm->frameNo);
    }
    {
      const int partyNew = CtJoypadNewWord(fm->s7, CtJoypadPort(fm->padSerial)) & CT_PAD_PARTY;   // ($F6, as the latch below makes it)
      if (partyNew && fm->menuPhase == 0 && !fm->battlePhase && !fm->inWorld && !fm->gameOver && fm->menuFb && fm->f.vm && !fm->fade && !fm->pendKind
          && fm->s7[MR_FIELD_TEXTBOX_SIDE] == 0                                 // C0/1985 `LDA $26 / BEQ ->198E` (else the flip)
          && fm->glb[0x0000] >= 0x49                             // C0/198E-1995
          && CtSceneExplore(fm->f.vm) && fm->s7[FR_DECISION_STATE] == 0 && fm->s7[0x110] == 0   // C0/1998-19A5
          && !CtSceneOffMainLoop(fm->f.vm)) {                    // C0/18D9 runs only inside C0/0097's loop
        fm->menuPhase = 1; fm->menuT = fieldMenuFadeT0(fm->menuTest ? NULL : fm->f.vm, fm->inWorld); fm->menuScreen = 0x07; fm->menuExchOn = 1; fm->menuExch68 = 0;
        if (!fm->coldResetHold && fm->seqOpen <= 0 && fm->gwPhase != 3 && !fm->loadFadeEntry)
          CtMenuClockTick(fm->s7);                               // the frame's head tick first (the X path's note)
        fm->s7[FR_PLAY_CLOCK_PAUSE] = 0xFF;                                    // C0/19A7-19A9
        CtJoypadLatchNew(fm->s7, CtJoypadPort(fm->padSerial));   // C0/0097-009F, ahead of the poll at the same head
        memcpy(fm->menuFb, fm->fb, (size_t)CAMW * CAMH * 3);         // the field is halted under the synchronous fade
        if (getenv("CT_SHOPTRACE")) printf("exchange: f%d Y -> mode 5, screen $07\n", fm->frameNo);
      }
    }
    fieldMenuOpenInput(fm);   // the Menu press (X), polled after the Party one (C0/1916 before C0/1920); C2/2522 on the overworld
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
                                         CtSceneBright(fm->f.vm), fm->s7[FR_INIDISP_SHADOW]);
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
      fm->s7[FR_INIDISP_SHADOW] = (uint8_t)(fm->menuT > 15 ? 15 : fm->menuT);      // (the byte: measured 01 .. 0F over the resume, C0:282B)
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
      fm->s7[FR_INIDISP_SHADOW] = (uint8_t)bri; CtSceneSyncBright(fm->f.vm);    // C0/1949 / C0/0CD4 DEC $19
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
    fieldPokeList(fm->frameNo);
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
    fm->padNew = fm->padHeld = 0;                        // $F6 | $F7 << 8 and $F8 | $F9 << 8 as this frame's loop reads them
    fieldPadFrame(fm);                                   // the NMI's pad read: after the compare, before the field's tick
    if (fm->seqOpen <= 0) {                              // (a $C3 stage reads none of them: C3/0A8E, `$02` alone)
      // C0/2848's ramp calls C0/881E alone (its d-pad gate shut: C0/284F `LDA $1F / PHA / STZ $1F`): no A handler, no box
      // flip, no decision reads the pad there.
      const uint8_t* pw = CtWramSys(fieldWram());
      if (pw && !fm->inLoadFade) {
        fm->padNew = (uint16_t)(pw[FR_PAD_DECODED_NEW] | (pw[FR_PAD_DECODED_NEW + 1] << 8));
        fm->padHeld = (uint16_t)(pw[BR_JOYPAD_HELD_WORD] | (pw[BR_JOYPAD_HELD_WORD + 1] << 8));
      }
    }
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
    // ...and on the load's last frame, C0/2848's `JSR C0/286C` (loadFadeEntry, set by fieldFadeFrame above): C0/286C ends in
    // its own vblank wait (C0/28A4 JSR C0/EC60), and the ramp's first C0/881E is in the loop after it (C0/2854), on the
    // frame `INC $19` makes $0119 01. A lead arriving on a conveyor takes its first step there, not a frame before (leg
    // 137n, loc 0FA: the cartridge's `$1D32` and the lead's first pixel at f18459, $0119 = 01).
    if (fm->loadFadeEntry) { fm->mlHead = 0; fm->mlBody = 0; }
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
      if (fm->goPhase == 1 && gw && (gw[FR_PAD_DECODED_NEW] | gw[MR_PAD_NEW])) fm->goPhase = 2;   // (a) 02A0-02A8
      if (fm->goPhase == 2) {
        if (fm->goBri > 0) { fm->goBri--; fm->fadeBri = fm->goBri; if (gw) gw[FR_INIDISP_SHADOW] = (uint8_t)fm->goBri; }   // (b) 02B5 DEC $19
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
      if (c7 && c7[MR_FIELD_TEXTBOX_STATE] == 0) { g_chestMsgLen = 0; g_chestUp = 0; }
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
      w[WR_RETURN_LOCATION] = w[MR_FIELD_LOCATION]; w[WR_RETURN_LOCATION + 1] = w[MR_FIELD_LOCATION + 1];       // 3B79 LDX $00 / 3B7B STX $05
      w[WR_RETURN_TILE_X] = w[MR_FIELD_LEAD_TILE_X]; w[WR_RETURN_TILE_Y] = w[MR_FIELD_LEAD_TILE_Y];       // 3B7D LDX $02 / 3B7F STX $07
      w[WR_RETURN_FACING] = w[MR_FIELD_LEAD_FACING];                              // 3B81 LDA $04 / 3B83 STA $09
      w[MR_FIELD_LOCATION] = w[FR_DEST_LOCATION]; w[MR_FIELD_LOCATION + 1] = w[FR_DEST_LOCATION + 1];       // 3B85 LDX $12 / 3B87 STX $00
      w[MR_FIELD_LEAD_TILE_X] = w[FR_DEST_TILE_X]; w[MR_FIELD_LEAD_TILE_Y] = w[FR_DEST_TILE_Y];       // 3B89 LDX $14 / 3B8B STX $02
      w[MR_FIELD_LEAD_FACING] = w[FR_DEST_FACING];                              // 3B8D LDA $16 / 3B8F STA $04
      CtSceneRebootDone(fm->f.vm); fm->rebootReq = 1; g_dfRebootLoad = 1;   // (its load's posts lead by REBOOT_SPC_LEAD)
      printf("reboot: op 0xDF/0xE1 at the vblank -> $0100=%03X, $0105=%03X\n",
             w[MR_FIELD_LOCATION] | (w[MR_FIELD_LOCATION + 1] << 8), w[WR_RETURN_LOCATION] | (w[WR_RETURN_LOCATION + 1] << 8));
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
          int b = fw ? fw[FR_INIDISP_SHADOW] : 0;
          if (b >= 1 && b < 0x80) {                          // 3FCD BPL taken -> 3FC1
            fw[FR_INIDISP_SHADOW] = (uint8_t)(b - 1); CtSceneSyncBright(fm->f.vm);   // DEC $19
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
    fieldGateWarpRequest(fm);
    if (fm->gwPhase && !fm->rebootReq) {
      fieldGateWarpFrame(fm);   // the gate warp's frame (moved out of main() unchanged, D8)
    }
    fm->seqId = fm->f.vm ? CtSceneSequence(fm->f.vm) : -1;
    if (fm->seqId >= 0 && !fm->rebootReq && (fm->seqOpen || fm->ffGo)) fieldSequenceFrame(fm);   // (not before the op's own fade is over: ffPro) (D8)
    // ---- The shared reboot: C0/0000 -> C0/005D -> C0/0066 `LDX $0100`. The location word, its arrival tile
    // $0102/$0103 and arrival bits $0104 (record 3 of a save covers $0100..$010F) are where the game resumes.
    // The port expresses it with the at-black transition machinery, which lands there through the same loader.
    // (FIELD_REBOOT_PEND: the reboot's at-black pend from $0100-$0104, here and in a native stage's end frame, below)
    // (FIELD_REBOOT_PEND: field_main.h)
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
        { uint8_t keep[14]; memcpy(keep, n7 + 0x0D38, sizeof keep);   // the shell's open, C2/8139 -> C2/9875: the bag
          CtMenuOpenSheets(n7);                                       // cleanup and the seven sheets' derived blocks
          memcpy(n7 + 0x0D38, keep, sizeof keep); }                   // ($0D38 lies in the block the RTL puts back)
        n7[MR_NAMING_DONE] |= (uint8_t)id;                       // C2/E1ED
        if (!n7[MR_NAMING_DONE]) {                               // C2/E24C with the row CT_ATBSEL names
          int row = (dbg.atbSel && *dbg.atbSel && atoi(dbg.atbSel)) ? 1 : 0;
          CtSceneSetAtbMode(fm->f.vm, row == 0);
          printf("atbselcfg: row=%d 2990=%02X bit6=%s\n", row, n7[BR_CONFIG_ATB], (n7[BR_CONFIG_ATB] & 0x40) ? "SET" : "CLEAR");
          n7[MR_NAMING_DONE] = 0x7F;                             // C2/E534 (the prompt's $0D13)
        } else n7[MR_NAMING_DONE] = 0x1D;
        const char* forced = dbg.nameAs;
        char nm[6]; int e = 0;
        for (int i = 0; forced[i] && i < 5; i++) nm[e++] = forced[i];
        while (e > 0 && nm[e - 1] == ' ') e--;
        nm[e] = 0;
        if (e > 0) battleHudSeedName7E(n7, id, nm);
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
    fm->decSt = fm->dbx ? fm->dbx[FR_DECISION_STATE] : 0;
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
    fm->tbWaiting = fm->tbActive && fm->bx && fm->bx[MR_FIELD_TEXTBOX_STATE] == 7 && fm->bx[FR_TEXTBOX_WAIT] == 0xFF && fm->bx[FR_TEXTBOX_WAIT + 1] == 0xFF;
    // The machine turned the page itself (C0/20A5 `LDX $34 / BEQ ->2058` with no press): a self-turning page code
    // (0x09/0x0A) left $0134 at 0 (tbMachineTick). The window follows the machine into its page ramp (8..C) as
    // it does a pressed page below; a pressed page sets tbPageFollowed itself, so it is not moved twice.
    if (fm->tbActive && !fm->isChoice && fm->bx) {
      int st = fm->bx[MR_FIELD_TEXTBOX_STATE];
      if (st >= 8 && st <= 0x0C) {
        if (!fm->tbPageFollowed && fm->tbMore) { fm->tbLine = fm->tbLast + 1; fm->tbReveal = 0; fm->tbLineStepDue = 0; fm->tbBreakAt = -1; fm->tbBufPos = -1; fm->tbBufN = 0; }
        fm->tbPageFollowed = 1;
      } else fm->tbPageFollowed = 0;
    }
    // talk: pick (options) / advance (turn the page) / dismiss
    if ((fm->padNew & CT_PAD_CONFIRM) && dbg.actDbg)
      fprintf(stderr, "[act f%d] Confirm pressed: vm=%d tb=%d nopt=%d choice=%d name=%d atb=%d over=%d | waiting=%d anim=%d reveal=%d limit=%d strlen=%d more=%d tbl=%d idx=%d ctl=%02X lock=%02X tbObj=%d\n",
              fm->frameNo, fm->f.vm ? 1 : 0, fm->tbActive, fm->nopt, fm->isChoice, fm->nameId, fm->atbGate, fm->gameOver, fm->tbWaiting, fm->tbAnim, fm->tbReveal, fm->tbLimit, fm->tbStrLen, fm->tbMore, fm->tbTable, fm->tbIndex, fm->bx ? fm->bx[FR_PLAYER_CONTROL] : -1, fm->bx ? fm->bx[FR_DECISION_STATE] : -1, fm->f.vm ? CtSceneTextboxObj(fm->f.vm) : -1);
    fieldTalkFrame(fm);   // the A press's talk scan (C0/1AAC).
    // C0/1916's slot (`LDA $00F6 / BIT #01 / BEQ ->1923 / JSR C0/1985`): the party button (Y) moves an open window
    // to the other side (1989 `EOR #03 / STA $26`). The no-window arm 198E (the exchange screen) is not ported here.
    // C0/1927's slot follows (`LDA $62 / BEQ ->192E / JSR C0/1ADF`): the decision's cursor arm, every frame while $0162
    // != 0; it runs after the press block (its 1B0C leg spends $0134). field_textbox_y_flip.md.
    if (fm->f.vm && fm->nameId < 0 && !fm->atbGate && !fm->gameOver && fm->mlHead) {
      uint8_t* yx = CtSceneMem7E(fm->f.vm);
      if ((fm->padNew & CT_PAD_PARTY) && yx[MR_FIELD_TEXTBOX_SIDE]) yx[MR_FIELD_TEXTBOX_SIDE] ^= 0x03;
    }
    if (fm->f.vm && fm->decSt && fm->nameId < 0 && !fm->atbGate && !fm->gameOver && fm->mlHead)
      CtSceneDecisionInput(fm->f.vm, fm->padNew, fm->padHeld);
    // choiceSel is a view of the ROM's cursor line $0163 ($0164 = the first option line), for the
    // renderer, which wants a 0-based option index.
    if (fm->decSt && fm->f.vm) { const uint8_t* dz = CtSceneMem7E(fm->f.vm);
                         int ln = dz[FR_DECISION_CURSOR_LINE], first = dz[FR_DECISION_FIRST_LINE];
                         if (ln != 4 && !(ln & 0x80) && ln >= first) fm->choiceSel = ln - first; }
    if (fm->selftest && fm->doSelect && !fm->didSelect && fm->tbActive && fm->nopt > 0 && fm->bx && fm->bx[MR_FIELD_TEXTBOX_STATE] == 7) { CtSceneChoose(fm->f.vm, fm->choiceSel); fm->didSelect = 1; }  // headless pick (once), on the wait state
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
    fm->tbAnim = fm->bx ? fm->bx[MR_FIELD_TEXTBOX_HEIGHT] : 40;
    fm->tbClose = fm->bx && fm->bx[MR_FIELD_TEXTBOX_STATE] == 0x0D;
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
      int c29 = tm ? tm[MR_FIELD_TEXTBOX_STATE] : -1, c27 = tm ? tm[MR_FIELD_TEXTBOX_HEIGHT] : -1;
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
    if (fm->selftest && fm->tbActive && fm->bx && fm->bx[MR_FIELD_TEXTBOX_STATE] == 7 && fm->tbMore &&
        (fm->tbAdv < fm->targetPage || (dbg.tbAutoAdv && fm->frameNo % 24 == 23))) {   // auto-advance for capture (window-sized jumps)
      if (fm->isChoice) { fm->tbPage++; fm->tbReveal = 0; }
      else { fm->tbLine = fm->tbLast + 1; fm->tbReveal = 0; }
      fm->tbAdv++;
      if (fm->f.vm) { CtSceneTextboxPage(fm->f.vm); fm->tbLineStepDue = 0; fm->tbBreakAt = -1; fm->tbBufPos = -1; fm->tbBufN = 0; fm->tbPageFollowed = 1; }   // 2086
    }
    if (fm->selftest && dbg.tbAutoAdv && fm->tbActive && fm->f.vm && fm->bx && fm->bx[MR_FIELD_TEXTBOX_STATE] == 7 && !fm->tbMore && fm->tbAnim >= 40 && fm->frameNo % 24 == 23) {
      uint8_t* ax = CtSceneMem7E(fm->f.vm); if (ax) { ax[FR_TEXTBOX_WAIT] = 0; ax[FR_TEXTBOX_WAIT + 1] = 0; }   // the press latch, spent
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
      { const uint8_t* pd = CtSceneMem7E(fm->f.vm); const int n = pd ? pd[BR_JOYPAD_HELD_WORD + 1] & 0x0F : 0; fm->cdx = k8902[n][0]; fm->cdy = k8902[n][1]; }
      // The run is the Dash row of the button map: C0/8925 `LDA $00F8 / BIT #02`, the held byte C2/8545 decodes from $00F2
      // through the map (bit 1 = C2/8555's `AND $2996 / CMP $2996 / ROR`). fieldPadNmi wrote it this frame.
      // field_dash_run.md.
      { const uint8_t* pl = CtSceneMem7E(fm->f.vm); fm->crun = pl && (pl[BR_JOYPAD_HELD_WORD] & 0x02) != 0; }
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
    if (fm->f.vm && !CtSceneMainLoopParked(fm->f.vm)) { uint8_t* lw0 = CtSceneMem7E(fm->f.vm); lw0[FV_LEAD_VEL_X] = lw0[FV_LEAD_VEL_X + 1] = 0; }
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
        fm->pz = lw[FR_LEAD_PLANE] & 3;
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
    if (!fm->battlePhase && !fm->ctlLocked && fm->seqOpen <= 0 && !(w17 && (w17[FR_TRANSFER_REQ] & 0x80)) && fm->mlBody && (fm->dx || fm->dy) && (fm->px != fm->doorFromX || fm->py != fm->doorFromY)) {
      // 9CAB-9CE3: the step's cell in the exit plane C0/A66B built ($7E:7080, indexed through the map's masks $1D1E/$1D1F),
      // bit 7 = no exit; the record ($E5, seven bytes) is taken when its x is the cell's x and its y within 3F (9CE5-9CF3),
      // or else its y is the cell's y (9CDB-9CE1). The compares are against the UNMASKED cell. field_exit_scan_guard.md.
      { uint8_t* s7x = CtWramSys(fieldWram()); long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
        int ftx = ((int)fm->px) >> 4, fty = ((int)fm->py) >> 4;         // the cell = the high bytes $1801/$1881 ($67 / $69)
        int msk = s7x ? (s7x[FR_MAP_MASK_X] | (s7x[FR_MAP_MASK_Y] << 8)) : 0;
        int k = s7x ? s7x[FR_EXIT_PLANE + ((((fty & 0xFF) << 8) | (ftx & 0xFF)) & msk & 0xFFFF)] : 0x80;   // 9CB7 LDA $7E7080,X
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
      uint8_t* ew = CtSceneMem7E(fm->f.vm); ew[FR_IRQ_SERVICE_OFF] = 0x80; ew[FR_SEQUENCE_ENTRY] = (uint8_t)fm->e5Seq; }
    if (!fm->battlePhase && fm->f.vm && fm->fade != 3 && !fm->coldResetHold && (fm->seqOpen <= 0 || fm->e5Tick) && (fm->gwPhase != 3 || fm->gwOpenF == fm->frameNo) && !fm->loadFadeEntry && !fm->stageExit)
      CtMenuClockTick(fm->gwPhase == 3 ? g_gwWram : CtSceneMem7E(fm->f.vm));   // (the warp's own image from its hand-off on)
    if (fm->pauseEnd) fm->s7[FR_PLAY_CLOCK_PAUSE] = 0;           // C0/1913 STZ $0407, after this frame's NMI
    // The field's legs do not run on the overworld: the world owns $7E:0B30..$1B2F (its 64 object blocks), which holds
    // the field's $0E00..$0EFF draw list, so the VM tick below is gated rather than the world relocated. (worldInit writes
    // the blocks at worldEnterAt, one frame after the location flip.)
    if (fm->audio) CtAudioSetEngineMode(fm->audio, fm->battlePhase ? 1 : 0);   // the loader clock's per-frame background: field or battle NMI/HDMA
    // Under the rule (g_ruleAudio): the V-IRQ a field script's JSL meets (fieldSoundPost / fieldSoundPostVm) is the field's
    // C0/ECCC at line 211 (VTIME $D3, C0/0B44), re-armed by every field NMI (C0/EA70), whose H-blank wait is the beam's;
    // none while $010F bit 7 is set (C0/ECD5 `BMI ->ED0C`), in the world or in a fight. The battle's posts and the C2
    // program's never reach line 211 (oracle_logical_frames.md 7).
    { const uint8_t* irqW = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
      g_fieldIrqLine = (!fm->battlePhase && !fm->inWorld && irqW && !(irqW[FR_IRQ_SERVICE_OFF] & 0x80)) ? 211 : -1; }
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
        CtSceneTick(fm->f.vm); g_vmTickedFrame = 1;     // the event VM: frozen in battle and on the overworld      //  scheduler is inside its visit)
        if (CtSceneIrqBeforeFlip()) fm->fieldIrqPreFlip = 1;   // (a song's upload came back below line 211)
        // A gate op that finds the screen black has no fade to run: 3FBB `LDA $19 / BEQ ->3FD3`, the quiesce and the
        // `JML $FD:FFxx` all in this visit, so the warp's program opens on the op's own frame (gate_warp_fd_family.md).
        if (!fm->gwPhase && CtSceneGateWarp(fm->f.vm) >= 0 && !CtSceneFfFading(fm->f.vm)) {
          fm->ffPro = 3; fm->ffGo = 1; fieldGateWarpRequest(fm); fieldGateWarpFrame(fm); } }
    else if (fm->gameOver && !fm->battlePhase && fm->f.vm) {      // ...what the defeat's passes DO run: C0/02A0's `JSR C0/00EB` (the camera,
      if (fm->goPhase == 2) CtSceneDefeatFadeFrame(fm->f.vm);  //   FD/C2C1, FD/E39C -- the room's colour animation goes on) and the fade's
      else CtSceneReturnWaitFrame(fm->f.vm);               //   C0/881E + FD/FFF7
    }
    // C0/EC60, the field frame's wait, opens with `LDA $0158 / INC A / AND #83FF / STA $0158`: $0158 counts the field's
    // frames (zeroed by C0/0C1A at a load and by the walk / run arms C0/A171 / A18C; read by the idle chain C0/A1FD). A
    // frame parked in a sound upload never reaches the wait; one inside entry 0C's C0/264F loops does (ctEntry0CFrame).
    if (fm->f.vm && !fm->battlePhase && !fm->inWorld && !fm->menuPhase && (!CtSceneMainLoopParked(fm->f.vm) || CtSceneEntry0CHold(fm->f.vm)) && fm->fade != 3) {   // (the load's NMI-off frames: no wait)
      uint8_t* iw = CtSceneMem7E(fm->f.vm);
      int c = ((iw[BR_FIELD_IDLE_COUNTER] | (iw[BR_FIELD_IDLE_COUNTER + 1] << 8)) + 1) & 0x83FF;
      iw[BR_FIELD_IDLE_COUNTER] = (uint8_t)c; iw[BR_FIELD_IDLE_COUNTER + 1] = (uint8_t)(c >> 8);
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
      if (nb && nb[FR_TEXTBOX_UPLOAD_REQ] && !CtFieldNmiTilemapArm(nb[FR_NMI_TILEMAP_JOB])) {
        if (nb[FR_TEXTBOX_UPLOAD_REQ] & 0x80) nb[FR_TEXTBOX_UPLOAD_REQ] = 0;
        int k = nb[FR_TEXTBOX_LINE] & 3;
        fm->tbSlotPos[k] = fm->tbBufPos; fm->tbSlotN[k] = fm->tbBufN;
        CtTextLineChars(g_fieldVram + 0x5800 + k * 0x200, g_font, fm->tbStr, fm->tbStrLen, fm->tbBufPos, fm->tbBufN);
        fieldLowKnown(0x5800 + k * 0x200, 0x200, 1);       // (BG3's characters 100-1FF: a room's map can name them)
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
    if (!fieldSoftReset(fm, 0)) fieldColdResetFrame(fm);   // C2/851B's, or the reset another path asked for (C0/000E)
    if (fm->battleTest && fm->f.vm) {                            // --battletest: verify the pinned oracle bytes once the
      uint8_t* s = CtSceneMem7E(fm->f.vm);                   // post-battle script persisted the Silver Points
      uint8_t* g = CtSceneMemGlb(fm->f.vm);
      int locW = s[MR_FIELD_LOCATION] | (s[MR_FIELD_LOCATION + 1] << 8);             // enemy-agnostic scenario dispatch: which staged fight
                                                          //   is this WRAM seed? (6=GATO, 19=FOREST/3x Hetake)
      int ackedBack = !(s[FR_TRANSFER_REQ] & 0x01) && (s[FR_ACK_FADE_FLAGS] & 0x01);   // C0/18B9 ack: battle handed control back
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
                w7[FR_CAM_LEFT], w7[FR_CAM_RIGHT], w7[FR_CAM_TOP], w7[FR_CAM_BOTTOM]); }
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
        { uint8_t* dw = CtWramSys(fieldWram()); if (dw) dw[MR_FIELD_LEAD_FACING] = (uint8_t)((dw[MR_FIELD_LEAD_FACING] & ~3) | (fc & 3)); }   // (as --reentertest's)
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
        fieldMapBake(&fm->f);
      }
    }
    { const char* da = dbg.dumpMapAt;                  // probe: live post-copy base dump
      if (da && fm->frameNo == atoi(da)) {
        FILE* mf = fopen("build/livebase.raw", "wb");
        if (fm->f.sd) CtMapCanvasNeedAll();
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
      int nextLF = !(CtSceneSequence(fm->f.vm) >= 0 || CtSceneGateWarp(fm->f.vm) >= 0 || fm->loadRampSkip || (rwn && rwn[FR_INIDISP_SHADOW] >= 0x0F));
      CtSceneSetLoadFadeIn(fm->f.vm, nextLF);
    }
    CtSceneHdmaAheadFrame((fm->f.sd && fm->f.vm && !fm->battlePhase && !fm->inWorld && (!fm->menuPhase || fm->fieldHeld) && g_vmTickedFrame) ? fm->f.vm : NULL);
    if (fm->f.vm) CtSceneSetLoadFadeIn(fm->f.vm, fm->inLoadFade);  // (the live scene keeps this frame's until the next tick sets it)
    g_vmTickedFrame = 0;
    // (g_bDriftAdj: at file scope since the loop's blocks moved out of main(), D8)
    fieldFightLinesFill(fm);                               // (its first reader: a shake of one layer moves the drift below)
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
      if (!(fm->fieldNmi && CtFieldNmiTilemapArm(cw[FR_NMI_TILEMAP_JOB]))) memcpy(g_fieldCgram, cw + 0x2200, sizeof g_fieldCgram);
      else if (getenv("CT_XFERTRACE")) printf("nmi: f%d $46=%02X tilemap -- no CGRAM\n", fm->frameNo, cw[FR_NMI_TILEMAP_JOB]);
      fieldFramePaletteFill(&g_framePalette, g_fieldCgram);   // (the frame's palette part: CGRAM as this NMI left it)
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
    // ...and the caption's clears and lines the tick left in $46 (C0/EB46-EB77): the NMI that shows this picture uploads
    // them first. The flag stays for the tick's own NMI, which sends the same bytes again. field_caption_plane.md sec. 10.
    if (fm->fieldNmi && fm->f.vm) { uint8_t* nm = CtSceneMem7E(fm->f.vm); const uint8_t job = nm[FR_NMI_TILEMAP_JOB]; CtVmCaptionNmi(nm); nm[FR_NMI_TILEMAP_JOB] = job; }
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
      if (cp && !(cp[FR_HDMA_BUILD_FLAGS] & 0x80)) {
        unsigned t = (cp[FR_HDMA_BUILD_FLAGS] & 0x01) ? 4 : 0;
        int hx = cp[0x11508 + t] | (cp[0x11509 + t] << 8), hy = cp[0x1150A + t] | (cp[0x1150B + t] << 8);
        int lx = cp[BR_FIELD_SCROLL_COUNTERS] | (cp[BR_FIELD_SCROLL_COUNTERS + 1] << 8), ly = cp[BR_FIELD_SCROLL_COUNTERS + 2] | (cp[BR_FIELD_SCROLL_COUNTERS + 3] << 8);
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
                      cs[FR_CAM_LEFT] | (cs[FR_CAM_LEFT + 1] << 8), cs[FR_CAM_TOP] | (cs[FR_CAM_TOP + 1] << 8), cs[FR_CAM_PHASE_X], cs[FR_CAM_PHASE_Y],
                      cs[BR_FIELD_SCROLL_COUNTERS] | (cs[BR_FIELD_SCROLL_COUNTERS + 1] << 8), cs[BR_FIELD_SCROLL_COUNTERS + 2] | (cs[BR_FIELD_SCROLL_COUNTERS + 3] << 8), cs[BR_FIELD_SCROLL_COUNTERS + 4] | (cs[BR_FIELD_SCROLL_COUNTERS + 5] << 8),
                      cs[BR_FIELD_SCROLL_COUNTERS + 6] | (cs[BR_FIELD_SCROLL_COUNTERS + 7] << 8), cs[BR_FIELD_SCROLL_COUNTERS + 8] | (cs[BR_FIELD_SCROLL_COUNTERS + 9] << 8), cs[BR_FIELD_SCROLL_COUNTERS + 0xA] | (cs[BR_FIELD_SCROLL_COUNTERS + 0xB] << 8),
                      cs[FR_LAYER_MAP_BUILT], cs[FR_LAYER_DETACHED]);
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
    const uint8_t* pg = fm->f.sd && fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;   // (the field's page; in a fight the one it saved)
    if (pg && fm->battlePhase && g_battleObjSaved) pg = pg + 0x12000 - 0x0920;
    if (pg && hostWideW() > CAMW) {
      g_wideBg = (pg[FR_LAYER_MAP_BUILT] | pg[FR_LAYER_DETACHED]) & 0x06;
      if (!fm->battlePhase) g_wideBg &= ~fieldHiddenBg(&fm->f, g_wideBg, fieldWideStillBits(pg));   // (one the room covers everywhere: no sky)
      int pw = hostWideW(), vx = fm->battlePhase ? fieldWideViewX(&fm->f, pw, fm->camx) : fm->wideX;
      g_wideStill = fieldWideStillBits(pg); g_wideStillVx = fm->camx; g_wideStillVw = fm->camx - vx + (pw - CAMW) / 2;
    }
    if (fm->f.sd && fm->wideW > CAMW && fieldWideSceneFront(fm->f.loc)) fm->bgDirty |= CtFieldSceneCutFront(fm->f.sd, fieldWideSceneFront(fm->f.loc));
    if (fm->f.sd) fm->bgDirty |= CtFieldSceneSetStill(fm->f.sd, g_wideStill, g_wideStillVx, g_wideStillVw);
    if (pg) {                                        // (the map's other rooms, left out of a larger picture: field_wide_rooms.h)
      const int more = hostWideW() > CAMW || fieldTallOn(fm) || fieldTallBattle(fm);
      const int lines = g_hostInteractive && CtSettingsGet()->fillBottomLines;
      fm->bgDirty |= fieldRoomsApply(&fm->f, pg, fm->romCamX, fm->romCamY, more ? ROOMS_PICTURE : lines ? ROOMS_LINES : ROOMS_ALL);
    }
    if (fm->f.sd) {                                  // (the glow's lowest row, the band's: a mod, fieldWideExtGlowEnd)
      fm->bgDirty |= CtFieldSceneSetGlowBand(fm->f.sd, !fm->battlePhase && hostWideW() > CAMW && fieldWideGlowBand(&fm->f));
    }
    // The tilemaps' own cells (scene.c RingOv): each layer's scroll is its counter ($1D87.. / $1D8B.. / $1D8F..) as the
    // picture shows it -- the camera's lag behind the HDMA set and the +1 line above, the same for the three -- and the
    // canvas pixel under the screen's first is the camera. The field's picture only; in the widescreen (a mod) its 256
    // columns, and the sides are the map's.
    if (fm->f.sd) {
      fieldPictureFrame(fm);   // the field picture's frame (moved out of main() unchanged, D8)
    }
    if (g_irqMapDirty) { fm->bgDirty = 1; g_irqMapDirty = 0; }       // (a door's block or a lid the IRQ wrote this frame)
    if (fm->f.sd && fm->bgDirty) fieldMapBake(&fm->f);
    g_bwW = 0;
    fm->fbView = fm->fb;
    if (fm->wideW > CAMW) { fm->fb = g_wfb; fm->camx -= fm->wideX; }
    g_fw = fm->wideW; g_fx = fm->wideX;
    fm->cw = fm->wideW; fm->ch = CAMH;
    fm->mot = &g_motBuf[g_motIdx];           // the picture's owners, recorded as it is drawn (motion.h)
    CtMotBegin(fm->mot, fm->wideW); g_mot = fm->mot; g_motOwn = CT_MOT_FIXED; g_motViewX = fm->wideX;
    fm->mot->scene = CtWramSys(fieldWram())[0x100] | (CtWramSys(fieldWram())[0x101] << 8);
    fm->mot->camX = fm->camx; fm->mot->camY = fm->camy;
    if (fm->f.vm && !fm->battlePhase) CtMotEngine(fm->mot, CtSceneMem7E(fm->f.vm), fm->romCamX, fm->romCamY);   // (the engine's fractions)
    memset(fm->fb, 0, (size_t)g_fw * CAMH * 3);
    memset(fm->front, 0, (size_t)g_fw * CAMH);
    CtArtPackTrim();
    CtHdFrame* const hd = fm->hd = CtHdGet();              // (the replaced figures, a mod: NULL when off)
    if (hd) hd->on = 0;
    if (fm->battlePhase) CtBattlePictureTables(&fm->liveHost, 1);   // (a side installed this frame: the picture's tables, to the HUD)
    // In battle the arena's BG1/BG2 scroll is the battle HDMA's (channels 1/2, CtFrameFight.scroll): the shake and any
    // line wave move each row of the field picture by that row's (dx, dy). The field picture is one canvas of both layers,
    // so a row whose two layers move apart cannot be drawn from it: such a row keeps the staged view and is reported once.
    // (arenaD / arenaRow: the rows' scroll records, at file scope since the battle compose moved out of main(), D8)
    // (the bottom lines drawn, a mod: the screen-fixed boxes keep their place in the taller picture -- fillBoxBegin. Where
    //  the V-IRQ blank would have run: the field and the fights, $010F bit 7 clear.)
    { const uint8_t* ib = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
      g_fillBoxOn = g_hostInteractive && CtSettingsGet()->fillBottomLines && !fm->inWorld && !(ib && (ib[FR_IRQ_SERVICE_OFF] & 0x80));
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
    // The frame's map part (frame.h CtFrameMap): the bake's planes and the crop, from here on what the passes below read.
    // (The last bake of the frame is above; the camera, the widescreen's shift and the line records are final.)
    const CtFrameMap* map = &g_frameMap;
    fieldFrameMapFill(&g_frameMap, fm);
    { static int lc = -1; if (lc < 0) lc = getenv("CT_LAYERCHECK") != NULL;   // (the map from its layers against the bake)
      if (lc && fm->f.sd) { CtMapLayers ml; if (CtFieldSceneMapLayers(fm->f.sd, &ml)) CtMapLayersCheck(fm->f.sd, &ml, map, fm->frameNo, fm->f.loc); } }
    if (CtTileIdCheckOn() && fm->f.sd) {               // (with the mods' sides -- a fight's camera is its view's -- and extra lines)
      const int bw = fm->battlePhase ? hostWideW() : 0, H = hostPicH(), x0 = bw > CAMW ? -fieldWideViewX(&fm->f, bw, fm->camx) : 0;
      const int y0 = H > CAMH ? -fieldTallViewYOf(fm, H) : 0, box[4] = { x0, bw > CAMW ? x0 + bw : map->cw, y0, H > CAMH ? y0 + H : map->ch };
      CtMapLayers ml; if (CtFieldSceneMapLayers(fm->f.sd, &ml)) CtTileIdCheck(&ml, map, fm->frameNo, fm->f.loc, map->wideX, box); }
    fm->mot->canvas = map->rgb; fm->mot->cW = map->W; fm->mot->cH = map->H;
    fm->mot->canvasX0 = map->camX; fm->mot->canvasY0 = map->camY;
    // (the offsets the canvas was baked at -- the picture's -- not the VM's of this moment: a self-scrolling layer moved since)
    if (fm->f.sd) { fm->mot->o2x = map->o2x; fm->mot->o2y = map->o2y; fm->mot->o3x = map->o3x; fm->mot->o3y = map->o3y; }
    else if (fm->f.vm) CtSceneLayerOffsets(fm->f.vm, &fm->mot->o2x, &fm->mot->o2y, &fm->mot->o3x, &fm->mot->o3y);
    for (int y = 0; y < map->ch && !g_picUnseen; y++)
      for (int x = 0; x < map->cw; x++)
        memcpy(fm->fb + ((size_t)y * g_fw + x) * 3, map->rgb + ctFrameMapAt(map, x, y) * 3, 3);
    fieldArenaApartFrame(fm, map);   // the arena rows whose two layers move apart.
    { const int so = map->objSubOp, hf = map->objSubHalf, both = map->objSubBoth, be = map->objSubBlend;   // a sprite that is the
      const uint8_t* mainPre = map->objSubPre;                                                           //  sub pixel (g_objSubOn, drawSprite)
      const uint8_t* mcov = map->cov;
      const uint8_t* mlvl = map->mainLvl; const uint8_t* slvl = map->subLvl;   // OBJ on both screens: under the BG pixels that beat it
      if (mainPre && both && !mlvl) mainPre = NULL;
      g_objSubOn = mainPre && mcov && map->covW == map->W && map->covH == map->H;
      g_frameWin.objOff = 0;
      if (fm->fieldNmi && !fm->battlePhase) {
        // (per line: TM / TS from channel 4 of the set the picture draws, CGADSUB from channel 6, read as the PPU's HDMA reads
        //  them while the picture is drawn -- as the next pass leaves them, CtVmHdmaAheadBank; an empty table or a channel
        //  off: the one value channel 4's $1520 / fieldShippedMath give the whole picture)
        const uint8_t* ow = CtSceneMem7E(fm->f.vm); uint8_t ofx[3];
        const uint8_t* a7f = CtVmHdmaAheadBank(ow);
        static HdmaHeld o4[CAMH], o6[CAMH];
        const int sb = (ow[FR_HDMA_BUILD_FLAGS] & 0x0F) != 0;                    // (the set: fieldHdmaTmRows / fieldShippedMath's test)
        const int on4 = (ow[FR_HDMAEN_SHADOW] & 0x10) != 0, on6 = (ow[FR_HDMAEN_SHADOW] & 0x40) != 0;
        if (on4) fieldHdmaWalk(a7f, sb ? 0x1394 : 0x10DC, 4, o4, CAMH);
        if (on6) fieldHdmaWalk(a7f, sb ? 0x1442 : 0x118A, 2, o6, CAMH);
        const uint8_t tm0 = (uint8_t)CtVmHdmaAhead(ow, 0x1520), ts0 = (uint8_t)CtVmHdmaAhead(ow, 0x1521);
        const uint8_t cg0 = fieldShippedMath(ow, ofx);
        for (int y = 0; y < CAMH; y++) {
          const int u4 = on4 && o4[0].live, u6 = on6 && o6[0].live;
          const uint8_t tm = u4 ? o4[y].b[0] : tm0, ts = u4 ? o4[y].b[1] : ts0, cg = u6 ? o6[y].b[0] : cg0;
          g_frameWin.objOffRow[y] = (uint8_t)(!(tm & 0x10) && !((ts & 0x10) && (ow[FR_CGWSEL_SHADOW] & 0x02) && (cg & 0x27)));
          g_frameWin.objOff |= g_frameWin.objOffRow[y];
        }
        // (The bottom lines drawn, a mod: a text box's lines are the ones channel 4 takes OBJ off, and a lowered box
        //  (fillBoxBegin) stands fillBoxDyOf lines lower than those. The rows move down with it; the lines it uncovers
        //  take the line above the box's, the picture's -- as fieldCh5Rows does for the window.)
        const int boxDy = g_fillBoxOn ? fillBoxDyOf(fm->tbTop, TB_H) : 0;
        if (boxDy > 0 && fm->tbTop > 0 && fm->tbTop + boxDy < CAMH) {
          memmove(g_frameWin.objOffRow + fm->tbTop + boxDy, g_frameWin.objOffRow + fm->tbTop, (size_t)(CAMH - fm->tbTop - boxDy));
          memset(g_frameWin.objOffRow + fm->tbTop, g_frameWin.objOffRow[fm->tbTop - 1], (size_t)boxDy);
        }
        // (...and in "the display's" taller picture, a mod (R5), the box leaves the view for its own place: every line of
        //  its band takes the picture's line next to it.)
        if (g_tallBoxOn && (fm->tbActive || fm->tbClose) && fm->tbTop >= 0 && fm->tbTop + TB_H <= CAMH) {
          const int nb = fm->tbTop > 0 ? fm->tbTop - 1 : fm->tbTop + TB_H < CAMH ? fm->tbTop + TB_H : -1;
          if (nb >= 0) memset(g_frameWin.objOffRow + fm->tbTop, g_frameWin.objOffRow[nb], (size_t)TB_H);
        }
        // (The widescreen, a mod: channel 4 has whole lines and the box only the middle's 256 columns. Where the line next
        //  to the box's has sprites, the box's lines lose them in those columns alone: what stands beside it stays.)
        else if (g_fw > CAMW && (fm->tbActive || fm->tbClose) && fm->tbTop >= 0) {
          const int end = fm->tbTop + boxDy + TB_H < CAMH ? fm->tbTop + boxDy + TB_H : CAMH;
          const int nb = fm->tbTop > 0 ? fm->tbTop - 1 : end;
          if (nb < CAMH && !g_frameWin.objOffRow[nb])
            for (int y = fm->tbTop; y < end; y++) if (g_frameWin.objOffRow[y]) g_frameWin.objOffRow[y] = CT_OBJ_OFF_BOX;
        }
      }
      g_objSubBoth = (uint8_t)(g_objSubOn && both);
      g_objSubMixed = 0;
      if (g_objSubOn) {
        g_objSubSub = (uint8_t)so; g_objSubHalf = (uint8_t)hf;
        memset(g_objSubMask, 0, (size_t)g_fw * CAMH);
        memset(g_objSubTop, 0, (size_t)g_fw * CAMH);
        memset(g_objSubDone, 0, (size_t)g_fw * CAMH);
        for (int y = 0; y < map->ch; y++)
          for (int x = 0; x < map->cw; x++) {
            size_t bi = ctFrameMapAt(map, x, y), i = (size_t)y * g_fw + x;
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
    for (int y = 0; y < map->ch && !g_picUnseen; y++)                    // the map, behind everything that follows: each pixel its layer
      for (int x = 0; x < map->cw; x++)                  // (at the camera alone: the fight's line records not taken)
        fm->mot->own[y * g_fw + x] = (uint8_t)CtMotMapOwner(map->motCov ? map->motCov[ctFrameMapWrap(map, map->camX + x, map->camY + y)] : 1, 0);
    // The caption plane (fieldVramSink, fieldBg3PlaneRow): BG3 from the VRAM image while its tilemap is the WRAM the NMI
    // uploaded, at the scroll the bake samples BG3 at (HOFS = camx + o3x). The field runs mode 1 with BG3's priority bit
    // ($2105 = 09): priority-0 cells are drawn here, priority-1 cells after the sprites below. field_caption_plane.md.
    g_frameCaption = (CtFrameCaption){ 0 };
    fieldBg3PlaneFrame(fm);   // the BG3 caption plane (field_caption_plane.md).

    // The iris window (fieldBgWindowRows): where window 1 takes BG1/BG2 off the screen the pixel is the scene composed
    // without them: the location's own BG3 (at its own scroll, C0/9252/928E) and the backdrop (disasm/notes/field_iris_window.md).
    fieldBgWindowRows(fm->f.vm ? CtWramSys(fieldWram()) : NULL);
    if (g_frameWin.bgOn && !fm->battlePhase) fillWinRowsHold(g_frameWin.bgL, g_frameWin.bgR, fm->fillHold);   // (the mod's held origin: the rows move with the map)
    fieldHdmaTmRows((fm->f.vm && !fm->battlePhase) ? CtWramSys(fieldWram()) : NULL);   // the box text's BG3 lines (drawTbSlots)
    g_bgWinLayOn = 0;
    // ...and window 1 on BG3 (fieldBg3WindowRows): the masked pixels are the map without BG3, for the sprites'
    // passes as the partial iris's (bgWinPart), and their layer for the colour math.
    fieldBg3WindowRows((fm->f.vm && !fm->battlePhase) ? CtWramSys(fieldWram()) : NULL, fm->cw, fm->ch, fm->fillHold);
    fieldWindowMapFill(&g_frameWin, fm, map);
    fieldBgWindowFrame(fm, &g_frameWin, map);   // the BG1/BG2 window's picture.
    fieldBg3WindowFrame(fm, &g_frameWin, map);   // the BG3 window's picture.
    // The colour window (fieldColWindowRows): its math needs each pixel's main layer, so while it is up the sprites stamp
    // their OBJ palette (plot's g_bObjPalMask) and the foreground pass below unstamps what it paints back.
    fieldColWindowRows(fm->f.vm ? CtWramSys(fieldWram()) : NULL);
    if (g_frameWin.colOn && !fm->battlePhase) fillWinRowsHold(g_frameWin.colL, g_frameWin.colR, fm->fillHold);
    if (fm->battlePhase) g_frameWin.colObjMath = 0;                 // (a fight's sprites are the battle compositor's)
    fm->colKeepMask = g_bObjPalMask;
    if (fieldColPassOn(&g_frameWin)) { memset(colObjPal, 0xFF, sizeof colObjPal); g_bObjPalMask = colObjPal; }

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
    // Battle compose: the module wipes the field object arrays at boot (C1:CE04; battle_stance.md addendum (1)), so the
    // field sprite draw and the occluder stencil pass are skipped and the stance is drawn instead -- in battlePhase and on
    // the headless --battletest CT_BATTLESHOT frame. The defeat sequence C0/02A0 draws nothing of the field's either: the
    // OAM is the battle's last, less the four entries C0/18C1's C0/B262 hides, over the field C0/0905 restored.
    fm->defeatHold = fm->gameOver && !fm->battlePhase && fm->f.vm;
    fm->battleCompose = fm->battlePhase || (fm->battleTest && fm->btBattleFrame && fm->btBattleFrame == fm->frameNo) || fm->defeatHold;
    // primary key = OAM priority group (gC sprites draw over the default layer, e.g. the save
    // sparkle over the NPC on it); secondary = the draw list's walk (above), else Y. insertion sort, stable for ties.
    for (int i = 1; i < fm->n; i++) { int ki = fm->order[i], ky = fm->oy[i], kl = fm->lay[i], ks = fm->sten[i], j = i - 1;
      for (; j >= 0 && (fm->lay[j] > kl || (fm->lay[j] == kl && fm->oy[j] > ky)); j--) { fm->order[j + 1] = fm->order[j]; fm->oy[j + 1] = fm->oy[j]; fm->lay[j + 1] = fm->lay[j]; fm->sten[j + 1] = fm->sten[j]; }
      fm->order[j + 1] = ki; fm->oy[j + 1] = ky; fm->lay[j + 1] = kl; fm->sten[j + 1] = ks; }
    // the iris window (fieldBgWindowRows) -- a priority-0/1 sprite shows only where it takes BG1/BG2 away.
    fm->winOn = g_frameWin.bgOn;
    // The widescreen's own objects (a mod). The ROM latches an object ($0F00, C0/A88D) only inside the camera's window
    // plus two tiles each side. A live one ($1100 bit 7 clear, $1A81 shown: A88D's two gates) standing only in the extra
    // columns is drawn here, behind the ROM's own, in the colours it had there or its sheet's, animated by animTickActor on a play state
    // of its own. Picture only: nothing is written. Gated on the wide picture, not on the view's place in it.
    // An object the sides drew last frame stays theirs past the latch while the ROM's list does not draw it yet and its foot
    // is still outside the view: the latch writes $0F01,X = FF (C0/A902) and clears $1B00,X, so a latched object has no
    // frame until the anim drain commits one -- a frame later (Zombor's torso at 087), or many when the drain's deadline
    // defers it (his legs, 14 frames). Off the 256 view that gap is unseen; in the sides it blinked.
    fieldWideLatchFrame(fm);   // the widescreen's off-view anim latch (C0/A902).
    fieldLeadAnimFrame(fm);   // the lead's animation, once the list says whether he is drawn (the sides' copy above has read the
                              //   script's mode, which this resets on the frame control unlocks).
    // CT_WIDEPOP=1 (probe, the widescreen's census): an object the wide picture shows in its sides only (no part of it in
    // the 256 view) that appears there, vanishes there or jumps (more than 16 px in a frame) while the screen is at full
    // brightness two frames running in one location. One line each: `widepop: f<N> loc=<L> obj<o> appear|vanish|jump
    // L|R at (x,y) from (x,y) spr=<s> ip=<$1180> | ...` (its screen place, the view's, who draws it, $0F00 / $1A81 /
    // $1100); `2` adds a `side-only` line per such object every 60 frames. Picture only.
    { static int wp = -1, pv[64], pax[64], pay[64], pso[64], pLoc = -1, pFr = -100, pBr = 0;
      if (wp < 0) wp = getenv("CT_WIDEPOP") ? atoi(getenv("CT_WIDEPOP")) : 0;
      if (wp && fm->f.vm && fm->wideW > CAMW) {
        const uint8_t* w7 = CtSceneMem7E(fm->f.vm);
        int loc = w7[MR_FIELD_LOCATION] | (w7[MR_FIELD_LOCATION + 1] << 8), vb = CtSceneBright(fm->f.vm), br = vb < fm->fadeBri ? vb : fm->fadeBri;
        int live = !fm->battleCompose && br >= 15 && pBr >= 15 && loc == pLoc && fm->frameNo == pFr + 1, romDrawn[64] = {0};
        for (int o = 0; o < 64; o++) romDrawn[o] = CtFieldDrawn(o);
        for (int o = 0; o < fm->nact && o < 64; o++) {
          int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, o, &pl, &sp, &ax, &ay, &fa);
          const WideScenePic* own = romDrawn[o] ? NULL : fieldWideScenePic(o);
          if (own) { ax = own->x; ay = own->y; }   // (where its picture stands: field_wide_scenes.c)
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
                   romDrawn[o], fm->sideShown[o], w7[0x0F00 + o * 2], w7[0x1A81 + o * 2], w7[FV_OBJ_STATE + o * 2]);
          }
          if (wp == 2 && so && fm->frameNo % 60 == 0) printf("widepop: f%d loc=%03X obj%d side-only %c at (%d,%d) live=%d\n", fm->frameNo, loc, o, side, ax, ay, live);
          pv[o] = v; pso[o] = so; pax[o] = ax; pay[o] = ay;
        }
        pLoc = loc; pFr = fm->frameNo; pBr = br;
      } }
    CtStencilSrc oStenSrc = ctFrameMapStencil(map);
    if (map->cov && map->covW == map->W && map->covH == map->H && map->mainLvl)   // (the bake's own size: the level map is the base's)
      oStenSrc.lvl = (g_objSubOn && !g_objSubBoth) ? map->subLvl : map->mainLvl;
    const int oamOn = fm->f.vm && !fm->battleCompose && CtSceneFrameLegsOn(), viewX = fm->wideW > CAMW ? fm->wideX : 0;
    fm->objsHeld = fm->modObjsHeld = 0;
    if (oamOn) fieldNmiObjs(fm);
    fieldWideObjsPlace(fm);
    fieldTallObjsFill(fm, map, fm->wideW);                   // (the extra lines' objects, a mod)
    // The field's sprites, from the OAM mirror over the map (a location with no script, or a run with no ROM image, has no
    // OAM built: the map alone).
    const CtFrameObjs* const fo = &g_fieldObjs;              // (the frame's sprite part: all the pass reads)
    if (oamOn && hd) fieldHdFrame(fm, map, hd, fo, viewX);
    fieldWideObjsDraw(fm, map, &g_frameWin, &oStenSrc, hd, 0);
    if (oamOn) {
      fieldSpriteOwners(fm);
      fieldObjIdCheck(fo, &fm->assets, fm->frameNo, fm->scene);
      CtObjCensus cen = { CtSceneActorCount(fm->f.vm) > 1 ? fm->pObj : -1 };
      fieldOamDraw(fo, fm->fb, fm->front, viewX, fm->fillHold - 1, fm->winOn, &oStenSrc, fm->mot, &g_frameWin, &cen, hd);
      fieldWideObjsDraw(fm, map, &g_frameWin, &oStenSrc, hd, 1);
      fm->occlCut = cen.cut; fm->occlWin = cen.win; fm->occlDrawn = cen.drawn;
      if (dbg.actDbg && cen.lead >= 0) fieldLeadPrioTrace(fm, CtSceneActorPrio(fm->f.vm, fm->pObj), cen.leadLow, cen.leadShown > 0);
    }

    // foreground: BG1/BG2 priority-1 tiles draw over the sprites (the player walks behind
    // counters, doorway arches, treetops...) -- re-draw those pixels from the base.
    // Except inside the open Telepod iris disc: the iris window clips BG1/BG2 there (W12SEL=0x22),
    // so the portal (its swirl OBJ + the BG3 contour) draws OVER the pod machine's foreground tiles.
    if (dbg.actDbg && g_frameWin.bgOn && (fm->frameNo < 3 || fm->frameNo % 30 == 0)) {   // CT_ACTDBG: the iris window the host clips with
      int t = -1, b = -1, wl = 256, wr = -1;
      for (int y = 0; y < fm->ch; y++) if (g_frameWin.bgL[y] <= g_frameWin.bgR[y]) { if (t < 0) t = y; b = y;
        if (g_frameWin.bgR[y] - g_frameWin.bgL[y] > wr - wl) { wl = g_frameWin.bgL[y]; wr = g_frameWin.bgR[y]; } }
      fprintf(stderr, "[iris f%d] window rows %d..%d widest %d..%d $0139=%02X $013C=%02X occl cut=%d win=%d drawn=%d\n",
              fm->frameNo, t, b, wl, wr, CtSceneMem7E(fm->f.vm)[0x0139], CtSceneMem7E(fm->f.vm)[0x013C], fm->occlCut, fm->occlWin, fm->occlDrawn);
    }
    fieldOverSprites(fm, map, NULL);
    g_bObjPalMask = fm->colKeepMask;
    // The widescreen's sides end at the room's scroll mask when the map holds more than the room (fieldWideMask).
    if (fm->wideW > CAMW) {
      fieldWideSides(fm, map, NULL);   // the widescreen's sides (a mod) (moved out of main() unchanged, D8)
    }
    if (!fm->battleCompose || fm->defeatHold) fieldMapHdFrame(fm, map, &g_frameWin);   // (its map in an art pack's scenery, a mod)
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
      if (fm->mot->valid && !g_bg3RowOn && !g_objSubMixed && !g_frameWin.colFixMap && !CtFieldSceneRingCells(fm->f.sd, NULL) &&
          hostBetween(fm->pr) &&
          map->layers) {
        motLayers[g_motIdx] = *map->layers;            // (its own copy: the host's fields below, and the last frame's kept)
        fm->mot->native = &motLayers[g_motIdx]; fm->mot->glow = !fm->battlePhase && fm->wideW > CAMW && fieldWideGlowBand(&fm->f);
        motLayers[g_motIdx].beyond = fm->wideW > CAMW ? map->edge.bgL | (map->edge.bgR << 8) : 0;
        fieldPastVoid(&map->edge, motLayers[g_motIdx].past);
        motLayers[g_motIdx].cut = fm->wideW > CAMW ? map->edge.cut : 0;
        motLayers[g_motIdx].cutL = map->edge.cutL; motLayers[g_motIdx].cutR = map->edge.cutR;
        motLayers[g_motIdx].still = fm->wideW > CAMW ? g_wideStill : 0; motLayers[g_motIdx].viewX = fm->wideX;
        if (g_frameCaption.on || g_frameWin.bgOn || g_frameWin.bg3On || g_frameWin.colOn || g_frameWin.colObjMath) {   // ...and what is composed over them: the iris, BG3's window, the colour window, the sprites' colour math, the captions
          CtFieldNativeFx* fx = &motFx[g_motIdx];
          fx->viewX = fm->wideX; fx->irisOn = g_frameWin.bgOn; fx->irisOff = g_frameWin.bgMask; fx->colOn = g_frameWin.colOn; fx->colObjSub = g_frameWin.colObjSub; fx->capOn = g_frameCaption.on;
          fx->bg3M = g_frameWin.bg3On ? g_bg3WinM : NULL;
          if (g_frameWin.bgOn) for (int y = 0; y < 224; y++) { fx->irisL[y] = g_frameWin.bgL[y]; fx->irisR[y] = g_frameWin.bgR[y]; }
          fx->circOn = g_frameWin.circle.on; fx->circX = g_frameWin.circle.cx; fx->circY = g_frameWin.circle.cy; fx->circR = g_frameWin.circle.r;
          fx->circBox = g_frameWin.win1.boxTop << 8 | g_frameWin.win1.boxLines;
          if (g_frameWin.colOn) for (int y = 0; y < 224; y++) { fx->colL[y] = g_frameWin.colL[y]; fx->colR[y] = g_frameWin.colR[y]; }
          fx->colMath = g_frameWin.colMath; fx->colHalf = g_frameWin.colHalf; memcpy(fx->colFix, g_frameWin.colFix, 3);
          fx->objMath = g_frameWin.colObjMath; fx->objPrevent = g_frameWin.colPrevent;
          fx->objSub = g_frameWin.colAddSub; fx->objSelf = g_frameWin.colAddSub && g_frameWin.colObjOnSub;
          if (g_frameCaption.on) fieldCaptionPlaneImage(&g_frameCaption, &g_framePalette, fx);
          fm->mot->nativeFx = fx;
        } } }
    if (fm->mot->valid) memcpy(g_motPic, fm->wideW > CAMW ? g_wfb : fm->fb, (size_t)fm->wideW * CAMH * 3);
    g_frameScreen = (CtFrameScreen){ .level = 15, .levelOver = 15, .over = 0, .blankFrom = CAMH, .motLevel = 15 };   // (the frame's screen part, filled below)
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
    fieldTextBoxDraw(fm);   // the text box.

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
    fieldWipeFill(&g_frameWin, CtWramSys(fieldWram()), &g_framePalette);
    fieldWipeDraw(&g_frameWin, fm->fb);
    // Final brightness = min of the VM brightness (op 0xF0 / the destination scene's own startup fade)
    // and the transition fade (fadeBri). Min, not multiply, so the two never compound: when a door fades
    // out the old scene is at vmBright 15 so min = fadeBri; when fading in, the destination runs its own
    // startup fade (vmBright 0->15), which min tracks 1:1. SNES INIDISP model (0..15).
    {
      int vmb = fm->f.vm ? CtSceneBright(fm->f.vm) : 15;
      int br = vmb < fm->fadeBri ? vmb : fm->fadeBri;
      if (fm->fieldResume) br = fm->menuT > 15 ? 15 : fm->menuT;                          // C0/2824's $0119, this frame's own
      if (fm->fieldEntry) br = 15 - fm->menuT < 0 ? 0 : 15 - fm->menuT;                   // C0/1949 / C0/0CD4's, as the menu block's
      // Ops DF / E1 (C0/3B71) and FF 96 (C0/4181) spin to the vblank that ends the frame of their visit and blank the
      // screen in it: 3B76 / 4186 `JSR C0/0B4E`, `LDA #80 / STA $2100`. A picture still lit is gone with that frame.
      if (fm->f.vm && (CtSceneReboot(fm->f.vm) || CtSceneColdReset(fm->f.vm))) br = 0;
      g_frameScreen.level = br; g_frameScreen.motLevel = br;   // (the frame's screen part: the level as drawn)
      if (fm->defeatHold) { g_frameScreen.over = 1; g_frameScreen.levelOver = br; }   // (the defeat wait's sprites come after: applied below, on all)
      const CtFrameScreen* scr = &g_frameScreen;
      if (scr->over == 1) {}
      else if (scr->level <= 0) memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
      else if (scr->level < 15)
        for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->fb[i] * scr->level / 15);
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
      fieldBattleCompose(fm, &g_frameWin, &fm->f, map, fm->fb);   // the fight's picture (moved out of main() unchanged, D8)
    }
    if (fm->endFeetSwap) memcpy(CtSceneMem7E(fm->f.vm) + 0x1D0C, endFeetField, sizeof endFeetField);

    // ---- Battle HUD strip overlay (interactive): drawn over the composed (frozen) field from the frame the strip's
    // iris arms (battle_hud_band_anim.md); CtBattleHudRender clips to the band $CA1E/$CA1F describe, which irises about
    // its centre. Phase 1 (command) is state-driven below; CT_BATTLEHUD_PHASE overrides. Never drawn outside battlePhase.
    fieldBattleHudFrame(fm);   // the battle HUD's strip and band.
    if (fm->battlePhase) CtBattlePictureTables(&fm->liveHost, 0);   // (the page as the tick left it again)
    // ...and the defeat wait's fade (C0/02B5 `DEC $19`) dims the whole picture, the fight's last sprites with the field.
    if (g_frameScreen.over == 1) { const CtFrameScreen* scr = &g_frameScreen;
      if (scr->levelOver <= 0) memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
      else if (scr->levelOver < 15) for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->fb[i] * scr->levelOver / 15);
    }
    // The battle's screen brightness: $2100 as its NMI wrote it this frame (battleInidisp, latched at the tick),
    // over everything the battle composes: the PPU scales the whole output (ppu.c: channel * brightness / 15; bit 7
    // blanks). $BB00 sits at $0F for a whole fight (CD:0D27 at entry, nothing else writes it on the attract's demo
    // battle); CF/E6F4's reset countdown is what walks it down.
    if (fm->battlePhase) {
      int br = (fm->battleInidisp & 0x80) ? 0 : (fm->battleInidisp & 0x0F);
      g_frameScreen.over = 2; g_frameScreen.levelOver = br;   // (the frame's screen part: the fight's level over all)
      if (fm->mot->valid) g_frameScreen.motLevel = br;         // (the frames between dim what they redraw the same way)
      br = g_frameScreen.levelOver;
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
      if (!(ib && (ib[FR_IRQ_SERVICE_OFF] & 0x80))) { memset(fm->fb + (size_t)211 * CAMW * 3, 0, (size_t)13 * CAMW * 3); g_frameScreen.blankFrom = 211;
        for (int y = 211; y < CAMH; y++) CtMotFixRow(fm->mot, y); }
    }
    if (fm->haltColour)                                         // C0/2E1E: no layer on, `$2100` = 0F, `$4200` = 81 (no V-IRQ: 224 lines)
      for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) {
        const int v = fm->haltColour >> (i % 3 * 5) & 31; fm->fb[i] = (uint8_t)(v << 3 | v >> 2); }
    if (fm->gwN) {
      // The gate warp, native (the warp machine above opened it): one frame of its program -- vblank to vblank, as the
      // cartridge's under the rule -- then its picture. The frame it reaches `JML $C0:0000` inside the vblank draws nothing:
      // the screen keeps the last picture (g_gwPic). The SPC runs its frame with the field's (CtAudioFrame: it is not a
      // translated stage's bus).
      if (fm->gwNState == 0) {
        stageWideBegin(0, 0, NULL);                    // (the widescreen's sides and the taller picture's lines: a mod)
        g_seqPicTunnel = CtGwarpTunnel(fm->gwN);       // (the tunnel past the edge, and its disc in a frame between: mods)
        fm->gwNState = CtGwarpFrame(fm->gwN, g_gwWram, &g_stagePic, g_gwPic);
        stageWideEnd(); g_seqPicTunnel = NULL;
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
        fieldWideAssemble(g_wide, g_wfb, fm->fb, fm->wideW, fm->wideX, fm->wideXc, &g_frameScreen, fm->mot, &g_frameWin);
        shown = g_wide; shownW = fm->wideW;
      } else if (g_seqWideW > CAMW && (fm->gwN || (fm->seqId >= 0 && fm->seqOpen > 0 && (fm->raceOn || fm->endOn)))) {   // a stage, wide: its side columns
        const int sx0 = (g_seqWideW - CAMW) / 2;
        for (int y = 0; y < CAMH; y++) {
          memcpy(g_wide + (size_t)y * g_seqWideW * 3, g_seqWide + (size_t)y * g_seqWideW * 3, (size_t)g_seqWideW * 3);
          memcpy(g_wide + ((size_t)y * g_seqWideW + sx0) * 3, fm->fb + (size_t)y * CAMW * 3, (size_t)CAMW * 3);
        }
        shown = g_wide; shownW = g_seqWideW;
      } else if (g_bwW > CAMW && fm->battlePhase && !fm->gwN && !(fm->seqId >= 0 && fm->seqOpen != 0)) {   // the widescreen battle: the
        const int bbr = g_frameScreen.levelOver;                                                         //   arena's sides round the view
        for (int y = 0; y < CAMH; y++) {
          memcpy(g_wide + (size_t)y * g_bwW * 3, g_bwFb + (size_t)y * g_bwW * 3, (size_t)g_bwW * 3);
          if (bbr < 15 && g_frameScreen.over != 2)       // (the defeat's level, as the view takes it: a fight's own $2100 is in g_bwFb
            for (int i = 0; i < g_bwW * 3; i++) {        //  already, and twice left the sides at a quarter in the Start pause)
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
        if (g_frameScreen.blankFrom < CAMH) memset(g_wide + (size_t)g_frameScreen.blankFrom * g_bwW * 3, 0, (size_t)(CAMH - g_frameScreen.blankFrom) * g_bwW * 3);   // (the IRQ's blank lines)
        if (fm->mot->valid && fm->mot->w == CAMW && g_bwW <= CT_MOT_W)   // ...and its owners, as wide: the sides are the arena
          battleMotWiden(fm->mot, g_bwPre, g_bwW, g_bwX, g_bwX != g_bwXc ? g_bwBand : NULL);
      }
      fieldTallBoxPlace(fm, (uint8_t*)shown, shownW, 0);   // (a box taken out of the view: its place, R5 -- before the settle)
      if (fm->mot->valid && fm->battlePhase)         // (a fight's boxes stand on the screen, a pixel of the colour under it too)
        for (int y = 0; y < CAMH; y++)
          if (g_bBoxRow[y]) {
            const size_t at = (size_t)y * shownW + (shownW > CAMW ? g_bwXc : 0);
            memset(fm->mot->own + at, CT_MOT_FIXED, CAMW); memset(fm->mot->world + at, 0, CAMW);
          }
      if (fm->mot->valid) CtMotSettle(fm->mot, g_motPic, shown, g_frameScreen.motLevel);
      if (g_frameScreen.motLevel != 15) fm->mot->arena.row = NULL;   // (a fight fading: its arena as composed)
      if (fieldTallPresented(fm) && shownW == hostWideW()) {   // (the field's own picture: its extra lines, a mod -- R2; a fight's, R6)
        g_tallNext = fieldTallRows(fm, &g_frameMap, &g_frameWin, shown, shownW);
      } else if (g_seqTallW && g_seqTallW == shownW && (fm->gwN || (fm->seqId >= 0 && fm->seqOpen > 0 && (fm->raceOn || fm->endOn))))
        g_tallNext = fieldTallStageRows(shown, shownW);    // (a stage's: its layers past the screen's top and bottom, R6)
      g_hostPaused = fm->battlePhase ? CtBattlePaused(&fm->liveHost) : fm->menuPhase == MENU_PHASE_PAUSE;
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
      fieldCharsKnown(1);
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
      fieldSelftestEnd(fm, &g_frameWin);   // the self-test's end (moved out of main() unchanged, D8)
    }
  }
  free(fm->fb); free(fm->sidx); free(fm->front); free(fm->btWram); free(fm->menuFb);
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
