# BelthasarProject

[![CI](https://github.com/TemplarServant/BelthasarProject/actions/workflows/ci.yml/badge.svg)](https://github.com/TemplarServant/BelthasarProject/actions/workflows/ci.yml)

## BelthasarNX: the Nintendo Switch port (this fork)

<p align="center"><img src="switch/social-preview.png" alt="BelthasarNX for Nintendo Switch" width="640"></p>

This fork adds a **Nintendo Switch homebrew build** of Belthasar on the
[`nx`](https://github.com/TitanNut88/BelthasarNX/tree/nx) branch. Everything below this section is the
original project's README.

- **Download:** `Belthasar.nro` from [the latest release](https://github.com/TitanNut88/BelthasarNX/releases/latest).
  Each version (`v0.1.0`, `v0.2.0`, ...) is built and published automatically when its tag is pushed
  (`.github/workflows/switch.yml`).
- **It contains none of the game.** You make the game's data on a PC from your own Chrono Trigger (USA) cartridge
  dump: on the same version as the release (`git checkout v0.1.0`, say), run `python tools/setup.py --rom <your dump>`. The file you need is
  `build/player/ct_assets.dat`.
- **On the SD card:** put `Belthasar.nro` and `ct_assets.dat` (plus a `ct_sram.srm` save if you have one) in
  `sdmc:/switch/BelthasarNX/`. Start it from the homebrew menu opened by holding **R** while launching a game, not from
  the album.
- **Controls:** the SNES layout on the Switch's own buttons (− Select, + Start). Click the right stick for the options
  overlay.
- **Full guide:** [docs/SWITCH.md](docs/SWITCH.md). Status: experimental, runs on real hardware.

Not affiliated with Square Enix, Nintendo or the upstream project's author.

---

A native C re-implementation of **Chrono Trigger** (SNES, USA, 1995), checked frame by frame against the original
program running in an embedded SNES core.

<p align="center">
  <img src="docs/media/widescreen-battle.gif" alt="A battle in the port with the widescreen mod on: Marle casts a spell on Zombor" width="796">
  <br><sub>The C engine running a battle from the attract demo, graphics mods on (<a href="docs/media/widescreen-battle.mp4">MP4</a>).</sub>
</p>

BelthasarProject is named after Belthasar, the Guru of Reason who designed the Epoch. The name keeps clear of the "Chrono"
trademark.

> **Legal notice.** This repository contains **no part of the game**: no program code, graphics, music, text or
> data from the cartridge. To use it you need your own dump of **Chrono Trigger (USA)**, made from your cartridge
> with a cartridge reader -- how: [docs/ROM.md](docs/ROM.md#dumping-your-cartridge), following the preservation
> community's guide <https://dumping.guide/carts/nintendo/snes>. The engine, the oracle and the setup flow check the
> dump before they use it:
>
> | | |
> |---|---|
> | Size | 4,194,304 bytes (4 MiB), headerless. A 512-byte copier header is accepted and stripped. |
> | SHA-1 | `de5822f4f2f7a55acb8926d4c0eaa63d5d989312` (the No-Intro dump) |
> | CRC32 | `2D206BF7` |
>
> Everything derived from the ROM (the asset container, generated tables, translated stages, test states) is
> produced on your machine from your dump and is never distributed. See [docs/ROM.md](docs/ROM.md).
>
> Chrono Trigger is © Square Enix (originally Square Co., Ltd.). BelthasarProject is not affiliated with or endorsed by
> Square Enix or Nintendo.

## What it is

BelthasarProject is not a byte-matching disassembly and not an emulator. It is a portable C engine that behaves like the
game: the field, the event scripts, battles, menus, the overworld and the sound, all re-implemented routine by
routine from the 65816 code. The method is the one [snesrev/zelda3](https://github.com/snesrev/zelda3) proved:

- The original ROM, run in an embedded SNES core (the **oracle**, built on
  [LakeSnes](https://github.com/elzo-d/LakeSnes)), is the only source of truth.
- Every behaviour is derived from the ROM's disassembly and the oracle's RAM. Nothing is guessed, tuned by eye, or
  special-cased per scene.
- A routine counts as ported when the oracle and the C code agree, and a regression check pins that agreement.

The rules behind this, and the decisions that shaped them, are in [docs/METHODOLOGY.md](docs/METHODOLOGY.md) and
[docs/DECISIONS.md](docs/DECISIONS.md).

## Screenshots

Every picture is the C engine's own output during the attract demo (not the emulator), made by
[`tools/release/make_media.py`](tools/release/make_media.py).

| | |
|---|---|
| ![The title screen](docs/media/title.png) | ![Frog's tech over three enemies in a battle](docs/media/battle-tech.png) |
| The title sequence | A battle tech, vanilla 256x224 |

With the graphics mods on -- the widescreen (16:9), the Steam margins, the scene adjustments and the bottom lines
filled -- the field, the overworld and battles show more of the map at the sides, and the special scenes are drawn
for the wide picture:

| | |
|---|---|
| ![A floating continent over the clouds, widescreen](docs/media/widescreen-zeal.png) | ![A battle on a bridge, widescreen](docs/media/widescreen-battle.png) |
| ![The party in a forest, widescreen](docs/media/widescreen-forest.png) | ![The party before a castle gate, widescreen](docs/media/widescreen-castle.png) |

<p align="center"><img src="docs/media/widescreen-black-omen.png" alt="The Black Omen rising over the planet under the red moon, widescreen with the scene adjustments" width="796">
<br><sub>The Black Omen rising under one red moon: the scene adjustments draw it for the wide picture.</sub></p>

The Steam margins draw the strip the Steam release draws past each room's edge, read by the setup from the player's
own Steam copy: no Steam data is in this repository or a release, only these pictures of it drawn.

The mods are switched on in the F1 overlay. With every option at its default, the game is the vanilla game:

<p align="center"><img src="docs/media/options-overlay.png" alt="The F1 options overlay, Video tab" width="796"></p>

## Status

The game boots like the cartridge does: the title sequence, the attract demo, the load screen, and a new game into
Crono's bedroom. From there the field, battles, menus, shops, the overworld and the music run on the C engine. The
project's owner plays it, reports what looks wrong, and each report is traced back to the ROM before it is fixed.
One route through the game is graded against the cartridge from New Game to "The End" (below); the game is **not
yet verified playable from start to finish** on every route.

| Area | State | Notes |
|---|---|---|
| Field | Works | Event-script VM and scheduler, collision, movers, sprite priority and draw list, camera, textbox, doors and location changes, chests, naming screen, minigames met so far (the fair, the tent of horrors), iris and window wipes, the staff roll's caption plane. The field VM covers 217 opcodes, 99.9% of all script sites. The remaining sites are two ops that reset the stack (the engine runs them as the reboot they are, but no sweep can grade them) and the ROM's own panic stub. |
| Battle | Works | ATB, the menu pass, physical attacks, techs (single, dual, triple), items, status effects, enemy AI from the ROM's condition tables, counters, death dissolve, rewards, level-up, running away. Enemy census: 253 of 255 enemy fights identical to the cartridge under the timing rule. |
| Menus | Works | All six X-menu screens (Item, Equip, Tech, Config, Save, Form), shops, the load screen. Saving writes the 8 KB battery image to `ct_sram.srm`. |
| Overworld | Works | Camera and tilemap streaming, the ambient-object VM (birds, boats), the ferry, party followers, zoned music. |
| Sound | Works | The bank `$C7` driver upload, the song loader, the command channel, and the sound processor's program itself as C (`src/sound/`), sample-exact against the vendored SPC700/DSP it replaced. |
| Title and attract | Works | The title sequence is the overlay's own machine; the attract demo is audited against the cartridge frame by frame. |
| Mods (F1) | Works | Widescreen (with the Steam margins, the scene adjustments and the filled bottom lines), internal resolution, frames between (60+ fps), the overscan scale, following the screen's refresh, free sync, instant sound uploads. Opt-in; with every option at its default the game is the vanilla game. |

### Not done

- **The vendored core stays as the reference.** `Belthasar` runs no emulated hardware: the sound driver, the `$C3`
  sequence stages, the gate warp, the window wipe, the overworld window and the HDMA table builder are native C. The
  vendored LakeSnes core remains the oracle, the sound's reference (`CT_AUDIO_SPC=ref`) and the in-game lockstep
  (`CT_FIELDLOCK`); the translated programs in `src/xlat/` are `ct.exe`'s references only (`--xlatcmp`).
- **Open divergences.** A list of known differences from the cartridge (a few frames of timing in some battle
  exits and location loads, a handful of pictures) is kept in [docs/ROADMAP.md](docs/ROADMAP.md#2-engine). Timing that
  comes from the SNES's limits -- the battle exit's release following the sound uploads' pace, and the random rolls it
  moves -- are not reproduced, by the owner's decision of 2026-11-07 ([CLAUDE.md](CLAUDE.md)).
- **One playthrough is graded from New Game to "The End".** `tools/playthrough.py` grades one route against the
  cartridge leg by leg: 161 legs from power-on to the end (4.8 million frames) and 16 branch legs off them. On the
  cartridge's clock -- the port's sound processor fed at the cartridge's cycles -- all 177 are the cartridge's; on the
  port's own clock 28 of them part from it where a fight's exit lands a frame or two away and the rolls its clock seeds
  move with it (the timing class above), each traced in
  [disasm/notes/playthrough_leg_ledger.md](disasm/notes/playthrough_leg_ledger.md). It is ONE route: other parties and
  endings are not graded, and of the side quests only Ozzie's Fort is (branches 137b-137e to its last room,
  155b-155g end to end with the route's last party, 2026-12-12/13); neither are the pictures inside a leg beyond the
  ones the `field-picture-*` checks pin. How far this reaches is kept in
  [docs/ROADMAP.md](docs/ROADMAP.md#story-coverage) (G1).

## Quick start

For experimental macOS support, see the [local app build guide](docs/MACOS.md).

### Requirements

- **macOS (experimental):** Xcode Command Line Tools, Python 3, CMake, Ninja,
  pkg-config and SDL2; see the [Mac guide](docs/MACOS.md).
- **Windows:** Visual Studio 2022 Build Tools (MSVC, with the bundled CMake and Ninja) and Python 3.
- **Linux:** gcc or clang, CMake, `libsdl2-dev`, Python 3. The Linux build is a compile-parity build, not the
  reference platform (see [docs/INFRA.md](docs/INFRA.md#build)).
- **Python packages:** `python -m pip install -r requirements.txt` (numpy, which part of the regression suite needs).
  `requirements-optional.txt` (Pillow) serves a few tools no check runs, such as the map editor.
- **Android (experimental):** the Android SDK and NDK, built from Windows with Gradle, with on-screen touch controls;
  see the [Android guide](docs/ANDROID.md).
- **Nintendo Switch (experimental):** devkitPro (devkitA64, libnx, switch-sdl2), built with CMake into a homebrew
  `.nro`; see the [Switch guide](docs/SWITCH.md).
- Your own ROM, as described above.
- On Windows, clone into a short path (for example `C:\src\BelthasarProject`): the build's object paths under a
  long directory exceed Windows' 260-character limit and the compiler check fails.

### 1. Fetch the libraries (not in the repository)

```bat
powershell -ExecutionPolicy Bypass -File tools\get_sdl2.ps1            :: SDL2 -> third_party\SDL2
powershell -ExecutionPolicy Bypass -File tools\get_imgui.ps1           :: Dear ImGui -> third_party\imgui (the F1 overlay)
powershell -ExecutionPolicy Bypass -File tools\get_vulkan_headers.ps1  :: Vulkan headers -> third_party\vulkan (optional backend)
```

Without SDL2 only the headless oracle harness `ct.exe` is built. Without ImGui `Belthasar` builds with no overlay.
Without the Vulkan headers the Vulkan backend is left out. On Linux and macOS, use the system SDL2 and fetch ImGui
with `python3 tools/get_imgui.py` (and the Vulkan headers with `python3 tools/get_vulkan_headers.py`).

### 2. Set up from your ROM

```bat
python tools/setup.py --rom path\to\Chrono_Trigger_USA.sfc
```

The setup flow (about 15-20 minutes the first time; later runs reuse what did not change):

1. verifies the ROM (size and SHA-1) and copies it to `Chrono_Trigger_USA_SNES.sfc` at the root;
2. builds a bootstrap oracle (`build/ct.exe`) from the *shapes* of the generated files (`tools/gen/shapes/`:
   declarations and sizes, no data);
3. replays the recipes (`tools/recipes/`): the oracle runs your ROM from power-on to every game moment the
   generators need;
4. generates the asset captures, extracts `ct_assets.dat` (`assets/extract_assets.py`), then generates
   `src/data/*.h` and `src/xlat/*.c` (`tools/gen/manifest*.json`);
5. packs the generated tables into `ct_tables.dat` (`tools/gen/pack_tables.py`), and writes a player's one-file
   `ct_assets.dat` with the tables inside to `build/player/` (a player's setup, `--out`, to their data folder);
6. if a Steam copy of Chrono Trigger is installed, reads its widescreen margins into `ct_wide.dat` (optional, for the
   "Steam margins" mod; `--steam <folder>` names one, `--no-steam` skips the step);
7. builds everything.

`python tools/setup.py --check` regenerates every generated file and compares it with what is in place.

The regression suite's state fixtures are made the same way: `python tools/fetch_saves.py` first (the public battery
saves several recipes start from, downloaded from their sources and verified by SHA-256: tools/third_party_saves.json),
then `python tools/fixtures.py make all` (see [docs/TESTING_OVERVIEW.md](docs/TESTING_OVERVIEW.md)). No state file the
suite reads may exist on one machine only: `python tools/input_provenance.py` says where each one comes from.

### 3. Build

```bat
tools\build.bat              :: or: python tools/build.py [target]
```

`tools\build.bat` calls `tools/build.py`, which checks that each target's executable was actually relinked and
refuses to build while a `build\ct*.exe` is running (a running `Belthasar.exe` locks the file). Close the game before
you rebuild.

### 4. Run

After the setup, `ct_assets.dat` at the root is all the game reads; the ROM (`Chrono_Trigger_USA_SNES.sfc` at the
root, or `CT_ROM=<path>`) is the input of the setup and of `ct.exe`:

```bat
build\Belthasar.exe --assets ct_assets.dat --boot       :: the cartridge's cold start: title, then load screen or new game
build\Belthasar.exe --assets ct_assets.dat --newgame    :: straight into a new game (naming, then the 1000 A.D. pan)
build\Belthasar.exe --assets ct_assets.dat --scene 5    :: drop into one field scene
build\ct_viewer.exe --datonly ct_assets.dat            :: scene browser (Left/Right scene, Space pause, F full map)
```

With a ROM-free `ct_assets.dat` (what the setup makes) the game reads nothing from the ROM: the field, battles,
menus, the overworld and the sound all come from the container ([docs/ROM.md](docs/ROM.md#the-rom-free-runtime)).
The battery save lives in `ct_sram.srm` (`CT_SRAM` sets another path; `CT_SRAM_FRESH=1` boots an erased cart).

### Controls

The keyboard is one SNES pad. A controller works too, mapped by position.

| SNES | Key | | SNES | Key |
|---|---|---|---|---|
| D-pad | Arrow keys | | L | D |
| A (talk, confirm) | Z | | R | C |
| B (cancel; hold to run) | X | | Start | Enter |
| X (menu) | A | | Select | Backspace |
| Y | S | | Run from battle | hold L + R (D + C) |

Other keys: **F1** (or the controller's Guide button) opens the options overlay; **F5 / F9** write and read a debug
snapshot (`ct_debug.*`, used to report bugs: if the game freezes while the music plays on, press F5 at once); **Esc**
quits. If Belthasar crashes, it writes `ct_crash.txt` (and a snapshot, `ct_crash.state`) in its folder: attach the
`.txt` to your report. Holding L + R + Select + Start restarts the game, as on
the cartridge.

### The F1 options overlay

The overlay pauses the game. Settings are kept in `ct_settings.ini` next to the executable (`CT_SETTINGS` sets
another path). Headless runs never read that file, so the test suite always sees the defaults.

| Tab | Options |
|---|---|
| Video | Window or fullscreen, window size, scaling (fit / integer / **integer, overscan** -- the next integer factor up, filling the screen's height and cutting only lines the game keeps empty -- / stretch), aspect (square pixels or 4:3), filtering, vsync, backend (SDL with its render driver, OpenGL 3.3 -- 4.1 on macOS -- or Vulkan; applied at the next start; Android has SDL only). The mods live here too: **widescreen** (off, 16:9, 16:10, 21:9, or the display's: whole pixels, no border), the **Steam margins**, the **scene adjustments**, **fill the bottom lines**, **internal resolution** (1x to 4x), **frames between** (draws the picture at the display's refresh rate between two 60 Hz frames, at a cost of one frame of latency), **follow the screen's refresh** (with VSync on a screen near 60 Hz, one game frame per refresh) |
| Audio | Volume, mute |
| Controls | Key and controller bindings; the left stick as the d-pad |
| Sync | **Frame-perfect** (default) or **free**: in free mode, waits that exist only because the SNES was busy (song uploads, load stalls) cost no frames. **Instant sound uploads** (a mod, on by itself in free mode) sends a new song or a battle's sound set at once, without the SNES's wait |

The mods do things the cartridge does not do, on purpose: they are outside the ROM-accuracy rule. Each is off by
default, and with everything off the game is byte-identical to the vanilla engine. What each mod draws is in
[docs/WIDESCREEN.md](docs/WIDESCREEN.md); what it does not cover yet (menus are pillarboxed in widescreen, the sequence
stages' frames between are a first step) is in [docs/ROADMAP.md](docs/ROADMAP.md#4-mods).

## How it is checked

`build/ct.exe` embeds the oracle: LakeSnes running your ROM. It can step the original game and the C engine side by
side and report the first frame where they differ (`--vmdiff`), cross-check all 512 field scenes (`--vm`), run the
ROM's own routines over generated inputs and compare them with the C version (the `--sweep*` modes), and dump or
watch any RAM the cartridge has (`--peek`, `--monitor`, `--read`). Timing is graded under "the rule", which is
zelda3's model: lag frames, beam-counter races and CPU cycle counts are removed on both sides, so the comparison is
deterministic.

`python tools/regress.py` runs the regression suite (`--quick` runs its pre-commit tier; `--summary` prints how many
checks each tier holds). A check passes when its
expected output lines appear, never because of an exit code, and a check whose inputs are missing is reported as
SKIP. Most checks also carry mutations: deliberate defects that the check must catch. A check that still passes with
its mutation applied is treated as a blind spot, not as coverage.

Read [docs/METHODOLOGY.md](docs/METHODOLOGY.md) for the method and [docs/TESTING_OVERVIEW.md](docs/TESTING_OVERVIEW.md)
for the suite.

## Documentation

| Document | What it covers |
|---|---|
| [docs/ROM.md](docs/ROM.md) | The supported ROM, dumping it, verifying it, what is never distributed, the leak scanner |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | The programs, the source layout, the data flow, each subsystem |
| [docs/METHODOLOGY.md](docs/METHODOLOGY.md) | The oracle, lockstep, sweeps, the no-invention rule, the timing rule, from RE to a pinned check |
| [docs/DECISIONS.md](docs/DECISIONS.md) | The dated decision log |
| [docs/ROADMAP.md](docs/ROADMAP.md) | What is left, by area, with where to start |
| [docs/TESTING_OVERVIEW.md](docs/TESTING_OVERVIEW.md) | The regression suite at a glance |
| [docs/TESTING.md](docs/TESTING.md) | The suite in detail: tiers, pins, per-check notes |
| [docs/MUTATION_AUDIT.md](docs/MUTATION_AUDIT.md) | Which checks are proven to grade something, and what is still open |
| [docs/INFRA.md](docs/INFRA.md) | Build, repository layout, the oracle workflow, state formats |
| [docs/DEBUG_SURFACE.md](docs/DEBUG_SURFACE.md) | The `ct.exe` and `Belthasar` debug modes and environment variables (`tools/doc_surface_check.py` lists any it misses) |
| [docs/RELEASE.md](docs/RELEASE.md) | The player's release package: how it is built and scanned, the setup screen |
| [docs/WIDESCREEN.md](docs/WIDESCREEN.md) | The mods: the widescreen, the scales and the frames between, what each draws that the SNES does not |
| [docs/ANDROID.md](docs/ANDROID.md) | The Android build (experimental) |
| [docs/MACOS.md](docs/MACOS.md) | The macOS build and app bundle (experimental) |
| [docs/SHADOW_PROPOSAL.md](docs/SHADOW_PROPOSAL.md) | Shadow mode: routine-level validation against the oracle |
| [docs/CAPTURES_WANTED.md](docs/CAPTURES_WANTED.md) | Historical (2026-08): the snes9x captures once requested, now replaced by recipes |
| [tools/README.md](tools/README.md) | The tooling index: where to start, the families of tools, `ctlib`, the conventions |
| [CONTRIBUTING.md](CONTRIBUTING.md) | Where a new contributor starts, the ground rules and the workflow |
| [CHANGELOG.md](CHANGELOG.md) | What each release changed |
| [CLAUDE.md](CLAUDE.md) | The project mandate as given to the coding agents, with the owner's dated decisions |
| [disasm/notes/](disasm/notes/) | About 290 reverse-engineering dossiers, one per mechanism |
| [.claude/skills/](.claude/skills/) | Step-by-step playbooks: derive, implement, pin, capture, triage |

## Credits and license

The code, tools and documentation written for BelthasarProject are under the [MIT License](LICENSE). The vendored
LakeSnes core in `snes/` keeps its own MIT license, the Gradle wrapper in `android/` its Apache-2.0, and the libraries fetched at build time (SDL2, Dear ImGui,
Vulkan-Headers) keep theirs. [CREDITS.md](CREDITS.md) names everyone whose work this builds on: LakeSnes, zelda3,
CTViewer, ChronoRET, Temporal Flux's LZ work, ctrando, the Data Crystal and Chrono Compendium communities, and others.

Much of the reverse engineering, the C and the documentation was written with Claude Code (Anthropic) under the
project owner's direction. [docs/DECISIONS.md](docs/DECISIONS.md) records which choices were the owner's.
