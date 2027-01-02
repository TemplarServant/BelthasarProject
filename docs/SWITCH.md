# Nintendo Switch (experimental)

The playable host (`Belthasar`: the field, the overworld, battles, menus, sound) builds as a homebrew `.nro` for a
Switch running custom firmware (Atmosphère), launched from the homebrew menu.

## What the .nro does and does not contain

- **No game data.** The Switch build is DATA-FREE, always (`switch/CMakeLists.cmake`: `CT_DATAFREE`), like the
  Android app: no table made from the ROM is compiled in, so a `.nro` built from the shapes
  (`tools/gen/shapes.py install`) holds no byte of the game.
- **The data is made on a computer, from your own dump.** Run the desktop Belthasar of the **same version** once: its
  ROM screen ([ROM.md](ROM.md#the-players-start-the-rom-screen)) leaves `ct_assets.dat` (with the tables inside) in its
  data folder, and `ct_wide.dat` when it found a Steam copy. The Switch never takes the ROM.

## Putting it on the SD card

```
sdmc:/switch/BelthasarNX/
  Belthasar.nro       the game
  ct_assets.dat       made by the desktop Belthasar from your dump (required)
  ct_wide.dat         the Steam margins (optional, the widescreen mod)
  ct_sram.srm         a battery save, the desktop's or an emulator's 8 KB .srm (optional)
  packs/              packs, as folders or .zip files (optional, the mod of the options' Pack)
```

The game also writes `ct_settings.ini` and `latest.log` there. A missing, damaged or other-version `ct_assets.dat` is
refused with a text screen that says which and waits for **+**.

Start it from the homebrew menu opened **from a game held with R** (title takeover), not from the album: the album's
applet mode has less memory. `latest.log` says which mode it ran in.

## Packs

A pack ([ART_PACKS.md](ART_PACKS.md)) goes into `packs` as a folder, `packs/<name>/pack.ini`, or as the .zip it came in. Click the right stick,
tab *Video*: *Unpack <file>* makes the folder of a .zip and puts the pack on, and *Pack* chooses among those there. The game stops while a large one
is unpacked. A pack must not carry the game's own recordings, pictures or texts. (Not tried on a console yet.)

## Controls

The Switch's pads are read by position, which is how the SNES pad sits, so the buttons are their own letters:

| SNES | Switch | | SNES | Switch |
|---|---|---|---|---|
| D-pad | D-pad (or the left stick) | | L / R | L / R |
| A / B / X / Y | A / B / X / Y | | Select / Start | − / + |
| Run from battle | hold L + R | | Options overlay | click the right stick |

Holding L + R + − + + restarts the game, as on the cartridge. HOME suspends it as any software. The overlay's
Controls tab rebinds the buttons; Video holds the mods (widescreen fits the TV's 16:9).

## Build

With devkitPro's pacman (Windows: the devkitPro installer, then its MSYS2 shell; Linux/macOS: `dkp-pacman`):

```sh
dkp-pacman -S --needed switch-dev switch-sdl2 switch-cmake switch-pkg-config
python3 tools/get_imgui.py            # the F1 overlay
python3 tools/gen/shapes.py install   # or a tree tools/setup.py set up from your ROM
cmake -B build-switch -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-switch            # -> build-switch/Belthasar.nro
```

`-DCT_NX_NXLINK=ON` makes a debug build that sends its output to `nxlink -s` instead of `latest.log`
(`nxlink -s -a <switch-ip> build-switch/Belthasar.nro` sends and starts it over Wi-Fi).

The `Switch` workflow (`.github/workflows/switch.yml`) does the same in devkitPro's `devkitpro/devkita64` image on
every push to `main` and every pull request, and keeps `Belthasar.nro` as the run's artifact. It publishes nothing:
releases go through `release.yml` and its scan ([RELEASE.md](RELEASE.md)).

### How it is put together

- The root `CMakeLists.txt`'s `if(NINTENDO_SWITCH)` branch includes `switch/CMakeLists.cmake`: the same source list as
  the desktop `Belthasar` (`CT_FIELD_SRC`), plus `src/platform/nx.c` and the data-free loader, linked with switch-sdl2 (on
  switch-mesa) and libnx, then packed by `elf2nro` with a NACP. `switch/icon.jpg` (256x256), when present, is the
  menu's icon; otherwise libnx's default.
- `src/platform/nx.c` (`CtSwitchConfigure`, called first thing in `main`) checks the data, makes the data folder the working
  folder, points `CT_SRAM` and `CT_SETTINGS` there, sends stdout/stderr to `latest.log`, and starts the game with
  `--assets ct_assets.dat --boot`. It also gives weak `getpid` / `dup` / `dup2` / `readlink` for the debug switches
  newlib may lack.
- The sound processor's coroutine uses the arm64 switch Android already uses (`src/sound/coro.c`): newlib has no
  `ucontext` either.
- The picture goes through SDL_Renderer on OpenGL ES (switch-mesa), as on Android; the desktop's OpenGL 3.3 and Vulkan
  backends are left out. No OpenMP: the option pictures (internal resolution, frames between) draw on one core, so
  leave those mods low on the Switch.
- `src/assets/rom_census.c` (`CT_ROM_CENSUS`, a desktop tool on mmap and SIGSEGV) passes the images through untouched.

### Not done

- Runs on real hardware (the title, a new game); wider play-testing is still to do.
- No touch controls in handheld mode (the Joy-Con are the pad), no on-screen keyboard (the game needs none).
- Performance of the heavier mods on the Switch's CPU is unknown.
