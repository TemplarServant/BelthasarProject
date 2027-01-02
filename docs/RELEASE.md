# Release packages

A player's release of Belthasar is a folder -- zipped on Windows, a `.tar.gz` on Linux -- and an Android APK, with
**no byte of the game** inside. The player opens Belthasar, chooses their own dump of Chrono Trigger (USA) on its setup screen, and the
game's data is made from it on their computer, once: one file, `ct_assets.dat` (the tables inside), plus `ct_wide.dat`
when a Steam copy is installed. From then on Belthasar reads only that data; the ROM is not needed to play
([ROM.md](ROM.md#the-rom-free-runtime)). The APK takes the same files, copied from the computer
([ANDROID.md](ANDROID.md)): a phone does not run the setup.

## Building one

    python tools/release/package.py [--out build/release] [--rom ROM] [--python DIR | --no-python] [--keep]

It runs on the platform it packages for (a Windows package on Windows, a Linux one on Linux):

| Step | What | Checked by |
|---|---|---|
| 1 | the public tree: `git archive HEAD` into `<out>/tree`, plus `third_party/` (SDL2, Dear ImGui, the Vulkan headers -- git-ignored, copied from the developer's tree) | -- |
| 2 | the shapes (`tools/gen/shapes.py install`): every generated file's declarations with every array zero, in place of `src/data/*.h` and `src/xlat/*.c` | `shapes.py check` (the suite) |
| 3 | the build in that tree: `tools/build.py ct` (the setup's oracle, from the shapes) and `CT_DATAFREE=1 tools/build.py Belthasar` (no generated table compiled in) | `tools/build.py`'s per-target verification |
| 4 | the release folder, then `tools/release/scan_rom_leaks.py --binaries` over it against the ROM and `ct_assets.dat` | the scan must say `clean` |
| 5 | the archive: `Belthasar-<git describe>-<os>-<arch>.zip` / `.tar.gz` | -- |

The release must be built from a **committed** tree: step 1 takes `HEAD`, not the working copy.

On Linux the build takes the system SDL2 (`libsdl2-dev`), cmake, ninja and gcc; `third_party/` holds only Dear ImGui
1.91.5 (`python3 tools/get_imgui.py`) and the Vulkan headers 1.3.296 (`python3 tools/get_vulkan_headers.py`). gcc's
OpenMP runtime is linked statically (CMakeLists.txt, `CT_OPENMP`), so the package needs no `libgomp`. The
executables need the glibc of the machine that built them or newer, so build on the oldest distribution the package is
for (Ubuntu 24.04: glibc 2.38 for Belthasar). The player installs `libsdl2-2.0-0` and `python3`; `zenity` or `kdialog`
gives the setup screen its Browse... (dropping the file on the window works without them).

`--android` packages the APK instead: the same steps 1-2 (with `third_party/SDL2-src`), then Gradle's `assembleRelease`
in that tree (always data-free, `android/CMakeLists.cmake`), signed with the release key when it is configured
(`android/keystore.properties`, or the `ANDROID_KEYSTORE_PATH` / `ANDROID_KEYSTORE_PASSWORD` / `ANDROID_KEY_ALIAS` /
`ANDROID_KEY_PASSWORD` variables), and the scan over the unpacked APK (`lib/*/libSDL2.so` listed as upstream). Its
`versionCode` is the commit count, so each release installs over the one before.

## The release workflow

`.github/workflows/release.yml`, started by hand (Actions > Release > Run workflow), builds and publishes a release in
two runs, so nothing is published that was not scanned against the ROM, and the ROM never comes near GitHub:

1. **`mode=build`, `version=vX.Y.Z`**: the Windows and Linux packages and the APK, from the shapes, with
   `--no-scan`, as the run's artifacts. The APK is signed with the repository's secrets `ANDROID_KEYSTORE_BASE64` (the
   `.jks`, base64), `ANDROID_KEYSTORE_PASSWORD`, `ANDROID_KEY_ALIAS`, `ANDROID_KEY_PASSWORD`; `apksigner verify` prints
   the certificate (`apk-signer.txt` in the artifact). Keep a copy of the `.jks` outside GitHub: a secret cannot be
   read back, and an APK signed with another key does not install over the old one.
2. **The checks, on a machine with the ROM**: download the artifacts, unpack each package and run
   `python tools/release/scan_rom_leaks.py <dir> --rom <ROM> --binaries --corpus ct_assets.dat` (with the
   `--third-party` names step 4 lists: `SDL2.dll`, `setup/SDL2.dll`, `setup/python`; for the APK `lib/<abi>/libSDL2.so`)
   -- it must say `clean`; run each desktop package's setup against the dump, and its game with no ROM present.
   Then update from the release before, on Windows, Linux and Android ([below](#updating-from-the-release-before)).
   Then the other proofs of [Before publishing](#before-publishing).
3. **`mode=publish`, `version`, `run_id` (the build run), `title`, `notes`**: those artifacts, byte for byte, as a
   release tagged `version` at the build run's commit (a prerelease when the version has a suffix, `v1.1.0-preview`).

## Before publishing

Each proof runs on the build run's own packages, or on a tree equal to theirs (`git rev-parse <commit>^{tree}`; the
CHANGELOG and its pin may differ). One that did not run is a reason not to publish.

| Proof | On what | Must say |
|---|---|---|
| the leak scan (above) | the three packages | `clean` |
| the fine search ([below](#game-data-and-program-constants)) | the programs of the **three** packages | 0 to read, or each new finding read by two people and accepted |
| the update from the release before ([below](#updating-from-the-release-before)) | the **three** packages | data, save and options kept |
| the whole route with no ROM | the **player's** package: its own program, with `CT_NO_ROM=1` and the `ct_assets.dat` its setup made | every leg ends as recorded; the logs of `CT_ROMVIEW_MISSLOG` and `CT_LZ_MISSLOG` are empty |
| the whole demo against the cartridge, every picture (`python tools/demo_exact.py`) | the tree | `0 not listed, 0 changed, 0 no longer differ` |
| the time of a frame | the package's program against the release before's, on a machine doing nothing else | in a **room**, on the **world map** and in a **fight**, each at 4:3 and wide: no case more than 0.1 ms slower |
| the count of the checks | every name of `tools/regress_checks.json` | none left to run without a written reason |

- **The route with no ROM** takes the player's data, never the developer's `ct_assets.dat`: that one lacks the tables the
  setup adds, and a developer's build falls back on the ROM, so a missing table shows nowhere else.
- **The demo** also runs before a change of the drawing the whole game shares goes into main, not only before a release.
  The pictures known to differ are in `tools/demo_known_differences.json`, each with its frames and its reason. That list
  only shrinks: a change that needs a new line in it does not go in. `tools/attract_divergence.py` has thresholds on purpose:
  it helps to find a cause and does not approve.
- **The count of the checks** goes by name, against `tools/regress_checks.json` of the commit being released, from the saved
  outputs and not from the lists of what was asked, and someone who did not run them makes it. Every check goes into exactly
  one of three groups: passed on this commit, still to run, or left out with a written reason. The three add up to the number
  of checks in the file. A check that was skipped, hit its time limit, could not start or has no line in any output has not
  run. A FAIL stays open until the check passes when run again and the cause of the first failure is known. A result taken
  from another folder counts only if that folder holds the same sources. The list a run starts from comes from a command (by
  area, or by the files changed), not by hand.

## Updating from the release before

Required for every release, on Windows, Linux and Android, before `mode=publish`. A clean install shows nothing of what a
player with last month's folder meets: the update from 0.38.0 to 0.39.0 changed the data's revision, and on Android the app
refused the old data without opening its file picker again, so the player could not go on.

Start from the release before **as it was published** (its package, not a build of its tag), with the data its own setup
made, a save made in it and one option changed from its default. Keep a copy of the three files (`ct_assets.dat`,
`ct_sram.srm`, `ct_settings.ini`) and their SHA-256. Then update as a player does:

- **Windows, Linux**: unpack the new package over the old folder; and once more the other way, the new package in a new
  folder with the old one's files copied in.
- **Android**: install the new APK over the old app, never uninstalling it. Both must carry the release key
  (`apksigner verify --print-certs`): an APK with another signature does not install over the published one. The emulator
  does.

| The data's revision | What must happen at the first start |
|---|---|
| the same as the release before | the game opens with the old `ct_assets.dat`; nothing is asked |
| changed | the setup screen (Android: the file picker) opens by itself and says why. Made or chosen again, the new data opens the game. Closed without choosing, the same screen is back at the next start |

In both cases the save's SHA-256 is the same after the first start, its slots load, and the changed option still stands. On
Android try each file the app takes (`ct_assets.dat`, `ct_wide.dat`, `ct_sram.srm`), in the version of this release.

The Steam margins' file has a format version of its own (`CTWD`, the number in `src/mods/widext.c` and `tools/steam_wide.py`; 4
since 0.36.0). With the same number an old `ct_wide.dat` goes on working and nothing is asked. With another one the
desktop game opens without the margins and leaves the file alone: *Steam margins* is greyed in F1, and, when the option and the widescreen were on,
the game says once at the start that another version made the file. Only a new setup, on a computer with the Steam copy, writes it again. The Android picker checks
the number on its own (`src/platform/player_files.c`), so a change of the number is made in the three places together, and the release
notes say it.

Write in the release's record which systems ran it, on which files. A system it did not run on is a reason not to publish.

## What is inside

    Belthasar-<version>-windows-x64/
        Belthasar.exe            the game (data-free)
        SDL2.dll                 SDL2's runtime (zlib licence)
        setup/ct.exe             the oracle the setup runs (built from the shapes), and its SDL2.dll
        setup/kit/               the public tree: tools/setup.py and everything it runs
        setup/python/            a Python runtime: the packager's own, pruned of what the setup never imports (PSF licence)
        LICENSE, CREDITS.md, README.txt
        ct_mapedits.dat          the owner's painted world-map cells (tools/map_editor.py; the scene adjustments mod)

    Belthasar-<version>-android.apk  the app (data-free; arm64-v8a and x86_64), signed with the release key
    CREDITS.md                       beside the APK, and beside a .nro: the notices a library's licence wants with every copy (the OGG Vorbis decoder's)

On Linux the Python is the player's `python3` unless `--python DIR` names one to bundle. macOS keeps its own start
(src/platform/macos_paths.m, a folder chooser) and is not packaged by this script yet.

## The leak scan of a release

`scan_rom_leaks.py --binaries` reads every file of the folder:

- text files as in the public tree's scan (their arrays, hex dumps, base64 ...), the kit's known exceptions included
  (`KNOWN_OK`, matched under `setup/kit/` too);
- binaries -- the executables -- are not findings by themselves; their bytes are searched against an index of the
  corpora (every 16th window), which finds any run of 39 bytes or more they share with the ROM or `ct_assets.dat`;
- windows that are structure, not content, never count: one value repeated, a ramp (`00 01 02 ..`), a word ramp
  (`00 00 01 00 ..`), bit masks (`80 40 20 ..`), two such pieces end to end (a padding run, then a ramp:
  `00 00 .. 00 01 02 ..`, found in the Linux `ct` against `ct_assets.dat`) -- identity, index and bit tables any
  program holds. Made two pieces: 12 of the ROM's 243,536 content windows (every 16th) and 128 of `ct_assets.dat`'s
  505,857 stop counting;
- the upstream runtimes shipped as they are -- `SDL2.dll`, the bundled Python -- are listed with `--third-party` and
  not searched (their own matches are ramps and zero runs against the container).

The scanner's two controls: the developer's `src/data/*.h` (tables made from the ROM) must come out NOT CLEAN, and an
executable with 64 ROM bytes inside must be found.

### Game data and program constants

The game's data comes from the player's ROM (`ct_assets.dat`), never from the source, however short the table. Data is
what the game's makers chose and the player meets: where a cursor stands, the settings a new game starts with, which pose
a character takes, the order of a list, a script's operands. What the program needs to work on the console's memory is not
data: an address, a size, a bit mask, the order of the bit planes.

When it is not clear which one a number is, look at how the ROM holds it: a value that is the operand of an instruction is
a constant of the program; a value the ROM reads from a table is the game's data.

One exception, decided 2026-12-26: `CT_SAVE_RECS` (`src/core/menu/menu_save.c`). The ROM reads it from a table, but it holds only
memory addresses and lengths: it defines the format of a save, it is not something of the game that the player meets.

A search finer than the scanner's (0.39.0: every shared run of 16 bytes, numbers of 1 or 2 bytes kept in 2 or 4, the
columns of a struct, against the ROM and the decompressed data) found these in the programs. They stay in the source:

| ROM | Source | Why it stays |
|---|---|---|
| `FF/FA7B`, 40 bytes | `src/core/menu/menu_save.c` `CT_SAVE_RECS` | the save's eight blocks: address, bank, size |
| `FF/FBC1`, 14 bytes | `src/core/menu/menu_save.c` `CT_PLUS_RECS` | the two blocks New Game + copies: address, bank, size |
| `C3/09D9`, 16 bytes | `src/core/stages/seq_racepic.c` `tab09D9` | the order of the bit planes |
| `C0/FF20`, 16 bytes | `src/core/room/move.c` `kMask` | bit masks, set and clear |
| `C2/055C`, 12 bytes | `src/core/world/world.c` `BASES` | six WRAM addresses |
| `C2/2D13`-`C2/2D29` | `src/core/world/world_load.c` `grey` | four colours, each the operand of an instruction |
| `FF/F82E` | `src/core/menu/menu_use.c` `kNine` | the operands of nine `TSB`s |
| `C0/29F7` | `src/core/room/window_map.c` `fieldWin29F7` | the window frame's tiles, each the operand of an `LDA` |
| `C2/8555` | `src/core/room/player.c` `MASK` | the WRAM addresses its instructions read |
| `$7E:5654` | `src/core/stages/seq_endingpic.c`, `src/core/stages/seq_entry4pic.c` | the PPU registers its instructions write, in order |

Out of the source with 1.0.0: `FF/CBB4`, the yellow of a usable item's name (`src/core/menu/menu.c` `CtMenuYellowPal` reads it from the
data; it was too short for the search to list), and the eight poses a self-check of `src/render/fight_pose_checks.c` expected (it holds
their hash).

The search is `tools/release/fine_search.py`. It is a required step of every release, on the programs of the three packages.
Run it on the day's main and on trial packages, before the release is built, not after the route:

    python tools/release/fine_search.py source
    python tools/release/fine_search.py programs <the programs> --corpus ct_assets.dat

| Package | The programs |
|---|---|
| Windows | `Belthasar.exe`, `setup/ct.exe` |
| Linux | `Belthasar`, `setup/ct` |
| Android | `lib/arm64-v8a/libmain.so`, `lib/x86_64/libmain.so` |

The corpus is the `ct_assets.dat` a package's own setup made. The developer's holds no tables: against it the menus' colours,
which the setup turns into RGB, went unseen up to 0.40.1 (they are read from the data since 0.41.0).

It exits 1 while there is a finding nobody read. Read each one against the rule above: the game's data goes to
`ct_assets.dat`; what stays gets a line in `tools/release/fine_known.json`, the finding's hash and the reason. It prints
places, not bytes; with `--show` it prints the game's bytes, for the screen of the PC that has the ROM only. `selftest` runs
its planted cases on made-up data, with no ROM.

The scanner alone does not show such a table: in a binary it is sure to find only runs of 39 bytes or more, and it does
not count a window with fewer than 8 distinct values. The Load screen's cursor table (`FF/B6F9`) passed that way in 0.38.0.

## The data's revision

A release whose extractor changed asks every player for a new setup (the data's revision stamp,
[ROM.md](ROM.md#the-data-free-belthasar)): their `ct_assets.dat` carries the revision of the extractor that made it, and
the launcher shows the setup screen when it is not the build's. Say so in the release notes when `src/data_revision.h`
changed since the last release (`git diff <last tag> -- src/data_revision.h`); the save and the options are kept.

## The setup screen

The setup the screen runs also makes `ct_wide.dat` when the player has the Steam release installed (the widescreen's
Steam margins, [WIDESCREEN.md](WIDESCREEN.md)): an optional step that never fails the setup. The release ships none of
the Steam data, only the kit's `tools/steam_wide.py` that reads the player's own copy.

The first run shows the setup screen (src/platform/launcher_ui.cpp): a desktop form with the system's UI font -- the ROM file
(Browse... opens the system's own chooser; dropping the file on the window works too), the game data's folder (Open
folder), the progress with the setup's step and the elapsed time, and Make the game data / Cancel / Try again / Play.
`CT_LAUNCHER_SHOT=<file.bmp>` with `CT_LAUNCHER_DEMO=choose|bad|verified|running|failed|done` renders a page to a
picture without running anything (docs/DEBUG_SURFACE.md).
