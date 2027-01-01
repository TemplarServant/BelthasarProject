// host_pace.c -- the host's clock: one engine frame each 1/60 s for the picture and the sound, and the screen's refresh as that clock (a mod).
#include "rom_tables.h"
#include "romview.h"
#include "SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <math.h>
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "battle.h"
#include "settings.h"
#include "overlay.h"
#include "touchpad.h"
#include "launcher.h"
#include "present.h"
#include "motion.h"
#include "fieldnative.h"
#include "widext.h"
#include "tables/ow_gullmap.h"
#include "menu.h"
#include "field_cost.h"
#include "title_intro.h"
#include "title_pic.h"
#include "audio.h"
#include "seq_gwarp.h"
#include "seq_pic.h"
#include "obj_limits.h"
#include "seq_entry7.h"
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "world_pic.h"
#include "field_canvas.h"
#include "battle_draw.h"
#include "scene_art.h"
#include "tables/ct_charbase.h"
#include "player.h"
#include "move.h"
#include "draw_list.h"
#include "tables/ct_ng_pan.h"
#include "world.h"
#include "tables/ow_era_placard.h"
#include "artmap.h"
#include "artpack.h"
#include "field_modes.h"
#include "field_window.h"
#include "field_hd.h"
#include "menu_sfx.h"
#include "plain_post.h"
#include "door_chest.h"
#include "timing_rule.h"
#include "field_caption.h"
#include "field_collide.h"
#include "field_wide.h"
#include "field_wide_rooms.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "field_load.h"
#include "field_battle.h"
#include "field_pad.h"
#include "menu_tilebuf.h"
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
#include "field_frameloop.h"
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
#include "field_fill.h"
#include "field_fight.h"
#include "field_snapshot.h"
#include "map_layers.h"
#include "tile_ids_check.h"
#include "crash_report.h"
#include "ct_need.h"
#include "exits.h"
#include "treasure.h"
#include "bank7f_ram.h"
#include "frame_phases.h"
#include "host_screen.h"

// ---- Host clock: one clock for the picture and the sound ----
// A host mechanism, shaped like the vendored LakeSnes loop: frame k is due at T0 + k/60 s and the SPC runs one frame
// (17088 APU cycles) per engine frame. Behind -> no sleep and no present until caught up; a stall over HOST_STALL_MS is
// dropped for both at once. disasm/notes/audio_output_pacing.md.
#define HOST_STALL_MS 250.0             // behind by more than this = a stall: drop it instead of fast-forwarding
double g_hostT0 = -1.0;          // ms (performance counter), the anchor frame k is counted from
long   g_hostFrames = 0;         // engine frames paced since the anchor
// The pacing starts again from the next frame: a pause is not a stall to catch up on (Android's return to the
// foreground, src/app/field_nmi.c).
void CtHostPaceReanchor(void) { g_hostT0 = -1.0; g_hostFrames = 0; }
int    g_hostSkipPresent = 0;    // a whole frame behind: this pass's present is skipped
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
int g_dispSyncOn = 0;            // the mod holds the clock this frame
static double g_dispSyncPeriod = HOST_FRAME_MS;   // ...and the screen's refresh period as the presents measure it (ms)
long g_paceQueueB = 0; static double g_paceRatio = 1.0;   // (the log's: the sound queue, the ratio)
static double hostFakeVsyncHz(void) {
  static double hz = -1.0;
  if (hz < 0) { const char* e = getenv("CT_FAKE_VSYNC_HZ"); hz = e ? atof(e) : 0.0; if (hz < 1.0) hz = 0.0; }
  return hz;
}
static double g_paceEndMs = -1.0, g_swapWorkMs = 0.0, g_swapOwnMs = 0.0;   // (the log's: a pass's work before its present,
void hostSwap(CtPresenter* pr) {                                    //  and the present call's own time)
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
