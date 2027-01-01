# The screen's refresh as the clock (a mod) -- issue #69

⚠ **A host mechanism, not a ROM one, and a mod**: opt-in (`[video] display_sync=1`, F1 > Video > "Follow the screen's
refresh (60 Hz)"), off by default and in every headless run. Nothing here is derived from the cartridge.

## 1. The report and the inference

Issue #69: at 60 fps the scroll judders and hitches, on the Steam release, on SNES emulators and on Belthasar, with any
combination of VSync and frames between; frame generation to 120 fps hides it. The inference made in the issue's answer:
the host paces the game with its own 60 Hz clock (`hostPace`, frame k due at T0 + k/60 s, audio_output_pacing.md sec. 6)
and not with the screen's refresh, so a screen a little off 60 Hz must repeat or drop a frame now and then.

That was an inference. What follows is what was measured, and what was not.

## 2. Measured: the own clock against a screen a little off 60 Hz

No real display exists in the session that measured this (a cloud container). Two stand-ins, both a MODEL of a VSync'd
screen -- a present returns at the screen's next refresh:

- `CT_FAKE_VSYNC_HZ=<hz>`: in a real-time run (Xvfb), the present spins until the next refresh of a screen of that rate.
- `CT_PACE_SIM=<hz>[,lock]`: the same on a virtual time line, with no real waiting (the regression check's).

`CT_PACE_LOG=<path>` writes a line per paced frame and `tools/pace_judder.py` puts the presents on the screen's timeline:
a present that took a second refresh is a REPEAT (the scroll stands for a refresh), a frame never presented is a DROP (the
scroll steps twice).

Real time, a still room (scene 2), 84.7 s graded per run, the mod off:

| Screen | Repeats | Drops | Of them the machine's own stalls | The clock's | The beat predicts |
|---|---|---|---|---|---|
| 59.94 Hz | 0 | 5 | 0 | 5 (one every 16.9 s) | 1 / (60 - 59.94) = one every 16.7 s |
| 60.00 Hz | 1 | 1 | 1 (+ its pay-back) | 0-1 | none |
| 60.06 Hz | 6 | 1 | 3 | 4 | one every 16.7 s |
| 59.50 Hz (54.7 s) | 0 | 28 | not told apart (an earlier build) | 28 (one every 2.0 s) | one every 2.0 s |
| 60.50 Hz (54.8 s) | 27 | 0 | not told apart (an earlier build) | 27 (one every 2.0 s) | one every 2.0 s |

So the mechanism is real and its size is exactly the beat between the two clocks: on a slower screen the host falls a
frame behind and skips a present (`g_hostSkipPresent`), on a faster one the screen shows a frame twice.

**What this does not show.** (1) That the reporter's judder is this. A 59.94 Hz panel gives one event every 16.7 s --
visible while the camera scrolls, but not "constant". A panel at 90 Hz showing 60 frames a second (a Steam Deck OLED
without its refresh set to 60) judders on every frame, a 2-1-2-1 cadence no 60 Hz clock removes: there the frames between
are the answer, not this mod. Only a log from the reporter's machine (`CT_PACE_LOG`, read with `tools/pace_judder.py`)
tells which. (2) Anything about a compositor's or a driver's own queue: the model's present returns at the refresh.

(The container's own noise, for the record: a first series whose stand-in SLEPT to the refresh showed 20-39 events a run
at every rate. They were sleeps that woke 9-14 ms late, i.e. refreshes the model never had. The stand-in spins.)

## 3. The mod

`hostDisplaySync` (src/app/field.c), called by `hostPaceDo`:

- **Wanted** when the option is on, VSync is on and the screen's rate as SDL names it is 59-61 Hz.
- **Taking the clock.** `hostSwap` notes when each present comes back. After 45 presents in a row a refresh apart
  inside 59.25-60.75 Hz the refresh is the clock: the pace no longer sleeps to its own deadline (the swap's wait is the
  frame's), and the own clock is moved to follow (`g_hostT0`), so leaving is seamless.
- **A missed refresh** (the pass's work ran over one) is judged on the screen's timeline (`due`, a refresh after the last
  present and pulled a tenth toward each that comes back near it; more than three quarters of a refresh late = missed) and
  paid back by a pass without a present, as the own clock pays a late frame. Six owed drops the debt.
- **Handing it back.** Presents under 16.46 ms apart three times in a row mean the swap is not waiting (VSync refused, a
  hidden window): the own clock again -- for 5 s the first time, for the run's rest the second. A pass that presented
  nothing of its own accord is timed by the own clock.
- **The sound.** A frame's 800 samples are made once a refresh, so a 59.94 Hz screen makes 47952 a second for a device
  that plays 48000. `hostSyncSound` resamples each block (linear, the phase carried) by the measured refresh period over
  16.667 ms, and by up to 0.3% more toward a queue of four frames. The pitch moves with the screen: 0.1% at 59.94 Hz,
  1.25% at the range's edge.

The game then runs at the screen's rate, not at 60.000: its logic, its sound and its play clock a fraction of a percent
slower or faster. That is why it is a mod.

## 4. Measured: the mod on

Same runs, the mod on (locked from frame 50):

| Screen | Repeats | Drops | Of them the machine's own stalls | The clock's |
|---|---|---|---|---|
| 59.94 Hz | 0 | 0 | 0 | 0 |
| 60.00 Hz | 0 | 0 | 0 | 0 |
| 60.06 Hz | 9 | 9 | 18 (a noisy run: every one a pass over a refresh, and its pay-back) | 0 |

On the virtual time line (`host-pace-follows-the-screens-refresh`, 58 s a run): the own clock 3 drops at 59.94 Hz and 3
repeats at 60.06 Hz; the mod 0 and 0.

## 5. Open

- **Not run on a real display or a real sound device.** The lock's behaviour against a real driver's VSync (a queue of
  frames, a compositor, variable refresh) is unmeasured. SDL's dummy sound device, the only one here, takes its samples at
  its own pace (the queue sat under its target with the level term at its limit), so the sound's level control is
  exercised but its result -- no underrun, no audible pitch wander -- is not graded.
- **The reporter's cause** (sec. 2). Ask for a `CT_PACE_LOG` at the panel's refresh.
- **120 Hz and up**: not handled here (two refreshes a frame would do the same); the frames between cover those screens.
