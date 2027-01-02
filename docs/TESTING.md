# TESTING — the one-command regression suite

```
python tools/regress.py               # full suite, max(4, min(12, CPUs-2)) parallel jobs
python tools/regress.py --quick       # tier "quick" only
python tools/regress.py --list        # list every check + tier + command
python tools/regress.py --summary     # the suite's counts: checks per tier, excluded, mutations (nothing runs)
python tools/regress.py --only vmdiff-bedslide render-scene1-snapshot
python tools/regress.py --jobs 8      # more parallelism (checks are read-only)
python tools/regress.py --build       # tools/build.py first (honest artifact check)
python tools/regress.py --pin NAME [NAME ...]   # re-derive their expected lines, in parallel (see "Pinned baselines")
python tools/regress.py --failed                # run only what failed on the last run
python tools/regress.py --repin-failed          # re-pin the last run's failures FROM THEIR SAVED OUTPUT (no re-run)
python tools/regress.py --no-oracle-cache       # run every oracle for real (see "Speed")
python tools/regress.py --clear-oracle-cache    # empty build/_oracle_cache
python tools/regress.py --check-inputs          # presence + sha256 vs tools/regress_inputs.json
python tools/regress.py --refresh-input-hashes  # rewrite sha256/size pins from disk
python tools/regress.py --mutate NAME           # prove NAME actually GRADES something
python tools/regress.py --mutate NAME@0,2       # only those of its mutations (the ones a change touched)
python tools/mutation_retarget.py [--write]     # list STALE mutations, re-target the ones a refactor only moved (the check every-mutation-names-one-place runs it)
python tools/regress.py --mutate-all            # every check that declares mutations
python tools/regress.py --mutate NAME --mutate-jobs 4   # mutants at once, each in a lab (default max(2, min(8, CPUs/2)); 0 = in place)

# One-command local gate (build every target + inputs + quick regress → build/preflight.json):
python tools/preflight.py
python tools/preflight.py --full                # full suite instead of --quick
python tools/preflight.py --target ct           # build only ct (the quick tier also runs Belthasar.exe)
tools\preflight.ps1                             # Windows wrapper
```

Run from anywhere — the script resolves the repo root from its own location and runs
every check from the repo root. Exit status is 1 iff any check FAILed (SKIPs don't fail).

## How much to run (the owner, 2026-12-30: testing took longer than the work)

| When | What | Aim |
|---|---|---|
| while working | the checks of what is being changed (`--only`, `tools/check_select.py --run`) | under 2 minutes |
| before a merge | `--quick`, the change's own full-tier checks and planted faults of the checks it adds or edits | under 15 minutes |
| ...that moves the pad, a fight, a load or the script machine | also the whole route once, `playthrough.py cmp all -j16 --clock --pictures` | about 20 minutes more |
| before a release | the full suite once, on the release's tree | overnight at most, never in the way of work |

- A change that must not change the game (a move, a split, a new interface) runs `tools/legs_ab.py` against a build the route was graded on,
  in place of the route: every frame of every leg the same in memory, sound and picture says more than the route's grades. `--few` while working.
- Work in several lanes is joined before it is graded whole. Each lane proves its own slices; the join runs once: `--quick`, `legs_ab.py` on
  every leg and `port_ab.py` with and without `--mods` against the program of the join before, both compilers, `oracle_same.py --write`, and
  `mutation_compile.py` (a planted fault may use a name another lane removed). The joined program is kept: it is the next join's A.
- The parts run beside each other; the longest starts first. Nothing is graded twice on one tree.
- A check over 60 seconds is `full`, never `quick`.
- The route's own run grades every field picture its legs show (`cmp --pictures`; 143 checks name it in `route_run`): a new
  picture from a leg's start costs nothing in a full suite.
- Only the frames near a picture are painted (`CT_DRAW_NEAR`). With `CT_NO_ROM` every frame is, since what the painting reads is
  graded there: the release's no-ROM route does that part.
- Speed (`frame_time_ab.py`) is measured only when what runs in every frame changed.
- A run far over its aim is stopped and looked into. The route took 5.9 hours on 2026-12-30 because the cartridge's kept
  runs were keyed by the cache's own settings (`playthrough.oracle_env`): setting `CT_ORACLE_CACHE_GB` played all of it again.

## Speed (2026-10-08, 2026-10-16)

- **The oracle cache** (`tools/ctlib/oracle_cache.py`). A `ct.exe --peek / --monitor / --hdma / --fb` run (--fb without --script) is a pure function
  of the binary, its arguments, its environment and the CONTENT of every file an argument or an env
  value names (+ the ROM); its outputs are enumerated (`--peek`'s OUT + .wram/.vram/.oam, `--fb`'s OUT + .wram, PEEK_SAVE, PEEK_THUMBS, PEEK_HASHES,
  PEEK_PCM, PEEK_ARAM, CT_DSP_RAWPCM, PEEK_SHOTS' frames). regress.py keys every such run of a check -- its own argv and
  its python tools' (`tools/oracle_cache_site/sitecustomize.py` on PYTHONPATH, CT_ORACLE_CACHE) -- in
  `build/_oracle_cache`, zlib-compressed, LRU-capped at `CT_ORACLE_CACHE_GB` (default 24; it was 8 and sat full).
  The path of a file the run READS is in the key, so a state or a battery a tool makes for it goes in the folder
  `tools/ctlib/workdir.py` `run_folder(kind)` names after the run (the tool's arguments and the CT_* settings), never after the
  process's number, the time or a random name: until 2026-12-25 seven tools did, and their cartridge side ran again on every
  suite and left another entry. Outputs may have any name.
  A run writes in a folder of its own (`build/_oracle_cache/_run`); the entry is made from there, and the files then move
  to the paths the call named (`tests/test_oracle_cache.py`). Before 2026-12-25 it wrote at those paths and the entry was read
  back from them: two suites in one tree stored a picture file half written, right in size, and a sound check failed from
  then on. An entry stored that way does not look wrong. The sign is a check that fails with the cache and passes with
  `--no-oracle-cache`; the cure is that check alone with `CT_ORACLE_FRESH=1` in the environment (`--only NAME`): its oracle
  runs are made again and replace their entries. `--clear-oracle-cache` throws every entry away, which costs hours.
- **The oracle alone, `build/ct_oracle.exe`** (2026-10-16). The cache used to key on ct.exe's sha256, and ct.exe links
  nearly the whole port (battle.c, ct_vm.c, menu.c ...) -- so EVERY port edit threw every cartridge run away. ct_oracle
  is ct.exe's own main.c built with `CT_ORACLE_ONLY`: only `--peek / --monitor / --hdma / --fb` (and `--serve`, the
  one-process oracle of tools/ctlib/oracle_session.py, which the cache does not use) are dispatched, every
  other mode answers 97 + `ct_oracle: not an oracle mode`, and the linker decides its sources (main.c, ct_cpu_infra.c,
  rom_verify.c, ct_lake_state.c, harness_drive.c, snes/*.c). The cache RUNS ct_oracle for those calls and keys on it;
  on the refusal it runs ct.exe itself, uncached. `ct` depends on `ct_oracle`, so they are always built together.
  Proof of equivalence: `CT_ORACLE_VERIFY=1` (a measurement switch) runs both on every miss and compares rc, stdout,
  stderr and every output file byte for byte into `build/_oracle_verify.log` -- 2026-10-16 every oracle call of the
  suite was SAME. A change to snes/*.c, main.c or the CPU infra misses, as it must; a change to the port does not.
- **The link identity is not the key** (2026-10-16). MSVC writes a fresh identity into every link (the PE stamp, the
  PDB GUID, the repro hash: 69 bytes) even of the same objects, so a rebuild that changed nothing -- a touch, the
  restore after `--mutate` -- used to miss everything. CMakeLists.txt builds with `/Brepro` and `/INCREMENTAL:NO` (the
  code bytes are then identical) and `oracle_cache._exe_sha` hashes the image with those 69 bytes zeroed. With
  `/PDBALTPATH:%_PDB%` the image names its PDB by file name only, so the same code built in another folder (a mutation
  lab) is the same bytes too.
- **The exclusive lane** (2026-10-16). `"exclusive": true` checks (they write a file) run one at a time in their declared
  order in ONE worker of the pool, beside the parallel batch; they used to run serially after it (112 s of the quick
  tier's 272 s). Audited: the files they write are shared only among themselves, none is graded on wall-clock time.
- **Measured** (quick tier, 595 checks, 12 jobs, 2026-10-16, each 595/0): a rebuild with no code change 340 s -> 192 s
  (the link identity); the cap 192 s -> 191 s (the quick tier's working set is 146 oracle calls, 0.13 GB); the lane
  191 s -> 122 s; after an edit to the port (battle.c) 177 s (ct.exe keyed, every cartridge run made again) -> 122 s
  (ct_oracle keyed, every one replayed). End to end, a quick run after a port edit: 340 s -> 122 s. The full suite
  after a port edit: 881/0 in 702 s (the runs of 2026-10-12..14 took 915-1120 s). An edit to a non-oracle mode of
  src/verify/main.c relinks ct_oracle with the same code, so it keeps the cache too.
- **One oracle run for many frames** (`PEEK_SHOTS`, `tools/ctlib/peekshots.py`): a tool that graded N frames by running
  `--peek` N times from the state (N^2/2 emulated frames) runs it once. Byte-identical to the per-frame peeks
  (`tools/peekshots_selftest.py`). menu_shell_cmp 716 s -> 18 s, menu_equip_list_cmp 352 s -> 5 s.
- **One pass a leg for the field pictures** (2026-12-18). `tools/field_picture_cmp.py --leg <leg>` takes every picture
  of a playthrough leg that plays the leg's own pad on the cartridge's clock in ONE pass a side: the cartridge plays the
  longest pad once, cut at each picture's frame, and the port plays it once with every picture shot. The 21 legs with more
  than one such picture are grouped that way (70 checks in 21 runs; each member's recorded line printed once, its pin
  taking exactly that line). Their own runs were 33.3 of the full tier's 51 CPU-hours (the 0.36.0 release gate, 4h33 on
  12 workers); the groups take 6.4 with the cartridge cache warm, and a cold cache replays the leg once a cut, so a
  group's timeout is its members' sum. `python tools/field_picture_cmp.py <name>` still runs one picture alone. A new
  picture on a grouped leg takes the group's argv (`--leg`), env and timeout. Pictures that start from one frame inside
  the leg (`at`) share a pass of their own, `--leg <leg> --at <frame>`: a planted fault then replays that stretch alone.
  The cartridge's state at a cut is kept, and a later cut of the leg is made from the latest one before it.
- **One port run for many checks** (2026-10-24). Checks that run the same command -- argv, env and env_rule -- share
  ONE process, and each is graded on its output (`tools/regress.py` run_group); a check with a missing input still
  SKIPs on its own. Many checks used to replay the same long run of the port to look at a different moment of it: 49
  ran the attract demo from power-on (`--scene 433`), each to its own frame with its own probes, 28% of the quick tier.
  `tools/regress_share.py NAME ...` gives a group one command -- the probes' env merged, `--frames` the largest, or
  `--argv` (frame_region_cmp.py takes several rectangles for one port run) -- only after proving, run against run, that
  every check grades the merged output as it grades its own: every expect line is there, its pin regexes take the same
  lines, and no expect line occurs more often (another probe printing it would let a mutation survive). `--partition`
  splits a set into the groups that pass; a check whose graded lines come from its own last frames or from where its run
  ends stays alone. A group's timeout is its members' sum. Then `--mutate` the members. The suite still runs every check;
  only its repetitions are gone. Measured 2026-10-24 (a 4-core cloud container, 3 jobs, every check PASS): the 954
  checks run in 893 processes; 31 `--scene 433` checks in 4 runs (615 s -> 106 s) and 16 attract frame_region_cmp
  checks in 1 port run; the quick tier 16.4 -> 10.0 minutes. The 89 mutations of the 46 regrouped checks: every one the
  checks killed before is killed after (3 survived and 14 were STALE before as well).
- **A few legs, graded on the whole route's run** (2026-12-26). `playthrough.py cmp all` plays each leg as its own
  `cmp <leg>`, and fifteen checks of a few legs asked for the lines the two whole-route checks ask for, on the same clock:
  their legs were played twice. Such a check names the whole-route check in `"route_run"`. When one suite runs both, what
  its own command would print is taken out of the route's output and graded by the same whole lines, and its row says
  `graded on the route's output`. It runs its own command alone (`--only`, `--mutate`, `--pin`), and whenever the route's
  run does not hold its legs: a time limit, an error, a leg with no verdict, a program, the game's data (by their sums) or
  another input (by size and date) that changed since the route started. Nothing is read from another night's run. tests/test_regress_route.py.
- **The cache keys on what the oracle reads** (2026-10-24). A run's key held every environment variable but the
  operating system's own (a list that grew one volatile variable at a time: WT_SESSION, VSCODE_GIT_IPC_HANDLE ...), so a
  variable only the port reads (CT_AUDIO_LOCKSTEP, CT_SHOTS ...) split the same cartridge run into several entries, and
  a host variable that changes per command (a cloud container's trace id) made every run of a tool miss the last. The
  key now holds the variables whose name is in the oracle binary as a C string (`getenv("CT_ORACLE_LOGICAL")`; no oracle
  source builds a name at run time), so it moves exactly with what the cartridge run can see.
- **Longest first**: the parallel batch is submitted in the order of the last run's durations
  (`build/_regress_times.json`), so the slowest check never starts last.
- **Re-pin without re-running**: every run saves its failures with their full output in `build/_regress_last.json`;
  `--repin-failed` rewrites each failed check's `expect` from it (old -> new lines printed), skipping a check with no
  `pin` regexes, a timeout, or a check whose argv/env changed since. Review the printed diff -- a re-pin is a claim
  that the new output is the right one. `--failed` re-runs just those checks.

The suite is **data-driven**: every check lives in `tools/regress_checks.json`
(`{name, argv, env, inputs, expect, pin, tier, timeout_s, notes}`), plus a top-level
`excluded` list recording candidates that were triaged OUT and why. `regress.py`
contains no per-check logic. An optional `env_rule` object is laid over `env` ONLY when the
infinitely fast CPU's migration switches are both set (`CT_ORACLE_NMION_HOLD=1` and
`CT_ORACLE_IFAST=1`, CLAUDE.md): for a check whose premise changes under them (the gate
cutscene's lockstep needs its oracle under the rule then). Without both switches it is not read.

## The checks of one area, and the ones nobody ran (`--area`, `--ran`; 2026-12-26)

A list of checks written by hand leaves some out and nothing says so (42 of the world map's, once). The areas of the game
are in `tools/regress_areas.json`: map, fight, room, sound, menu, stage, display, save, route, tools.

```
python tools/regress.py --area map --list                  # which they are
python tools/regress.py --quick > quick.txt
python tools/regress.py --area map > map.txt               # run them (--area map sound: of either)
python tools/regress.py --area map --ran quick.txt map.txt # which of them ran in neither: NOT RUN <name>, and exit 1
```

- A check is in every area one of whose patterns is found in its name, its command or the files its planted faults edit, or
  that names it (`also`); when in doubt it is in both. The patterns came first, then every check was read for what they
  missed. `tests/test_regress_areas.py` fails on a check with no area; that a new check is in ALL its areas is for its
  author to see (`--area X --list`).
- An area can hold a check that plays the whole route (`map` and `menu` do: a planted fault of it edits their code). It
  takes an hour: leave it out with `--list` and `--only` when the route is a step of its own.
- Not run: in no output, a SKIP, a time limit, a command that could not start. A FAIL did run, and is listed as FAILED; the
  exit code is about what did not run (the run that failed has said so with its own).
- Every run prints the tree it is made from (`regress: tree ...`, the git tree and a sum of the changes not committed), and
  again at its end if it changed. Outputs of two trees, or with a verdict outside a run that names its tree, are refused
  (exit 2). A run cut short, with no last line, does not count: its code may have been edited meanwhile. A list of single
  checks (`10:49 PASS ow-mover 12s` a line) names no tree. `--ran result.log@<commit>` takes the word of who ran it for
  both, and says so.

## Selecting the checks a change can reach (`tools/covmap.py`, `tools/check_select.py`; 2026-12-17)

The full suite is ~630 timed checks and ~48 CPU-hours cold; most changes reach a small part of it. The selection runs
only the checks a change can alter, from a coverage map of what each check executes.

```
python tools/covmap.py build                 # the map: every check under gcc --coverage (Linux/WSL; hours, once)
python tools/covmap.py info                  # its commit, checks, size
python tools/check_select.py --why           # the working tree vs its merge-base with origin/main: each check + why
python tools/check_select.py --run [-- --jobs 8]   # run them (tools/regress.py --only-from)
python tools/check_select.py --audit-mutations      # soundness against the suite's own mutation proofs
python tools/check_select.py --selftest      # the C reader (check check-select-classifies-c-changes)
```

- **The map** (`build/_covmap/map.json.gz`, not tracked). `covmap.py build` mirrors the tree into a lab
  (`build/_mutlabs/cov`), builds it with `CT_COVERAGE=1` (CMakeLists.txt: `--coverage` on every executable but
  ct_oracle, which is replaced by the main tree's own binary so the oracle cache still hits), and runs each check as
  regress.py does with its own `GCOV_PREFIX`. Per check it keeps the executed lines of every C file, the functions that
  hold them (read with the selector's own C reader: gcc inlines small static functions BEFORE it instruments, so their
  own counters stay zero while their lines count -- the first audit caught it), the repository's Python files its
  processes ran (sitecustomize.py, `CT_COVMAP_PYLOG`) and whether it ran the oracle alone (`CT_COVMAP_ORACLE_LOG`;
  those runs leave no coverage). The map is keyed by its commit and refused if made from a modified tree.
- **The rule** (the module doc of check_select.py has it in full). C: each changed line is placed in its top-level
  item, old side for a removed line and new side for an added one; a hunk whose code is the same without comments and
  blanks changes nothing. Inside function F -> the checks that executed F in that file; a prototype of F -> every
  check that executed a function named F; a `#define`/`#undef` of NAME -> wherever NAME is used, through the macros
  that use it (a function -> its checks, a .c's static item or conditional -> the file's, a global declaration or a
  header's conditional -> ALL; a name `##` pasting could build -> ALL); another preprocessor line or a file-static item
  of a .c -> every check that executed anything in that file; global data, types, a header's other preprocessor lines,
  a top-level macro invocation -> ALL. A whole new plain data declaration (every code line of it added, no type body,
  no function pointer) whose names the tree before the change never had -> nothing: no old code can read it, and its
  readers are new or changed lines, selected by their own items. A file ct_oracle
  is built from adds every check that runs the oracle alone. Python under tools/ -> the checks that ran it; the harness
  (regress.py, the oracle cache, the labs, these two tools) -> the quick tier; the data generators (tools/gen/, assets/,
  tools/setup.py) -> ALL; recipes.py/fixtures.py -> every check
  with a made state among its inputs. tools/regress_checks.json -> the checks added or changed; a recipe or fixture
  JSON -> the checks reading a state it makes (through every recipe made from it). Docs, notes, Markdown, .github,
  .claude -> nothing. Anything else (CMakeLists.txt, build.py, generators) -> ALL.
- **Why it is sound.** A run is deterministic: a check that executes no changed function, reads no changed data and
  runs no changed tool runs the same instructions before and after the change. A function no check executed selects
  nothing: only its callers reach it, and they changed too. The map's age is handled the same way: when the map's
  commit is not the base, the checks the map-to-base change selects are added (only their runs may differ from what
  the map saw), and a map-to-base change that selects ALL makes the answer ALL. A check the map lacks (newer, skipped,
  timed out) is selected whenever any code is. No map, a modified-tree map: ALL.
- **The audit** (`--audit-mutations`): every declared mutation is an edit its check is proven to catch, so the
  selection for that edit must contain the check. A MISS is either a gap in the rule or a mutation its check no longer
  reaches (prove with `--mutate NAME`).
- **Windows**: MSVC has no gcov; build the map on Linux or WSL. The selection itself (check_select.py) runs anywhere
  given the map file.

### The route's legs a change touches

A change of behaviour also names the legs of the route (`tools/playthrough/route.txt`) that play what it changes, in its pull
request, and runs them before it asks to be merged:

```
python tools/playthrough.py cmp 135_death_peak_0f6,136_death_peak_terrace [--clock] -j2
```

Name them by where the change can be seen: the rooms, the fights, the menu or the world map it is about, and the first leg
after each -- a frame gained or lost shows where control comes back. The map cannot choose them: the whole route is one check in
it, and the full tier alone runs that check. A shared mechanism (the start or the end of every fight, a load, a fade) needs `cmp
all`. A session with no ROM or no states asks one that has them, and says so under Open until it is done.

Why: on 2026-12-26 a correction of the snow after a fight passed its own check, and in the night's joined suite leg
135_death_peak_0f6 was DIFFERENT: the control came back one frame early. These two legs take two minutes, three with `--clock`, with nothing cached.

## The one rule that matters: signatures, not exit codes

Selfchecks now return a meaningful process exit (0 = success criteria, 1 = mismatch,
2+ = setup). The suite **still** never trusts exit codes for PASS/FAIL: a check
**PASSes iff every literal substring in its `expect` list appears in the combined
stdout+stderr**. That keeps a pinned residual count (a known mismatch, process exit 1)
green until the pin is intentionally changed. On FAIL the runner prints the
first missing expectation and the actual nearby output lines.

## Prerequisites (all in the repo root)

- `Chrono_Trigger_USA_SNES.sfc` — your own dump, verified by SHA-1 wherever it is read (`src/assets/rom_verify.c`,
  `tools/ctlib/rom.py`); `python tools/setup.py --rom <file>` puts it in place and does everything below.
- `ct_assets.dat` and the generated files (`src/data/*.h`, `src/xlat/*.c`) — made by `tools/setup.py` from the ROM
  and the power-on recipes. `Belthasar.exe` checks pass the .dat explicitly via `--assets` (there is no default).
- Oracle states and WRAM seeds: the recipe-made ones come from `python tools/fixtures.py make all` (the recipes in
  `tools/recipes/`, listed per domain in `tools/fixtures/<domain>.json`), after `python tools/fetch_saves.py` (the public
  battery saves some recipes start from: `tools/third_party_saves.json`, each file's URL and SHA-256). A state no recipe
  made yet would be a private capture from the owner's playthrough (`tools/private_captures.json`, SKIPped with its name
  in a fresh clone); that list has been empty since 2026-10-23. The check `inputs-come-from-recipes-or-sources` (`tools/input_provenance.py`) fails on a check that reads a state
  file from none of the three, and on a private entry no check reads: the private list only shrinks. The catalogue, with sha256 pins and each file's
  provenance, is **`tools/regress_inputs.json`**; [TESTING_OVERVIEW.md](TESTING_OVERVIEW.md) counts the checks by
  class (ROM only, recipe fixtures, private captures).
- The files of 1.0.0 (`saves/release10/`: F5 files of each kind of moment, a battery save) are made by 1.0.0 itself and by no other
  program: `python tools/release10.py build` once (the tag v1.0.0 in a folder of its own, about 13 minutes), then
  `tools/fixtures.py make all` makes them with the rest. Without it `make all` says so and the four `save-...-of-1-0-...` checks SKIP.
- Built binaries `build/ct.exe`, `build/Belthasar.exe` (via `tools\build.bat` /
  `python tools/build.py`).

**Verify the capture kit before a full run:**

```
python tools/regress.py --check-inputs
```

MISS lines print the `how` field from the manifest (ROM source, extract command,
or RE capture recipe). After intentionally replacing a pinned file, re-hash with
`--refresh-input-hashes` and commit the updated `regress_inputs.json`.

A check whose declared `inputs` are missing is reported as **SKIP with the missing
file named** — it stays in the suite so the needed capture stays discoverable. After
the table the run lists those files by where each comes from, with the command that
makes it (`regress.py` `skip_advice`): made from the ROM (`tools/setup.py --rom`), a
recipe's state (`tools/fixtures.py make all`, or `make <path>` for one), a public
battery save (`tools/fetch_saves.py`), or one of the owner's captures that no recipe
makes yet — so a state anyone can make does not read like a file only one machine has.
A check that needs a program names it in `needs_tool` (a list; any one of them on PATH will do), and SKIPs without one.

A state of the playthrough's route (`saves/playthrough/<leg>.state`) is no declared input: most tools make the ones they
lack (`playthrough.py` `ensure_states`). A tool that only opens one goes through `need_state` / `peek_wram`, which stops the
run with `route state <path> does not exist: SKIP`; `regress.py` reads that line and reports a **SKIP** with the path, only
when the run had graded nothing before it: with a result already printed it is a FAIL. In a `cmp` of several legs the leg
without its state is `NOT GRADED`, counts as not SAME and fails the check, so it hides no other leg's verdict. A state
that is there but that `ct.exe --peek` cannot load is a FAIL, with what `ct.exe` printed.

**An oracle state a tool makes belongs to the oracle that made it.** A tool that saves
its own state (`PEEK_SAVE=… ct.exe --peek …`) makes it on every run when that is cheap
(owwin_step_cmp, wipe_step_cmp, reload_cost_cmp, naming_cmp's boot drives: under 5 s), or
keys it to the exe that made it when it is not (stage_rule_cmp: two power-on runs, kept
under `build/_stagerule/` by ct.exe's sha1) — never `if not os.path.exists(state)`. A kept
state replays the rule that made it: ow-window-object-routine-and-mask-vs-oracle sat green
three days on a 2026-09-18 state after a07ca0f / 30ccdce had moved the call's beam
(disasm/notes/field_window_wipe.md, "The virtual beam", 2026-09-30). A state shared by two
checks the suite runs in parallel lives in each check's own directory.

`--build` runs `python tools/build.py` (not the old banner-only path). `build.py`
fails if a `ct*.exe` from this `build/` is still running (file lock). Kill any
running `Belthasar.exe`/`ct.exe` before `--build`.

## Tiers

Tier assignment is by **measured runtime**: roughly <20 s → quick, else full.
Timeouts are ~5× observed time (minimum 30 s). `python tools/regress.py --summary` prints the
current counts from `tools/regress_checks.json` (the dated table is in
[TESTING_OVERVIEW.md](TESTING_OVERVIEW.md#current-numbers)); `--list` prints the set, with `?` as the tier
of an untiered check.

- **quick** (591 processes, about 82 CPU-minutes in the timed run of 2026-12-12, `build/_regress_times.json`; its
  longest process, a group of attract checks, 818 s, sets the floor): the micro-execution sweeps of ROM routines, the
  `--vmdiff` / field / battle / menu lockstep checks against the oracle, scene renders, and the engine's pinned
  behaviours. Pre-commit tier.
- **full** (all of them): adds the slower checks — whole fights and attract legs against the logical oracle, the
  long menu and shop audits, the widescreen and other mod checks, the ROM-boot drive validators — and the ones with
  no tier, which run only here: the two lockstep checks (`lockstep-talk-box-machine-clean`,
  `lockstep-scene120-stairs-entry-lucca`), the race / ending / Lavos / Tyranno / panorama chains,
  `jackie-saves-census-vs-oracle`, `ocean-palace-aftermath-chain-vs-oracle` and the four `battle-*-feet-vs-oracle`
  checks. The full tier's processes took about 1,550 CPU-minutes in the same timed run; the longest, the playthrough's
  legs (`playthrough-legs-vs-rule-cartridge`, `playthrough-legs-on-the-cartridges-clock`), about 90 minutes each, set
  its floor.

## The GitHub CI (`.github/workflows/ci.yml`)

The repository is public and the ROM never comes near it, so GitHub's runners test what needs no ROM. On every push to
`main` and every pull request:

- **Every planted fault compiles** (`tools/mutation_compile.py`, Linux; see "Every mutation must compile").
- **No game file in the tree** (`tools/release/check_tracked.py`, also the quick check `tree-tracks-no-game-file`, which asks
  git for the tracked files and so fails in a copy that is no checkout, such as a mutation lab): no
  tracked file is one `tools/release/export_public.py` keeps out of the public tree (the ROM, `ct_assets.dat`,
  savestates, captures, battery saves, `src/data/*.h`, `src/xlat/*.c`, ...), and no tracked file is a binary but the
  README's pictures in `docs/media/` and the upstream files the script names. Gradle's own action checks the Gradle
  wrapper's jar: Gradle's published checksums, plus the one pinned in the workflow -- the jar is SDL2 2.32.10's
  `android-project` copy byte for byte, an old wrapper that is not on Gradle's list. This is the half of the leak check that needs no ROM: the byte
  search, `tools/release/scan_rom_leaks.py`, needs the ROM and stays CONTRIBUTING.md's step before a pull request.
- **The build on Linux and Windows** (`ubuntu-24.04` gcc, `windows-2022` MSVC), **and on macOS by hand** (`macos-15`
  clang, only on a run started with `gh workflow run ci.yml --ref <branch>`; GitHub cancels a macOS job no runner took in
  15 minutes, so it is not a condition for a merge; run it after a change to `src/platform/macos_*.m` or the build): the shapes
  (`tools/gen/shapes.py install`) in place of the generated files, then `tools/build.py` (every target, its artifact
  check), and last the data-free `Belthasar` (`CT_DATAFREE=1`), the game a release ships.
- **The suite without the ROM**: `tools/regress.py` (the few ROM-free checks pass, every other one SKIPs) and
  `python -m unittest discover -s tests`. The job fails if a check FAILs or if none PASSes. The host-tool tests and the
  data-free build run even then (not when the build failed, nor in a cancelled run): one red check does not hide them. Every SKIP is a check the run
  has not tested: a check that grades the game declares the ROM or a state made from it among its `inputs`, so it never
  runs on the shapes' zeros. The Android app (the NDK, SDL2's source) is built only by the release workflow
  (`.github/workflows/release.yml`); the CI only parses the `__ANDROID__` branches, on Linux.

The suite with the ROM (after `tools/setup.py` and `tools/fixtures.py make all`) stays the gate for behaviour; a green
CI says the tree builds and carries no game file, not that the game is right.

### no-script-shadows-the-stdlib (`python tools/stdlib_shadow_check.py`)
A script run as `python tools/x.py` has its own folder first on `sys.path`, so a `tools/<name>.py` named like a module of
Python's standard library is imported in place of that module, by the standard library too. `tools/dis.py` did it (now
`tools/romdis.py`): Python 3.14's argparse imports `inspect`, which imports `dis`, and the release's setup died on the
disassembler's import (GitHub issue #8). The check lists every tracked script outside a package and fails on any such
name; it needs no ROM, so the CI runs it. The script count is not pinned, only the `0`.

## The attract vehicle (`Belthasar --scene 433` from cold)

Most attract checks run `Belthasar.exe --assets ct_assets.dat --scene 433` with no seed. Since 2026-10-21 that start PLAYS
THE POWER-ON (src/app/field_setup.c, `ATTRACT_LOC`): the reset's driver upload, scene 0's boot script and 1B1's load with its sound
posts, on a blank cart whatever ct.srm holds -- the same run as `--boot` on an erased cart, numbered so that its frame 0 is
the power-on run's frame 91 (the 91 before -- the reset, scene 0, 1B1's load and the title's opening -- print as
f-91..f-1). Since the power-on itself is ported (boot_loader.md sec. 10), `--boot`'s frames are the cartridge's: the
vehicle's frame f is the cartridge's frame f + 91. Its SPC therefore has the cartridge's history: before, it
started cold inside 1B1 and its driver's phase was its own, so a sound handshake could land a frame off where the
cartridge's did not (1C00 and 7D00 +1). Every attract load now takes the cartridge's frames, and every visit its length
but 087's (+1, its battle exit's `70 00`; disasm/notes/field_load_cost.md secs. 13-15). A check that grades the vehicle's
picture or a field animation's phase compares with the power-on cartridge (`--peek boot`, picture P = peek P + 92):
saves/attract_cena_inicial.state (the owner's real-time capture, which no check reads since 2026-10-22) is another history, its
$051D tile-step count of the other parity from the 07D load on. Its recipe-made stand-in, saves/attract_cena_inicial_rule.state
(tools/fixtures/attract_rule.json), IS the power-on's history: a --peek of q frames from it is --peek boot of 2159 + q, so the
vehicle's picture p is that state's p - 2067 on the field (p - 2066 in a fight, P+1; one less after 087's visit). A `--boot` drive presses Start on the title at
frame 198 (`n:198,s:1,...`; 133 before the power-on). The power-on needs the SPC: with `CT_NOAUDIO` the run boots scene 0
lit at once and keeps its own (earlier) frames. A `--scene 433` with `--loadwram`, `--loadstate`, `--at`, `--newgame` or a test harness is still the plain
cold start.

### shadow-attract (`ct.exe --shadow --frames 9000`, the routine-level shadow)

The routine-level shadow (docs/SHADOW_PROPOSAL.md, phases S0 and S1's field VM). The oracle plays the attract demo
from power-on under the logical rule; at each call to a registered routine the harness runs our C function on a copy
of the oracle's WRAM and compares, at the return, all 128 KB (less the pushed stack bytes, and C3/0002's workspace for
the VM handlers, as `--sweepops`) and the registers the caller reads. Registered: C1/AF22 (`battleRngBase`; 92 calls,
A's low byte and X), C0/ACFD (`CtBuildVelocityPriority`; 3150 calls), C1/DC64 (not reached by the attract), the 211
field-script opcode handlers of `g_ctVmOps` through `CtFieldRunnerOne` (the IP back in X and the carry), and the battle
AI's walk C1/AFD2, its 41 condition handlers and the commit C1/8C3E, run whole (`CtBattleAiWalkWhole` / `CondWhole`).
146388 calls reach 116 of the 281 entries; 0 mismatched (the pin of 2026-10-22; 30100 calls and 99 of 257 entries
when the check was written). `skipped` counts handler bodies another handler runs
as a subroutine with the same X and Y (op 95's C0/5410 inside op B6), graded at the caller's entry; `unported` counts
the cases `CtFieldRunnerOne` traps (the sound posts E8/EA/EB/EC, some FF and 83). Needs only the ROM. Eight declared
mutations (`--mutate shadow-attract`) all turn it red: the RNG cursor, the draw in A, X's high byte, op 10's jump
base, op 2D's carry, the $01F0 staging of the move-toward-an-actor body, C0/ACFD's velocity store and the AI commit's
$B242 record. Re-pin only a change in the counts with
mismatched still 0, after confirming the oracle's run itself changed.

### playthrough-legs-vs-rule-cartridge (`python tools/playthrough.py cmp all`, the playthrough)

One route from power-on (an erased cartridge) to the end of the game, `tools/playthrough/route.txt`: the rule cartridge's
pad in the `--btnscript` grammar, cut into legs (`## 06_marle -- note`). Each leg starts from the cartridge's state where
the previous one ended -- the tool plays the route from power-on itself and keys the states (saves/playthrough/) on the
route and the oracle's source, so nothing is downloaded -- and is played on both sides from that state: the port seeded with
its WRAM and SPC, the same pad one frame later as the walkscript's raw `H` tokens. Graded per leg: the chains of the
location, the storyline, the party, the gold, Crono's HP and the control byte, and the leg's last picture against the
port's frames -6..+6. A DIFFERENT leg is a residual to fix (its line is pinned, as everywhere in the suite); `diff <leg>`
writes the picture comparison. Writing legs: `try <leg> "<pad>"` (the picture in build/_playthrough/try.png), `walk <leg>
"<prefix>" <x> <y> [--exit]` (tools/walkto.py from that point), `scene <leg> "<prefix>"` (a scene played by its message
boxes: an A only when one waits, a few frames in -- a fixed-cadence A turns a frame's difference into a box's). A fight
the walk meets is played by tools/battle_pilot.py's Pilot; its first frame is kept in build/_playthrough/fight_start.state
(and the pad that led to it in `.pad`), and a try lasts at most 20 minutes (`PT_FIGHT_WALL`; the pilot's own `--wall`):
a fight that goes wrong is tried again from that state with `battle_pilot.py`, never from the leg's start. The route is the work of many sessions: it grows leg by
leg, and every leg added is a stretch of the game the port is graded on from then on.

The oracle's key (tools/playthrough.py `oracle_source_sha`, since 2026-12-18) is the text of the files ct_oracle is built
from and the headers they include, without comments and blank runs, plus only the enumerator values that code uses and
without the headers' declarations of names nothing else in it has (prototypes on one line or more, `extern` variables,
types of pointers to functions, `CT_` macros): a comment, a reindent, a name added to a header (field_vm.h, battle_ram.h,
... are in the closure through harness_probe.c) or something of the port's declared in one (scene.h, ct_vm.h, move.h ...)
leaves every state and cartridge run valid; a used value, a declaration of a name the closure uses, or any code change
replays them. A key made under an earlier form (src3, which dropped only the one-line prototypes; src2, which kept every
prototype; the closure's bytes, or the binary's) is accepted once and rewritten, so a change of form replays nothing; and
build/_playthrough_oracle_keys.json remembers the src3 and src2 keys this clone saw under each key, so a state a branch
made under its own older key is good on main and the other way round.

Every leg's line is pinned (01-137 since 2026-11-11; 123-137 were in the count alone until then), and
disasm/notes/playthrough_leg_ledger.md says, leg by leg, why a DIFFERENT one differs: timing in a named class, or a port
difference still open. The legs from Crono's fall to his return (123-136) are where the lead is another character's object:
123, 124, 129, 132 and 136 end on the cartridge's picture only because the host draws the lead with that character's own
sheet (field_sprite_prio_and_player_gate.md sec. 7).


### playthrough-branch-side-quest-ozzies-fort-vs-rule-cartridge (`python tools/playthrough.py cmp 137b_ozzies_fort,137c_ozzies_fort_flea_plus,137d_ozzies_fort_super_slash,137e_ozzies_fort_traps`)

The first side quest a leg enters (ROADMAP G1): a branch of leg 137 that takes the Epoch from the End of Time to 600 A.D.,
lands by Ozzie's Fort, presses A on its entrance and plays Ozzie's welcome to the hall. Graded as every leg; SAME on the
port's own clock and on the cartridge's. Two more legs go on from it, each a branch of the one before: `137c` (up the
hall into 0B7, Ozzie's scene, the fight with Flea Plus won by attacks alone) and `137d` (0B2 and the guillotines, 0B8 and
the fight with Super Slash), then `137e` (0B3, Ozzie's scene on the walk, the door into 0B4); all SAME on both clocks,
every chain on the same frames. The four lines are also in the two
whole-route checks (`cmp all`: 143/171 and, on the cartridge's clock, 171/171 -- those totals follow from adding four
SAME legs; `cmp all` itself was not run again). The
legs, stretch by stretch, and how the world's entrance list was read: disasm/notes/playthrough_leg_ledger.md, "Side quests".

### playthrough-branch-side-quest-ozzies-fort-last-party-vs-rule-cartridge (`python tools/playthrough.py cmp 155b_strong_party_to_ozzies_fort,155c_fort_flea_plus,155d_fort_super_slash,155e_fort_traps,155f_fort_last_stand,155g_fort_ozzies_end`)

Ozzie's Fort from end to end with the route's last party (ROADMAP G1): five branch legs off leg 155 -- the way there
(leg 156's opening, then the Epoch to 600 A.D.), Flea Plus, Super Slash, 0B3's rooms, and 0B4's fight with Great Ozzie,
Super Slash and Flea Plus played by `tools/battle_pilot.py`; a sixth, `155g`, plays the fort's last room (0B5). All SAME, every chain on the same frames. The six lines are
also in the two whole-route checks (149/177 and 177/177, by addition; `cmp all` was not run again). The party of leg 137
lost the last fight on the cartridge, which is why the fort is played twice: disasm/notes/playthrough_leg_ledger.md,
"Side quests".

### playthrough-branch-retinite-vs-rule-cartridge, playthrough-branch-retinite-on-the-cartridges-clock (`python tools/playthrough.py cmp 137i_retinite_marle_ayla [--clock]`)

Fiona's Villa side quest, the fight in the Sunken Desert's last room (ROADMAP G1): branch leg `137i`, from 137h's end --
the party exchange (Marle, Ayla, Crono), the walk into the pincers' zone, Retinite won by `tools/battle_pilot.py`
(`PILOT_SOFT`: Marle's Ice whenever the target's `$3E` is not 7F; `PILOT_BUFF`: Haste), the rewards and Ayla's box.
SAME on both clocks, the end picture 0 px. The line is also in the two whole-route checks (152/181 and 181/181, by
addition; `cmp all` was not run again). Mutation: the AI's element condition 15 (C1/959A) inverted -- the parts never
take the water reaction. Re-pin only when the leg's pad changes in the route. The fight's rules, read off the AI
scripts: disasm/notes/playthrough_leg_ledger.md, `137i_retinite_marle_ayla`.

### playthrough-branch-fiona-robo-stays-vs-rule-cartridge, playthrough-branch-fiona-robo-stays-on-the-cartridges-clock (`python tools/playthrough.py cmp 137j_fiona_robo_stays [--clock]`)

Fiona's Villa side quest after Retinite (ROADMAP G1): branch leg `137j`, from 137i's end -- the exchange (Robo for
Crono), the way out of the Sunken Desert (0A1's ladder, 0A0 running), 1F1, Fiona's Villa, Robo stays, 1F1 again. SAME
on both clocks, the end picture 0 px. It pins the world loader's order: C2/26D6 (the story page's flag block into
`$1BA7`) runs before the loader C2/2C1D, whose C2/2DE1 picks the extra palette's row on 1F1 by `$1BA8` bit 7. Mutation:
the two rows swapped in `owBlackOmenArt`. The line is also in the two whole-route checks (155/184 and 184/184).
Re-pin only when the leg's pad changes in the route. disasm/notes/overworld.md, playthrough_leg_ledger.md.

### playthrough-branch-fiona-shrine-and-red-gate-vs-rule-cartridge, playthrough-branch-fiona-shrine-and-red-gate-on-the-cartridges-clock (`python tools/playthrough.py cmp 137k_fiona_shrine_campfire,137l_lucca_red_gate [--clock]`)

The end of Fiona's Villa (ROADMAP G1): `137k` -- the Epoch to 1000 A.D., Fiona's Shrine, Robo back, the campfire --
and `137l` -- Lucca through the red gate to 990 A.D., the machine's password (L, A, R, A on the live pad), Lara saved,
the morning. SAME on both clocks, the end pictures 0 px. Mutation: op 38 (C0/6706, L held) on R's bit -- the password
is not read. Both lines are also in the two whole-route checks. disasm/notes/playthrough_leg_ledger.md.

### leg-sound-touch-counts-into-an-exits-fade-vs-cartridge (`python tools/leg_sound_cmp.py touch-counts-into-an-exits-fade`)

The sound commands of leg 137j's first 700 frames, the cartridge's against the port's: 25 on each side, none
differing. The last three are the exit object's touch function (`E8 FF`) in 0A1, run on three visits while the lead
walks over its tile -- the third inside the exit's fade, which the port's own rule used to drop. Mutation: that rule
back. disasm/notes/field_touch_preempt.md sec. 12.

### shadow-route-magus-fight (`ct.exe --shadow --btnfile tools/shadow_routes/magus_fight.btn`, a route)

The shadow's first route (docs/SHADOW_PROPOSAL.md, S2). The oracle boots with a public battery save,
`saves/public/fantasyanime/ctsave07-azala.srm` (`CT_ORACLE_SRAM`; the 51 public saves under `saves/public/` are
gitignored, and `SOURCES.md` / `SHA256SUMS` there say where each came from), loads slot 1 (Magus' Castle) and plays the
route file for 16270 frames: down the dark stairway (the Vamp ambush, fought by attacking), up into Magus's hall, the
summoning, and the fight, attacked until the party falls. Every timing is this project's, written leg by leg with
`tools/shadow_route.py`. 348503 calls reach 107 entries, 0 mismatched (the current pin; 88644 calls and 87 entries when
the route was first written); it grades what the attract cannot reach, C1/DC64's hit roll (11 calls) and AI conditions
08, 0B, 11 and 18. Ten declared mutations turn it red, the first of them the hit roll's `$18` record. The route is frame-timed
under the logical rule: a change in the counts with mismatched 0 means the oracle's run changed; re-pin only after
confirming that, and the last line's location (`00AC`) says whether the route still ends in the fight's room.

### shadow-route-menu-items-equip (`ct.exe --shadow --btnfile tools/shadow_routes/menu_items_equip.btn`, a route)

The shadow's menu route: from the same save, the X-menu's Item screen (four Tonics on Crono) and Equip screen (the Flint
Edge in place of the Slasher and back, the first helm and armour candidates), 3360 frames, quick tier. It grades the
inventory routines C2/8791 (4 calls) and C2/87D5 (8) on all 128 KB, A and X. Its first run found a port defect: C2/87FA,
the inventory's find, records the slot it found in `$04C7` and zeroes `$04C8`, which `mInvFind` did not (now fixed with
the 256-slot scans and the add's 8-bit sum, menu.c). Four declared mutations turn it red, among them the `$04C7` record
and the remove's emptying of a slot's id.

### field-battletest-gato (`Belthasar.exe --battletest`)

The battle-infrastructure phase-1 end-to-end check (op 0xD8 → the C0/1770 transfer
consumer → C0/024C/0617/0557 staging → the battle module boot → the ROM's own
C1/8357 debug instant-end → op-0x16 victory branch → Silver Points). It seeds the
whole VM from the pinned oracle capture `saves/battle_re/gato_t0.raw.wram` (raw
128 KB WRAM, f145 = the last frame before the GATO cutscene sequence) and verifies
**countable signatures** against the oracle's staging capture (`gato_t2.raw.wram`):

- staging 18/18: the GATO slot-3 record at `$29E3` == `08 06 08 0f 04 92 00 42 01
  00 80 7f` byte-for-byte (including the live `$0F01` pose byte 04 = GATO's idle-bob
  anim-1 row 1), `$019D` = `10 80` (eligible list = obj8\*2 + terminator), `$2989/
  $2A1F` = `92/20` (the D8 operands), lead respawn cell `$0102/03` = (8,11), and the
  slot-3 back-map `$01A6` = `10`;
- stats: enemy block `$612D` id 0x92 with maxHP 76 staged from ROM `CC/4700 + id*23`
  and the name "Gato" decoded from `CC/6500 + id*11`;
- points: post-battle `$7F0052 == 0x0F` (op-0x5B `+= 15` then op-0x58 persist).

`CT_BATTLE_DEBUGEND=60` (declared in the check) fires the debug end after 60 module
frames. The `battletest: battle fN` line is engine-op-timing sensitive and NOT an
expectation; the PASS line is the pin. Needs the ROM (enemy stat/name tables).

### field-battlehud-gato (`Belthasar.exe --battletest` + `CT_BATTLESHOT`)

Pins the battle-mode HUD strip render (`CtBattleHudRender`, `src/render/battle_draw.c`,
from the strip's VRAM image; full derivation in
`disasm/notes/battle_hud_render.md`). Same GATO seed as `field-battletest-gato`;
`CT_BATTLESHOT=build/bhud_check_p0.raw` composes the field frame + draws the strip
(phase 0 = ENEMY-NAME, the default — `CT_BATTLEHUD_PHASE` unset) once the battle
resolves, dumps it (`[u32 w][u32 h][RGB]`, the same format `CT_MENUSHOT` uses), and
prints `battlehud: fnv=XXXXXXXX phase=0` (fnv-1a over the dump) — that line plus the
existing `battletest: PASS` line are the pin. Marked `"exclusive": true` since it
writes a file (the suite's other checks are read-only and run in parallel).

The composed frame also draws the **combatant STANCE** now: the battle compose
SUPPRESSES the field OBJECT sprites (the module wipes the field object arrays at boot,
`C1:CE04`) and draws the baked stance OBJs (`battleStanceRender` + `src/data/battle_stance.h`, retired 2026-12-13 -- the stances come from the pose engine;
derivation `disasm/notes/battle_stance.md`) — so the dump replays the oracle battle OAM
(Crono sword-ready / Marle ready / GATO battle pose) instead of the frozen field sprites.
This re-pinned the fnv (`70D3486A → 4FA1B68A`). Implementer-verified vs the regenerated
oracle f460 fb (`tools/_gen_battlestance.py`, not in the repository; btnscript `100:8,0:452`): the 2672
combatant-OBJ opaque pixels are **0/2672 byte-exact** (and 0/2672 vs the baked color); the
BG behind aligns to the oracle at a 2px camera-scroll offset (the two capture sources
differ) with no leftover field sprites. Re-pin only after re-confirming that byte-exact
stance diff.

Pixel-truth (verified by the implementer, not re-run by this check every time): the
same C dump, diffed against the oracle targets via
`tools/_gen_battlehud.py --diffc-enemy/--diffc-cmd` (not in the repository; an additive diff-only mode; the
oracle derivation logic is untouched) — the strip is **12288/12288 byte-exact on BOTH
phases** (mean|err| 0.00, max 0; glyph-INK 1262/1262 enemy-name + 2221/2221 command;
box-interior body 10162/10162 + 8904/8904). Chrome = the full-strip opaque BG1 layer
(`ctBattleHudBg1*`, baked from the BG1-only oracle render `PEEK_ISOBG=0`) with the
BG3 text drawn on top — see the dossier's Q2/D4. Phase 1 (COMMAND) is exercised the
same way with `CT_BATTLEHUD_PHASE=1` but is not pinned in this check (one argv+env
per check can't produce two phases' output from a single run); re-run manually to
re-verify phase 1, or add a second check if that becomes worth the extra
exclusive-run cost.

### Screen $0D: the ATB selector and the naming (`tools/naming_cmp.py`, `field-atbsel-*`, `field-naming-*`)

The new-game Battle Mode selector and every naming screen are ONE screen of the menu shell, $0D (op C8 $C0+ ->
C0/0CC7 -> `JSL C2:8000` mode 3; C2/E1E3's sub-states: 0 the router C2/E1ED, 2 the selector C2/E236, 3 the naming
build C2/E201, 4 the prompt C2/E209, 1 the keyboard C2/E21E). The port runs it through the same shell as the X menu
and the shop (`src/app/field.c`, `menuScreen == 0x0D`), so a headless run meets it exactly as the cartridge does and has
to press through it -- the selector no longer auto-resolves under `--selftest`. Under `--newgame` the op triggers at
f13, the selector's P is f45 (first call, A dropped, f46), and an A at f60 puts the prompt up from f74: that is why
every `field-naming-*` drive starts `wait:60; a:1;`.

* The screen is drawn at the PICTURE's lines. The naming's prompt box (the bake CT_ASSET_NAMEMSG) was
  cut from the oracle's FRAME, which centres the 224-line picture in a 239-line frame (snes/ppu.c ppu_putPixels:
  line y at frame row 2y + 16), and keeps its 8-line head: src/render/menu_name_pic.c draws it `NAME_HEAD` lines up (the selector
  and the naming's windows, drawn from the ROM, are at the picture's lines by construction). Until 2026-11-13 the
  whole screen was 8 lines below the cartridge's (leg 49, Robo's naming: ink on lines 16-222 for the cartridge's
  8-214) and `tools/naming_cmp.py` compared it four thumbnail rows off to fit; it compares row for row now. The
  mutation `NAME_HEAD 0` turns the keyboard's and the selector's checks red.
* The PICTURE is graded against the cartridge frame by frame by `tools/naming_cmp.py`: `menu-naming-screen-vs-oracle`
  (the keyboard), `menu-naming-quotes-and-full-name-vs-oracle` (the two quotes, the arrows over a full name),
  `menu-naming-boot-selector-vs-oracle` (a blank cart from power-on through the selector, the prompt,
  the keyboard and the close), `menu-naming-boot-confirm-in-fade-vs-oracle` (A inside the fade-in),
  `menu-naming-marle-direct-vs-oracle` (a later naming: no selector, no prompt),
  `menu-naming-window-colour-3-vs-oracle` / `-6-` (`marle --colour N`: the same one with the window colour
  set in Config, `$2991`, on both sides: the opening, the screen and the close). These replaced the own-reference
  `field-atbsel-shot-*` / `field-atbsel-typewriter-step*` pins (CT_ATBSELSHOT is gone).
* `field-window-colours-with-no-dump-vs-cartridge` (tools/window_colours_cmp.py): each of Config's eight windows with no ROM file
  beside the game, against the cartridge in six places, with no read ct_assets.dat has no table for.
* `field-atbsel-flag-*` drive the real selector (Down or not, then A) and pin the `atbselcfg:` line C2/E24C's
  confirm prints; `field-atbsel-cursor-sfx*` its row blip and the $0D76 throttle; `field-naming-*` the keyboard's
  sounds and silences. A run that ends with the screen up prints its tallies from the menu block's frame cap.
* `CT_NAMEAS=<name>` is the harness BYPASS for runs that do not grade the screen (field-newgame-pan and the like): the
  op is stepped over at its park with the RAM the screen would leave ($2990 bit 6 from `CT_ATBSEL` when the router
  would run the selector, $299F, the name record) and no frame of the screen is drawn.

The selector's picture is the menu engine's (`CtMenuDrawAtbSel`, src/render/menu_config_pic.c; the bake src/data/atbsel.h is retired,
2026-12-14): C2/E576's display list `$FF:C429` (BG1's string 0x24 over the title characters `$FF:F008` and `$FF:F488`,
its VOFS HDMA `$FF:BA1B`; BG2's window, op 04, with window list 9's gradient), the hand at the row's node of `$FF:B7FA`,
and the description typed into BG3 by the task C2/FA49 / C2/FAA8 (the shell's typewriter, two characters a call from
the `$FF:CF3B` string, $0DC9 = 2) with C2/FAE9's upload of the strip at $5E00 to VRAM $7800 and its map cells.
Derivations: disasm/notes/battle_atbmode.md, disasm/notes/naming_screen_sfx.md.

### field-battleloop-gato (`Belthasar.exe --battletest` + `CT_BATTLE_MASHA=1`)

Pins the minimal canonical ATB battle loop (`src/core/battle/battle.c CtBattleTick`, derived in
`disasm/notes/battle_loop.md` PART 2 + the two closed ADDENDUM equations) resolving the
GATO fight by a REAL HP-kill instead of the phase-1 debug end. Same GATO seed;
`CT_BATTLE_MASHA=1` auto-presses A every frame (a PC attacks the instant its command
opens) AND suppresses the `--battletest` debug-end auto-fire, so the fight plays out.
The loop runs the ATB timers (`$AFAB+idx` −1/tick with the FD/B807 speed reload
`$B158`), opens a PC command (`$95D5`/`$95DB`/`$9609`), applies the closed damage
equation (`$AEEF` from ROM `CC/213F[0x3A]`/`CC/89C6[1]`, `base·(256−def)/256 + rand`),
HP/death, and the real victory writer (`$7F01EC=0`, C1/817A). It prints
`battleloop: victory f1949 pcAttacks=4 cronoHP=48 marleHP=36` — the victory's module frame,
the PC attacks landed and the final party HPs (the current pin; the first one, matching dossier S4,
was `victory f296 pcAttacks=6 cronoHP=44 marleHP=65`) — plus the existing `battletest: PASS` line (the field
script's op-0x16 victory branch pays the 15 Silver Points `$7F0052=0x0F`). Per-hit
damage is byte-exact vs the dossier's observed table (Crono→GATO 16/17, Marle→GATO 8,
GATO→Crono 13). Deterministic (the RNG index `$26` is inherited from WRAM=0 and the
omitted miss-roll never advances it). The victory-frame/attack-count/HP line is the
pin; re-pin via `--pin` ONLY after an intentional loop-timing/damage change re-verified
against `battle_loop.md`'s per-hit numbers.

### field-battle-{confirm-boundary,lowhp-blink-*,victory-*} (the derived-fixes round)

Five checks pinning three behaviors added in the derived-fixes round (dossiers
`disasm/notes/battle_confirm_queue.md`, `battle_hud_names_blink.md`,
`battle_hp_timing.md`, `battle_gato_idle_victory.md`):

- **field-battle-confirm-boundary** — the target-select CONFIRM must COMMIT even on the
  enemy-dispatch / span-end BOUNDARY frames (the old deferred-latch drop, "sometimes A
  does nothing"). `CT_BATTLE_SCRIPT="n:20,a:1,n:391,a:1,n:600"` enters target-select then
  confirms at the OLD span-end drop frame (f572); the per-frame commit + `battleDispatch-
  Scheduled` land Crono's hit (`gatoHP=59 pcAtk=1` — GATO 76→59, from the `CT_BATTLE_TRACE`
  stderr). A regression drops the confirm → pcAtk stays 0 → the substring vanishes. Byte-
  deterministic; re-pin only if the confirm damage legitimately changes.
- **field-battle-lowhp-blink-white / -grey** — the low-HP HP/MP-digit FLASH. `CT_BATTLE_
  CRONOHP=5` (critical, ≤ maxHP/8) + a HUD battleshot at f240 (WHITE phase) vs f252 (GREY
  phase, 12f later). The two `battleshot: fXXX fnv=` values MUST DIFFER = the 12-frame blink
  toggles (white 96744109 ≠ grey 1AD3A30C — re-pinned in the WAVE 1 computed-PC-anchor pass,
  see below); an always-grey/white regression collapses them. fnv32 render canaries (brittle)
  — re-pin the PAIR together via `--pin` after an intended HUD render change, re-verifying
  pal2↔pal3 on HP/MP only (name/bar static).
- **field-battle-victory-settle / -hold** — the victory SETTLE-IN ladder (the "stuck" fix,
  first baked in `battle_settle.h`, now gone) + GATO's dead-standing FREEZE. `CT_BATTLE_MASHA=1` battleshots at
  f1984 (victoryHold≈20, the animated C1/M1 settle keyframe) vs f2054 (victoryHold≈90, the
  held battle_end kf0/kf1). The two fnvs DIFFER = the celebration ANIMATES (settle→hold), not
  the old frozen snap; GATO renders frozen in both (the `deadStandFrame` latch). fnv32
  canaries; TIMELINE-sensitive — re-pin the PAIR if the fight retimes (settle poses were
  verified vs oracle `view_190`, Crono footprint IoU 0.95; re-pinned 1422DB73/64E28C28 in the
  WAVE 1 computed-PC-anchor pass, see below).

**Victory REWARDS sub-round** (dossiers `battle_results_window.md`, `battle_victory_rewards.md`,
`battle_tech_learn.md`) — all three drive the forest fight (`--scene 19 --battletest
saves/battle_re/forest_pre.raw.wram`, `CT_BATTLE_TRACE=1 CT_BATTLE_MASHA=1`) to a real HP-kill victory
and pin a `CT_BATTLE_TRACE` line (byte-exact vs an oracle `--monitor --writer` capture):

- **field-battle-results-reward** — the accumulated per-kill rewards from `CC/5E00` applied at victory:
  `xp=9 tp=3 gold+48 drops=1 itemBD`, both PCs `xp=9`, Crono `tpnext=2` / Marle `tpnext=7` (no learn:
  block+0x2D 5/10 > earned 3). Baseline for the two forced checks below.
- **field-battle-levelup-growth** (`+CT_BATTLE_FORCELVL=1`) — stages both PCs to L10/NEXT-XP 5 so the 9
  XP crosses → L11 with the byte-exact stat growth (`battle-levelup pc0(g=1 L=11 hp=85 …)`), vs the
  oracle forced-level-up capture.
- **field-battle-tech-learn** (`+CT_BATTLE_FORCETECH=1`) — stages both PCs' `block+0x2D` (TP-to-next-tech)
  to 2 so the 3 TP crosses → Crono learns **Cyclone** (tid 01), Marle learns **Aura** (tid 09):
  `battle-techlearn pc0(n=1 bits=80 lc=1 next=86 tid=01 list=01) pc1(n=1 bits=80 lc=1 next=46 tid=09
  list=09)`. `bits`=`$2837+cid` learned bit, `lc`=`$2830+cid` learnCount, `next`=`block+0x2D` after the
  reload+CANONICAL double-subtract (Crono Slash 90−2·3+2=86, Marle Provoke 50−2·3+2=46 — oracle
  `forest_learn2.state` both `block+0x2D`=2, `$5E5A`=0056/`$5EDA`=002E EXACT). `list=` replays the
  battle tech-list staging scan on the post-learn `$2837`, proving the learned tech stages next battle for
  FREE (composes with `field-battle-tech-cyclone-menu`). The second pin `battle-results seq=…,5:1,5:109`
  confirms the kind-5 "{name} learned {tech}!" results line is built. Re-pin only after re-validating the
  learn law vs the oracle (`battle_tech_learn.md` PART 3).

**battle-results-text-origin** (`CT_BATTLE_RENDERWRAM=saves/battle_re/bat9.raw.wram
`CT_BATTLE_RENDER_RESULTLINE=0:9`) — WHERE the reward line sits inside the results window, as opposed
to `battle-results-band-24-lines`, which grades the window CHROME and samples text-free columns only.
`renderwram: msgtext=x8..154 dy=6..15` is read back out of the rendered pixels and reported RELATIVE to
the band top, so the identical line is pinned at the opposite band position by
`battle-results-band-24-lines-bottom`. X and the advance are ROM-DERIVED: `$0234` (the pen X, set to 8
by `C2/57DF` and used as the pixel X by `C2/5DE7`/`C2/5E02`) and the `$C2:60E6` width table `C2/5E27`
advances by, whose SPACE entry (CT `$EF` → index 79) is 4, not the 5 the port hardcoded. The band-row-6
offset is an ORACLE MEASUREMENT at both positions (`forest_battle_3hetake` line 1: band 8, ink rows
14..23; `bat4_lake` line 1: band 184, ink rows 190..199) — the `$CA24` upload's VRAM row is not derived,
and the dossier says so. Three mutations killed. Re-pin only against a fresh oracle capture of the same
line, never to bless a shifted line. Dossier: `disasm/notes/battle_results_text_origin.md`.

**ATB-latch + GATO-moveset sub-round** (dossiers `battle_atb_reload.md`,
`battle_gato_moveset.md`, `battle_forest_return.md`), three checks:

- **field-battle-atb-no-double** — the ATB turn latch (`pcInTurn[3]`, the `$93EE` port).
  The double-attack repro `CT_BATTLE_SCRIPT="n:20,a:1,n:3,a:1,n:135,a:1,n:3,a:1,n:400"`
  presses A twice, then twice again; only the FIRST attack lands (`gatoHP=59 pcAtk=1`, GATO
  76→59). The old LEVEL-check re-enqueue let the second attack fire on the commit→dispatch
  tick (`gatoHP=59→27 pcAtk=2`). Re-pin only if the per-hit damage changes.
- **field-battle-gato-song-attackA** — the HOLD fight (`n:900`, GATO un-hit → attack-A +
  song). attack-A now reads enemy record #0 (pow 12): Crono 70→62 (−8, was −13 on the
  hardcoded rec#1). The SONG (type-0/power-0 tech) drains 1 via the universal min-1 floor
  (C1/DCF0-DCF6): Marle 65→64 with a "1" popup, superseding the `isTech?0` "0"/no-drain bug.
  Two `CT_BATTLE_TRACE` act-end lines are the pin. (attack-A applied 8 vs oracle 9 is a
  pre-existing enemy-physical def-scaling residual — GATO A36=0, Crono def 16 — not this fix.)
- **field-battle-gato-flurry** — the attack-B FLURRY render (CD/7B8F "several punches"). MASH →
  GATO block2 attack-B ($9877=0x34) at f811; the battleshot at f813 (rel 2, cycle-0 flash-beat
  = GS2 fist-out + white palette-flash) pins `fnv=987EFFDF`, distinct from the retract frame
  and from attack-A's single swipe (7 cycles over the 49f rear-up window). fnv32 canary; re-pin
  via `--pin` after re-verifying the flurry render intent.

- **battle-animeng-gather-attack-poses-vs-cartridge-vram** (`python tools/animeng_gather_cmp.py`) — the pose engine's
  gather of GATO's assemblies 0x11 (the up rear-up) and 0x15 (the front claw swipe's first pose) against the cartridge's
  OBJ tiles 0x68-0x9F, read from the VRAM of the recipe `battle_gato_press_action` run to each pose: 56/56 twice. It
  took the place of the comparisons the build made against the captured `battle_gato_atkfaces.h` and
  `battle_anim_add.h` (ROADMAP D7), which are gone.
- **battle-animeng-gather-idle-strike-and-stances-vs-cartridge** (`python tools/animeng_pose_cmp.py`) — the pose
  engine's gathers of GATO's idle assemblies 0x00 (rest) and 0x05 (swap), and the PC gather of Crono's strike (E3
  0x51), against the cartridge's VRAM in the recipe `battle_gato_press_action` (hold driver f395 / f460, mash driver
  f485): 56/56, 56/56, 16/16. It took the place of the comparisons the build made against the captured
  `battle_anim.h` (ROADMAP D7), which is gone. Since the retirement of `battle_stance.h` it also grades Crono's and
  Marle's stances (E3 0xC6 / 0xDA) at hold f460: their 16 tiles each against the VRAM and their 4 cells each against
  the OAM entries that name them (taking the place of `field-battle-animeng-pc-gather`).
- (2026-12-14, ROADMAP D7) `field-battle-animeng-idle-gather` is retired with the captured E3 records, windows and
  sheet `animeng_{e3,e4,sheet}_gato.h` it checked. GATO's poses are gathered the ROM's way (C1/1C4A for combatant 6,
  `CtBattleEnemyGatherTiles`) over his sheet decompressed from `$DF:0000`, and graded against the cartridge by the
  two checks above, the sheet itself against the cartridge's `$7F:8000`; his idle cadence is the cartridge's picture
  in `battle-picture-seq-gato-idle-vs-cartridge`.

### WAVE: ANIM-ENGINE PORT STAGE 1 (GATO idle/walk/facings from the real E3 pose engine)

Dossiers `disasm/notes/battle_anim_engine.md` (§B.1 + ADDENDUM 1 = contradiction C1 resolved) +
`battle_animeng_{script,builder,tiles,corpus}.md`. `battleGatoRender`'s idle + facing branches now
run the REAL enemy pose engine (`ctAnimengPoseIdx` tick → `$967B` → `ctAnimengGather` sheet gather →
`ctAnimengGatoBlit` compose), driven then by `animeng_{e3,e4,sheet}_gato.h` (now gone), RETIRING `ctGatoIdleTrajV2`
(kf6/kf7) + `battle_gato_faces.h` (now gone). GATO's idle emerges as the E3 assemblies
`idx04/idx03/idx04/idx05` (period 120, 87f rest / 33f swap — the oracle STEADY idle, confirmed on
`gato_noatk` + `gato_inbattle`); the walk facings emerge as their own leg-cycle assemblies (LEFT
`idx08/07/06/07`, RIGHT `idx0B/0A/09/0A` — corpus §3.1 walk poses matched 12/12). SIX GATO-idle fnv
canaries RE-PINNED (`-lowhp-blink-white/-grey`, `-crit-flash1/2`, `-victory-settle/-hold`) + the TWO
walk-facing canaries (`-gato-facing-left/-right`): the retired bake collapsed the rest phase into a
single `idx00` pose + a SYNTHETIC uniform ±1px dy-bob, while the engine renders the real per-cell
assemblies + their real gathered tile stream (each validated 48/48 VRAM + 12/12 OAM vs the oracle).
The swap-cursor idle frames stayed BYTE-IDENTICAL (`-pc-approach-early/-late`, phase 90/99 = swap
cursor, unshifted), confirming the engine is byte-exact where the bake was faithful — the shifts are
all the sanctioned bake→engine improvement, NOT a wiring regression.

### WAVE 1 (dissolve gate/palette, battle camera, computed PC anchors, op-0xD9 handoff)

Dossiers `disasm/notes/battle_death_dissolve_gate.md` + `battle_entry_camera.md`. Five
GATO-fight fnv canaries above (`field-battlehud-gato`, `-lowhp-blink-white/-grey`,
`-victory-settle/-hold`) were RE-PINNED in this round: `src/app/field.c` replaced the baked
absolute Crono/Marle stance anchors with a COMPUTED anchor (`battlePcAnchorDelta`, gone since: a member draws at his live foot; the same
`16·rel+fine+extent` law already used for the enemies), and `src/core/room/ct_vm.c`'s op-0xD9
(MOVEPARTY) handler now keeps each PC's WRAM position mirror (`$1800/$1880`) genuinely live
during a scripted walk (previously only the interactively-controlled lead got this, so a
follower's mirror went stale mid-walk) plus a per-frame arrival check (previously gated on
the issuing object's own script cadence, letting a follower overshoot its target tile). The
GATO fight's staged PC tiles are now byte-exact vs the oracle (was: Marle co-located with
Crono, ~39px off — see `field-battle-gato-staging-handoff` below); a residual few-px
SUB-tile offset (the D9 mover's exact landing precision, not yet byte-exact vs the ROM) is
what shifted the 5 fnvs — visually re-verified sane, not a wiring regression. New checks:

- **field-battle-forest-lastkill-dissolve** — the FIGHT-ENDING enemy must dissolve (dossier
  `battle_death_dissolve_gate.md` PART 1: the stand-vs-dissolve gate now keys on the enemy's
  ROM anim-set byte, `$E4/F600+id*10+4`, not the old "another enemy still alive" position
  gate that wrongly made the last Hetake stand). A MASHA forest fight battleshot at f1425
  (kill+18f, inside the dissolve dither window) must show the red/orange+white dither
  pattern, not a static idle mushroom.
- **field-battle-gato-staging-handoff** — `CT_BATTLE_STAGEDBG=1` on the GATO fight pins
  Marle's staged tile at `rel(0B,06)` = `(11,6)`, matching the oracle exactly (was `(08,08)`,
  co-located with Crono). Guards the op-0xD9 WRAM-mirror-sync fix.
- **field-battle-forest-camera-composite** — the arena-origin battle render camera (dossier
  `battle_entry_camera.md` D.1: `camx=$1D0A·8, camy=$1D0E·8` during `battlePhase`, replacing
  the player-follow camera that previously kept running through battle on a stale position).
  Exercised via a GENUINELY INTERACTIVE forest entry (`--loadwram` + `SDL_VIDEODRIVER=dummy`,
  NOT `--battletest`, which resolves synchronously and never sets `battlePhase`) using the new
  `CT_BATTLESHOT_FIELD[_AT]` hook (self-exits once armed, so the check terminates
  deterministically). Confirms the 3 Hetakes + Crono + Marle composite ON the forest terrain.

### field-menutest-gato (`Belthasar.exe --menutest`)

The X-menu phase-1 end-to-end check (the C0/18D9 X edge → the C0/192F gates
`$011F!=0 && $0162==0 && $0110==0` → 15-frame entry fade + the C0/011B save block →
the mode-1 main screen (`src/core/menu/menu.c`) → B → the C0/1A03-style restore → 15-frame
resume fade). Seeds the VM from the same `saves/battle_re/gato_t0.raw.wram` capture
(scripted X at f0 — the ROM polls buttons at C0/00A1 BEFORE the VM pass at C0/00BF,
and the seeded gato script E3-locks explore on its first VM visit). Verifies:

- panel DATA against the oracle menu observation (`m1_gato_menu`): Crono LV1
  HP 70/70 MP 8/8, Marle LV1 HP 65/65 MP 12/12, from party `$7E2980-82` + the char
  sheets `$7E2600+id*0x50` (`+3/+5/+7/+9` HP/MP words, `+0x12` LV);
- TIME 08:28 (`$7E0400-06` play clock, HH:MM per the C2/F28E display rule) and
  400G (`$7E2C53` 24-bit);
- `fnv32` of the composed menu frame — a render canary over OUR reused chrome/font
  (the ROM menu's own BG tiles are an open question; menu pixels are not byte-exact
  by design). Re-pin only after an intended menu-render change;
- **resume byte-identical**: a press-instant vs resume-instant snapshot (player
  pos/facing/plane, camera, every actor position+facing, every VM IP, party)
  compared memcmp-equal — the menu must not perturb the live field.

No ROM needed (everything reads the seeded WRAM + `ct_assets.dat`).
`--menutest <wram> --selftest out.raw` additionally dumps the composed menu frame
for visual layout checks.

The scripted drive also asserts the two ROM ENTRY GATES (`menugate:` /
`menusavegate:` refusal signatures): screen 5 (Form) refuses when
`$0F0B + $0F0C < 2` (C2/C627 + the roster builder C2/CD2B with the `$7F01DF`
party-lock bitfield), and screen 6 (Save) refuses when bit6 of
`($0D34|$0294|$0299|$029E)` is set, `$0D34` computed at menu-open from the
location word (C2/CEDC + C2/9875: overworld or `$7F01CE` bit15 = save allowed).
On the gato field state both REFUSE, matching the oracle's `--monitor` traces
(menu_open_items.md §3.1/§4.1).

### menusave-ow-open (`Belthasar.exe --menutest` + `CT_MENUOPT=5 CT_MENUSCREEN=6`)

Pins the ENTERED Save screen render as an fnv32 canary (only the f34 fnv line —
`CT_MENUSCREEN` deliberately breaks the scripted sub-screen drives, the
`menu-ribbon-select-colors` pattern). Seeded by the same gato WRAM; the OPENED
screen itself was byte-compared at pin time against the oracle's real entered
Save screen (`saves/ow_w0.state` + X, Right×5, A — regen recipe
`tools/_gen_menuchrome_save.py`, not in the repository): chrome, save CGRAM palettes, the per-window
16-step 5-bit COLDATA ramp (`ctMenuSaveGrad5`), the windowed-half-color-math dim
of the non-cursor bands, and the hand ink box are byte-exact; the slot
summary-text glyphs are the documented 8x8-font boundary (the ROM rasterises
through C2/EF65's VWF). Re-pin only after an intended save-render change,
re-verified against the oracle captures.

### camera-reenter-scene5 (`Belthasar.exe --scene 1 --reentertest 5`)

`--reentertest N` drives a REAL door transition (pendKind=1 — the same at-black
block + `camX = px-128` scroll re-seed as an overworld entry, pendKind=3) from
single-screen scene 1 into a chosen destination scene N, using N's own spawn as
the arrival. It pins that the scroll camera RE-CENTRES on scene entry: entering
multi-screen scene 5 (Leene Square, W=768) at spawn (344,512) must produce
`cam(216,400)` so the player lands on-screen at (128,112). The pre-fix bug left
`camX` holding scene 1's stale value → `cam(440,400)`, player off-screen at x=-96
(only visible in a MULTI-screen scene; the `$1D1A` clamp masked it in single-screen
rooms, so `worldtest`'s Truce-market entry never caught it). Not an fnv pin (the
fair has ambient NPCs) — it pins the camera coordinates; re-pin only after an
intentional, oracle-validated camera-model change.

### field-battle-forest-return (`Belthasar.exe --scene 19 --loadwram … + CT_RETURN_PROBE_AT`)

The INTERACTIVE post-victory RETURN (battle_forest_return.md ADDENDUM AD.5) — the
check the headless `--battletest` path structurally cannot host (it never runs the
per-frame field resume). Boots the genuinely-interactive forest fight
(`forest_pre_wrapped.lakewram`, battlePhase path), mashes to victory
(`CT_BATTLE_MASHA`), and `CT_RETURN_PROBE_AT=120` snapshots the field 120 frames
after the resolve, printing `returnprobe: fN explore=E placed=P placed_enemies=X
fieldfnv=F` then exiting. Pins: control restored by the regroup script's own `E3 01`
(explore=1), the 3 dead Hetakes epilogue-dead-marked and gone (placed=2,
placed_enemies=0), and — by the probe firing at all — no post-battle hang (the
pre-fix engine deadlocked forever). Seeded by the derive lane's forest capture;
re-pin the fnv only for an intentional field-render change.

### field-battle-crit-flash1 / -flash2 (crit double-flash, battle_timing_audit.md §2)

Crono's 0x01 crit is a DOUBLE slash: two whole-screen washes at rel+50 (primary
strike, ~7f fade) and rel+91 (second slash, ~15f fade); rel+87 — the old,
refuted single-flash pin — is dark between them. Forced crit (`CT_BATTLE_CRITRATE=255`)
+ a fixed confirm script dispatches at f185; the two checks pin the shot fnv at f235
(rel+50) and f276 (rel+91). Re-pin only with a brightness sweep re-showing the two
onsets. (Since 2026-12-19 the washes in these pictures are the crit script's own palette records, not a render lerp:
see the next check.)

### battle-crit-flash-palette-records-vs-logical-oracle (`python tools/crit_flash_cmp.py`)

The crit's two washes are palette-effect records 8/9 (`$7E:0580`) that role 8's `80 12 A0` / `80 12 A8` stage
(C1/621B -> D1/F74D) and FD/E39C runs on the live page `$7E:2200` (disasm/notes/battle_crit_flash.md). On
battle-pc-crit-vs-logical-oracle's scenario (cartridge `bat3crit.state` under the rule; port `forest_pre.raw.wram` on
scene 19, crit rate 255; both recipes in `tools/fixtures/battle.json`), each side aligned on its own `$A013` rise, it
pins the records every frame rel 0-200 (201 / 201 identical), the frames they run (rel 50-57, 87-102), the footprint
(BG words $10-$7F) and the BG page on every live frame (24 / 24 identical). The page is not graded outside those
frames: the two fights' forest colour animation (words 17-19) runs at another phase. Re-pin only with an
oracle-validated change to the records or the page.

### battle-oam-builder-on-the-cartridges-wram-vs-oracle (`ct.exe --battleoamrom`, the fight's OAM builder)

Step 0 of disasm/notes/battle_oam_build.md: src/render/battle_oam.c (the ROM's CE/F066 park + CF/E83A compose, check-only)
run on the CARTRIDGE's own WRAM at every compose of the rule's attract at f7700 (the 087 Ice Sword fight, recipe
`saves/attract_087_ice_f7700.state`, tools/fixtures/attract.json) builds the shipped `$0710-$091F` byte for byte:
`0 differ` over 217 composes, and a coverage line (cells, number rows, effect objects, shadows, afterimages, front
entries) so a run that stops laying a kind of piece fails. It grades the builder's derivation, not the port's battle
state (tools/battle_oam_cmp.py does that, with a work list). Re-pin only with a builder change that keeps 0 differ.

### battle-oam-fx-frames-and-number-rows-follow-the-main-loop-vs-rule-cartridge (`tools/battle_oam_cmp.py marle-heal`)

The port's state, built into the fight's OAM by the same builder at each NMI head, against the OAM the rule's cartridge
ships (GATO's arena, Marle's heal and GATO's attacks; tools/battle_ab.py's drive from `saves/battle_re/gato_wait.state`):
1220 of 1221 frames identical, the one left the boot's first upload (battle_oam_build.md sec. 5 item 1). Pins items 4 and
5: the compose's copy takes the effect objects' animation bytes and ShowDamage's bytes as the main loop found them
(battleOamMainLoopHead), and ShowDamage's second visit lays the number rows in WRAM as C1/5B49-5CBD does. Its twin
`battle-oam-cell-offsets-follow-the-action-poses-vs-rule-cartridge` (gato-attack, 1020 of 1021) also pins item 7 (`$993C`
the frame before's). Re-pin only with fewer differing frames, each change explained from the cartridge.

### battle-oam-attract-fights-front-flags-and-afterimage-steps-vs-rule-cartridge (`tools/battle_oam_cmp.py attract`)

The same grading over the attract's three fights (0AD, 07D, 087; the cartridge from `saves/attract_cena_inicial_rule.state`
under the rule, the port from `--scene 433`, each fight laid by an exact-match vote): 373 / 374, 627 / 628 and 531 / 532
frames identical, the one left in each the boot's first upload (item 1). Pins battle_oam_build.md sec. 5 items 8, 9 and
11: the compose's copy takes the draw list's front flags `$A5CD` and presence `$96F5` from the tick's head (ops 27 / 28
are the script's, after the compose), the afterimage's countdown `$AB88` steps at the compose's place in the frame
(after the recorder, before the script), and an effect object a script teleports keeps its old point in the copy.
Re-pin only with fewer differing frames, each change explained from the cartridge.


### battle-pieces-vs-built-oam-through-vram-and-cgram (`tools/battle_pieces_cmp.py gato-attack attract`)

Step 2's measurement (disasm/notes/battle_oam_build.md sec. 7), port only: with `CT_BATTLE_PIECESCMP=1` Belthasar lays,
for every fight picture and each class of piece alone, the pieces the painter recorded against the port's built OAM
(the image the NMI shipped; entries 0-3 from the host's bracket / hand latch) drawn through the port's OBJ VRAM image and
its shipped CGRAM. GATO's attack (seeded with the cartridge's VRAM, as tools/battle_ab.py vram=True) and the attract's
three fights: enemy, effect objects, number rows and the cloud identical on every picture (the hand too, but only through
the GATO seed's field VRAM); PC cells, the
afterimage, the ground shadow and the bracket a PINNED RESIDUAL (tiles only: the VRAM image has no PC group-0 uploads
and no boot UI tiles; `--oracle` shows the pieces equal the cartridge's own OAM + VRAM + CGRAM). Re-pin only when a class
moves toward identical or a piece's source is switched, each move explained.

### battle-pieces-roly-dissolve-from-the-oam-vs-rule-cartridge (`tools/roly_dissolve_cmp.py --oam`)

A corpse's dissolve drawn from the OAM (disasm/notes/battle_oam_build.md sec. 9): scene 119's ambush (recipe
tools/recipes/fxr_roly_s119.json, the Roly Rider dies at the port's f949) with the fight's OBJ VRAM image on (the WRAM
seed given the battle state's VRAM, `CT_SEED_VRAM`), so the NMI ships CD/3ED2's level packets into the image
(fight_obj_vram.c battleObjDissolveLevels) and the corpse's pieces take their entries' tiles. Every picture -2..+45 against
the rule's cartridge in an 80 x 80 box around the corpse: 0 px; the corpse's 344 pieces from the OAM, none left the
painter's, and the painter's own pixels equal their entries' (CT_BATTLE_PIECES_SRCTRACE). Before the packets the OAM
path drew the corpse whole (31 of the 48 pictures off, up to 628 px). One packet a level (a type-1 corpse); the
multi-packet corpses are the field-picture checks of legs 137 and 143. Re-pin only with a picture change measured
against the cartridge.

### field-battle-miss-forced (physical MISS presentation, battle_miss_evade.md)

The physical to-hit MISS (`C1/DC64`: miss iff `hit×100/evade < rand(0..99)`, hit =
attacker block+0x3A, evade = target block+0x3B). `CT_BATTLE_ENEMYEVADE=255` (a test
hook mirroring `CT_BATTLE_CRITRATE`) forces every alive enemy's staged evade high so
Crono's first physical MISSES GATO deterministically. The `battlemiss:` line pins all
four presentation laws at once: `tgtHP=76(dmg0,flat)` (no HP write — `C1/EC39` zeros
the display-only stage), `missPopup=1` (the "MISS" glyph, OBJ tiles 0x19A/0x19B pal0
via `C1/E8E2`, instead of a damage number), `hurtPose=0`+`flash=0` (the victim gets no
hurt-flash/knockback — it stays idle), `span=125` (the attacker's full swing still
plays; the turn is consumed). The when-hit counter is not armed (dmg=0 never reaches
`battleApplyDamage`). CRUCIAL: the hit roll draws `$26` only when a miss is possible
(`hit<evade`); every normal fight has `hit≥evade` → no draw → `$26` unperturbed → all
other battle pins stay byte-identical (this check adds a miss WITHOUT moving a pin).
f305 = the first-miss span-end (shares the mash cadence/intro with field-battleloop-gato
— re-pin together if that timing changes). The glyph pixels are separately pixel-verified
byte-exact by `tools/_gen_battlefx.py --verify`, not in the repository (119/119 opaque px vs a forced-miss fb).
Seed `gato_t0.raw.wram`. Re-pin only after re-verifying the miss law + presentation.

### field-battle-pc-approach-early / -late (Crono runs to the victim)

The PC physical-attack APPROACH mover (battle_pc_approach_facing.md PART 1): Crono's
swing travels to the victim at 2px/f on the CC/F494/F594 track primitives (read from the ROM's
tables directly, battle_ai_interp.md §11b; the baked `src/data/battle_tracks.h` is no longer used), stops adjacent (victim foot+8), strikes, springs home 4px/f.
Forest MASHA fight, first attack dispatch f168 (32px LEFT): shots at f172 (rel 4,
offset 26px out) and f181 (rel 13, 8px out) pin two DISTINCT mid-travel frames — the
travel itself (the old baked hop drew one fixed position). The C1/5480 grid
pathfinder stays the dossier P1 OPEN (dominant-cardinal form implemented).

### field-battle-gato-facing-left / -right (GATO turns while walking)

GATO's four directional pose sets (battle_pc_approach_facing.md PART 2), selected per
mover segment by `mvFacing = ctBattleFaceTab[bearing]` (the C1/37E9 $96DE stamp) and
drawn then from `battle_gato_faces.h` (the oracle facing captures verbatim; now gone, the pose engine draws him) at his
live foot. HOLD fight (no input): he attacks Marle to his right (f2830, facing 3)
and returns leftward (f3080, facing 2). MASH fights never walk (when-hit counter),
so every older pin is untouched by construction. DOWN (facing 1) remains the
committed idle bake; the within-facing walk-cycle tile stream is the P4 boundary.

### field-battle-song-pose-and-notes (GATO's singing pose and the notes; was field-battle-song-spotlight)

The song tech ($9877=0x10), mid-hold (`strike#2+85`): GATO's front singing pose with its sway and the up-to-5 note
sprites (battle_song_spotlight.md). The battleshot composes the combatants and the action feedback on black, so the
spotlight is NOT in this hash: since 2026-10-07 the spotlight is the arena's own colour math (`CtBattleFxLayerCompose`,
src/app/field.c -- the song program's BG3 beam on the SUB screen added to BG1/BG2 over lines 0-160, the room's palettes
faded under it), and `battle-gato-song-spotlight-is-the-arena-colour-math-vs-rule-cartridge` grades it against the
cartridge (tools/gato_song_cmp.py). Until 2026-10-24 this check was named for the spotlight and its notes still said it
pinned the cone; it was renamed to what it grades (docs/MUTATION_AUDIT.md).

### field-scene120-lucca-e0-fadechange (op-0xE0 fade-changeloc, the "She's Princess Nadia!" loop)

Pins the canonical op-0xE0 model (field_op_e0_fadechange.md): stage $0112-$0116 +
latch $0117.bit7 + fade $0119=0x0F + PARK-ON-OP (ROM C0/3AB7 ends TYX/CLC; the
C0/5AB1 runner stores the ip on CLC), with the commit raised by the per-frame drain
(C0/0C8A -> locChange at fire+16). Scene 120 (Guardia Castle 600 corridor), flags
storyline=0x10 + glb[169]=0x02 (`saves/s120_lucca_flags.bin`), player placed at tile
row Y=11 (`--at 600 184`) — obj0's op-0x22 PC-tile mirror (loc[9]/[10]) arms obj17's
branch-B gate, the Lucca "Crono!".."She's Princess Nadia!" cutscene plays under an
A-mash walkscript, and its `E0 6C 02 00 00` must FADE-CHANGE to scene 108 (expect
`changeloc: scene 120 -> 108` + `selftest: scene 108`). Pre-fix the engine skipped/
deferred the E0 and the autorun JUMPBACKed into the dialogue forever (the reported
loop). Deterministic (f957 both pin runs). Re-pin only if textbox pacing or the
walkscript grammar intentionally changes.

### seq-gwarp-{80,81,82,83}-native-vs-oracle (`ct.exe --gwarpcmp`, the gate warp native)

The gate warp (op `FF 80`-`83`, bank $FD) runs native in Belthasar.exe: src/core/stages/seq_gwarp.c, its logic over the WRAM and its
picture through src/render/seq_pic.c. Each check opens it from the Telepod's state at the routine's entry (`PEEK_POKE=7F269C=81..83`
picks the other three, as the `-xlat-lockstep` checks do) and lays it against the oracle at every stop CtXlatStageFrame makes:
all of WRAM (stack and direct page included), VRAM / CGRAM / OAM from the setup's poll (frame 112), the display registers
from the first NMI's frame (114), the picture every frame, and the WRAM the `JML $C0:0000` hands the reboot. The pin is
`-- IDENTICAL`; re-pinning is only legitimate if the frame counts move (the drive or the state changed), never to absorb a
difference. Dossier: `disasm/notes/gate_warp_fd_family.md` sec. 11.

### field-telepod-latch-a-on-raised-arms-vs-rule-cartridge (`python tools/telepod_latch_cmp.py`)

Pins op 0x04/0x07 met with the caller's wait latch (`$7F0980,X`) ALREADY set: C0/6109 `BRL 61A7` polls on the op's
own operands and installs nothing. On the Telepod the pod's touch function (obj11 fn2, priority 2) parks on `04 06 36`
(Crono's fn6, the raised arms); A on the frame fn6 starts pre-empts it with fn1 (the same code, priority 1), whose own
call meets the latch and waits for the fn6 already playing. The port used to install it afresh and Crono raised his arms
twice (the user's report, 2026-10-19). Seeded by `saves/field_re/scene8_pod_latch.state` (a recipe twin of the user's snes9x
capture spliced over `scene8_gate_cutscene.state`: recipe `fxr_scene8_pod`, tools/fixtures/rest.json); the cartridge under the rule against the port from the same WRAM and SPC, six
events on the cartridge's frame plus the count of fn6 runs. Re-pin only if the capture or the drive changes, never to
absorb a difference. Dossier: `disasm/notes/call_wait_latch_preempt.md` sec. 4.

### field-telepod-lateral-touch-drops-the-lead-step-vs-rule-cartridge (`python tools/telepod_step_drop_cmp.py`)

Pins that an invoke which installs a function on the LEAD after his op B0 armed this frame's step drops it. C0/3040
`STA $1A01,X` arms the ticket and C0/9E29 copies the controller's velocity into `$1900/$1980`; the install's `STZ $1A01,X`
(op 0x02-0x07: C0/6034 / 60FD / 6199; op D9 32FE; ...) clears it later in the same event pass, and C0/A810's integrate
(AB06 `BEQ`) does not move him. On the Telepod a Left or Right press on the touch frame: the cartridge's Crono stays on
`$1806 = 3704` with a stale `$1906 = F0`; the port's host had already moved him 1 px, so his fn7 MOVETO took one more step
and obj11 left its `04 06 47` 4 frames late. Per pad (Left, Right) four events and Crono's `$1806/$1886` over 120 frames,
the cartridge under the rule against the port from the same WRAM and SPC (`saves/field_re/scene8_pod_latch.state`).
Re-pin only if the capture or the drive changes. Dossier: `disasm/notes/call_wait_latch_preempt.md` sec. 5.

### field-lead-walks-only-on-his-b0-ticket-vs-rule-cartridge (`python tools/lead_step_ticket_cmp.py`)

Pins that the free lead moves only on the `$1A01,X` ticket his own op B0 arms in the pass (C0/3040), which C0/A810's
integrate reads (AB06 `BEQ`). Three seeds of `saves/field_re/scene8_pod_latch.state`, the same WRAM poked on both sides,
Left held: Crono parked on a `B2` (C0/3543, no arm: he stands), Crono's period `$1000 = 04` (the queue build enqueues him
one frame in four: one step in four), and a song upload posted mid-walk (the step his B0 armed lands on the JSL's return
frame). The port's host moved the lead on every frame he was not scripted. Crono's `$1806/$1886` over 70 frames per case.
The port's poked countdown is one higher (its first tick from a seed runs an event pass the cartridge's first --monitor
frame does not). Dossier: `disasm/notes/call_wait_latch_preempt.md` sec. 6.

### field-scene8-telepod-touch-trigger (`--scene 8` + `CT_TRIGDBG=1`)

Pins that a CLASS-7 object (`$1100 = 07`: positioned, sprite-less, no loader op) gets
its `$0F00` activation latch **with the camera parked at the map origin**. That is the
one case C0/A947 covers and C0/A88D does not: A947's four window compares are
CMP+BMI/BPL = SIGNED on UNCLAMPED edges, A88D's are BCC/BCS on saturated ones, and the
port used A88D's form — so `$1D0A - 4` wrapped to 0xFC, read unsigned as 252, and every
class-7 object fell outside the window. Both ROM object scans gate on `$0F00` (activate
C0/1CFC, touch C0/9923), so scene 8's Telepod DEMO trigger (obj12, tile 4,4) was dead:
the reported "Crono steps on the pod and nothing happens". The `camcells` line is pinned
WITH the verdict on purpose — it is the precondition, and a check pinning only
`touchable=1` would still pass if the camera moved off the origin. Oracle:
`out_s8.state` obj12 `$1100 = 07`, `$0F18 = 80` every frame, writer `C0:A983` = the
instruction after A980 `STA $0F00,X` inside A947. Dossier:
`disasm/notes/field_trigger_latch_a947.md`.

### field-scene129-class7-action-probe (`--scene 129 --at 46 148 --play "…a:1…"` + `CT_ACTDBG=1`)

THREE fixes in one signature, all from the Manoria Cathedral report. `hit=13`: the ROM's
own action probe (C0/1CFC) now reaches obj13, the class-7 trigger at tile(2,8) — same
A947 latch as above (the sibling obj15 is the PENDANT pickup whose fn1 ends in the
naga-ette `D8 92 80` battle). `obj13 at(46,128)`: op 0x8D (C0/4C27) stores the script's
two 16-sub-pixel words VERBATIM — the −1/16 foot anchor belongs to op 0x8B's synthesised
`0xFF` low byte, not to every setter — so a tile-aligned word (`8D E0 02 00 08`,
y = 0x0800) no longer lands a row high (oracle `$1880/$1881 = 0x0800` exactly).
`fgpx=543134`: the BG1/BG2 priority-1 mask is built on the SUB-screen compose pass too;
scene 129's `screen_flags = 0xB4` puts BG1/BG2 on the sub screen, so the cathedral used
to report `fgpx = 0` and nothing could occlude a sprite (the nuns drew over the pews).
Deterministic (`[act f9]` both pin runs).

### field-scene157-fixed-sprite-prio (`--scene 157 --selftest`)

`fgskip` — the count of foreground pixels a sprite covered — went 6 → 102 when the
front/back-of-foreground decision started honouring the op-0x8E byte. `$0F80` bit 7 is
the AUTO switch: SET = the foot tile's prop1/prop2 bit 6, CLEAR = the byte's own nibbles
(`$0C01 = pv & 0x30`, `$0C00 = (pv << 4) & 0x30`, C0/4CB7-4CC8). The port read the foot
tile unconditionally with a 0x33-only override, which agrees wherever the tile happens
to say the same thing — scene 18's ticket vendor, the same `$8E = 0x23`, sits on a tile
that already had the head-front bit, which is why the wrong rule survived. Scene 157's
barman (obj8, also 0x23) sits on a tile with neither, so his head drew behind the bar's
foreground row; oracle `o157` has `$0C00 = 0x30 / $0C01 = 0x20`. Brittle-by-design pixel
canary as well as a counted one — re-pin only after an oracle-validated render change.

### field-scene240-no-pc-loaded (`--scene 240 --selftest`)

A location whose script loads NO PC draws no player. Locations 92 and 240 are pure
LOADMON cutscene maps and the ROM leaves the lead-object offset `$0197` at its 0x80
"none" sentinel (`--teleport 240 …` reports `player=UNPLACED, leadPC obj=64 [sentinel]`
and the oracle's frame is entirely black). This host renders the lead PC itself, at its
own px/py, so it needs that answer explicitly: `CtScenePlayerLoaded` (the init scan's
`found`) gates the draw. `fnv32=E5C51DC5` IS the all-black frame.

### ow-world1-colour-math (`--scene 112 --at 304 470 --walkscript "d:40,.:260"`)

Walks our own engine out of loc 112 into the 600 A.D. overworld and pins
`cgadsub=04` + the whole-frame fnv at the same camera, mover and frame number. `$0046`
is the CGADSUB shadow the overworld NMI pushes to `$2131` every frame (C2/0296) and each
world's LOAD SCRIPT sets it with ambient-VM op 0x13 at `$7F:0405` — world 0 `44` (HALF
add on BG3), world 1 `04` (FULL add), world 2 `3F`. The port hardcoded world 0's `0x44`,
so 600 A.D.'s BG3 mist and ocean composited half-bright ("the 600ad smoke looks
strange, dark"). The shadows now travel with the world snapshot (blob **fmt 5**,
`$0045-$0049`), because the load script has already retired by the time those snapshots
are captured. ⚠ The `cgadsub=` and `fnv32=` fields were APPENDED to the `selftest-ow:`
line so the older `selftest-ow: world 0` substring pins keep matching. Dossier:
`disasm/notes/ow_colour_math_per_world.md`.

### ow-era-placard-hides-while-walking (`--scene 1 --loadwram ow_w0.lakewram --walkscript "l:200"`)

Pins the era placard's SHOW/HIDE gate, i.e. the overworld's per-frame **draw list**.
`ow-era-placard-world0` only ever idles, so it cannot tell a gated placard from an
always-on one -- both are drawn on its last frame, and the port shipped the always-on one
("on the overworld, the sign placard should not show all the time"). This drive walks
into the coast and then stands still, and the signature is the whole mechanism:
`start=show`, `f45=hide` on the step whose `C2/36E7 STZ $1BF7` resets the counter,
`f228=show` when the script's own `4C F7 1B 78 0A` finally sees `$78`, and
**`showAt$1BF7=$78`** -- the op-0x4C operand itself, so the check grades the ROM's number
and not this port's frame numbering. ORACLE (`saves/ow_w0.state`, `--btnscript 40:300`):
last `STZ` at f65, `$1BF7` reaches `$78` at f185, and the OAM shadow `$7E:0700` gains the
placard (`FC C0 AC 31`) on that same frame -- 185-65 = 120 = `$78`. The frame COUNT between
step and show is deliberately NOT pinned: it is 119 or 120 depending where in its own
2-frame op-38 cycle the object sits when the step lands, so it is not a ROM constant. The
`f45`/`f228` numbers ARE this port's timeline and are a tripwire only -- re-pin them when a
derived change to the world boot or the mover legitimately moves the whole drive, NEVER to
make a lost hide look intentional. Three mutations (drop the gate, drop the `STZ $1BF7`,
move the enqueue onto the expiring dwell) are all killed. Dossier:
`disasm/notes/ow_placard_draw_list.md`.

### ow-place-name-banner-vs-rule-cartridge (`tools/ow_banner_cmp.py`)

The overworld's place-name banner is the ROM's object, class `$5628` (world_map.c obNameBanner): the name `$1B58` written one
glyph a frame by bank C2's text engine (vwf.c) into `$7E:8621`, queued to VRAM `$1E00`/`$1F00`, six 16 x 16 pieces over
the party through the draw list. Cartridge `saves/ow_w0.state` against the port's `saves/field_re/ow_w0.lakewram`, walked
onto the Market's entrance and off again; each phase aligned on its own event. Pins the block's timeline (state, `$1B58`,
X/Y, pen, glyph count) and, on 15 frames, 0 bytes differing in the strip and frame, the direct page `$0200-$02A1` and the
block (its frame counter and the port's +3E left out), 0 in VRAM `$1E00-$1FFF`, the same OAM entries and 0 px in the
text's box. Four mutations (all glyphs in one call, no centring, no WRAM descriptors, no arrival test `$0282`) are killed.
Re-pin only against a fresh oracle measurement of the same route. Dossier: `disasm/notes/vwf_engine.md` sec. 6.

### ow-world-map-on-foot-vs-oracle / ow-party-exchange-on-foot-vs-oracle (`tools/epoch_board_cmp.py --walk-map / --walk-exchange`)

Select and Y on foot on the overworld (GitHub issue #7): the lead's poll C2/3567 stores `$027C = 6` (the world map) or,
from storyline 0x49, `$027C = 9` (the party exchange, C2/251E with mode 5). Jackie's ch24 on foot, a step down on both
sides first (it zeroes the capture's idle and placard counters, `$02B1` / `$1BF7`), then the press; graded the timeline
from the store and pictures through the screen and back, all 0 px. Each pins a one-frame residual on the way back, named
in its notes (the map's rebuild priced with world 0's rest; the exchange's song-down handshake on the SPC's tick phase).
Re-pin only against a fresh oracle measurement.

### battle-y-moves-the-windows-to-the-top-vs-oracle (`tools/battle_window_side_cmp.py`)

Y in a battle moves the strip and the windows to the other side (the battle NMI's CD/092F-0972; D1/FE4C installs the
other preset and copies the side into `$CA22`, which the port's renderer follows). On tools/battle_ab.py's synthetic GATO
fight, Y at f700 and f800 on both sides: the layout bytes (`$00F8 $EC $CA21 $CA22`) frame for frame, and the pictures'
differing frames, which must be exactly those of the same run with no press (the fight's own residual). Three mutations:
no toggle, the toggle on this frame's pad instead of the previous frame's latch, the side from `$2989` instead of `$CA22`.

### field-scene5-bottom-edge-draw-window (`--scene 5 --at 376 488`)

Pins that the draw list is the ROM's camera window and NOTHING narrower. `placed` is
already `$0F00,X`, and C0/B127 — the ROM's own draw-list gate — runs literally the same
four compares as C0/A88D against the object's TILE doubled: in pixels
`camX-32..camX+CAMW+31`, `camY-16..camY+CAMH+47`. A hand-rolled box ANDed on top allowed
only `+16px` below the camera, 31px tighter than the ROM on the one edge that shows, so an
NPC entering from below was culled until its FOOT came within 16px of the screen — by which
point ~16px of it was already due, and it popped in instead of sliding in. The fixture is
chosen so TWO objects sit in exactly the rejected band: at cam(240,352) the oracle's `$0F00`
active set is {12,14,15,16,17,21,22,23,24} and ours was missing obj24 (foot y 596, head 12px
on screen) and obj15 (foot y 623). `9 NPCs` (it read 7) is the countable; the fnv is the
canary. A camera anywhere else in this scene grades nothing — re-pin only with the same
`--at`.

### field-scene4-door-opens-on-step (`--scene 4 --at 168 111 --walkscript u:30`)

Pins both halves of the door machine. C0/9D35, inside the player-collision commit,
builds the `(row << 8) | col` index of the tile AHEAD in the direction of travel from
`$1D71`/`$1D73`, tests `$7E7000,X & 0x10` (prop1 bit 4 = the DOOR flag), and on a hit
stores it in `$015B` and raises `$0117` bit 4. collision.c carried that leg as a comment
("side-state only"), and `fieldTileFetch` never handed prop1 bit 4 back even though
`pack_collision` has always carried it (zflags bit 3 → packed z-byte bit 5). C0/0D3E is
the consumer: clear the bit, read the L1 metatile at `$015B` and dispatch on its VALUE —
0xE6/0xEC/0xEE/0xFA/0xFC — into five handlers that are each just `INC A / STA $7E3000,X`
over a fixed 2/4/6-tile block. Open = closed + 1; it is a one-shot and it never closes.
MEASURED on loc 004: `$7E320A/320B F2→F3 F4→F5`, `$7E330A/330B F6→F7 F8→F9`,
`$7E340A/340B FA→FB FC→FD` at f17, writer C0:1212, with NOTHING in the collision planes
moving. The `[door] tile(10,4) opened=1` line (CT_TRIGDBG) is the countable; the fnv is
the canary. ⚠ The host also has to seed `$1D1E`/`$1D1F` — unset, they mask every door
index to (0,0). Dossier: `disasm/notes/field_doors_occluders_decisionbox.md`.

### field-stairs-fall-camera-follows-vs-rule-cartridge (`--scene 131 --loadwram fall_stairs083.lakewram --walkscript d:200`)

A recipe twin of the user's snes9x capture at the top of loc 083's stairs, which a script has turned into a conveyor (`$7E:7000` = 0D).
Down held: the cartridge's lead falls while `$011F` is 0, and the camera follows through the momentum C0/88E5 turns
into the scroll request (the collision C0/8A6D still runs on `$0120`). Pins the port's camera steps during the fall
(38 f5, 39 f11, 3C f23, 40 f39; the cartridge's 1-2 frames later). Two mechanisms: the host runs the controller with
explore off (no d-pad; the lead integrated only while its script sits at op B0), and the collision fetch reads the
prop planes from the scene's WRAM (the host's packed copy had lost the conveyor bits). Input made by recipe
`fxr_fall_stairs083` (tools/fixtures/rest.json).

### battle-hypno-wave-rings-rotate-vs-rule-cartridge

Lucca's Hypno Wave on tools/battle_ab.py's synthetic fight (`tech 2 1`, the same WRAM on both sides). Its BG3 rings widen
by a colour rotation: the program's op 8E arms record 11 (mode 3, CGRAM $19-$1B up one every four frames, FD/E4E8). FD/E39C
runs the colour modes 1, 2, 3 and 8 in the fight as on the field; the port's battle service had left them off, and the rings
stood at the load's colours, drawn smaller than the cartridge's (worst 4714 px a frame). Pins the A/B summary (worst 1611 px:
the rings equal; ~80 px a frame and the name box's close are left). Needs gato_wait.state.

### field-defeat-holds-the-room-and-the-fight-sprites-vs-rule-cartridge

A lost fight (`$7F01EC = 1`, `$2A1F` bit 5 clear): C0/0283 goes to the defeat sequence C0/02A0, whose passes are
`JSR C0/00EB` until a button edge and then the fade -- no C0/00BF, so no script, mover, drain or draw pass, and the NMI
keeps uploading the fight's last OAM (the rule's cartridge in Yakra's room: OAM in the fight and in the wait differ in
entries 0-3 only, C0/B262's hides). The owner's F5 at the Chancellor (loc 0C6), every PC at 1 HP: pins no object
change between the ack (f2412) and f2700, the room's own colour animation going on from the ack's next frame (C0/00EB,
`$2278` a step every 7 frames -- no C0/0304 reload hold), and the f2700 frame's FNV (the party fallen, Yakra standing). Before, the VM
ticked through the wait -- the scene played on as if the fight were won -- and the field's objects were drawn standing.
Its input, saves/field_re/yakra_defeat_039.state, is a CTFS image (tied to sizeof(CtScene)) made by recipe
`fxr_yakra_scene` (tools/fixtures/rest.json) in place of the owner's F5 snapshot.

### field-battle-discards-an-open-box-vs-rule-cartridge

A fight requested while a dialogue box is open: op D8 (C0/3A83) and C0/1770 do not look at the box, and the staging
C0/024C drops it -- C0/0257-0263 `STZ $0129 / $0126 / $0127`, no close ramp; the box's script advances after the return.
The magus_scene state, a recipe twin of the user's snes9x capture (the cult's box opens by itself as the party walks
down), the request poked at f87 with
`CT_POKEWRAM_AT`: pins the three bytes cleared at f92 (the rule's cartridge, the same poke: at the poke + 6). Before, the
port kept the box through the fight and drew it over the arena -- the user's report. Input made by recipe
`fxr_magus_scene` (tools/fixtures/rest.json).

### battle-end-pc-stands-where-the-fight-left-it-vs-rule-cartridge

A PC an enemy pushed: the battle's epilogue C0/08A1-08C8 stores its field words (`$1800/$1880`) from the battle record,
so it stands where the fight left it the moment the field resumes. GATO's fight (battle_ab's seed, Crono solo): GATO's
blow leaves Crono three lines lower; pins `$1882 = 300B` at the port's ack (the cartridge's `0B30`). Before, the restored
entry page kept the pre-battle word (090B) and the lead was drawn there on the return's first frames -- the user's
"blink in the previous place". The damage number's origin is the same live position (C1/5B4D-5B6E), which re-pinned
field-battle-status-render. Needs gato_wait.state.

### battle-lost-fight-continues-vs-oracle (`tools/battle_lost_continue_cmp.py`)

A fight the party may lose (`$2A1F` bit 5, which GATO's `D8 92 20` stages) goes on after a defeat: C0/0289-029E sends it
to C0/0304, the won fight's return, the followers' regroup and the control's return included. battle_ab's enemy B6 wipes
the party in GATO's arena on both sides; every change of `$7F01EC`, `$7F03FE` and `$011F` from f800 to f1100 must be the
cartridge's (`830 01EC=01`, `967 03FE=02`, `1007 03FE=03 / 011F=01`, `1046 011F=00`). Before 2026-10-14 the port ran that
tail for a won fight only and the player never regained control. Quick tier (~7 s). Needs gato_wait.state.

### ocean-palace-aftermath-chain-vs-oracle (`tools/ocean_aftermath_cmp.py`)

From Lavos rising to the party's new leader, port against the rule's cartridge. From the user's capture before the Mammon
Machine scene (saves/field_re/pre_scene_19f.state + .lakewram: loc 19F, storyline CB), no input to f6000, then A every 40
frames to f9600 on both sides. Graded: the location chain `19F 1F4 1F5 1EE 1F5 165 1F4 182 1ED 10F 1A9`, the storyline (CD)
and the party at the end (`02 04 01 | 80 85 81 03 05 80`: Lucca, Frog, Marle, with Marle's reserve entry marked), and the
Last Village box's own timing ("A tidal wave!": its `03 08` pause, `06` 121 frames after state 7, then `07`, then `0D` with
no press). Before 2026-10-14 the port stopped black on overworld 1F4 (op 03), had no world-to-world exit, kept Crono in the
Last Village, waited for A on self-closing boxes and listed Marle twice on the exchange screen. Untiered (full run
only, ~2.5 min). The state is made by the recipe lg_ocean_palace_19f (Jackie's ch22 played through the Ocean Palace,
since 2026-10-23; until then the user's capture).

### race-step-485d-vs-oracle (`tools/race_step_cmp.py --poked`)

The motorcycle race's per-frame task `$7E:485D`, native (src/core/stages/seq_race.c), against the cartridge call by call: from the
recipe twin of the user's Lab 32 capture (saves/race_re/race_user.state, recipe `lg_race_lab32`) four drives (idle, B
boosts, steering with bumps, the camera) are
walked in 37-frame segments and at every stop the task runs once on both sides from the same frame (`ct.exe --callrom
7E485D --writes` with CT_CALLROM_ALLWRITES=1, against `ct.exe --racestep`); 22 more frames have the finish's two arms and
the eight bump codes poked in (the win with every jackpot score, Johnny's win). Every WRAM byte and APU port write equal:
`racestep: <drive> N stops, 0 differing`. Untiered (full run only, ~1.5 min). Input made by recipe
(tools/fixtures/lategame.json).

### race-task-4339-vs-oracle (`tools/race_step_cmp.py --task 4339 --poked`)

The race's camera task `$7E:4339` (src/core/stages/seq_race.c CtRaceTask4339): the story's L/R turn of the camera (`$0044` != 0), the
steering masks `$00B6/$00B8` the race task steers by, the camera's height (X/A every second frame). The same walk as
race-step-485d-vs-oracle (261 calls) plus 61 poked frames: L/R at every counter edge on both frame parities, and the angle
on every quarter boundary. Untiered (full run only, ~1.5 min). Input made by recipe `lg_race_lab32`.

### race-scripts-vs-oracle (`tools/race_scripts_cmp.py`)

The race's two `$C3` script tasks, `$7E:3749` (page `$0A00`) and `$7E:3754` (page `$0B00`), run by C3/0AFF's interpreter
natively over their WRAM pages (src/core/stages/seq_race.c CtRaceScript): along the idle drive's start (every 13 frames to f900) and
on 75 poked IPs each -- the inline call `$3F59` with seven RNG counters (both camera intros), the countdown's sounds, the
finish `$4211`-`$424C` and its END, every loop at its limits. Every WRAM byte and the post's port writes equal the
cartridge's (`--callrom 7E3749` / `7E3754`). Untiered (full run only, ~30 s). Input made by recipe `lg_race_lab32`.

### race-story-plays-through-in-the-port (Belthasar, a recipe twin of the user's Lab 32 capture)

Johnny's race in the port itself: from saves/race_re/race_user.lakewram (a recipe twin of the user's capture, loc 0DF,
recipe `lg_race_lab32`), A at f30 -- the second-meeting arm's `CHANGELOC 10F` (f46) and `FF 00` at f66 open the native race
(seq_race.c, 73 black frames of opening: the overlay's C3/0557 cycles, the init's DMAs, the setup's 9521394 and the song's
upload), which runs to its END and reboots into 10F, whose script returns to 0DF at (39,14) -- the cartridge's path. The
picture is graded by race-story-picture-midrace-in-the-port-vs-oracle and race-story-picture-finish-in-the-port-vs-oracle.
Untiered (full run only, ~3 s).

### race-stage-logic-vs-oracle (`tools/race_stage_cmp.py`)

The motorcycle race's LOGIC end to end, native (src/core/stages/seq_race.c CtRaceStageOpen / CtRaceStageFrame): the overlay
decompressed into $7E:3000, the common init, the setup's race values, page A's run inside the setup, then one NMI a frame
(the clock, the task snapshot, the pad and the pause, the tasks $3749 $3754 $42BD $4F54-logic $4339 $485D in order) to the
script's END. The cartridge plays the recipe twin of the user's Lab 32 capture under the rule; the port runs `ct.exe --racestage` from the
cartridge's WRAM at the hand-off with the same pad (its frame k = the cartridge's k + the setup's frames, the pad read one
frame after it is held). Four drives (idle, B boosts, steering with bumps, the camera): every race byte equal on every
frame and the END on the same frame (f2877, f2843, f2841, f2844). The picture's bytes are not graded (stage 2).
Untiered (full run only, ~1 min). Input made by recipe `lg_race_lab32`.

### battle-lavos-mimic-fight-vs-rule-cartridge (Belthasar, from the oracle's pre-fight state)

The Day of Lavos's first mimic fight (scene 467, `D8 91 E0`) from saves/lavos_re/lavos_1d3_wait.* (Jackie's ch26 party in
front of the shell): up 300 frames into it, then A every 12. Crono kills the slot-3 mimic; Ayla's attack, committed on
it, is re-targeted at the dispatch by C1/D63F (the hop through $AE6D, then `LDX #0003 / LDA #0B / JSR C1/AF22` until a
living seat: $26 5C -> 60, seat 9) -- the port used to strike the first living slot; the victory has no celebration
($2989 bit 0: C1/35A9 returns before the ladder and the 64-frame $5DC9 hold); the ack and the arena 15A. The cartridge:
$26 = 62 f767, 65 f1075, the ack f1380, 15A f1490 -- the port on each to 3. Untiered (full run only, ~10 s). Input made
by recipe `lg_lavos_1d3_wait` (tools/fixtures/lategame.json).

### lavos-day-chain-in-the-port (Belthasar, the oracle's own run from Jackie's ch26)

The Day of Lavos in the port, from the End of Time bucket's arrival (saves/lavos_re/lavos_1d2_arrival.*, loc 1D2): up to
the party, 1F7 (Lavos rises -- its world script's `34 44 7B`, C2/7B44: `$7F00AA` bit 0; without it 1F7 replays), back to
1D2, the talk in 1D3, the first mimic arena 15B, then the walk into Lavos and A only: the first fight and its arena 15A.
Every location change on the cartridge's frame to 3 until the fight (the cartridge: 961, 2057, 2226, 2481, 3225, 3456,
3838); inside the fight the pad meets the menus a frame apart (15A f5570, the cartridge f5500) -- the fight itself is
battle-lavos-mimic-fight-vs-rule-cartridge. Untiered (full run only, ~13 s). Input made by recipe
`lg_lavos_1d2_arrival` (tools/fixtures/lategame.json).

### ending-chain-after-lavos-in-the-port (Belthasar, the oracle's own run from Jackie's ch27)

After Lavos's core (saves/ending_re/ending_052_f1745.*, loc 052): A every 202 frames through 10F, 002, 04F to the night
fair 050, the walk to Leene's Square 051 once control is back, the telepods' farewells 055 and down to the square again.
Every location change and both control returns on the cartridge's frame to 3 (10F f82, 002 f1040, 04F f2038, 050 f8054,
control f11888, 051 f13474, 055 f13986, control f28650, 051 f44407). (The cartridge's $011F = 1 inside each load -- C0/0BC8
at its start, the fn0's `E3 00` at its end -- is not on screen; the port writes both on one frame.) Untiered (full run
only, ~70 s). Input made by recipe `lg_end_core_defeated` (tools/fixtures/lategame.json).

### other-endings-<name>-picture-vs-rule-cartridge (`python tools/endings_cmp.py <name>`)

The picture of the endings before the last one (disasm/notes/other_endings_picture.md), seven checks: 0ef, 190, 05b (the
whole staff roll), 10f, 159, 025a and 025b. Both sides start in scene 052 from saves/ending_re/ending_052_f1745.state
(recipe `lg_end_core_defeated`) with the story's counter `$7F0000` changed, choose the ending themselves and play it alone;
every frame of the port is set beside the cartridge's, the whole 256x224. 0ef, 190 and 05b pin the whole ending; the others
pin the scenes that match, by name, and leave out the ones with a known difference (002, 0AC, 024, 02C, 02E: the note's
section 4). 025b pins no count and no d, because the gate op's frame (section 4 B) moves every scene after it. Re-pin when a
fix moves a scene by a frame and its line still reads 0 frame(s) differ; never when frames differ. The cartridge's hashes
are kept in build/_endings/cart, by the state, the pad and ct.exe. Full tier, 1-3 minutes each. Mutations: one each -- the text box's side, op 2F's row,
op F0's rate (05b and 10f), op E6's drift (025b), op F4's shake, op 33's palette slot.

### tyranno-ff24-chain-plays-through-in-the-port (Belthasar, scene 301 from Jackie's ch17)

The Tyranno Lair's top from the ROM's own load (saves/tyranno_re/tele301_req.*: ch17 brought in by `--teleport 301 8 30 0
--method req`): the walk to the trigger row, Azala's talk and the fight driven with A (both enemies' HP poked to 1 at f1700 --
a fixture: the party loses on A alone), `FF 24` natively (src/core/stages/seq_entry4.c, 23 black frames) to its END, the reboot into 301,
world 1F3 with the impact's colour fade (world op 49, C2/1B15: $0047-$0049 down by 4 a frame) and 105. The END comes 1734
frames after C3:0000, the cartridge's 1734 (sequence_table.md sec. 15); since the re-pin of 2026-10-22 the fade and 105 are
on the cartridge's frames. Untiered (full run only). Input made by recipe `lg_tyranno_tele301` (tools/fixtures/lategame.json).

### battle-azala-ring-op-eb-in-the-port (Belthasar, the same fight unpoked)

Azala's technique arms effect program 74 (D1/6CD9), whose loop runs op EB (CD/185F -> D1/EFE3, the ring of 106 point pairs
around point 0): without it the program stopped and the fight froze with the boulder on screen. Pins the loop's exit and the
program's end (`stops=0`). Untiered (full run only). Input made by recipe `lg_tyranno_tele301`.

### panorama-story-ff23-plays-through-in-the-port (Belthasar, the attract's hand-off with the story's bytes)

After the Blackbird, scenes 102-107's controller takes its story arm (`$7F0057` bit 2 clear, the storyline D3): `DD F6 03
91 35` stages the Epoch's world 1F6 and `FF 23` opens entry 3 natively (src/core/stages/seq_entry3.c, 18 black frames), which runs to
its END; the teardown reboots into 1F6 (its world natives C2/7B5A / 7B9F) and the world script goes on to 1DD at f1010, as the
cartridge (the seed is cut inside the load's ramp and the check says so, CT_SEED_LOADFADE=1), from
saves/blackbird_re/ff23_story_f18.*. The picture is graded by entry3-story-picture-in-the-port-vs-oracle. Untiered
(full run only). Input made by recipe `lg_blackbird_story_poked` (tools/fixtures/lategame.json).

### ending-scenes-<case>-vs-rule-cartridge (`python tools/ending_rooms_cmp.py <case>`)

The endings' scenes no other check has (disasm/notes/ending_scenes_forced.md), six checks: 17b (the developers' room and its nine
rooms), k (Marle's walk, 04F, 057), e (001, 00C, 0FC, 10E), b2 and b4 / b4-end (054, the fair, 02D, 056, 058). They prove the
scenes, not the way to them: the story's counter is poked in scene 052 (recipe `lg_end_core_defeated`) on both sides, which then
walk and play alone on one pad. Every frame: the picture, the location, who has control, every object's place, the roster and the
story's flags. Full tier, 2-6 minutes each.

### field-native-letters-over-people-equal-the-composed-frame (`python tools/native_fx_check.py people`)

The frames between (a mod) over 057 as ending K walks to it: the credits' letters stand over people, and the native drawer's
picture at t = 256, 1x is the composed frame's in 2000 frames of 2000 (disasm/notes/field_caption_plane.md sec. 10). Full tier, a minute.

### ending-story-plays-through-in-the-port (Belthasar, the oracle's own playthrough)

The game's ending in the port itself: from saves/ending_re/ending_pre_ff2b.lakewram (Leene's Square, the talk to obj9
made), obj10's `CHANGELOC 02D` and `FF 2B` open the native ending stage (seq_ending.c, 48 black frames: the overlay's C3/0557
cycles, the init's DMAs, the setup's 10986252), which runs to its END and reboots into 02D; the field's chain 105 -> 059
-> 05A follows (the cartridge's), and scene 90's `FF 2E` opens at f6840 (the cartridge: f6838) with its 52. The picture is
graded by ending-ff2b-story-picture-in-the-port-vs-oracle and ending-ff2e-story-picture-in-the-port-vs-oracle. Untiered
(full run only, ~7 s). Input made by recipe `lg_end_pre_ff2b` (tools/fixtures/lategame.json).

### ending-stage-logic-vs-oracle (`tools/ending_stage_cmp.py`)

The ending's $C3 stage, its LOGIC native (src/core/stages/seq_ending.c on seq_stage.c's shared machine; entries 10/11/14/15 are one
setup, $7E:8538): the overlay, the common init, the setup's script pages and shadows, page A inside the setup, then one
NMI a frame -- the vblank hooks' logic, the two scripts with their `F5` waits on the song's marker (the SPC's port 2), the
fades $347A/$3495/$34E3 (the last one ENDs), the tasks whose work the logic reads ($90C1, the orbit $992A, $997D, the
credits' pager $9B4F, the rolling text $9E7B, the planet $9A0C), the backdrop reloads' list resets, and C3/09A4's song
change with the frames its upload holds the NMI. Two drives from the oracle's own run (saves/ending_re, reached from
Jackie's ch27): `FF 2B` (Leene's Square) from its hand-off at f130 -- 4747 frames, every logic byte equal, the markers and
the END (f4925) on the same frames -- and `FF 2E` (scene 90, "The End") from f6837 -- 10948 frames, 0 differing, the
markers on the same frames. The port runs `ct.exe --seqstage` from the cartridge's state at each hand-off (its SPC and its
PPU's field bit seeded from it). The picture's bytes (the hooks' scratch in page A, the HDMA shadow $038C, the two RNGs)
are not graded (stage 2). Untiered (full run only, ~2 min). Inputs made by recipes (tools/fixtures/lategame.json).

### ending-ff2d-picture-native-vs-oracle / ending-ff2d-plays-to-the-end-in-the-port-vs-oracle

The developers' room's ending, `FF 2D` ($C3 entry 13: the fast credits, "The End", the drifting stars;
disasm/notes/entry13_fast_credits.md). The first runs the native stage beside the cartridge from the frame before the op
(`ct.exe --racepiccmp`, 2600 NMIs: VRAM, CGRAM, OAM, the registers, HDMA and every pixel); its line's "race-WRAM difference
557" is the one frame the cartridge is sampled inside the script's sound posts. The second plays the room's last box in the
port and compares its frame 2500 with the cartridge. Seeded by the recipes `lg_dev_room_talks_done` and
`lg_dev_room_ff2d_handoff`: forced states (the room by `--teleport`, the five talks' byte set). A re-pin is right only if the
recipes move the op's frame; the 0 px and the 0 state frames never move. "the race's WRAM differs on 1 frame(s), the last 557"
is the line that sees a memory difference after that frame (outside $0100-$06FF and $1E00-$1FFF).

### ending-ff2d-sounds-on-their-frames-vs-cartridge / ending-ff2e-last-song-posted-vs-cartridge

The sound commands of two endings against the cartridge's (`tools/sound_post_cmp.py`). FF 2D with `SNDPOST_SPC=1`: the `spc`
figure is how far apart the two sound processors were at the store, in frames; the F6's displayed frame (f281 against f297) is the
opening's, by design. FF 2E from Leene's Square: song 7 is posted 1,800 frames after the script clears `$0384`. About three
minutes. Re-pin a port frame that moves with a stage's opening; never a missing command.

### keep-music-song-exact / keep-music-effects-over-song / keep-music-song-changes / keep-music-church-cursor / keep-music-option-file / keep-music-with-instant-uploads / keep-music-with-instant-uploads-church / keep-music-both-mods-over-the-attract / keep-music-state-of-another-build

The mod "the music keeps its voices" (`music_keeps_voices`, src/sound/keep_music.c), off everywhere else in the suite. The
first two compare samples: the song under effects against the song with none, and the effects against the console playing
the same song at volume 0. The third turns the mod on in the middle of an effect and goes through song changes, fades and
pauses: the same notes in order. The fourth is the game (`tools/keep_music_cmp.py`, the recipe `party3_field`): the menu's
cursor in the cathedral. The fifth is the option: a headless run, a file without the key and one that says 0 sound as today,
one that says 1 has the mod, and turned on and off as the song plays the frames before and after are today's. The next
three have both sound mods on, this one and the instant uploads: songs changed under effects play the notes of the songs with
no effect, and the attract is the same game. The last loads a savestate's part of the mod with another version, another size
and a bad answer: left out, the sound loads. The zeros, "no step lost", "as today" and "identical" are the verdict and never move; the counts move only with the generator
(src/verify/keep_check.c) or the script.

### effects-pack-sounds-as-the-game

A pack's sound effects (`tools/song_pack_check.py effects`, `ct.exe --keepmusic effectfiles` and `effecttone`). The game's 379 effects are
exported in the middle of a song that must not notice, and read back: each comes out its own file sample for sample, and as loud as
the game's own, fiftieth of a second by fiftieth (not sample for sample: the driver starts an effect on its next tick). Then what
the game does to an effect, and the game's sound machine beside one with no pack. All of it is verdict; only the count of effects over
a song moves, with the generator. About a minute and a half.

### songs-pack-sounds-as-the-game

The game's songs as a pack's (`tools/song_pack_check.py songs`, `ct.exe --keepmusic songfiles`). Five are exported in the middle of another
that must not notice, and read back: each is the game's own sample for sample to its end. Then a file that goes round has to play its
pass again, and the game's own notes to come again when it does, on the same voices and the same tick of the driver. How loud they are is
not compared there: the game's tremolos do not stand where they stood a pass before. All of it is verdict; the seconds move only
if the loop is looked for differently. All 82: `CT_AUDIO_SPC=machine CT_ART_PACK=<folder> ct.exe --keepmusic songfiles 1,2,...`, two minutes in
eight runs.

### ogg-songs-are-read-or-refused / ogg-song-a-seek-lands-on-its-sample / ogg-song-tone-in-the-game

A pack's OGG songs (`src/mods/oggfile.c`, `tools/ogg_song_check.py`), on files the check puts together from a tone of ours. The first needs no ROM
and no data: every way a loop can be said, every reason a file is refused for, files with bytes changed at random, and the decoder itself: its bytes, and that
nothing calls its upper half, vorbisfile (`ov_...`; `ov_time_tell`, `ov_crosslap` and `ov_..._lap` have known faults, CVE-2026-137078 and CVE-2026-137079, and
no mended release). The second: a place read after a seek is the place read from the start, sample for sample, and all the song's frames are there, also in files whose
pages say their place wrong, as `ffmpeg -c copy` leaves them. The third is the game, which decodes on the sound program's own stack. Every line is verdict.

After a change to `oggfile.c`, or another decoder, run damaged files once under gcc's `-fsanitize=address,undefined`: a `main` that opens each file, reads it from
end to end and from thirty places, over some ten thousand files of the check's `damaged()`. On 2027-01-02: 96,000, no memory error, no song taken that could not be read to its end, no place unlike; what is left are shifts
and sums of the decoder past an int's end. The stack, measured then: 14 KB for an encoder's files up to quality 10, 198 KB for the largest codebooks taken, of 1 MB.

### word-pack-save-and-refused-exchange-screens / word-pack-words-in-the-menus / word-pack-words-in-more-menus / word-pack-words-in-the-shop / word-pack-words-in-the-treasure-boxes / word-pack-words-in-a-fight / word-pack-words-at-a-fights-end / word-pack-names-on-the-world-map / word-pack-files-exported-and-refused

A pack's words in the menus, the fights and on the maps (`tools/word_pack_check.py`), a check a group of its 27 drives: public saves, and the
recipes `shop90`, `gato_wait` and `ow_w0`. Each drive is played four times: with no pack, and with the game's own words exported, other words, and
words longer than their places. The verdict never moves: `same` differs in 0 pictures, no line says OUTSIDE or DIFFERS, every place a drive names is used
(a treasure's box stands in one of two). How many pictures and points `changed` and `long` differ by is the port's own drawing: re-pin it when the
pack's drawing, its places or the words the tool makes up change, after a look at the pictures (`--look`). `files` plays nothing: the export is the same
with no dump, and `--pack-check` names one fault of each kind. The four of the quick tier take about 25 seconds alone, the full ones a minute and a half each at most.

### pack-zip-installed-whole-or-not-at-all

A pack out of a .zip (`src/mods/packzip.c`, `tools/pack_zip_check.py`), on archives made by the check: no ROM and no data, so the CI runs it. Good
ones must come out as what went in, whatever the names look like (an old code page's letters, `./` before each, capitals, a pack called Music), wrong ones be refused with their reason and leave nothing, and archives with changed bytes never crash it,
write outside its folder or leave a part. After a change to the installer or to the inflate of `src/mods/png.c`, run it once over a
program built with gcc's `-fsanitize=address,undefined`, whose `main` hands its arguments to `CtPackInstall` and prints the two lines
`--pack-install` does (`--exe <program> --seeds 5000`, eleven seconds). About four seconds.

On Android the same code is called from the app's file screen, whose Java the suite only reads (`android-one-game-a-process`). After a change to
`SetupActivity.java`, in an emulator with archives of your own: a good .zip, a bad one and `ct_assets.dat` picked together; a pack that is there,
with *Cancel*, with *Replace*, and with *Replace* and a damaged .zip (the old one stays); a .zip of exactly 8192 bytes (a pack, not a save); one of some
hundred MB, turning the screen and leaving the app meanwhile; and `am force-stop` while that one replaces itself (the old one is back at the next start).

### art-pack-techs-land-pixel-by-pixel / art-pack-tech-backgrounds-land-pixel-by-pixel / art-pack-tech-whole-lands-pixel-by-pixel / art-pack-tech-files

A pack's sheets for the sprites of the techs (`tools/artpack_check.py`). The first plays five fights from the recipe `gato_wait`, one member and one
tech each, with the sheets the exported list names for it: unedited, the pictures are the plain game's; random pixels land one by one where the
game's would. The verdicts never move, nor do "of none 0" and "left 0"; the sprites and the pixels counted move with the fight itself. The second
does the same with the sheets of the tech's background, over four techs and once between two frames; its reference finds the point of a turned tile by another road than
the drawing does, so that a fault of one shows. The third has
both halves and the party's figures in one pack: every sprite takes the light of the pack's background, not of the game's. The fourth
plays nothing: the export is the same with no dump, its two halves agree, an export over a pack leaves what is there, and `--pack-check`
names one fault of each kind. About forty seconds, a minute, two minutes and two seconds.

### sounds-list-names-every-use

The two `where.txt` (`tools/song_pack_check.py where`) against a second walk, in Python over the ROM: the same songs and effects at the same
places. The counts are the game's data and never move.

### options-widescreen-ff2d-names-and-the-end-stand-once

A mod's check: FF 2D's last screen in 16:9 has black sides and the 256 picture in the middle (`tools/widescreen_check.py
fast-credits`). 29962 black is all of them.

### field-draw-list-rebuilds-the-oam-mirror / field-draw-list-rebuilds-the-oam-mirror-over-the-attract

The field's draw list (src/core/room/draw_list.c) lays back the OAM mirror the draw pass left, byte for byte, after every pass
(`CT_DRAWLISTCHECK=1`; disasm/notes/object_list_above_oam.md sec. 6). The port against itself: it proves the list, not the pass,
which `sweepdraw-b271-gate` and `field-oam-party-walk-game-vs-cartridge` hold to the cartridge. The first five counts are the
run's coverage and move with the scene's play; re-pin them only with the last two at 0. Two planted faults, on scene 167: a
refused object given entries, and the records read at the pass's end.

### fight-draw-list-names-the-entry-of-every-piece / fight-draw-list-names-the-entry-of-every-piece-over-the-attract

The fight's draw list (src/core/battle/fight_list.c) names, for every piece of the picture, the OAM entry found at the piece's place
(`tools/fight_list_check.py`, `CT_FIGHTLISTCHECK=1`; disasm/notes/object_list_above_oam.md sec. 8). The port against itself: the entries
are held to the cartridge by `battle-oam-builder-on-the-cartridges-wram-vs-oracle`. The counts of pictures, pieces and entries are
coverage and move with the fights' play; re-pin them only with the six difference counts at 0. Three planted faults: a list not
cleared between builds, an effect cell counted without its number (only the Dragon Tank's fight sees it), the cloud's 16 entries dropped.

### fight-status-icons-from-the-oam-vs-rule-cartridge

The status icon over a character's head takes its tiles and colours from its OAM entry and the fight's sprite tiles, as every other
sprite of a fight (`tools/status_icon_cmp.py`; disasm/notes/object_list_above_oam.md sec. 8.2). The seven statuses with an icon are written
on both sides, each changing into the next: 210 of 210 pictures the cartridge's, and the 81 after the last status too (that one, berserk,
also repaints the character). Two planted faults: the icon left to the painter, and the boot's sheet shipped without the icons' rows.

### fight-berserk-colours-vs-rule-cartridge

A berserk character turns red (C1/3107-313D) and attacks alone. `tools/berserk_colour_cmp.py` writes the status on both sides on the same
frame and lets both play: one, two and three seats, as it comes, lasts and goes, with one of them felled, landing during a blow, under a
spell, as a command is popped, across a lifeline's revive, and under a dual tech another seat confirmed. Every picture sampled is the
cartridge's (disasm/notes/battle_status_render.md, last section). Eleven planted faults.

### battle-sim-sweep-before-a-counter-down-the-list-vs-rule-cartridge

The same status, waiting while a spell fells the first enemy of its list and the second one counters: the turn goes before the counter
(C1/8809 of the first entry), and `$A118` counts down at every close with a PC among the victims. Pins the monitored bytes, their frames and
the deaths, not the pictures: without the VRAM seed one frame draws the dead enemy again (the next entry grades them). Two planted faults.

### battle-sim-partner-felled-by-poison-before-the-technique and seven more (a participant who cannot act)

A technique or an item confirmed while an enemy acts, and a participant who falls or loses his will before it runs: by poison
(`partner-felled-`, `third-member-felled-`, `item-user-felled-by-poison-`), by a status (`partner-confused-` / `-asleep-` /
`-stopped-as-the-technique-waits`, by enemies 81, 35 and 96) or berserk by a poke (`berserk-partner-`); and
`confused-seat-felled-by-poison-still-strikes`, C1/8511 asking the flag alone. The commands, the FIFO, the ATB, HP and MP, the bag,
their frames and every picture. Nine planted faults. disasm/notes/battle_dual_triple_techs.md sec. 6.

### battle-sim-corpse-stays-hidden-as-a-counter-opens / -two-corpses-then-a-counter / -counter-over-a-corpse-to-the-victory / -corpse-of-a-physical-blow (`-vs-rule-cartridge`)

Four fights on gato_wait with the port's VRAM seeded (`battle_sim ... vram=1`), graded on every picture and on the marks that
take a dead enemy out (`$A0A8`, `$96F5`), the HP and the deaths' frames. Without the seed the enemies are drawn from
their sheets and a corpse shows whole for one picture. disasm/notes/battle_death_dissolve_order.md, "The corpse as a counter opens".

### battle-fx-op-f8-turns-a-colour-vs-rule-cartridge

Enemy CB's tech A5, whose effect program is the one with op F8 (CD/17BE): the colour it turns on both palette pages, the program's
length and every picture. Three planted faults. disasm/notes/battle_fx_program_census.md, "Op F8".

### field-draw-list-answers-for-no-room-but-its-own / field-draw-list-is-empty-after-a-cold-reset

The widescreen's sides ask the draw list what the ROM draws, so the list may not outlive the page `$0E00-$0EFF` it was walked from.
`CT_DRAWLISTASK=1` walks the page as C0/B2A5-B2C2 does, once a field frame, and compares it with the list, object by object: over the
attract's first 8,000 frames, whose sequences between the rooms clear the page ($7E:3063), and over a soft reset in Crono's room
(C0/000E). disasm/notes/object_list_above_oam.md sec. 10. The first two counts are the run's coverage; the last is 0 or the list is
stale. Three planted faults: the native sequences' opening, the staged ones' and the reset, each without its call.

### magus-vortex-entry5-stage-logic-vs-oracle (`tools/ending_stage_cmp.py --drives 85`)

$C3 entry 5 (`$7E:7092`, A = 85), the vortex after Magus's fight -- reached from no `FF` op: scene 0AC's `FF 9B` sets `$0139 =
0B` and C0/21E1's entry 0B (C0/260E) jumps to C3:0000 (sequence_table.md sec. 17). Its LOGIC native (src/core/stages/seq_entry5.c): the
common init's bit-7 arm (the clear from `$0920`, no song test and no driver reset), the setup's writes, the two pages, the
call $7286 (page A's random jump on the overlay RNG `$039B`), the spin $7193, the flash $737E (C3/02DD: `$0386`, which the
field inherits) and the party's four animation records ($74F5 / $76A5 / $7721 / $77AE), whose scratch `$F0` / `$F2` / `$F4` the
RNG folds in. The drive's two states are made from the playthrough route (leg 95 at f83960 and f83983, cached in build/_stage:
~13 min the first time). Pinned: 1158 frames, the END on the same frame, 11 frames differing -- the `$0388` hold of page B's
song post (25 frames on the logical cartridge, whose main loop never waits there, 14 on the port's SPC); re-pin only with that
residual measured away.

### map-build-a33b-vs-rom (`Belthasar --mapbuildtest`), fight-return-at-once-equals-its-legs, leg-window-fight-return-decodes-the-map-header-vs-cartridge

`C0/A33B` puts a location's map in WRAM and decodes its header (sizes, colour math `$0BDF` / `$0BE0`, TM / TS, the layers'
own scroll, the masks and the bounds). The first check runs the ROM's routine on the oracle's CPU and `fieldMapBuildA33B` on
the 512 locations, over an object page and a `$7E:3000-$FFFF` filled with A5 (nine locations' streams read on past their
image), and compares WRAM from `$0700` on: it needs the ROM only. `fight-return-at-once-equals-its-legs` (`Belthasar
--returntest`) then runs a fight's return both ways the port has, all at once and one wait at a time, on every location, and
compares the header's cells: the decode (`C0/0316`) comes before obj0's slot 1 (`C0/0330`), which writes some of them. The window
grades the call a fight's return makes (`C0/0316`): leg 137v's script leaves `$0BE0` = 17 before the Mother Brain's fight,
and the return stores the header's 00 over it. disasm/notes/battle_forest_return.md.

### field-script-instructions-with-no-dump (`tools/sweep_scripts.py`)

The 23,075 distinct instructions of the 512 rooms' scripts, each run by `CtFieldRunnerOne` over seven WRAM states as object 1
and as object 8, once with the dump and once with `ct_assets.dat` alone: the 128 KB, the IP and the carry agree, and no ROM page
is asked for that no table covers. The count moves only when the states or the decoder change. docs/ROM.md, "What sees a table
the container lacks", lists the ops it leaves out.

### rooms-open-with-no-dump (`tools/rooms_no_rom.py`)

Each of the 512 locations opened with CT_NO_ROM=1 and played for 60 frames, with no uncovered read in CT_ROMVIEW_MISSLOG or
CT_LZ_MISSLOG. The overworld's eight maps (1F0-1F7) open only by the game's own way in, so those load from the Load screen, a
public save standing on them; the port must say where it is. A room must be itself on its first frame, and at the end itself or a room its script names in the
ROM (ops DC-E1): 000, 00B and 052 go straight on. About two minutes. It never re-pins: a location that fails names the ROM page the container lacks.

### sequence-stages-open-with-no-dump (`tools/stages_no_rom.py`)

Ops `FF 07 09 23 24 26 2A 2D 2F` run from the scene that holds them with CT_NO_ROM=1: the stage opens and no read is left
uncovered. The states are the ones the stages' picture checks play from, or a leg's start; `$7F0136` bit 7 (the Race Log) picks
`FF 09`, `$7F006E` picks the endings' `FF 2A` and `FF 2F`. It grades no picture: the picture checks do, with the dump.

### leg-window-op-d5-equips-with-no-dump-vs-cartridge (`tools/leg_window_cmp.py op-d5-frog-takes-the-masamune-no-dump op-d5-blackbird-takes-the-equipment-no-dump`)

Op D5 in its only two scenes, the port with no ROM (CT_NO_ROM=1; `no_rom` in a window): the bag whole and the seven sheets,
step by step against the cartridge. The rest of the windows run with the dump beside ct_assets.dat, where a table missing from
the container is read from the ROM and nothing shows. disasm/notes/field_party_gate_family.md.

### ladder-pose-run-on-vs-cartridge / ladder-pose-menu-return-vs-cartridge (`tools/ladder_pose_cmp.py run-on` / `menu`)

The lead on a ladder's tile (loc 0E6, from the playthrough's 52_factory_floor.state): he runs onto the rungs sideways and holds the
first frame of his run there (C0/9EA4 leaves `$1680`), and after the menu he stands up (C0/01CC -> C0/7F7E cleared `$1D34`). The
party's animation bytes and positions and `$1D34`, every frame, on the same frame number. disasm/notes/field_ladder_anim.md sec. 6.
Full tier (~6 s each).

### leg-window-hazard-wrap-vs-cartridge (`tools/leg_window_cmp.py hazard-wrap`)

A WINDOW of a playthrough leg: where the legs grade the bytes that say the story went the same way, a window grades one
mechanism inside a leg, step by step (`tools/leg_window_cmp.py`: both sides start from the cartridge's state at a frame of
the leg, made from the route and cached in build/_legwin, and play the leg's pad; a step is a run of frames on which the
named cells hold, compared by value and length). This one is leg 118, room 199 of the Ocean Palace, f35190 + 5510: the
launcher (object 23) calls objects 11 and 12 (op 02 stores the callee's `$1180,X` at once, C0/6027), they SETCOORD and fly
at the party's tile with `97 11 12` (C0/50B9), a fight catches them past the map's left edge (`$1816` = FF2B) and after it
the op issues again from the tile BYTE (`$1801,X` = FF): 03 - FF borrows in C0/ABA2, so both fly left across the whole
256-tile coordinate and arrive ~1190 frames later. The port took the tile from its pixel (-1) and aimed the short way
right; C0/AA07's clamp (the carry out of the position's low byte) and C0/305D's snap (the low byte's high nibble) had the
same pixel-for-byte confusion. Graded: the event PC and the two position words of each object, 1335 steps, 0 differing.
The fight itself (cartridge f35351-f39421) is not graded -- its exit's length is the playthrough's timing class -- only
that both come back on the same value (the `free:` line, outside the pin, says how many frames apart). Full tier (~45 s
with the state cached, ~4 min the first time). Re-pin only when leg 118's pad changes in the route.

### field-soft-reset-lrselstart-vs-cartridge (`tools/soft_reset_cmp.py`)

L+R+Select+Start alone resets the machine from any module's pad latch (C2/851B): the field, the overworld and a fight, a tap and
a long hold each; and ten taps around the menus, whose NMI runs the same latch -- on the X menu's screen, on the shop's, while
the light goes down before them, lit again after, and inside the stretches with the NMI off, where nothing resets; and one
with the world map up, followed into the demo. Then the combo inside the Start pause, and held through each stretch another NMI
owns: the title's opening, a race's and the race, the ending, the fight's boot, the gate warp (disasm/notes/reset.md). The frames
of the reset and of the boot's first location are the cartridge's.

### soft-reset-ends-every-visit-vs-cartridge (`tools/soft_reset_visits.py`)

One tap of the four buttons in 17 more places, and two other taps on the title: whether the machine resets, the boot's locations
(one frame allowed, and printed) and the picture 300-2600 frames later, 0 px, so nothing of what was interrupted is left. Where
each NMI hears or not is in disasm/notes/reset.md. Re-pin only when a state's recipe changes.

### ow-party-exchange-comes-up-as-the-cartridges (`tools/ow_exch_open_cmp.py`)

The overworld's exchange screen, the 14 pictures around its build and fade against the cartridge's: opened afresh, and after
the X menu was closed on its third tab. The build yields twice on every visit; the port took one after such a menu, a frame
early. The song is left alone (`$7F01CF` bit 6) or its wait would hide the frame.

### ow-menu-in-the-flying-epoch-drops-the-waiting-upload-vs-cartridge (`tools/epoch_board_cmp.py --fly-menu`)

X inside the flying Epoch on the one pass in four that leaves an upload in the NMI's queue: the menu's way back empties the
queue (C2/2560 `JSR C2/03EF`), so the first lit frames are the rebuilt world's. The port made the old upload: 337 px of one frame.

### ow-menu-keeps-the-regions-song-vs-cartridge (`tools/ow_menu_music_cmp.py`)

The menu opened just after a music region's border: the region object's requests are posted in the menu block's two waits of
17 NMIs (C2/0454), whose count stands while a song goes up. 17 presses around the three posts, the menu's prelude and the
return on the cartridge's frames, the posted commands in its order. The port served no request there and the song was lost.
Notes: disasm/notes/menu2_overworld_entry.md, "The two waits post the region's song".

### ow-menu-opens-on-the-leads-input-frame-vs-cartridge (`tools/ow_menu_press_cmp.py`)

X on the overworld is read by the lead, on its input frame only (C2/3567, phase 1 of C2:345D): 16 two-frame taps over two
steps, X held from inside a step through the menu's close, and two taps while an event cell walks the party. The port read
it in its host on every frame: the menu opened with the lead between two cells, and inside the event. Notes:
disasm/notes/menu2_overworld_entry.md, "Measured (2026-12-23, issue 425)".

### leg-window-overworld-menu-after-the-exchange-vs-cartridge (`tools/leg_window_cmp.py overworld-menu-after-the-exchange`)

Leg 137w, 2300 A.D., f700 + 600: the party exchange with Y (f842), then the menu with X (f1184). Graded: `$027C` (05 at the
press) and the menu's brightness `$0D10`, step by step from the press on: 40 frames of black, then the fade-in. The mode is
the call's (C2/2545-2550), so nothing of the exchange may reach the next visit. disasm/notes/menu2_form_screen.md 2.14.

### leg-window-overworld-menu-fades-are-the-worlds-objects-vs-cartridge (`tools/leg_window_cmp.py overworld-menu-fades-are-the-worlds-objects`)

The same leg, f700 + 480: the overworld menu block C2/251E around the exchange. Graded, frame for frame: `$1C` / `$1D` (the
fade objects C2:2EC1 and C2:2EC4), the dust's `$24` and its wave's phase `$01E2` (one step per pass of the map's objects),
and the sea's four colours in the CGRAM shadow (`$0968`). 17 passes on the way in, none while the NMI is off, 17 on the way
back, the sea from its first colours. The menu between them (f864-f1138) is not graded; its `free:` line says the port comes
back a frame later (the exchange's song), outside the pin. disasm/notes/menu2_overworld_entry.md, "The two waits".

### leg-window-menu-return-vs-cartridge (`tools/leg_window_cmp.py menu-return`)

The second window: leg 119, room 19B of the Ocean Palace, f20 + 1880. The pad opens the menu at f30, the Form screen puts
Lucca in Ayla's seat (`$2980-82` 00 01 05 -> 00 01 02) and the menu returns at f1524. The open stashed three WORDS per
party slot (C0/011B: `$7F1D09,X` the X word, `$7F1D0F,X` the Y word, `$7F1D15,X` the `$0C00` pair, of the object `$0197,X`
names; an empty slot stashes nothing); the return's reconcile C0/1A03 respawns the characters' objects and C0/1A6F-1A97
stores those words, whole, into the object the table names NOW. So Lucca's object 3 takes slot 2's place to the subpixel:
`$1806` = 0800, `$1886` = 0DFF. The port restored whole pixels (0DF0), Lucca walked a frame behind on the follower ring
and the leg's control hand-off at f15560 came a frame early. Graded: `$0197` (6), `$0194` (3), `$1802` / `$1882` /
`$0C02` (6 each, objects 1-3), 154 steps, 0 differing. The menu itself (cartridge f36-f1524) is the free span: the window
only checks that both come back on the same cells (the `free:` line is pinned here -- it IS the restore). Full tier (~12 s
cached). Four mutations: whole-pixel restore, no reconcile, the Y word's low byte not stashed, the `$0C00` pair not
restored.

The quick check `field-menu-party-reconcile` (scene 8, a debug start with no cartridge twin) prints the same store by
slot (`menureconcile: slot N obj M at X Y (stash X Y, moved|kept) prio PP`): it pins that a respawned object whose arrival
arm already wrote the stash's words still takes a position of its own (third mutation: left out, the slot line reads
`at FFF0 FFF0` and the scene draws one object fewer), and that slot 1's record is what the ROM leaves for a slot that was
empty at the open -- it writes nothing, so the stale 0000 / 0000 goes into the new holder.

### leg-window-fight-poses-vs-cartridge (`tools/leg_window_cmp.py fight-poses`)

The third window, and the first that grades INSIDE a fight: leg 119, loc 1A0 of the Ocean Palace, f16200 + 5900 -- the
field before the fight with a Barghest (59) and three Thrashers (6D), then its first 5700 frames. The cells are the PC
pose machine's: the window cursors `$968C-8E` (C1/2EA9), the visits' deferral flags `$9922-24` (C1/2E18; a publish
C1/1C5A clears one), the re-aim latch `$A098` (C1/2F22) and the facings `$96DB-DD`. 140 steps, 0 differing. Three
mechanisms cross it, each with its mutation:

- **f17577 / f20063, the actor turns to its target.** C1/49FF, the physical's verdict routine, stores the actor's facing
  toward the target (C1/4A31-4A3D) as the action opens. A ranged attacker has no walk and no `72 0D` to do it later:
  Lucca's `$96DB+2` goes 00 -> 02 on the cartridge and stayed 00 on the port (she shot facing the wrong way), and her next
  re-aim then published nothing, so the next seat's visit was not deferred.
- **f20016, the re-aim's feet.** The NMI's stepper (CF/F978) runs before the main loop's walk dispatch (C1/10A9): the
  re-aim reads enemy seat 6's foot of that frame, (9C,96), and stores facing 02; the port read (9B,97) and stored 01.
- **f21445, a status at an action's close.** C1/305C runs the scan C1/2F97 whole for every combatant: enemy tech 67's
  icon is not the latched one, so C1/301F restarts the three windows (`$968C` FF FF FF) and the next pass starts them at
  entry 0. The port's close kept the cursors.

Why it matters beyond the picture: the pose machine's phase decides WHICH seat made the last C1/2986 call, and resolver
17 (an enemy's "nearest other enemy") reads that call's stale `$9873` when no other enemy is left. In this fight the port
passed a condition the cartridge fails, drew once more on `$26`, and the next fight's crit stream gave Lucca a crit the
cartridge does not have (playthrough legs 119 + 120, the old warp f33341+2). Two spans are not graded and their `free:`
lines pinned: the boot to the first window (cartridge f16201-f16420; the port's boot is 13 frames shorter, the
first-window class) and the close's scan frames (f21440-f21449; the port's close service runs three frames after
C1/4127). Full tier (~2 min cached, ~6 min the first time). Re-pin only when leg 119's pad changes in the route.

### leg-window-world-entry-bg3-vs-cartridge (`tools/leg_window_cmp.py world-entry-bg3`)

The fourth window, and the first on the overworld: leg 131, f4860 + 100, the Epoch setting down on the 2300 A.D. map
(world 1F2). The cells are BG3's scroll words `$24` / `$2A` and the pending camera deltas `$1BF1` / `$1BF3`. The
lead's velocity stands in the two words (0001 / 0001) through the descent, the BG3 visits skipped by `$0294` bit 4; the
first visit after it takes them -- FFFD / 0003, the 16.16 step plus (1, 1) -- and zeroes both (C2/7737-7754). The port
read a camera copy that was 0 and left the WRAM words at 1 (disasm/notes/ow_bg3_animator.md, its last section). 81 steps, 0
differing; the descent (cartridge f4861-f4878) is the free span, its `free:` line pinned -- both come back on the first
visit's values. Full tier (~30 s cached). Two mutations: the camera's copy instead of the words, the words left standing.

### leg-window-map-entry-event-spawn-pass-vs-cartridge, playthrough-leg-67-map-event-in-the-spawn-pass-vs-cartridge

The lead's init on the overworld (disasm/notes/ow_event_cells.md sec. 5). The window (`tools/leg_window_cmp.py
map-entry-event-spawn-pass`): leg 67, f36860 + 140, the 600 A.D. map coming up on its armed event cell after scene 097.
The cells are `$0280` / `$0281` and the first nine bytes of the party's three blocks (`$0DF0` / `$0E30` / `$0E70`: class,
phase, the visit counter, the return and pc words). The cartridge's first frame with the blocks has +02 / +03 = 01 01 on
all three, their own op's address at +07 (`$0482` / `$0488` / `$048D`) and `$0280` = 01: the pass that allocates the lead
visits it (C2/34F8), and the scanner starts the event in that pass. 44 steps, 0 differing; the load (f36861-f36955) is the
free span, its `free:` line pinned. Two mutations: the init left to the host's next frame, the pc stored only when a
visit ends. The leg alone (`tools/playthrough.py cmp 67_masa_mune_fight`) ends on the cartridge's picture; it was 126 px
away, the second follower's walk frame. Full tier (~1 min and ~4 min). The two `ow-event-cell-*` checks carry the same
mechanism on a battery save: `$027C = 1` at +32 on both sides, their pictures 0 px (they pinned +31 and up to 57,344 px
as the load clock until 2026-11-11).

### leg-window-fight-exit-kept-music-vs-cartridge (`tools/leg_window_cmp.py fight-exit-gives-up-the-kept-music`)

A fight's EXIT when the room's music played through it. Mt. Woe, loc 188 (leg 113's first fight): `$2A1F` bit 6 keeps
the field's song, `$2A21` bit 7 rides with it, and the exit's head CD/03B4 (`LDA $2A21 / BPL / LDA $2A1F / AND #BF /
STA $2A1F`) gives the bit up -- so the exit posts CD/039E's fade, waits its fifteen frames and polls the driver's fade
count like any other (disasm/notes/battle_exit_fade_poll.md sec. 6). The port's exit had no head and left 12 frames
early. The window starts both sides from the cartridge's state at f250 (the field, before the encounter) and plays the
leg's 7900 frames of pad; the fight is the `free` span and its line is the grade: `the port +0 frame(s)`. One
mutation (the bit kept): -12. ~1 min the first time (the state), ~25 s cached.

### leg-window-map-opening-input-frame-vs-cartridge (`tools/leg_window_cmp.py map-opening-input-frame`)

The lead's visit is in its slot of the object pass (disasm/notes/ow_event_cells.md sec. 5, "The whole visit is in the
slot"). Leg 68, f1500 + 60, the 600 A.D. map opening for free roam: the cells are `$027C`, the lead's place
`$0283`-`$0286`, the idle counter `$02B1` and the lead block's class, phase and visit counter. `$02B1` stands at 00
while `$027C` = 0 and is 01 on the frame the script stores `$027C = 1` (f1516) -- the input frame runs in that same
pass -- and the first step moves `$0283` on f1517 with the phase byte at 02. 60 steps, 0 differing. Two mutations: the
idle arm while `$027C` is not 1, the visit before the pass. Full tier (~30 s cached).

### playthrough-leg-131-map-dust-line-table-vs-cartridge, playthrough-leg-68-map-mist-line-table-vs-cartridge

The overworld's per-line BG3 (HDMA channel 1 on `$2111`): the 2300 A.D. map's dust (C2/7759) and the 600 A.D. map's
mist (C2/7652). Each is one playthrough leg alone (`tools/playthrough.py cmp <leg>`, its own scratch folder), ending on
the cartridge's picture: 131 was 3,648 px away and 68 was 7,749. The rule (disasm/notes/ow_bg3_animator.md, its last
section): the table's words are the running pass's -- HDMA reads the RAM table while the picture is drawn, the rest of
the camera is the NMI's latch -- and a word written in a line's H-blank is the next line's, so row y shows word y.
Full tier (~40 s and ~25 s). Two mutations each: the latched table, the word a line late. The playthrough check pins
the same two lines.

### field-ring-*-vs-cartridge (`tools/field_ring_cmp.py`): camera-columns, half-camera-edge

The field's BG TILEMAPS as the port keeps them, against the cartridge's VRAM, and the picture drawn from them
(disasm/notes/field_bg_tilemap.md sec. 7). The ROM fills a layer's 64x32 tilemap at the load, rebuilds a half on op
0xE5's styles and otherwise only edits the row or column the camera crosses -- BG2 and BG3 with the CAMERA's window,
whatever their own scroll. `tools/field_ring_cmp.py <name>` starts both sides from the cartridge's state at a frame of
a playthrough leg BEFORE the room's load (the port only knows the words its own uploads wrote; the state is the leg's
pad played that far on the cartridge, cached in build/_fieldpic with the route's key), goes on with the leg's own pad
and prints two lines: the known words of each tilemap and how many are not the cartridge's (CT_SHOTS_RING's dump
against `--peek`'s VRAM), then the picture's distance and the cells the port drew from the tilemap (CT_RINGDBG).

- **camera-columns** (leg 86 f15100 +1400, loc 0A3; 269 px before): op 0xE6 drifts BG1 alone 80 px, op 0xE5 rebuilds
  BG1 over the mountain's opening, then the three layers go 16 px left -- BG2's columns 62-63 come on at the screen's
  left holding the camera's chip columns 9 and 8 (the left edge's builder C0/83E5), not the map's wrap. Three
  mutations: no cell drawn from the tilemap, the left edge reading the window's right column, a style's tilemap never
  uploaded. ~2 min the first time, ~15 s cached. Re-pin only against the cartridge: a known-word count that moves
  means an upload was added or lost.
- **half-camera-edge** (leg 40 +2846 from the leg's own start, loc 0DD; 73 px before, on one frame in every 16): the
  broad pin -- two loads and the camera streamed every way: BG1 1958 known words, BG2 1505 in the half-camera mode
  (`$0BC9` bit 7: its own window `$1D12-$1D18`, committers C0/95E3-9683, builders 8285 / 8305 / 8385 / 8405), BG3 2048
  (built from the map), none different from the cartridge's VRAM, and the frame where 12 cells of BG2's tilemap are
  not the map's at its scroll is the cartridge's to the pixel. Four mutations: no cell drawn from the tilemap, the
  half-camera crossing at `$1F` not flagged, BG2's columns started at the camera's row, the room before's words kept
  known past a load. ~20 s.

### field-picture-*-vs-cartridge (`tools/field_picture_cmp.py`): death-peak-snow, end-of-time-pillar, party-stack-order, backdrop-out-of-the-math, bg3-above-every-sprite, sprites-on-the-sub-screen-under-bg3, fixed-colour-over-the-map

A field PICTURE, the port against the cartridge from one cartridge state. A leg's own end picture is graded wherever the
route cut the leg -- after a walk, a load or a fight whose length is the timing class -- so it says little about how a
room is drawn. `tools/field_picture_cmp.py <name>` takes the cartridge's state at a leg's START (the route's, made from
power-on by tools/playthrough.py) or at a frame inside it (`at`: the leg's pad played that far on the cartridge, cached
in build/_fieldpic with the route's key), leaves the pad alone for 30-40 frames on both sides and compares the pictures at
the lag that fits best (`fieldpicture: <name> leg <n>[ f<at>] +<k> idle frames: <d> px differ at port <lag>`; `--png`
writes the cartridge, the port and the pixels apart to build/_fieldpic). Seven pictures, all 0 px
(disasm/notes/field_bg3_wave_and_obj_under_bg.md, field_draw_list_order.md sec. 6):

- **fixed-colour-over-the-map** (leg 122 f61500, loc 19F; 49,965 px before): op 0xF1 fades the throne room with
  CGADSUB 97 and no sub layer, so every BG pixel's operand is the fixed colour `$0121` (channel 6's rows, FD/C6E7) --
  the port did that math only inside a colour window (disasm/notes/field_quad_window.md, its last section). The one
  `own` picture: the state is cut inside a walk, so both sides go on with the leg's own 24 frames of pad and the
  port's first key is the leg's pad frame before the cut (an idle pad lets the port's direction go a frame early).
  Two mutations: the fixed colour only inside a window, the fade's target for its current value. ~4 min the first
  time (the state is 61,500 frames into the leg), seconds cached.
- **death-peak-snow** (the start of leg 135, loc 0F6; 19,770 px before): the snow is BG3 under the window wave --
  HDMA channel 3 gives BG3HOFS a line at a time (picture row r shows transfer r - 1), the wave's phase `$1DFB` moves
  four a pixel with BG3's vertical committers (C0/9721 / C0/975F), and the snow's priority-1 pixels, above every OBJ
  (BGMODE 09), half-add the party and the Poyozos under them. Four mutations: the row on its own transfer, the phase
  left alone, BG3's priority tiles under the sprites, the rows never handed to the bake.
- **end-of-time-pillar** (the start of leg 107, loc 1D0; 3,605 px before): the lead stands in a pillar of light, a BG
  priority-1 pixel over its OBJ; with OBJ on both screens the pillar adds the sprite, its sub pixel. Three mutations:
  BG3's priority pixels only, the foreground re-drawn over the mixed pixel, the sky's rows on their own transfer.
- **party-stack-order** (the start of leg 126, loc 1DE; 312 px before): the party's three members on one pixel, the
  third in front -- the room's last object is a party member, so C0/A810 returns at A88C before the party tail and the
  draw list keeps the loop's order. One mutation: the tail whatever the last object is. (The picture does not move:
  every lag ties and +0 is printed.)
- **backdrop-out-of-the-math** (leg 130 f2531, loc 1A7 with a text box open; 846 px before, 12,179 before the wave):
  window 1 takes BG1 and BG2 off the main screen inside a disc; the backdrop left there is not in the colour math
  (CGADSUB bit 5 clear), so the disc is black and BG3's plasma on the sub screen does not show through. Around it the
  plasma waves under the open box, whose lines take no row shift. Two mutations: the backdrop always in the math, an
  open box turning the wave off.
- **bg3-above-every-sprite** (the start of leg 88, loc 0A5, Magus's lair; 299 px before): a room with no colour math
  whose trees are BG3 priority-1 tiles and whose bats are OBJ of priority 3 -- BGMODE 09 puts BG3.1 above every OBJ,
  so the bats hang behind the silhouettes. One mutation: BG3's priority tiles not re-drawn over the sprites.
- **sprites-on-the-sub-screen-under-bg3** (the start of leg 39, loc 0D6, Arris dome): TM 04, TS 13, CGADSUB 44 -- BG3
  alone on the main screen and everything else, the sprites too, seen through it. The guard of the pass above: its
  first form covered the mixed sprites with plain dust (415 px, nine playthrough legs). One mutation: a mixed pixel
  left alone only with OBJ on both screens. (A still picture: +0 is printed.)

`attract-0a5-bats-behind-the-trees-vs-rule-cartridge` (`tools/frame_region_cmp.py`, the lockstep vehicle) pins the same
rule in the attract's own visit to Magus's lair: two whole frames of the bats' stretch, port f5540 against the
cartridge's f3473 and f5600 against f3534, 57344 / 57344 identical each (263 px apart at f5540 before). Full tier
(~2 min). The mutation is bg3-above-every-sprite's.

Full tier (~20 s each with the route's states made; the states themselves come with the playthrough check's). A pixel
apart is a bug: re-pin only against the cartridge, never to the port's own picture.

### sprite-pack-tile-index-is-11-bits (`tools/sprite_pack_check.py`), playthrough-leg-126-ayla-frames-vs-cartridge

A sprite frame's chip word carries an 11-bit tile index: the anim drain's two copiers mask it with `AND #07FF` (C0/E687,
C0/E534; disasm/notes/sprite_chip_tile_index.md). The extractor read ten bits and capped a character's pack at 1024
tiles; Ayla's has 1120 and 29 of her frames use tiles $400-$45F, drawn from the tiles 1024 below.

- `sprite-pack-tile-index-is-11-bits` (quick, under a second) prints two counts of the user's own ROM and pack: the
  extractor's sprite 5 (1120 tiles, no chip past them, 29 frames on tiles 400-45F) and ct_assets.dat's seven characters
  (1785 frames, no chip past their packs). A pack extracted before the fix reads 1024 tiles / 133 chips past: run the
  asset step again (`python assets/extract_assets.py <rom> ct_assets.dat`). Two mutations: the 10-bit cap on the pack,
  the 10-bit bound on the tiles kept.
- `playthrough-leg-126-ayla-frames-vs-cartridge` (full, ~40 s) is leg 126 alone (`tools/playthrough.py cmp
  126_wing_dalton`, its own scratch folder): the leg ends on the cartridge's picture, 275 px before. It exists so the
  compositor's mask has a check its mutation can run; the playthrough check pins the same line.

### jackie-saves-census-vs-oracle (`tools/jackie_census_cmp.py`)

Real battery saves across the story (saves/downloaded/ctjackie, gitignored; fetched by `python tools/fetch_saves.py`
from tools/third_party_saves.json, and ch16's state made by recipe `jackie_ch16`), booted the
player's way and pressed through with A. Seven saves whose world scripts needed what the 2026-10-14 census found missing
(ops 24, 44/45, 4F and the native C2/7BC4) must run without a PARKED/UNDERIVED line; ch16's world map buffers after op 4F
equal the cartridge's (`map ch16 diffs 0`); ch23 (loc 173, after the Ocean Palace) pins the frame with the lead drawn --
the lead is `$0197`'s object, not the first fn0 with op 0x57 (Crono's own load). Untiered (full run only, ~2 min).

The `lead ch23` hash is the port's own picture (a render canary): re-pinned 2026-11-11 when the lead took its own
character's sheet -- the old picture had Marle's object drawn with Crono's frames in her palette row. Its mutation puts
sprite 0 back.

### menu-load-screen-saved-names-and-clock-vs-oracle, the renamed-characters checks

A name is the record at `$7E:2C23 + 6 * char-id` and nothing else (the port has no copy of its own), and a save's summary
prints the slot's records, `+0x05B0`. Five checks poke or save names out of the naming screen's keys -- both quotes (E1, E2),
a typed space (EF), an erased letter (FF), digits and signs -- and compare whole pictures or text rows with the cartridge:
`menu-load-screen-saved-names-and-clock-vs-oracle` (`tools/boot_loader_cmp.py --edit ... --open 0..2`: also the hours' tens,
99:59 past `$0406`, the gold hidden by `$7F:0190` bit 7, a save in window colour 2), `menu-renamed-characters-vs-oracle` (Equip,
Item with an item's seven users, Form), `menu-tech-description-renamed-characters-vs-oracle` (a dual tech whose description
begins with Crono's name, typed letter by letter), `menu-save-summary-renamed-characters-vs-oracle` (a save made on the overworld) and
`field-textbox-renamed-character-vs-oracle` (`tools/textbox_window_cmp.py names`, a line that names Lucca, typed letter by
letter).

A headless run that starts in a scene (`--scene N`) without a new game or a state has zeros in the records, and the port prints
nothing for such a name, so the text after it moves. No game reaches a box that way: the new game's op 0x4E writes the names
before the first scene (the cartridge's engine would print 256 glyphs, C2/5C17's count from 00). A drive that grades such text or
its timing pokes the new game's names (CT_POKEWRAM `2C23=A2,...`, `tools/ctlib/newgame_names.py`).

### menu-boot-loader-era-* , menu-save-screen-era-unknown-vs-oracle (`tools/boot_loader_cmp.py --walk / --loc / --save`)

The era line of the summary keeps the name drawn last (C2/D3C3 against `$0D77`; disasm/notes/boot_loader.md 5.3): blank on the
Load screen for a save of era 0 until another era has been shown, "???" after it, and always "???" on the Save screen.
`menu-boot-loader-era-drawn-last-vs-oracle` walks the cursor of a public battery as it is (saves/public/zophar/chrono-1.srm, slot
0 at 1DA) and grades the era line alone (x 32-103, y 149-164) on 70 frames; `menu-boot-loader-era-walk-whole-picture-vs-oracle`
puts slot 2 of ctsave02-future.srm at 1DA (`--loc`, the checksum made again) and grades every pixel of 70 frames;
`menu-save-screen-era-unknown-vs-oracle` loads ctsave16-lavos.srm's slot 0 and goes to the menu's Save screen. Re-pin only
with the cartridge's evidence: the lines count differences, and 0 is the only right number.

### New Game + (`menu-boot-loader-new-game-plus-vs-oracle`, `menu-boot-loader-dim-row-text-vs-oracle`, `new-game-plus-mark-path`, `shadow-route-new-game-plus`)

The Load screen of a cart with a finished game, every pixel of 160 frames against the cartridge; the same screen of a cart
without one, where Left and Right do nothing; A with a direction on one frame, on the list over an erased save and on the question
(`menu-boot-loader-a-with-direction-vs-oracle`, `menu-boot-loader-question-a-with-direction-vs-oracle`); the mark in the battery file from the end of the game to the next start; and
FF/FAED, what the save hands on, byte for byte. disasm/notes/new_game_plus.md. 0 is the only right count of differences.

### The menus' pad: held arrows, START, L / R and a Custom control pad

Five `tools/menu_audit_cmp.py` drives, every frame against the rule's cartridge: `itemhold` (`menu-item-held-arrow-vs-oracle`: an
arrow held in a list that scrolls, START under it), `cfghold` (`menu-config-held-arrow-vs-oracle`: the plain repeat, 32 frames
then every 5), `techscroll` (`menu-tech-list-scroll-vs-oracle`: the Tech list's slide and pages), `shophold`
(`menu-shop-held-keys-vs-oracle`: the same in a shop, L and R held) and `remap` (`menu-remapped-confirm-and-cancel-vs-oracle`:
`$2993` / `$2994` poked to Y and Select on both sides). `field-menu-dpad-autorepeat` is the port alone, in the quick tier. In a drive a
press is `(mask, frame)` or `(mask, frame, n)`, held n frames; START, L, R, Y and Select go through CT_HOLDBTN, so they combine
with an arrow. Four more give the port the pad word itself (`PADWORD`), so any two keys combine: `openheld`
(`menu-arrow-held-through-the-opening-vs-oracle`), `techmembers` (`menu-tech-members-held-arrow-vs-oracle`), `itemkeys` and `techkeys` (`menu-item-two-keys-at-once-vs-oracle`,
`menu-tech-two-keys-at-once-vs-oracle`).

### menu-exchange-vs-oracle (`tools/menu_exchange_cmp.py`)

The party exchange (menu mode 5, screen `$07`): the field's Y at storyline 0x49 opens it, the song task posts `14 3E` and
`81 01 FF`, the cursor walks the two columns, Robo is picked from the reserve and swapped for Marle, B closes it (the song put
back, the field reloaded with the new party). The recipe gato_wait on both sides (`7F0000=49, 2982=02, 2983=03, 0126=00`;
the port's SPC is the state's, in lockstep): the party, the roster `$0F02-$0F0C`, the picks, the cursor, the song bytes,
`$0D10` and `$0119`, each while the screen owns it -- 0 differing over 2937 frame-fields (2267 when first pinned; the BG3
wave's bytes and `$0DA0` were added 2026-10-18). Quick tier (~2 s). The picture is graded by
menu-exchange-picture-vs-oracle (full tier, `tools/menu_exchange_pic_cmp.py`: 0 px differ on its frames).
disasm/notes/menu2_form_screen.md 2.14.

### battle-victory-teardown-frames-vs-oracle (`tools/battle_victory_teardown_cmp.py`)

The victory's C1/356D takes four frames: one C1/1BAA queue removal per seat in V, V+1 and V+2 (each closed by C1/007E's
wait), then `$95D5 = FF`, the C1/0C2D repaint and the pose ladder's arm in V+3; the first victory pose publishes in V+5.
GATO's fight made into a Dark Matter kill with tools/battle_ab.py's pokes, Magus solo and Magus + Crono + Marle, on the
rule's cartridge and the port: the queue, the chooser, the menu bytes, `$E5`, `$A1` (from V) and `$9907` from V-2 to V+40,
0 differing on both parties (the engine before 2026-10-13: 95 and 114). Full tier (~35 s). Needs gato_wait.state. Re-pin
only after looking at both sides' frames; the zeros must stay zeros. disasm/notes/battle_end_ui_teardown.md sec. 9.

### battle-xstrike-death-fade-waits-for-the-effect-vs-rule-cartridge

An enemy a tech kills: CD/0043, the death routine, waits until `$CCEA` is 0 (the tech's effect program has ended and
CD/0453 has cleaned up) before the #95 post and the red fade record 10 (`$0598 = 40 C0 0F 10`); the clean-up's own colour
record is the same record 10. The magus_scene state, a recipe twin of the user's snes9x capture (the Diablos fight),
X-Strike learned by `CT_POKEWRAM`:
pins `$CCEA` cleared at f795 and the death's record f797-812 (the rule's cartridge: f796, f798-813). Before, the port
waited a fixed two frames, its fade started at once and the clean-up's record overwrote it: the corpse dissolved in its
own colours. Input made by recipe `fxr_magus_scene` (tools/fixtures/rest.json).

### field-savepoint-a-opens-the-save-screen-vs-rule-cartridge / field-shelter-only-on-the-save-point-vs-rule-cartridge

The save point. Its object (the same script in every location that has one) sets `$7F01CF` bit 7 while the lead stands
on its tile and, on A (the pad's `$00F8` bit 7, op `31`), runs `C8 40`: mode 6, screen `$0B` (C2/D4F0), the Save screen
without the ribbon, whose B closes the menu (C2/82B2). The first check holds A on the tile of
`saves/field_re/savept084_lake.state` (a recipe twin of the user's game state on loc 084's save tile, made through the
ROM's loader) and
pins the park, the menu's C frame, the save's jingle (slot 1 written) and the script's resume; the frames are the
rule's cartridge's (the park 3 frames apart, every step after it equal; the screen 0 px from the cartridge's). The second
tries the Shelter off the tile (refused: C2/9969 clears `$77C8` bit 1 when `$0D34 != 0`), then on it: the party's HP
and MP restored on the cartridge's values, a frame ahead (the port's input convention). Both read the input made by
recipe `fxr_savept084` (tools/fixtures/rest.json).

### sweep-band-25a3 (`ct.exe --sweepband25a3`) / battle-flame-toss-band-vs-rule-cartridge

The band C1/25A3 (C1/1FDD's routine 0: Slash, Lucca's Flame Toss, the enemies' area 08) against the ROM micro-executed,
8000 fuzzed cases over four battle states, all of WRAM compared but the direct page; the tally counts the cases with two
victims or more on each side and each `$9608` arm, and the check fails if any is zero. The live check plays the Manoria
nuns fight with Flame Toss learned (`CT_POKEWRAM 2839=80`) and pins the staging `$9604-$9608 = 00 01 04 02 01` and the
victim `$AD8E = 04` the rule's cartridge shows for the same target. Both read battle states made by recipes
(`fxr_m81_nuns` in tools/fixtures/rest.json, the sweep's four states in tools/fixtures/battle.json).

### field-organ-door-opens-live (`--scene 129 --loadwram m81_naga_after_fight.lakewram --walkscript …`)

The same machine on a door a SCRIPT drew, played live. From the WRAM after the Naga-ette fight the drive mashes A
through the scene and Frog's naming (`CT_HOLDBTN` Start accepts it), plays the Manoria cathedral's organ from below
(obj13: `E5 27 01 28 04 0C 04 3B` copies the door's rect over the wall on all the planes, C0/AF4E) and walks right
and up into the door. The countable is `doorlist: f3634 C0/28C0 tile 070D` (`CT_DOORLIST`): C0/9D35 found prop1
bit 4 on the tile ahead and C0/0D3E took the request; `changeloc: scene 129 -> 130` says the walk went through. The
host's collision planes (`f->C`) take a scripted copy by re-reading the destination rect from the WRAM
(`fieldCollFromWramRect`); its old copy of its own packed cells dropped the door flag (zb bit 5), so the exit took
the party through the door shut. A `--loadstate` / F9 hides this (it re-reads every plane from the WRAM), which is
why `field-loadstate-keeps-the-door-the-organ-opened` passed throughout. Its input `saves/field_re/m81_naga_after_fight.lakewram` is made by recipe
`fxr_m81_naga_after_fight` (tools/fixtures/rest.json). The request's frame is the port's own drive's; re-pin it only for a
change that moves the walk or the scene before it.

### field-scene200-prio0-occluder-order (`--scene 200 --at 632 143`)

Pins that a `$0F80` priority-0/1 occluder blanks a sprite pixel ONLY where it is in front
of it. On hardware OBJ-vs-OBJ is settled first by OAM index and only the winner's priority
is weighed against the BGs, so the front/back answer is the same `(group, Y)` key the draw
list already sorts by. The port cut them AFTER every sprite instead, i.e.
unconditionally — and scenes 200/401 have three companion sprites at `$0F80 = 0x04`
(group B, OAM base 0x1A0, the BACKMOST group) sitting on the knight, Crono and the
princess, eating most of all three. The oracle's OAM has those companions at entries
104-115 (priority 0) BEHIND the characters at 28-43 (priority 2) and draws all three
whole. Occluders now cut at their own turn in the sorted list, which also retires the
`ctlLocked`/player-mask exception: the intro blanket (group C, the FRONT group) still cuts
sleeping Crono and `render-scene1-snapshot`'s fnv is unchanged. The NPC count in the
signature includes the occluders now (they are entries in the draw list); the fnv is the
canary.

### field-obj-unit-priority-seated-soldiers-vs-oracle (`tools/frame_region_cmp.py`, loc 07B)

Pins that every OBJ UNIT takes the priority byte the anim drain gives it and that a
priority-0/1 unit loses to BG1/BG2 even when the object's other half does not. The 600 A.D.
castle's seated soldiers are `8E 12` ($0C00 = 20, $0C01 = 10): the cartridge hides their
lower unit behind the chair, the port drew it over the chair (the user's F5 capture
ct_debug_022). Port seeded with `saves/field_re/loc07B_soldiers_seated.lakewram` against the
oracle on the `.state` it was cut from: the whole frame identical. The fixture's recipe is in
regress_inputs.json; disasm/notes/field_obj_unit_priority.md.

### field-scene434-decision-box (`--scene 434 --talk 11` + `TB_AUTOADV=1`, frame 500)

Norstein Bekkler's lab, captured on the OPTION page of its `C0 40 03` box (operand1 = the
string, operand2 = the option-line range per C0/367C, so 0x03 = lines 0..3 = four
options). Pins two render facts measured against the oracle at the same box: the decision
window is the ORDINARY 80-row dialogue window on every page (it used to be auto-sized to
the page's line count and 9-patched, giving a 2-line prompt a 53px box — the oracle's
prompt and option pages occupy identical rows and the window texture maps 1:1 onto them,
checked pixel-for-pixel against `saves/ct_window.bin`), and the cursor is the ROM's
pointing HAND, not a triangle and not the menu's hand (`src/data/menu_itemdetail.h` agrees
on 63 of 138 opaque pixels). `src/data/dlg_cursor.h` is generated by
`tools/gen/dlg_cursor.py` from an oracle frame minus the window texture — the same fb-lift
that produces `T_WINDOW` itself. Brittle-by-design pixel canary; the capture frame (500)
is chosen because the box's own pages advance on a timer under TB_AUTOADV.

### field-battle-zorder-bat9-oam / -forest-live (the battle draw list)

Two halves of the same law. The ROM has no "PCs over enemies" rule: CF/E83F builds a list of the
render objects `0x0C..0x16` (= combatants 0..10) keyed on `LDA $1D17,Y` = `$1D23+cmb` = the LIVE
SCREEN Y, SELECTION-SORTS it DESCENDING, and hands out OAM blocks from ENTRY 4 up (`LDY #0010 / STY
$C9`; entries 0-3 are the bracket/hand). Lower OAM index = in front, so the largest Y is FRONTMOST
and the two kinds INTERLEAVE. `-bat9-oam` grades the sort against the ORACLE'S OWN NUMBERS: the
`CT_BATTLE_RENDERWRAM` vehicle reads the seed's `$1D23`, and `bat9_lake.state`'s OAM blocks decode to
objects 8, 6, 0, 2, 7, 1 — including the cmb0-before-cmb2 TIE at Y=128, which is the ROM's
`BCS`-keeps-the-earlier rule. `-forest-live` grades the same order built from `h->mvLiveY` in a
RUNNING fight, so it also pins the claim that our mover's Y IS `$1D23` (both read Marle 144, Hetake
127/95, Crono 71). Dossier: `disasm/notes/battle_sprite_zorder.md`.

### field-battle-cyclone-holds-its-facing-until-the-idle-reaim

The Cyclone's script has no op 72 (C1/5FDE), so Crono keeps the spin's last facing (down) after the act end and the
idle walk's re-aim latch C1/2F22 turns him up and publishes the pose (cartridge: `$96DB` 01 at f627, 00 at f951,
C1:2F94). Pins the spin's last `ascface` and the first seat-0 `pcwalk ... aim=1`. Mutation: an act-end re-aim of
every PC attacker (the removed SETTLE) leaves the latch nothing to change -- no aim=1 line, the check fails.
Dossier: disasm/notes/battle_facing_engine.md section 4 (correction).

### field-battle-item-revive-hand-on-fallen-vs-oracle

Revive's target hand sits on the fallen ally, not on an enemy. Revive's group is 03 (CC/1BB5), which has no bit 7: the
hand renderer used to take only bit-7 groups as PC-side and read `$9614` (an index into the fallen list) as an enemy
slot. C1/1979 has no side test: it draws on the actors of `$A62D`, which C1/20E0 fills with the fallen seats. The check
drives the `field-battle-item-revive` seed (Crono alive, Marle fallen) into the target select and reads
CT_BATTLE_HANDTRACE on f190: `cmb=1 oam=A0,5F`. The cartridge's own bytes match, from gato_wait.state with
`tools/battle_ab.py`'s `item_pokes_marle(0xC7, dead=True)` and `d,d,a,a` from c640: `$A62D = 01 FF FF`, `$0700 = A0 5F 00 32`
at c678. One mutation (the old `group & 0x80` gate) turns it red.

### field-battle-item-{elixir-script,ether-mp-row,heal-op43,revive-op43}-vs-oracle / field-battle-tech-cyclone-front-entry-vs-oracle

The anim-script ops a7b7a5d ported on a branch, reconciled with main (`disasm/notes/battle_asc_inert_ops.md`). Each
is a `--battletest` drive on a `saves/battle_re/*.raw.wram` seed whose trace lines carry the LOGICAL oracle's own
numbers at the same rel (frame - `$A013` rise): the Elixir's C0/C2 orbits (mover mode 5, the `$A3DF` depth flip),
ShowDamage's `$2300/$2380` copy, record set 1 and the popup animator CF/E781 (`$AC5A`, `$A0E8`, `$A0DC` set and
cleared, the MP number resting 18 px higher on D1/5E49); the Ether's kind-2 number on the same curve; Heal's six and
Revive's one op-43 stores and the objects' positions after them; Crono's always-front FE entry through the Cyclone
(the list sees `$A5CD` one frame after ops 27/28). `attract-0ad-battle-turn-machinery-vs-oracle` carries the
X-Strike's four FE edges (CT_BATTLE_ZTRACE). Re-pin only after re-measuring the oracle side
(gato_elixir.state / gato_cyclone.state / attract_demo_battle_f1850.state, the recipes in the checks' notes).

### field-battle-idle-dwell-rate (`CT_BATTLE_RENDERWRAM` + `CT_BATTLE_IDLETRACE`)

An idle-window entry lasts `dwell` VISITS of the C1/3407 cursor tick, and a visit is NOT a frame —
C1/3232 dispatches a rotating group. Measured on the oracle's own counters (`--monitor "$9695:1"`
etc.), the DECs alternate **13 / 7 frames** in both bat2 and bat4 = exactly **2 dwell units per 20
frames**, and the outputs agree (the Beetle's cursor steps every 20f at dwell 2, the Avian's every
~30f at dwell 3). The port used 2 frames per unit — five times too fast, which is the user report
this closes. **The line pins `dt=` (the frames the previous entry held), not just the cursor**: the
first version of this check pinned `(frame, cursor)` pairs and its mutation SURVIVED, because 20
frames at the wrong divider is still 2 cursor steps modulo the Beetle's 8-unit cycle, so every
sampled frame lands on the same cursor. Pin the QUANTITY, not a sample of a periodic function.

### field-battle-enemy-name-list / -hud-name-after-victory (the strip's enemy names)

The name box is built ONCE, at staging, by CC/ECB2 — dedupe the staged slots' ids into the 3-entry
list `$98FF` (counts in `$98CC`), copy each type's 11-byte `$CC:6500` record into the strip's text
buffer `$7EACBC + k*24` — and **never re-read**: `--monitor "ACBC:12" --writer` over a whole forest
fight logs ONE write (CC:ED66) and nothing after, and at the victory results screen the oracle reads
`$96F8` all-00 and `$AF02` all-FF while `$ACBC` still holds "Hetake" and its strip still shows it.
`-enemy-name-list` pins the BUILD (dedupe + per-type counts + the fact that 0xEF is the record's
SPACE, so "Avian Chaos" and "Blue Imp" survive whole); `-hud-name-after-victory` pins the RENDER
~1000 frames after the last kill (the box still reads "Gato"), which is the user report: an empty
box read as "this menu should have disappeared". Dossier: `disasm/notes/battle_hud_enemy_names.md`.

### battle-strip-upload-{main,item,cancel}-vs-oracle (the strip's upload pipeline)

`tools/battle_strip_upload_cmp.py main|item|cancel` runs GATO's fight from the same WRAM on both sides (gato_wait.state,
Crono alone with every tech and 99 MP) through the drives of `disasm/notes/battle_hud_upload_pipeline.md` and grades, from
the band's settled frame to the drive's end: the WRAM images the menu pass writes (`$0CC0`, `$A6E1`, `$0E80`, `$0B40`,
`$99E3`; port f = cartridge f), the strip's VRAM (`$7820` / `$7A00`: the port's `CtBattleStripVram` at f against the
oracle's `--monitor V7820:384,V7A00:384` at f+1 -- the port's upload is the NMI that opens the next frame) and the strip's
thumbnail rows (port P = cartridge P+2), then lists the frames where the strip's picture changes on each side. The pinned
events are the dossier's: the HP refresh c596, the hand c648, the Tech list c660, its hand cleared c668, the confirm's band
c686 (main); the item list c668 and its cursor c680 (item); the cancel c672. A change that moves one of them is a timing
change of the menu pass or of the NMI's copy, never a re-pin without a cartridge run that shows it.

### attract-party-leave-visit-vs-logical-oracle — a leg's length is a visit count

USER REPORT (translated from Portuguese): *"the demo scene is ending a little before the music"*. The attract's legs are graded against the
LOGICAL oracle (`disasm/notes/attract_leg_clock.md`), and the first hub was 8 frames short because op 0xD4 (C0/394E)
scanned the membership array `$2980` instead of the party OBJECT slots' `$1101,X` -- so its exit carry, which `5AB4
BCC` turns into the end of a visit, came out 1 where the cartridge's is 0. The check pins the visits themselves, on
`$2980`'s writes: the hub's leaves at post+38 / +42 and the 1F5 at +66 (the oracle's f39 / f43 / f67), and the 0AD's
closing swap as three ops in one visit then one. ⚠ **Re-anchoring after a change like this is MEASURED per vehicle**
(`--selftest`, lockstep, unpaced interactive each number the attract differently): run the old and the new binary,
diff their `$0100/$0119/$1E00` timelines, and move each check by the offset of ITS frame. Taking the first shift under
which a check passes is not enough -- on a still frame several shifts pass (field-07d-obj8-spawns-on-lead passed at +10;
its frame had moved +12).

### menu-x-refused-off-the-field-main-loop (`CT_MENUGATE`) — X only works where C0/00A1 runs

USER REPORT (translated from Portuguese): *"the menu can be opened on the save selection screen, in the intro, etc"*. C0/00A1 `JSR C0/18D9` is the
only caller of the field's X poll in bank $C0, inside the main loop C0/0097..00BD; op 0xC8 (every mode: naming, the
load shell, a shop), op 0xFF < $90 (the title, the credits, a gate warp) and op 0xDF/0xE1 all leave that loop, so the
cartridge cannot open the menu under any of them. The port excluded the naming screen alone. `CtSceneOffMainLoop` now
answers for all of them, and `CT_MENUGATE` prints every X press with the gate's inputs -- the check pins a press on the
title (`seq=2`) and one on the load screen (`shell=65`), both `explore=1 $0162=00 $0110=00` (C0/192F-193D alone would
have opened the menu) and both `refused`; the loader row line is the liveness.

### fair-silver-points-shown-vs-oracle / fair-silver-points-tally-persists-on-entry — the Silver Points chain

USER REQUEST: *"implement the silver points count in leene's square"*. The count is three ROM mechanisms the
port lacked (`disasm/notes/fair_silver_points.md`): the init pass never ran op 0x53 (C0/693D), so loc 5's obj0 fn0
`53 52 00 1B` never loaded `$7F0052` into the tally local and every entry restarted the count at 0 -- the first win
then wrote 1 over the saved total through fn3's `58 1B 52 00`; the live VM stepped over op 0x4C (C0/680C), so the
keepers' `4C 00 02 7E 1B` never put the count into `$0200`; and the dialogue carried a literal `{num}` where code
0x0D (C2/5953) prints `[$3D]` = `$0200` in decimal. `-shown-` grades the keeper of the Tent of Horrors from a fresh
load seeded with the ORACLE's flags (`saves/field_re/fair_sp1.flags`, `$7F0052 = 01`): local `$1B` = 01 at f0, `$0200`
= 01 at the A press, and the box text; `-tally-persists-on-entry` wins the bell on the same fresh load and pins 01 ->
02 in the local, then in `$7F0052`. `CT_FIELD_MEMMON` reads bank $7F through FLAT addresses (`10052` = `$7F0052`).
The oracle side of each (`tent_keeper_lake.state`, `s5_bell_marle.state`) is in the check's notes.

### shop-buy-sell-ram-vs-oracle / shop-screens-vs-oracle — the shop, RAM and picture

USER REQUEST: *"implement the shops"*. Event op 0xC8 $80-$BF is menu mode 2 = screen $0C (the shop number is the
operand & $3F); the dossier is `disasm/notes/shop_screen.md` (section 12 = the port). `-ram-` drives the fair
merchant's shop $10 from `saves/field_re/shop90.lakewram` (the oracle state's WRAM) through a buy and a sell of a
Karate Gi and pins the windows ($04CA max+1, $1044 total), the bag and the gold after each commit, the $55 trade
sound with its throttled blip, and the script resuming at the close -- the values the oracle's bs_a run measured
(C2:FDD3 / 87BD / 87D0 / FDAF / 87F3). `-screens-` runs `tools/shop_screen_cmp.py`, which drives BOTH sides the same way
and compares eleven whole frames at 0 px. ⚠ **The frames are ALIGNED, not equal**: the port opens the shop 22 frames
sooner (the menu shell's black and its C2/83B2 fade-in are not modelled -- the X menu's neither), an oracle `--peek`
picture lags its logic by one frame, and the cartridge's menu reads a press one frame after the pad latch; the
tool's docstring states each offset and where it was measured. If the shell's timing is ever ported, the tool's
offsets are what changes, not its expectations.

The same work re-pinned seven menu checks for one colour (the hand's and the arrow's OBJ mid grey is 107,99,99 on
the oracle's own Item, ribbon and shop frames; the shared assets had 106,98,98) and two Form checks for the sprite
machine's picture lag (a new pose shows one frame after the OAM -- measured on the shop and on the Form screen).

### field-arrival-gate-vs-oracle — the event VM's local words are little-endian

USER REQUEST (queued 2026-09-24): unify the VM's local-word byte order. The event VM stored a local WORD big-endian
(`ct_vm.c` r16/w16, the CTViewer convention) where every ROM word op is a plain 16-bit load/store: op 0x13 is C0/6313
`REP #20 / LDA $7F0200,X`, and C0/42C9's `LDA #0008 / STA $0D00,X` went through the same w16 (so
`field-pc-slot-arm-stores` had pinned the bug: `0D00=00`, re-pinned to the oracle's `08`). Op 0x49 (the pointer read,
C0/67C7) had no arm at all, so the twelve locations that open with `49 05 01 7E nn` + `13 nn <location> ..` -- where
did the party come from -- never matched. `tools/arrival_gate_cmp.py` pokes `$0105` into `saves/ow_w0.state`,
teleports the ORACLE into location 65 through its own loader, then hands that WRAM (graded bytes cleared) to the port
and reloads 65 with `CT_CHANGELOC` so the port's init pass derives `loc[0B]` and `$7F01A3` itself (`--loadwram` alone
overlays `$7E` after the init pass). Both arrivals ($01F0 -> bit 3, $01F1 -> bit 4) must match. The fix routes the
whole variable grid, the pointer read 0x48/0x49 and the local arithmetic 0x5B..0x6F through move.c's
`--sweepops`-graded bodies in step() AND the init pass; `assets/script.py` mirrors it (`ct.exe --vm` 512 OK), and op
0x60's length is the ROM's 4 (C0/6AC9), not 3.

### field-textbox-window-vs-oracle / lockstep-textbox-four-lines-tent-keeper / lockstep-decision-box-s434-clean — the dialogue window

USER REQUEST (queued 2026-09-24): port the textbox's 4-line window (`$0131`). `disasm/notes/textbox.md` section 4 has
the derivation: four lines a page (C0/2126's line cursor `$0131` wraps 3 -> 0; a page CLEARS, nothing scrolls), a
typewriter that renders on every state-6 iteration with a break costing its own, the line buffer `$7E:F000` reaching
the screen through the field NMI (C0/EB79 -> C0/6ECB, into window line `$0131` while `$0136 != 0`), the text row at
window top + 10, the closing quote's own glyph, and a pressed page whose clear (1FB4) is the next frame's.
`-window-` runs `tools/textbox_window_cmp.py`: the tent keeper's four-line box and Marle's page turn, both drives
ALIGNED (the port's press on the frame the cartridge reads its own), the text rows compared at 0 px on 21 frames --
typing, breaks, the end, the old page leaving line by line, the new page's first characters. The two lockstep checks
grade the machine (`$0129`/`$0126`/`$0134`/`$0131`) every frame with `CT_FIELDLOCK` + `CT_PROJECT=box`.
⚠ The same work re-pinned ten checks whose frames or pictures moved with those facts (the notes of each say which);
`field-textbox-typewriter-vs-oracle` went from "apart f101..f479" to CLEAN over 1099 frames. Open, graded nowhere: the
decision hand is on screen two frames after `$0162 = 2` on the cartridge (the port draws it from the arming frame;
the routine is not found), the window's open-ramp pixels, and its left-edge weave.

### assets-dialogue-every-script-box-reads-the-rom / field-loc010-obj9-last-string-types — the table's last string

USER REPORT 2026-09-30 (F5 capture `build/ct_debug_003.state`, loc 010): a window opened with no text and stayed.
obj9's `BB 26` asked for string 38 of table `$FF:8400`, and the pack held 38 strings (0..37): no string, so the
typewriter never finished, state 7 never came, and no press could dismiss it. The ROM keeps no string count --
C2/57E7 `LDA $0C / AND #00FF / ASL / TAY / LDA [$0D],Y` reads string idx as the u16 at table + 2*idx -- but the
packer bounded each table with a CTViewer heuristic that needs the NEXT pointer, so every table lost its last string,
and 16 boxes in 16 locations ask for exactly that one. `tools/dialogue_refs_check.py` walks every location script
(from every fn pointer on through internal RETURNs), pairs each box op with its script's 0xB8 table and compares the
string with that ROM read, twice: in `ct_assets.dat` (`dat` -- a stale pack fails here) and in the extractor's own
output (`extractor` -- the mutation). The field check pins the reported box through the engine (`--talk 9`: typed
from f16, state 7 at f44). Re-pin the first only if the script walk legitimately finds a different box census.

### field-inn-sleep-vs-rule-cartridge — sleeping at an inn: loc 10F's way back and the wake-up

USER REPORT 2026-09-30 (F5 capture `build/ct_debug_004.state`, the Truce Inn keeper's "Check in?"): after sleeping
the screen stayed black. The keeper's `E0 0F 03 08 08` sends the party to loc 10F with the way back stored in
`$7F0166..016C`; 10F's obj0 counts, copies it into locals 0A-0D and leaves with op 0xE2 (C0/3B9E: op 0xE0's
fade-change with every operand a LOCAL), which the live VM stepped over. `tools/inn_sleep_cmp.py` runs the cartridge
under the rule and the port seeded from its WRAM (`saves/field_re/inn_sleep_10f.state` / `.lakewram`, made by
teleporting `base_loc6` to the counter, poking the keeper's five stores and teleporting to his destination) and grades
the return (frame, location, tile, facing), the beds and the wake-up walk of obj1/obj2 frame for frame. The walk found
two more mechanisms: the init pass lacked the result-word loads 0x19/0x1C and wrote the PC loader's own `$1100,X` only
after every fn0 (Marle took Crono's bed), and the host's scripted-lead follow rounded the lead's words. The walk
starts on the same frame on both sides (f335) since the re-pin of 2026-10-22: the walked load (field_cost.c) prices loc
00C's reload to the cartridge's frame, which closed the earlier pinned residual (the port's walk one frame early); the
comparison still aligns each side on its first step. Op 0xE2's own handler is graded by `sweepops-player-script-opcodes`
(its seeding was blind at first: two mutations survived a zeroed local array).

### menu-shell-open-close-vs-logical-oracle — the menu shell's open and close

USER REQUEST (queued 2026-09-24): model the menu shell's timing. `disasm/notes/menu_shell_timing.md` (sections 1-6
derived, section 9 the port) is the whole timeline: the caller's 15-frame fade, the switch, 16 black init frames with
the NMI off, the screen's substate 0 (the ribbon builder's yields, the shop's C2/DACA), the fade-in C2/83B2, the first
input call at P+1 dropping A/B/L/R, and on the way out C2/83CA's fade-out over the frozen image, the RTL, the field's
reload and C0/2824's fade-in. `tools/menu_shell_cmp.py` compares the brightness level of every frame on the X menu and
the shop against the LOGICAL oracle (the real-time one has lag frames in both builds) -- 0 frames differ. The reload
window is not graded here: its length comes from the location load model, graded by field-reload-cost-vs-oracle (the
reload's frames now equal the cartridge's: 39/39 and 38/38 at loc $082, 37/37 at loc $005; it was 2-3 frames short
when this check was written). ⚠ The same work re-anchored
46 menu checks: every drive's first wait after the menu opens grew by the shell's delta (19 field X, 18 overworld, 22
shop) and their frame-only lines moved with it -- nothing inside the menu changed.

### menu-open-sheets-and-tonic-clamp-vs-oracle / menu-wram-around-the-x-menu-vs-logical-oracle — the menu's RAM

USER REPORT 2026-09-24 (translated from Portuguese): *"when using a tonic, it is possible to exceed the character's maximum HP"*. The item appliers
clamp to the sheet's +$3F (effective max HP), which only the menu's open pass (C2/8139 -> C2/9875 -> C2/99B2: all
seven sheets recomputed and written back) makes true; outside the menu the word holds something else (1028-1029 on
party3_field). `-sheets-` compares the seven sheets after the open and a Tonic on Lucca (39 -> 88 on the recipe twin, both sides).
`-wram-` grades the menu program's own bytes every frame of one X menu against the logical oracle: the RNG cursor
$0D00 (C2/842F, from S0), the brightness shadow $0D10, and $0D38 -- which also pins the callers' RAM discipline (the
field's C0/011B / C0/0905, the overworld's C2/2E23 / C2/2E72) the port did not have.

### menu-equip-list-climb-and-preview-vs-oracle — the Equip screen's candidate list

USER REPORT 2026-09-24 (translated from Portuguese): *"when opening to equip weapons, the box does not rise with the canonical animation"*.
`disasm/notes/menu2_equip_change.md` section 5: C2/A4AF's eight-frame climb, the settled bar's own ramp, C2/A697's
descent after C2/A64D's yield, and the live preview C2/A5C3 / C2/A5E7 (new values in palette 2 / 7) the port never had.
`tools/menu_equip_list_cmp.py` runs one drive over all of it and grades three things on every frame f138-f330 against
the logical oracle: the rows of the window rules, the bar's pixels, the Attack digits' pixels.

### menu-equip-list-draws-no-count-vs-oracle / menu-equip-list-slide-draws-no-count-vs-oracle

USER REPORT 2026-10-09 (translated from Portuguese): *"the equipment count shows on the Equip screen when there is more than one"*. C2/8953 copies
each candidate's bag count into `$0F62` (and C2/9F75 stages it in `$04CA` for the slide's incoming row), but the row
writer C2/A569 -> C2/A59A puts the name's 10 cells and nothing else into the BG buffer; the port drew the count at x116.
Every earlier equip drive poked count-1 items, so nothing graded it. `tools/menu_audit_cmp.py equipcount` (Iron Blade x3,
Steelsaber x12) and `equipslidecount` (weapons 02-0D held 2-13, the one-row slide) grade every frame against the logical
oracle; `disasm/notes/menu_equip_list_no_count.md` has the oracle's BG buffer / VRAM rows. Re-pin only for an
oracle-verified change to the drives.

### shop-equip-mode-vs-oracle — the shop's equip sub-mode, every frame

Task 4 of the 2026-09-24 queue: Up/Down on Buy/Sell (C2/E017 -> substates 6-8) ran nothing in the port.
`disasm/notes/shop_screen.md` section 13 is the port and what its picture needed: the NMI's HDMA mask `$0D13` (the
equip set's scroll tables, all read from the ROM tables C2:C213 installs), BG2 V = `$0D0A | $0D0B << 8` (the second
window layout in BG2 map rows 32-59), the C2/8385 upload records (a redraw no record carries shows a frame late), the
description TYPING one decoded character per frame (C2/FA49's task; the buy and sell lists too) and the weapon's
colours 13-15 that C2/F5A7 loads into the party's OBJ palettes on the way back to Buy/Sell.
`tools/shop_equip_cmp.py` drives both sides through every path (the fair merchant, a Power Ring and a Third Eye poked
into the bag; the drive is in its docstring) and compares a THUMBNAIL of every frame (the oracle's `PEEK_THUMBS`, the
port's `CT_SHOTS_THUMBS`, the same records) on the LOGICAL oracle: port frame P = oracle thumbnail P+2, a press one frame
later on the port. Four lines: the mode f50-f501 = 0 frames differ; the buy list after it = 0 frames; the bag and
Crono's sheet after the shop closes = 0 bytes. `--peek F ...` adds full-resolution frames and PNGs under build/_shopeq/.

**THE ALIGNMENT (2026-09-24), for every menu tool.** The cartridge displays a frame's state during the NEXT frame (the
NMI at the end of frame P uploads its tiles, sprites and brightness together), so the port's frame P is the oracle's
`--peek`/thumbnail P+2 on the LOGICAL oracle, with the port's press one frame after the oracle's drive
(`tools/menu_audit_cmp.py` measured it on the member select's cursor, the screen switches, a field walk and the
menu's sprites). The menu tools had used P+1 (and the shop's the real-time oracle, whose lag frame in C2/DACA makes its
P+2 the logical P+1), and four behaviours had been modelled with one compensating frame: the shell's brightness
("the previous frame's value"), the Equip list's climb/descent start and its "commit frame shows the list as it was",
and the menu sprite machine's "the pose shows one frame late". All four are removed; menu-shell-open-close,
menu-equip-list-climb-and-preview, shop-equip-mode and shop-screens are 0 at P+2 without them. Memory
ct-frame-alignment-p2.

### menu-audit (tools/menu_audit_cmp.py) -- the audit instrument, not a check (yet)

User request 2026-09-24: *"investigate the menu again, all of its screens and features"*. One drive through the
ribbon's tabs (Equip's member select, its gear panel and list; Item's list; Tech; Config; Form; the close), thumbnails of
every frame on both sides at the alignment above, the differing frames listed in runs with the difference's bounding
box. It found the chrome palette's floor(v*255/31) conversion (every menu frame), the member boxes' dim (C2/9E76's
palette | 4, one frame behind the hand), the dimmed panels' icons (CGRAM row 4, not halved RGB) and the alignment
itself. What it still lists is the audit's queue.

### `--ram 0026:8` on three menu-audit checks -- what the menu leaves on the direct page

Playthrough leg 116 (2026-11-10): a fight began with `$7E:0027` odd on the cartridge and even on the port, and from
there the cursor pass and the handlers ran on the other iterations (C1/82A2, C1/8313 test bit 0 of the count C1/8121
`INC $0027` keeps; the battle never initialises it). Between fights the MENU writes that byte: C2/9503 fills
`$0000-$00FF` at every open, and C2/8ECC stores a field cast's or an item's six amount words at `$0022-$002D`. The port
had neither. Three checks now compare `$0026-$002D` at the drive's end, the menu closed (seed: party3_field, the same
recipe as the drives'):

- **menu-config-cursor-memory-toggle-vs-oracle** -- no cast: the fill's zeroes where the seed holds `C2 DC 50 ..`;
- **menu-tech-cast-vs-oracle** -- Slurp, C2/8ECC's random arm (`30 00 2E 00 2A 00 28 00`);
- **menu-item-tonic-use-vs-oracle** -- a Tonic, the flat arm on the `$0DBF` the pick stores (`32 00` four times).

`$0022-$0025` and the routine's scratch (`$02-$09`) are left out: the cartridge's later menu frames reuse them, and the
port does not mirror the menu's scratch. Re-pin only if the drive changes -- the values are the oracle's.

### audio-pacing-no-drift (`CT_AUDIO_PACE`) — grading a symptom you cannot hear

USER REPORT (translated from Portuguese): *"the sound sometimes cracks"*. The crackle is a real-time property of a windowed host, so
the check grades its CAUSE instead: the producer emitted one 1/60 s of audio per LOOP ITERATION (a hard
`if (audioAcc < 1.0) audioAcc = 1.0;` floor that also destroyed the fractional remainder) while the frame
governor budgets 16 ms — 800 samples at 48 kHz IS 16.6667 ms, so production outran the device by up to
4.17 %, and the only relief valve discarded **266.7 ms** in one `SDL_ClearQueuedAudio`. The fix is the
vendored LakeSnes reference's own shape (`_vendor_LakeSnes/main.c:323`): no floor, plus a queue LEVEL GATE
at 6 frames. **The expectation is `verdict=OK`, a comparison of two quantities measured in the same run
(ticks advanced vs wall clock elapsed)** — not an absolute timing, so it is not flaky on a slow host; with
the floor restored the same run reads `ticks == iters` and `verdict=DRIFT`, which is the pinned mutation.

⭐ 2026-09-23 — ONE HOST CLOCK (USER REPORT (translated from Portuguese): *"the demo scene is ending a little before the music"*). The
fix above clocked the SPC by the wall clock but left the ENGINE on `if (el < 16) SDL_Delay(16 - el)` (at least
16 whole ms, never paid back): 60.58 f/s on a 170 Hz screen, 44-56 f/s headless under a coarse timer, against
the SPC's 60.00 -- the attract's closing fade reached song `$18` ~80 frames early. Now `hostPace` (field.c top,
the vendored LakeSnes loop's shape) puts frame k at T0 + k/60 s and a paced host runs ONE SPC frame per engine
frame; the check's line grades `frames` against the wall clock AND `ticks == frames`, `irregular=0`,
`reanchors=0`. Its mutation is the old governor. **audio-pacing-coarse-timer** is its twin under
`CT_HOST_TIMER_MS=16` (a minimised window's timer, the case that had moved the SPC off the engine's frames):
an oversleep must be paid back. Its three mutations: drop every late pass instead, the old governor (~31 f/s),
and the wall-clock SPC -- which only a jittery host can tell apart, since on a perfectly paced run it too runs
one frame a pass. End to end: the paced attract's audio output is sample-identical to the lockstep run's over
all 11151 frames.

### field-battle-item-script-sfx-* / -heal-number-green (items)

An item use is a bank-CE anim SCRIPT (`CD/63F0[$9877*2]`, loaded by C1/47C6 + C1/47D7 exactly as a tech is
by C1/4617 + C1/4623) and nothing ran it, so items posted the caster's WEAPON hit sound instead of their
own `78/79/7A` ops. The `-sfx-*` checks pin the ids, tracks and opcodes the script itself carries (the
Elixir's middle post is an **op 0x79**, the panned family). `-heal-number-green` pins the OTHER half: the
popup's palette comes from the ROM's KIND byte `$AD9E` (C1/5B99-5BAD: kinds 1/2 → OAM attr 0x39 = OBJ
palette 4 = the green ramp at D1/4D88), and the line names `romKind` + the palette so the check says WHICH
rule fired rather than only that some pixels changed. Dossier:
`disasm/notes/battle_item_anim_sfx_and_heal_colour.md`.

### vmdiff-scene8-taban-moveto / -moveto2 (the scripted MOVETO, from the user's own savestates)

USER REPORT (translated from Portuguese): *"taban crosses the teleport (blocked tiles) when running in scene 8"*. Taban is **obj10**,
running op 0x96. Two port inventions made him walk a different path from the ROM's — a straight diagonal
that crosses the Telepod: (1) the heading was HELD while both axes were short of the target tile, but
`C0/4F61` re-reads `$1801/$1881` and recomputes at `4FAB` on every step issue (oracle: obj10 re-aims at
f2/f6/f14); (2) the arrival snap corrected ONE AXIS per visit, but `C0/305D` sets both velocities in one
call (`3079` falls into the same Y test at `3089`) — it is diagonal. Both fixtures were the user's snes9x
captures converted with `tools/s9x_to_lake.py`; today each is a recipe twin of the user's snes9x capture
(`fxf_scene8_taban_moving` / `fxf_scene8_taban_moving2`, tools/fixtures/field.json). `--withpos` grades POSITION, so this pins the mover
sub-pixel for sub-pixel over 600 frames. **-moveto2 is the control**: it was already CLEAN before the fix,
so it proves the change did not move a case that was already right. Dossier:
`disasm/notes/field_moveto_reaim_and_snap.md`, which also records what came back clean first (1728
`--stairtest` runs, all 256 collision tiles, the follower, the run magnitude).

⚠ **A re-pin is not always a re-pin.** `field-scene434-decision-box` failed in the same pass and its
frame was re-ANCHORED (500 → 470), not re-pinned: the conversation clock moved with the scene's NPC and
f500 had advanced past the option page, so pinning what f500 now shows would have kept the check green
while grading a page with no decision box in it. At f470 every textbox field is byte-identical to the
original expectation.

### field-chest-* (the treasure-chest subsystem, `--scene N --at X Y --walkscript` + `CT_CHESTDBG=1`)

Five checks for a subsystem the port simply did not have — user report *"chests do not open"*. A chest is
not an event object and uses no opcode: it is the `$F5:F000` table + the `$7E:70C0` plane + the probe
`C0/1DF4` that the A handler *falls through* into (`C0/1ADC BRL ->1DF4`, which our own
`field_action_probe.md:26` had annotated "nothing happens"). Dossier:
`disasm/notes/field_treasure_chests.md`.

| check | grades | its mutation |
|---|---|---|
| `field-chest-opens-item` | the whole path: flag, item, bump, message (loc 26, item 202 Lapis) | delete the probe call — **no chest in the game opens** |
| `field-chest-gold` | payload bit15 → gold `payload << 1` = 100G, and the `{num}` string | drop the `ASL` — every gold chest pays half |
| `field-chest-already-open-is-empty` | a re-press awards nothing and shows "Empty!" | `fieldTreasureOpened` → 0 — chests re-award forever |
| `field-chest-preopened-at-load` | `C0/A782`: an opened chest is drawn open **at load**, no press | disable the pre-bump — re-entering redraws it closed |
| `field-chest-e0-metatile-family` | the second closed id (`$E0 → $E1`), loc 47 | keep only `$FE` — the `$E0` chest never opens on screen |

Three things worth copying from these:

1. **The trace is the check.** `CT_CHESTDBG` prints the ROM's own quantities — probed tile, global
   flag index, raw payload word, result code, decoded message — so four of the five grade *semantics*,
   not a framebuffer hash, and a wrong item id or a wrong gold amount is legible in the FAIL diff.
   The message is printed with its centring spaces stripped precisely so the text is gradable.
2. **The pre-bump check must not press A.** With a press it would pass on the runtime bump alone and
   the load-time pre-bump could rot green. Its walkscript is `u:2,.:40` — nothing but a load — so the
   only thing that can produce the expected frame is `C0/A782`. It is the one of the five that has to
   be graded by render, because the pre-bump has no other observable.
3. **Its fixture is a flag image, not a savestate.** `saves/field_re/chest26_opened.flags` is a 0x200
   `$7F` page with byte 1 = 0x40 — global chest index 6 (loc 26's first record) opened and nothing
   else — fed with `--loadflags`. Cheap to regenerate and readable in one line, unlike a state blob.

All included checks were verified read-only (no file writes), so they run as
parallel subprocesses. A check that writes a file declares `"exclusive": true`: it runs in the
exclusive lane (one at a time, in declared order, beside the parallel batch -- see "Speed").

### field-battle-{pcblock-derive,lucca-type2,marle-type2} (the PC damage pass)

Three checks for "lucca's damage too high"; the interesting part is what makes them un-rottable.

1. **The fixture must carry the ROM's `FF` tail.** The battle block is a copy of the field sheet, and
   `$CC:0000 + cid*0x50` ships `FF` at `+0x41..+0x4F` for all seven characters. On a seed whose sheet
   has already been derived, deleting the equipment derive changes nothing and the check goes green
   over a broken engine — which is exactly how the defect shipped, because every battle fixture in
   this suite is an oracle capture of a Crono/Marle fight, i.e. the two charIds the old bake covered.
   `gato_t0.raw.wram` carries the tail for both PCs; `party3_freshsheet.lakewram` is `party3_field`
   with the tail restored on Lucca's and Frog's sheets.
2. **A per-formula VARIANCE RANGE needs its own observable.** The first version of
   `field-battle-marle-type2` pinned the base and the fight length, and the mutation that swaps the
   type-2 range for the type-1 one SURVIVED: both draw exactly one value from the same stream
   position, so the base is unchanged and the attack count is unchanged. The `atkdmg` line (base,
   bonus, def, crit, dmg) is what kills it.
3. ⚠ **A mutation whose `find` string is not in the file is reported as SURVIVED, not as an error.**
   That happened here: the fix renamed the line the mutation targeted (`dmg += battleRng(...)` became
   `bonus = battleRng(...)`), and the run printed a plain `SURVIVED` that looks exactly like a blind
   check. Before believing a survivor, `grep` the `find` string. This is the fourth way a check can
   lie, beside the three already listed above.

### field-battle-endteardown-mode6 (the battle-end survivor law)

The lesson here is **an arm no fixture can reach is an arm no check can grade**. The ROM's law is
"a staged enemy's field object survives iff it was staged MOVE-MODE 6" (C1/B3BB masks `$29C6` to
`& 0x40` at every battle exit, C0/07ED reads it back). Every battle fixture in this suite stages
move-mode 5 enemies and kills them all, so the law and the invented axis it replaced
(`alive-list != FF || deadStanding`) agree on every one of them, and BOTH mutations survived by
construction. Two test surfaces make the disagreement reachable, and neither changes engine behaviour:

* `CT_STAGE_MODE6=<hex slot mask>` forces the staging bit for the named slots, so the check can pin a
  slot that is `alive=0 stand=0` and still survives — which is exactly the case the old axis gets wrong.
* `saves/battle_re/forest_teardown.lakewram` is `forest_pre_wrapped` with ONE byte changed (obj22
  `$1201 = 0x01`, the `(… & 3)` source of the staging record's `+7`), which is what makes `C1/B3BB`
  ITSELF observable: the `endclear` line reads `01 -> 00`, and a run without the mask reads `01 -> 01`
  and keeps a dead enemy. With the stock fixture all three slots stage `0x00` and the mask is a no-op.

The control is `field-battle-forest-return` — the same run without the env var, whose pinned
`fieldfnv=D72503D8` is unchanged by the whole pass.

A second trap from the same pass: `--battletest`'s pinned GATO staging record checks `$29E3+7 == 0x42`,
and that byte now legitimately reads `0x40` after a fought-out victory because the teardown runs. The
harness samples AFTER the run, so the check accepts both values with the moment spelled out — the same
shape as the `$AF0D` comment beside it, which exists because `$AF02` "legitimately drains to all-FF".

### vmdiff-scene254-textbox-unpark / -phase1 (a lockstep A/B, and how it lied twice)

Scene 254 is CT's combat tutorial — dense op-0xC2 dialogue plus scripted movers — and running a lockstep
on it produced two harness lessons worth more than the fix they found.

1. **A `CLEAN` line is worthless without a LIVENESS line.** `--vmdiff` used to take ONE HELD button word
   (`CT_BTN`), and a held A dismisses nothing — the ROM's box machine advances on an EDGE. The scene froze
   on its first textbox and 3000 frames of `CLEAN` compared two stopped machines: `oracle ip-steps=12`
   over 1200 frames. `VMDIFF_BTNSCRIPT` gives the mode a real per-frame drive script, and every run now
   prints `liveness: oracle ip-steps=N ours=M`, with an explicit "NOTHING RAN" when N is 0. **Pin the
   liveness line BESIDE the CLEAN line, never instead of it.**
2. **A lockstep whose verdict depends on the PHASE of its own input is not a lockstep.** The first version
   of this check was green — and shifting its drive script by ONE frame turned 4 of 8 phases red, always
   in the same direction, while the liveness line stayed byte-identical in all eight. Two causes: the port
   modelled the unpark as a fixed 12-tick countdown (the resume is really "the first scheduler visit with
   `$0129 == 0`", which lands at press+11..+15 depending on the object's visit lattice), and the harness
   keyed its dismiss on OUR injected press, which reaches the ROM a frame later than it reaches us (the
   joypad auto-read latches at vblank). **`-phase1` is the same run shifted one frame**, and it exists
   because a single phase cannot grade a phase-invariance.
3. **Put each mutation on the check that can see it.** The arm-frame mutation (the close ramp starting one
   frame early) is INVISIBLE at shift 0 and a 4-frame divergence at shift 1, so it belongs on `-phase1`.
   The op-0xFF mutation diverges at f435, so `-unpark`'s window had to grow 400 -> 460 to grade it — 460
   being the largest window that is still CLEAN on this fixture. A mutation left on a check whose window
   or phase cannot reach it reports SURVIVED and reads exactly like a blind check.

### The door and chest SOUNDS, folded into the checks that already prove the open

`field-scene4-door-opens-on-step` and `field-chest-opens-item` each gained one `CT_FIELDSFX` line
rather than getting a check of their own. That is deliberate: a sound whose only reason to exist is an
event should be pinned ON the check that proves the event, or the two can drift apart silently.

What the two lines encode is the DERIVATION, not just "a sound happened" -- the conditionalities are
opposite and each check's drive discriminates its own. The door's `JSR C0/1B90` is straight-line inside
each of the five handlers, so it follows the HANDLER: the scene-4 drive raises the request ten times
(ten `[door]` lines, one `opened=1`) and posts exactly ONE sound. The chest's `JSR C0/1BA7` sits BEFORE
the metatile test, so it follows the REQUEST -- and `field-chest-already-open-is-empty`, which presses A
three times, still posts once, because the treasure probe stops raising the request.

Mutations, both verified: pan `$0A00 + $0197` -> a constant `0x80` turns BOTH checks red; deleting the
door post turns the door check red and leaves the chest one green.

⚠ These grade STAGING. Measured, not assumed: the checks run `SDL_AUDIODRIVER=dummy`, so
`SDL_OpenAudioDevice` never opens and no `CtAudio` exists -- with `CT_AUDIO_FORCE=1` +
`CT_AUDIO_VOICETRACE=1`, `CtAudioVoicesSounding` reads 0 for all 90 frames of a scene-2 run, i.e. for
the scene's own MUSIC too. Output grading needs an environment with a real audio device; it is not a
property of these two posts.

### menu-item-descriptions-from-rom (a change that turned NO check red)

`Belthasar --assets ct_assets.dat --desctest` -> `desctest: C8 -> "Recovers HP/MP at Save Pts."` etc.

This check exists for a reason worth repeating: the menu's item and equipment DESCRIPTION lines were
being SYNTHESISED (`"Restores %d HP"` from the effect record, `"Power +2"` from a bonus mask) where the
ROM stores them at `$CC:2EB1`, and replacing the whole thing with the real strings **turned no existing
check red**. The item/equip checks pin trace lines, MP caps and SFX posts; none of them renders a
description. A swap from fabricated text to real text that nothing notices is the definition of an
ungraded change, so the probe was written before the commit, not after.

The eleven ids are chosen to span every arm the synthesiser got wrong -- one it happened to match (BD,
also the entry a previous session confirmed against the ORACLE, which cross-checks the text decoder),
three it had no effect-kind for and printed nothing (C6/C7/C8), a tab whose ROM form carries QUOTES
around the stat word (CD), two whose vocabulary AND amount it invented (96 "Strike +2", 98 "Vigor +2"),
an id whose ROM string is EMPTY where it printed text anyway (B6), and the table's longest string (74),
which the old 24-byte caller buffers would have truncated. The trailing line
`table 242 entries, 105 non-empty` is the anti-vacuity half.

It calls `CtMenuEquipDesc` itself rather than reading the baked array, so it grades the code path.
Mutation: returning a fixed `"Power +1"` from that function takes it red.

Re-pin only after re-deriving from C2/F2F3 -- and note that routine needs M=8/X=16 to disassemble at
all; with 8-bit index registers it desyncs two instructions in and the `LDX #2EB1` disappears.

### field-menu-equip-gearpanel-shows-its-list / field-menu-equip-list-window-rises

`Belthasar --scene 8 --play "..."` with `CT_EQUIPDEMO=1 CT_MENUGEOM=1` (+ `CT_MENUGEOM_AT`) ->
`menuequipgeom: sub=N slot=0 cand=3 rules=... rows=...`.

These pin the EQUIP screen's two window LAYOUTS, which the port had collapsed into one: it reused the
gear-panel chrome for the candidate list, so the first two candidate rows were drawn inside the
slot-type ("Weapon") box and the rest spilled over its bottom edge, and the gear panel showed no list
at all. The ROM's substate 3 runs `$FF:BEA4`/`$FF:BEEC` through `C2/ED31`, whose `02` BLOCK COPY moves
the item-list box up four tile rows (32 px) and restores the description bar from the off-screen row-32
backup (disasm/notes/menu2_equip_change.md F).

The signature GRADES THE COMPOSED PIXELS, not the constants: `rules` = the horizontal chrome edges in
x118..132 (a column no item name or count reaches) and `rows` = the first scanline of every text band
in the left box. Both were measured on the ORACLE's own renders of `saves/eq_spare.state`
(`ct.exe --peek ... --btnscript "0:20,200:2,0:60,100:2,0:40,100:2,0:60"`, plus one more `100:2,0:60`
for substate 3) and cross-checked against the user capture `divergence_equip.state` (600 A.D.,
accessory row, one candidate) -- all three profile identically, because the scanned column is
data-independent. Five mutations, all killed: dropping the 32 px, not drawing the gear panel's list,
reusing the gear chrome, not shortening the right box (EXP/NEXT reappear at y184/192), and rising the
substate-3 rows.

Re-pin only after re-measuring the oracle renders -- these are oracle numbers, not ours.

### field-party-slot-table (a PC is named by SLOT, and what to do when nothing observable changes)

`CT_SLOTTRACE=1 CT_CARRYPARTY=0,1,2 CT_CALLFN="1:6:3:10,..." Belthasar --scene 21 --frames 160`
-> `slotop: op=A9 n=04 -> $019B=06 obj=3`.

Second slice of the same delegation as `field-item-op-live-vm`. Ops 0x22/0x24/0xA9/0x95/0xB6 name a PC
by PARTY SLOT through `$0197/$0199/$019B` (`LDA $97,X`, C0/65F4 / 6628 / 560E), and the live VM resolved
them as `operand + playerObj`. The operand is the ALREADY-DOUBLED slot index -- measured, it is only ever
0, 2 or 4 -- so the paraphrase was off by a factor of two on all 40 non-zero-operand sites.

**This check exists in the shape it does because the behaviour is NOT observable, and that was measured
rather than assumed.** The party spawns stacked (scene 21 with a three-member party puts objects 1, 2 and
3 on the same tile), `--scene` skips the entry settle so no walkscript spreads them, and the objects the
paraphrase picks instead are unplaced ones that the ROM's own `$1100` bit-7 gate rejects. So the facing
op 0xA9 produces is identical either way. Per `grade-invariant-when-no-behavior`: when nothing moves a
behavioural signature, pin the INVARIANT plus a liveness line -- here the resolution trace itself, which
`CT_SLOTTRACE` prints deduped so it is short and stable.

Two-level grading, both verified: the RESOLVER is `move.c`'s `ctVmPartySlotTarget`, covered by
`sweepops-player-script-opcodes` at 60 micro-executed cases each for 0x22/0x24/0xA9 -- mutating its stride
gives **12251/12600 (349 mismatch)**. The WIRING is this check -- reverting op 0xA9 to `operand + playerObj`
makes BOTH `op=A9` lines vanish. Neither mutation survives.

`CT_CALLFN` is what makes the site reachable at all: every non-zero-operand site lives in an fn slot 3..15,
and before it no headless driver could enter one.

### field-party-gate-live-vm (the $C2 family, and a census that chose the fixture)

`CT_BAGDUMP=2 CT_ITEMDEMO=1 CT_ACTIVATE=19:5 Belthasar --scene 71 --frames 90`
-> `party: 000180 res=808080808080 0:70/70,8/8 1:65/65,12/12  partyops=1`, where the control run
without CT_ACTIVATE prints the wounded pair and `partyops=0`.

Third slice of the delegation. Seven of the ten $C2 opcodes (0xCF/0xD0/0xD1/0xD7/0xF8/0xF9/0xFA, 153
sites) had NO arm in the live VM while --sweepops reported all ten byte-exact -- because it grades
move.c's harness-only runner. The BODY is now shared (vm_ops_party.c CtVmPartyGateFamily, 600 micro-executed
cases); this check grades the four-line wiring that reaches it. Mutation: restoring the old
advance-the-IP-and-do-nothing turns it red.

**The fixture was chosen by census, and that is the part worth copying.** The obvious fixture is
Crono's bed -- and it does not work: scene 2 obj11 slot1 parks forever on the op-0xC0 DECISION BOX two
instructions before its 0xF8 (traced: `[run obj11] @0571 op=C0 p1` repeating), and neither
`TB_AUTOADV=1` nor a `--play` A-press sequence dismisses it. Rather than guess at another scene, a
walk of all 504 scenes looked for family ops with NO box (0xBB/0xC0-0xC4/0xC8) in front of them on the
path from an fn entry: 244 (scene, object, slot) entries qualify, and scene 71 obj19 is the cleanest
heal among them. That same census is the honest reason this check grades ONE of the seven opcodes --
the rest are only reachable through dialogue a headless driver cannot answer.

### field-item-op-live-vm (the $C1 item family, and grading the runner the GAME executes)

`CT_BAGDUMP=4 CT_ACTIVATE="15:5" Belthasar --scene 439 --frames 60` -> `bag: D6:01 ... gold=400 famops=1`.

This one exists for a structural reason, not a scene-specific one. The tree has TWO field-VM opcode
implementations (`disasm/notes/vm_two_implementations.md`) and the dozen `--sweep*` checks all grade
`move.c`'s `CtFieldRunnerOne`, which **no player ever executes**. The seven `$C1` opcodes
(0xC7/0xC9/0xCA/0xCB items, 0xCC/0xCD/0xCE gold -- 375 static sites over 105 of the 504 shipped
scenes) were the sharpest case: four of them had NO arm in the live `ct_vm.c` runner at all, so every
"you got an item" in the game advanced the IP and did nothing, and `--sweepops` was a perfect 12600/12600
throughout. **A sweep score on a runner nothing calls cannot see that.**

What it pins: scene 439 obj15 slot1 is the fair pendant pickup, script `CA D6` at body `0486`
(C0/37B1 -> leaf 1 = C1/D005), so the activate must leave `$7E:2400=D6 / $7E:2500=01` -- the same pair
the real capture `saves/field_re/two_member.state` carries. `famops` is the anti-vacuity half: the identical command
WITHOUT `CT_ACTIVATE` prints an empty bag and `famops=0`, so the check cannot rot green by ceasing to
reach the opcode. `gold=400` is the `fieldLoad` purse seed, not a script effect -- it pins that AddItem
leaves `$2C53` alone.

Mutation, verified in both directions: mapping op 0xCA to leaf 2 instead of 1 takes
`sweepops-player-script-opcodes` to **12490/12600 (110 mismatch)** AND empties this bag. Re-pin only
after re-deriving from `C0/37B1` and `$C1:D126`; a changed item id is a red flag, not a baseline drift.

### title-intro-swing-vs-oracle / title-intro-logo-vs-oracle (the whole title animation)

`python tools/title_intro_cmp.py <swing frame> ...` runs the engine to a frame of the title
sequence, runs the ORACLE to the boot frame that swing frame IS (k + 141), and diffs all 57344
pixels of the composed 256x224 frame. It is graded against the cartridge, not against itself -- a
hash of our own output only grades our agreement with ourselves.

The two checks split the sequence by cost, not by kind. `title-intro-swing-vs-oracle` (quick, ~18 s)
takes frames 0/10/100/150/400/500/588/620/745: the mode-7 pendulum, the copyright block, the clock
spiralling out of the bob and the first mode-2 frame. `title-intro-logo-vs-oracle` (full, ~46 s)
takes 800/1040/1290/1500/1989: the letter slide, the TRIGGER logo scrolled in with the clock hands
in their yellow flash, the offset-per-tile ripple damping out, and the settled title -- the frame
the port used to BAKE (`src/data/title_screen.h`, deleted) and now computes.

**Frame choice is load-bearing here, and one round of mutation testing proved it.** The first
version of the swing check used 0/100/150/300/500/588 and its `$F8`-carry mutation SURVIVED: the
carry inside `$7E:31BF` moves the matrix by one unit, which at those frames moves no pixel at all.
At frame 10 the same mutation is 9939 pixels and at 400 it is 1151, so those two replaced 300. Two
other frames are in the list for their own reason: 150 is where the swing moves fastest and is the
only frame that notices a one-frame slip in the matrix, and 745 is the frame `$2105` becomes 2.
Re-pinning is legitimate only after a render change verified against oracle framebuffers; a changed
pixel count is a red flag, not baseline drift.

A fourth, **title-sequence-sound-reaches-driver** (quick, ~2 s), grades the sequence's MUSIC end to
end: the setup's own song load (`$7E:5AA5 LDA #$30 / JSR $375F`), then `$7E:34AB` staging
`$1E00=$81 $40 $00` and, fifteen frames later, `$7E:34D5` staging `$1E00=$F0` alone -- all through
the real `$7E:1E00` mailbox and the real emulated Akao driver. `posted -> $1E00=00` is the
anti-vacuity half: the driver clears the command byte only when it has actually read it, so the check
cannot pass by staging into a mailbox nobody services.

The check also pins a COUNT -- `title-sound: 13 post(s), $2143 wait 6 frame(s)` -- because an extra
`staged` line would not fail a substring match. (It was 3 posts -- the setup's song, `$34AB`'s fade and
`$34D5`'s stop -- until the re-pin of 2026-10-22 for the power-on boot, disasm/notes/boot_loader.md sec. 10.) The `6` is the setup's own spin (`$7E:5AAA LDA $2143 / AND #$0F /
BEQ`) and is **measured by the port's own emulated driver, not baked** -- the oracle spins boot
133..139, just over six frames, and the port's SPC answers on the same schedule.

⚠ **All four bytes are pinned, `$1E03` included -- and an earlier version of this check deliberately
did NOT pin it, for a reason that was wrong twice over.** The note then read: "`$1E03` is persistent
RAM neither routine writes, the ROM leaves `$06` and this port leaves `$05`, and pinning it would pin
the song loader's unmodelled record write-back." The write-back (`$C7:0A39`) had been in
`src/audio/audio.c` all along, and the `$05` was **song 0's** record byte -- the port had simply never
played the title's song, so it was still carrying the field's. The lesson is the general one: when a
value is wrong, find who wrote it LAST before blaming the routine that would have written it.

A third check, **title-intro-machine-vs-oracle-wram** (quick, ~18 s), grades the machine's CELLS
instead of its pixels: `tools/ti_sim.py` runs the model against a `--monitor` stream of the oracle's
live WRAM in the three ways the sequence can end -- the script's own handover, a button press, and
the same press with L held (which still fades but leaves `$7F0060` at zero). 94105 values, 0
mismatches. It exists because the pixel checks drive no buttons: without it the START, the L/R
suppression and `$7E:34C2`'s fade have no cell-level pin at all. ⚠ It grades the DERIVATION, not the
shipped C -- the pixel checks and `boot-natural-blank-cart`'s fade line do that.

**title-figures-are-the-title-sprites** (quick, under a second; `Belthasar --titlefigs 2010`) takes every frame's sprites as the
drawer does, from the list of figures the tasks leave beside the OAM (src/core/frame.h `CtFrameTitleFigs`), and compares them with that
OAM, entry for entry; the pinned lines also say in which frames each figure is drawn and where it stands in the first and the
last. The `0 frames` never moves. The title never reaches the PPU's sprite limits, so the check puts down more figures than a line
holds and draws them with "No sprite limits" off and on, in both drawers; and it measures that the widescreen moves the copyright
alone.

Nine mutations across the four, all KILLED: the 1-based scanline, the `$F8` carry and `C3/0D5E`'s
size bit (the copyright block goes 8x8) on the swing; the offset-per-tile "this is BG1" bit, the
letter-slide clamp, the palette job's final restore-the-base-palette copy and the brightness latch on
the logo; `BIT #$30`, `$39B1`'s replace-in-my-own-slot and `$34AB`'s `$1E01` parameter on the WRAM check;
and, on the sound check, dropping `$34D5`'s command and dropping `$34AB`'s `JSL $C7:0004`.

Five more were WRITTEN, SURVIVED, and were then deleted rather than kept as decoration: the sine
routine's `CPX #$0200` carry (the spiral's angle never reaches `$100`, so it is always 0), the PPU's
per-line sprite limits (20 is the most any scanline of this sequence carries), the `largeField` clip,
the fade's step period `$038E` (which is 1), and `$375F`'s `STA $0389` (the port SEEDS `$0389` from a
snapshot taken after the setup, so C3/09A4's watcher cannot be made to fire here). All five stay in
the code because that is what the hardware and the ROM do; none of them is pinned, because a mutation
nothing can kill is not a grade. The notes on the checks say so.

### seq-credits-* (sequence-table ENTRY 1, and grading a stage the game only reaches at f2788)

The `$C3` sequence table has sixteen entries and the title is one of them (`disasm/notes/
sequence_table.md`). Entry 1, the staff credits, is the second one ported, and it needed a different
kind of harness: **the oracle cannot be driven to it.** The stage is reached only from inside the
attract demo, thousands of frames into a plain boot, so there is no savestate to start from and no
button script that gets there.

So the reference is a plain boot run to a frame that happens to be inside the page, and
`tools/seq_stage_cmp.py` **finds its own alignment** rather than counting frames by hand: a probe run
reads the overlay's own 16-bit frame counter `$7E:0008` out of the `.wram` sidecar and derives
`setup = probe - $0008`, after checking that the probe really landed on this entry (`$0384`) and this
page (`$0382`). If the boot's timing ever moves, the probe moves with it. The engine side is
`Belthasar.exe --seqstage <entry> <frames> [page]`, which runs one entry standalone -- the common init,
the setup, then that many NMIs -- and dumps the composed frame to `CT_SEQSHOT`.

Four checks, split by cost:

* **seq-credits-timeline** (quick, ~0 s) needs no oracle at all. `--seqtimeline 1 6` opens the stage
  six times and prints each visit's clock: `fadein=15 hold=90 teardown=15 total=105`. Those three
  numbers are the task list's own -- `$347A` stepping `$038D` to `$0F`, `$6BE5` comparing the NMI's
  sixteen-bit counter against `#$005A`, `$34E3` walking back down to `INC $00` -- and they match the
  oracle's own f2803 / f2878 / f2893. The **sixth** line is the point of the sixth visit: `$0382` is
  not in the common init's clear list, so the page wraps 5 -> 1.
* **seq-credits-vs-oracle** (full, ~100 s) is the pixel truth: page 1 at frames 1/5/15/40/89/95/104 --
  both fades, the frame each ends, the hold and its last frame -- all 0 px of 57344.
* **seq-credits-oam-vs-oracle** (quick, ~0 s) grades the OAM the stage BUILDS, as bytes, against
  the oracle's own `.oam` sidecar: an fnv32 over the 544 bytes the PPU keeps, plus the count of
  sprites that are not parked. ⚠ The pinned digest is the **cartridge's**, recomputed from
  `o[0:512] + o[0x400:0x420]` of a `--peek` capture -- a hash of our own output would only grade our
  agreement with ourselves.
* **seq-credits-pages-vs-oracle** (full, ~70 s) is page **5**, eight thousand frames into the boot.
  It grades what page 1 cannot: that `$0382` really survives the overlay's reboot, that the fifth
  pair of pointers is read, and that the font is a boot asset rather than something a page builds.
  ⚠ Pages 2-4 were checked the same way by hand and are deliberately NOT pinned -- each costs its own
  multi-thousand-frame oracle boot, and page 5 can only be right if all four before it were.

Twelve mutations across the four, all KILLED: the fade-in's `$0F` target, the hold's `#$005A`,
`$39B1` vs `$39A7` (replace-in-my-slot vs delete-me -- deleting drops the teardown and the stage
never ends) and the page wrap on the timeline; the tilemap's `- $40` bias, the OAM's `- $21` bias,
the sprite pen's five-pixel pitch and mode 0's 2bpp depth on the pixel check; the `$E0` park, the
high table's fill and writing to the `$7E:0700` shadow instead of real OAM on the byte check; and
`$0382` cleared with the rest of the common init on the pages check.

⭐ **The OAM check exists because a mutation SURVIVED.** `$7E:6B04` fills the low OAM table with the
fixed `$E0` at `$7E:4565`, which parks an unused sprite past the bottom of a 224-line screen. Zeroing
it moves all 112 unused sprites to (0,0) and changes **not one pixel** -- a parked sprite draws
through CGRAM entries this stage never defines. The credits write only colours 0-3 and 128-131, and
the rest of the `$7E:2200` shadow is leftover from whatever ran before; **219 of 256 entries differ
between the page-1 and page-2 captures**, so it is not stable state and seeding it would be both
invention and wrong. The bytes can be graded where the pixels cannot, so the mutation moved onto a
check that can kill it instead of being deleted as ungradeable.

⚠ **Porting this entry changed the TITLE's render, and that is the interesting part.** `$2107`,
`$2108`, `$210B`, `$2101` and `$2131` used to be constants inside `tiBgPixel`/`tiEvalSprites`/the
colour-math table -- the title's own values, baked. They are registers, and the two stages disagree
about every one of them, so they now come off the machine and mode 0's 2bpp fetch and layer order sit
next to mode 2's and mode 7's, transliterated from `snes/ppu.c`. The title's nine pinned frames stayed
at 0 px through the change, which is the only reason to believe the generalisation was neutral.

## Mutation testing — proving a check GRADES something

A green check proves nothing until you have seen it go red for the right reason. That step used to
be a manual ritual done from memory; it is now data, declared next to the check it is supposed to
falsify:

```json
"mutations": [
  { "why": "the same-world skip comes back at BOTH overworld-entry sites",
    "edits": [ { "file": "src/app/field.c", "find": "<exact substring>", "replace": "<substring>" },
               { "file": "src/app/field.c", "find": "<the other site>",  "replace": "<substring>" } ] }
]
```

`python tools/regress.py --mutate NAME` (or `--mutate-all`) runs the baseline, then for each
mutation applies every edit, rebuilds, re-runs the check, and **requires it to FAIL**. The source is
always restored and rebuilt (`finally`). Exit status is 1 if any mutation SURVIVED.

**TIMED OUT is not KILLED** (2026-12-22). A mutant's run cut by the check's `timeout_s` proves nothing on a busy machine,
so it counts as a survivor. Give the check a longer limit; only a mutation whose fault is an endless loop declares
`"hang": true`, and then the cut is its kill.

**A fault in code only one system builds** says so with `"os": "posix"` or `"os": "nt"` (`os.name`'s words): elsewhere it
is listed as NOT HERE and counts neither way.

**Every mutation must name one place** (quick check `every-mutation-names-one-place`, 2026-12-22). `--mutate` refuses a
`find` that occurs twice or not at all (STALE), and nobody sees it until that check is mutated again. Red: make the
`find` longer, or name every site under `edits`.

**Every mutation must compile** (full check `every-mutation-compiles`, `python tools/mutation_compile.py`, 2026-12-25). A
mutant the compiler refuses is a BUILD FAILED, which proves nothing, and nobody sees it until that check is mutated again:
the first sweep found 22 of 3,503, most of them broken by a change to the code (a field that moved to WRAM, a function
that moved to another file), not to the check. The tool applies each one that edits a `.c` or a `.h` and only compiles the
file it edits (for a header, every source that includes it), with the oracle's definitions too where the file has any,
and only counts a source in which the fault changes what the preprocessor hands the compiler. A file that does not compile unedited leaves its
faults UNPROVEN, and the run fails; so do a NAME that is no check and a run that compiled nothing. One with
an edit no source reads (under an `#if` nothing turns on, in a macro nobody uses) is UNREAD and fails too, unless the
mutation's `"unread"` field says why. A fault with another system's `"os"`, one in C++ and a declared unread one are NOT
CHECKED: named, never counted as good, no failure. It needs gcc or
clang: without either the check SKIPs (`needs_tool`). The CI runs the whole sweep on Linux in a job of its own on every
pull request, whatever it changed; the check declares the ROM, which it does not read, so that the CI's build jobs leave
it to that one. Red: write the fault again so that it still does what its `why` says. If it then compiles and SURVIVES,
the check does not watch what it says: that is the finding, not a reason for a weaker fault.

**In parallel, in mutation labs** (`--mutate-jobs N`, default max(2, min(8, CPUs/2)); 2026-10-16). Each mutant runs in a
LAB, `build/_mutlabs/<k>` (`tools/ctlib/mutlabs.py`): a copy of the working tree -- its uncommitted
edits and its ignored inputs too (the ROM, `ct_assets.dat`, `saves/`, `third_party/`, `src/xlat/`,
`src/data/`, the loose states at the root, `build/recipes/`) -- with its own `build/`. A run first
syncs every lab with the working tree (a manifest of stats: after the first copy, ~0.3 s a lab), then
each job takes a free lab, applies the edits THERE, builds it (`tools/build.py`, every target), runs
the check with cwd = the lab, and restores the lab. A check's baseline runs in a lab too, and its
mutants are queued once it PASSes; the slowest checks (`build/_regress_times.json`) go first.

- **The working tree is never edited.** Other sessions and the player can build and run in it during
  a mutation run; an edit made meanwhile is not in this run (the labs synced at its start).
- **The oracle cache is shared.** The labs' checks use `build/_oracle_cache` with
  `CT_ORACLE_CACHE_ALIAS=<lab>|<repo>`: a path under the lab in an argument, the environment or the
  cwd keys as the same path under the repo (`oracle_cache._canon`), and `ct_oracle.exe` is the same
  bytes wherever it is built (CMakeLists.txt `/PDBALTPATH:%_PDB%`: the full PDB path used to sit in
  the image and move .rdata by its length). So a port mutant's cartridge side is a hit on its
  baseline's runs, and the baseline's on the suite's.
- **The verdicts and their lines are the serial path's** (KILLED / SURVIVED / STALE / BUILD FAILED),
  printed one line per job as it lands and then in full, per check, in the order given. A baseline
  that does not PASS is reported and its mutants skipped; the other checks go on and the exit status
  is 1, as on the serial path. `NAME@0,2` (only those mutations) works the same in the labs.
- `--mutate-jobs 0` is the old path: one mutant at a time, in the working tree itself (don't edit
  files meanwhile -- the restore writes back the original).
- A lab is ~0.7 GB (0.4 GB of sources and inputs, its build); it persists between runs, and deleting
  `build/_mutlabs` only costs the first copy (~20 s for 4 labs) and a full build per lab again.
- The labs' exes live under `build/`, but `tools/build.py` refuses a link only over an exe running
  IN its own `build/`, so a mutation run never blocks a build of the working tree.
- **Measured** (2026-10-16, 20 CPUs; `attract-battle-abort-reset`, `battle-enemy-census-mechanisms-vs-oracle`,
  `slot1-runner-battle-menu-vs-oracle` (exclusive), `shadow-route-menu-items-equip`: 23 mutations, 16 killed, 7 STALE,
  so 16 builds + runs; the oracle cache warm): in place (`--mutate-jobs 0`) 686 s; 4 labs 239 s (329 s when the labs are
  made from nothing); 8 labs 194 s (271 s from nothing). Every run printed the same verdict lines, `missed:` lines
  included. The oracle cache held 20 entries before and after every lab run: each cartridge run of a lab was a hit.

- **KILLED** — the check noticed. It also prints which `expect` line went missing, which is usually
  the fastest description of what the check actually grades.
- **SURVIVED** — the check does not grade that line, whatever its notes claim. Fix the check, not
  the report.
- **STALE** — the `find` text no longer matches exactly once. The mutation drifted from the source;
  re-derive it. (Treated as a survivor: an unrunnable proof is not a proof.)

A single `find`/`replace` pair is sugar for the one-site case. Use `edits` when one behaviour lives
at more than one site — the first full `--mutate-all` run caught exactly that: a mutation patching
only the door-exit overworld entry SURVIVED because the scenario enters through the other site.

**It has already caught a false check.** `field-ow-reentry-reloads-tilemap` passed, and its
mutation survived, because `expect` is a SUBSTRING match: the probe printed one unnumbered
`ENTRY tilemap ... fnv=` line per overworld entry, so the expectation was satisfied by the FIRST
(pristine) entry while the second was corrupt. The probe now numbers entries (`ENTRY#1`, `ENTRY#2`)
and the check requires both. Hand-verification had "confirmed" that check two hours earlier by
eyeballing the output — the harness disagreed and was right. **When a mutation survives, believe the
harness over your memory of having checked.**

## Event-anchored snapshots — `CT_BATTLESHOT_ON` instead of `CT_BATTLESHOT_AT`

A snapshot check has to name a MOMENT. Naming it by frame number (`CT_BATTLESHOT_AT=272`)
pins the moment to a timeline that legitimate work moves, and the check does not fail when
that happens — it keeps passing on whatever the frame now contains. That is the worst
failure mode a check has: green, and grading something other than its own name.

`CT_BATTLESHOT_ON=<event>[#N][+F]` takes the shot `F` frames after the `N`th occurrence of
a named battle event, so the moment travels with the fight. The vocabulary is `battleTrace`'s
own — `strike`, `death`, `act-end`, `enemy-arrive`, `enemy-think`, `victory`, … — and it is
recorded whether or not `CT_BATTLE_TRACE` is set. Defaults: `#1`, `+0`.

**Pin this line, and only this line:**

    battleshot: on enemy-arrive#1+13 fnv=B681508E

It carries the moment's identity and its render, and no frame number. The human-readable
`anchor '…' fired f293, shooting f306` and `f306 fnv=…` lines also print — do NOT pin them.
Pinning a frame there puts the clock straight back into the expectation and hands back the
brittleness the anchor exists to remove: a legitimate re-time would fail the check while the
moment stayed exactly right. What must not change is WHICH moment is graded and WHAT it looks
like. An anchor that never fires is loud on its own (`NEVER FIRED — saw N occurrence(s) in M
frames`), so a silent no-shot is not a way to pass.

### Converting one

Run the scenario with `CT_BATTLE_TRACE=1`, find the event the moment actually belongs to,
measure the offset, re-pin, and **mutate** — the conversion is not done until a mutation of
the mechanism the check is named for kills it. Three of the four checks `cbdd2e4` flagged
were converted this way, and every one of them taught the same lesson twice:

- **`field-battle-hetake-attack-pose`** was `_AT=272`, named for the attack-pose ladder.
  This session's damage and AI fixes moved the fight ~20 frames and f272 landed *before the
  run's first enemy event* (`enemy-noop` f285 … `enemy-arrive` f293) — before the attack
  began. Green the whole time. Now `enemy-arrive+13`.
- **`field-battle-dissolve-serial`** was `_AT=790`, named for one corpse dithering while the
  next waits. The Cyclone strike is f279 and a corpse takes ~41 frames, so both were long
  gone: it was grading a static cleared frame ~430 frames past its subject. The PARALLEL
  mutation — the user's actual bug — sailed through it.
- **`field-battle-forest-lastkill-dissolve`** was `_AT=1118`, which is after `victory` (f935)
  and inside the results screen.

**Deaths do not land on the strike.** The first replacement anchors used `strike+K` and were
also wrong: victims die at ACT-END (Cyclone strike f279, both deaths f563). `strike#3+18` for
the last-kill check landed 65 frames before the fight-ender died — and still *killed* its
mutation, for the wrong reason: the two earlier corpses stand there under it. A kill is not a
pass mark; check WHICH line went missing and why. Both now anchor on `death#N`, added for this.

**One event slot cannot hold a frame.** `death`-anchored shots first reported `saw 0
occurrences` while the trace printed both deaths: a Cyclone double-kill emits `death`,
`death`, `act-end` on the same frame, and polling a most-recent-event slot once per frame only
ever sees `act-end`. `battleTrace` now counts matches against a watched name as they fire, so
`#N` indexes occurrences, not frames.

### When NOT to anchor

The fourth flagged check, the `field-battle-lowhp-blink-grey`/`-white` pair, stays on `_AT` on
purpose. Its moment is a phase of a blink keyed to the absolute frame counter (`(frameCtr/12)&1`);
no event expresses it, and anchoring would fix the offset from the event and let the parity fall
wherever a re-timed fight put it — a fake anchor that reads as rigorous and grades a coin flip.
An honest frame number beats that. It was mutation-tested rather than assumed sound: killing the
blink kills `-grey`, forcing constant grey kills `-white`, so both frames still sit on live,
opposite phases.

### slot1-runner-battle-menu-vs-oracle (`python tools/slot1_runner_cmp.py`)

C0/595C runs obj0's slot-1 function to its terminator after every rebuild of the `$7F:2000` script
image: the location load, the menu exit (C0/0206) and the battle return (C0/0330)
(disasm/notes/obj0_slot1_runner.md). The tool runs both sides live for three scenarios — the
attract's loc 0AD battle, the loc 082 two-Diablos battle, the loc 082 X/B menu — and grades the
cartridge's `--lifetrace` (C0/5977 dispatches) against the port's `CT_SLOT1TRACE`: the op trail and
where it stops, obj0's IP/priority untouched, and for the battles the mailbox from the first
C0/1BE6 driver-mode post through the first post after the runner (`70 00`, `10 18`, `18 BA` at 0AD).
Frames are NOT compared: the cartridge spends ~13-19 frames in the reload chain, the port none.
Seeds: `saves/attract_loc0AD_flea_rule.state`, `saves/battle_re/party3_field.{state,lakewram}`,
`saves/grupo_3_mapa.state`, `saves/battle_re/party3_form.raw.wram`. Re-pin only if the oracle side
itself changes (a new trail means the cartridge ran different ops — find out why first).

### attract-battle-rng-stream-vs-oracle (`python tools/attract_battle_rng_cmp.py`)

The attract's three demo battles (0AD, 07D, 087) share ONE battle RNG stream: C1/800A seeds `$26` from `$29AD`,
the boot's two shuffles and the AI init (C1/80E8 -> C1/8C09) draw from it, and C1/8443 hands the final `$26` back.
A draw one fight misses rotates the next fight's turn order. The tool runs both sides live -- the port's attract
(`--scene 433 --selftest`, `CT_BATTLE_MEMMON` + `CT_BATTLE_TRACE`) and the cartridge's `--monitor
7EB163:11,7EB185:1,7E29AD:1 --writer` under the rule from `saves/attract_cena_inicial_rule.state` (recipe-made,
tools/fixtures/attract_rule.json) -- and grades per fight the turn order
`$B163`, the first cursor pass's `$B185` (C1:82EE) and the `$29AD` handback (C1:8448): nine values. Frames are NOT
compared. Its three mutations are the three mechanisms it pins (disasm/notes/battle_boot_turns.md §7): the boot
eval drawing before the demo bit comes back, op 04 (C1/98C5), and C1/FD5E's multiplies leaving `$2E` = 0 for the
first shuffle divide. Re-pin never: the expected values are the cartridge's.

### attract-07d-playanim-list-vs-logical-oracle (`python tools/attract_playanim_list_cmp.py`)

The 07D's Frog Squash (tech $28) plays its hurt anims with `06 05` / `06 03` on track 3 (the primary) and track 4
(the `$A018` list). C1/4D08 arms EVERY member of that list on track 4 (C1/4D79); the port armed `$A018[0]` alone,
so two enemies flinched and three stood idle (disasm/notes/battle_playanim_list.md). The tool runs both sides live:
the port's attract (`--scene 433 --selftest`, `CT_BATTLE_ASCTRACE`: `ascposearm` / `ascpose` of the `sel=28`
action) and the cartridge on `CT_ORACLE_LOGICAL=1` (the effect load makes real-time lag frames) with `--monitor
7EA124:11,7E9907:11,7EA13A:11` from `saves/attract_07d_battle_f4540.state`. The frame counters are tied at the
action's first arm (Frog's anim 10), then it grades every arm (frame, combatants, mode -- on the cartridge `$A124`
:= mode and `$A13A` := FF) and the published pose `$9907[0..7]` on every frame to the action's end. Its mutation
is the old single-combatant arm. The 03/26 wait-on-the-whole-list path is NOT graded (tech $28 plays only 06 on
track 4). Re-pin only if the action's length changes with an oracle-verified reason; the counts are the cartridge's.

### attract-07d-enemy-staging-vs-oracle / vmdiff-07d-field-sorcerer-placement / field-07d-obj8-spawns-on-lead-vs-oracle

The 07D's field places its enemies and its sprite-133 object with op 0x8C (C0/4BC3: the TILE is the low byte of a
scene var, `$1800` is kept) out of vars that op 0x21/0x22 fill with an object's tile bytes, and a PC's load op
writes the party table `$0197` itself (C0/42B3). disasm/notes/field_op8c_place_from_vars.md. The first check runs
the attract and the cartridge (`--monitor 7E29BF:60` under the rule from `saves/attract_cena_inicial_rule.state`) and compares the five
staged enemy records byte for byte; the second is the field lockstep from `saves/attract_07d_field_f4320.state`
(PEEK_SAVE of the attract at f4320), whose first divergence is now f176 of 200 (the pin, graded against the rule's
oracle; it was f81 when this was written -- the party's op 0xD9 walk, an OPEN residual: the port's walk ended 8 frames
early); a LATER first divergence after a D9 port is an improvement to re-pin. The third peeks the port's WRAM just after the 07D load (selftest f5830) for obj8 and `$0197`, the
cartridge's load values. Re-pin none of them on the port's word: the values are the cartridge's.

### vmdiff-gato-d9-release-vs-oracle / vmdiff-forest-ambush-d9-vs-oracle / attract-demo-battle-midwalk-seed-stages-vs-oracle

Op 0xD9 (C0/326C) releases the party onto the walk programs C0/5CEC copies to `$7F3720/3740/3760`, and the scheduler
queue (C0/59D9) runs the lead first (disasm/notes/field_d9_party_walk.md). The two locksteps run the GATO approach
(`saves/gato_t0.state`, first divergence f143 = the battle boot) and the forest ambush
(`saves/battle_re/forest_wait_ambush_active.state`, f232) through the walk; before the port they diverged at f41 and
f247, on the release. (Both seeds are recipe-made now: on the owner's captures the pins were f144 and f282; the forest
twin's scene runs 50 frames shorter, so its op D8 comes at f229.) The third seeds the attract's demo battle from the cartridge's WRAM taken mid-walk and pins the
staged party records (`$29B0`), the cartridge's bytes. A LATER first divergence is an improvement to re-pin; an earlier
one is a regression.

### field-forest-ambush-stages-vs-oracle

The forest ambush lockstep above stops at f232, which is `--vmdiff`'s reach: op D8 runs at f229 on both sides, the
battle consumer (C0/1770) arms at f230 and the cartridge's objects stand still, and `ct.exe` links no field.c. This
check continues in the real host: `Belthasar --scene 19 --loadwram saves/battle_re/forest_wait_ambush_active.lakewram`
(the state's own WRAM) with `CT_FIELD_MEMMON`, pinning the staged interface on the port's f229-f231 (the recipe twin's
frames; on the owner's capture it was f279 / f281 / f282): `$29B0`, the eight `$29BF` records, `$019D`, `$0102` -- the logical oracle's bytes.
Its mutation stages a frame later. Re-pin never: the values are the cartridge's.

### battle-hud-strip-command-windows-vs-oracle (`python tools/battle_hud_strip_cmp.py --suite`) / battle-hud-live-forest-ambush-vs-oracle

The battle HUD strip is two tilemaps the ROM rebuilds from the command queue `$A6D9`: BG1's frame rows `$0B40` (the
base `$D1:5800` + C1/081E's frame per enqueued seat) and BG3's text `$0CC0` (the name list C1/04DC under C1/0785's
command windows, the hand at 6 x `$A6DD`) -- disasm/notes/battle_hud_command_windows.md. The first check renders the
port's strip from the cartridge's own WRAM (`CT_BATTLE_RENDERWRAM`) in seven queue states and compares it with the
cartridge's picture of the same frame, pixel for pixel over the 48 strip lines. Residual cells at cols 26..29 are
running ATB gauges (the cartridge's picture is its last HUD rebuild, a few frames old); bat9-frog-active's cols 20..21
are the HP-column reflow O3. The second runs the live host from the forest ambush and pins, with `CT_BATTLE_MEMMON`,
the boot's clear of a stale band mode (D1/F2AC `STZ $CA1E`), the band's open, and the frame row `$0B80` the port writes
for Crono and for Crono + Marle -- the cartridge's `$0B80` at f440 and f515. Re-pin only with an oracle-verified reason;
a change in the residual cells means the ATB gauge moved, not the windows.

### battle-hud-window-colour-vs-oracle (`python tools/battle_hud_strip_cmp.py --colours`)

The strip's windows in the player's Window Color (`$2991 & 7`). No battle code loads window graphics: the frame tiles
F0..FF / 3FC..3FF and CGRAM row 0 are the field window's, as the location load left them (C0/6E5C, C0/70E9), and the
bodies' gradient is HDMA channel 5's records (D1/F83D) -- disasm/notes/battle_hud_render.md, "THE WINDOW COLOR". The
check is the --suite comparison on the Dragon Tank's fight (loc 01C) loaded in colours 2, 4 and 6
(saves/battle_re/wincolour/tank_c2/c4/c6.state, made by recipes in tools/fixtures/rest.json). Colour 0 is the --suite check's. Re-pin never:
the strip is the cartridge's on all 12288 px of each state.

### sweep-bganim-machines / field-bg-seed-{tent-keeper,party3,loc13B-colour-cycle}-vs-oracle (the field's background)

The field BG as the ROM draws it (disasm/notes/field_bg_anim.md): the PPU's colour math in 5 bits, the animated tiles
(FD/DE98 + FD/E022, from the field's IRQ), the colour animation (FD/E292 + FD/E39C modes 1/2/3/8, the live page $7E:2200
the NMI uploads) and a seed's own map ($7E:3000). `sweep-bganim-machines` (`ct.exe --sweepbganim`) micro-executes the
three routines against the port -- the two loaders for all 512 locations, the runner on 3000 seeded states (VRAM
compared whole), the record service on 6000 -- and pins the byte-exact counts with their liveness. The two seed checks
run `tools/menu_audit_cmp.py`'s no-input drives `tkfield` / `p3field` against the LOGICAL oracle for 90 frames, P+2:
the tent keeper's shadows (BG2 half-added over BG3) and waving flags, party3's torch glow (BG3 added over BG1/BG2), its
open door; `field-bg-seed-loc13B-colour-cycle-vs-oracle` (drive `c315field`) the colour animation in the picture --
loc 13B's orange circuits, four `8x` records through the live page. Its fixture is the ROM's own load
(`ct.exe --teleport 315 2 8 0`, saves/field_re/loc13B_teleport_lake.state + its WRAM as the seed), because party3's
torch records colour nothing on screen (turning the colour machine off changes no pixel there). PINNED RESIDUALS, both sprite-side and older than this work (the HEAD binary shows the
same frames): the tent keeper's bottom-left NPC group blinks on f1/f9/f10/f30/f34/f70, and one pixel of Crono at
(68,110) on party3 and (42,130) (thumbnail) on loc 13B. A count that grows is the background; the full-resolution peeks (f2, f45) are the exact grade.

THE SAME CHANGE RE-PINNED 28 CANARIES (2026-09-24), each attributed by diffing the HEAD binary's frame against the new
one: pure rounding-size deltas (<= 8 per channel: every shadow, light and glow the 5-bit math moves) in render-scene1/5,
the 16E parallax, op41/42, scenes 2/129/200/434; tile and colour animation frames (the seed's machine, or the ROM's from a
cold `--scene` load) in scenes 5/6/26/315/439 and the battle arena; three are oracle-graded and IMPROVED:
attract-fade-rate-01B 51827 -> 53248/53248, vmdiff-wmask-party3 / -framelegs-party3 seven more modelled bytes (the
torches' colour words) with the divergence list unchanged. menu-x-refused-off-the-field-main-loop now reads $0110 = 01
at both presses, the cartridge's value (the init pass runs obj0 fn0's `4A 10 01 00 01`); see its notes.

### sweep-door-list-routines / field-door-list-vs-logical-oracle (the opened-door list, $7F:1CC8)

disasm/notes/field_door_list.md. `sweep-door-list-routines` (`ct.exe --sweepdoorlist`) micro-executes C0/28E1 (the
re-apply) and C0/28C0 (the append) against ct_vm.c over the whole 128 KB, and a door request through C0/0C76 (append +
the five handlers' `$7E:3000` bumps) on the list and the map span, with every arm, the append's three exits, the E6
handler's 16-bit carry and the bank-`$7F` wrap counted in its liveness line. `field-door-list-vs-logical-oracle`
(`python tools/door_list_cmp.py`) runs three drives on both sides and compares the list and the `$2935` door's six
cells EVERY frame: `reload` (party3_field's open door across X/B), `walk` (the door closed and the list emptied by
PEEK_POKE, opened in the drive, then X/B), `load` (a poked list across the scene-468 stairs' location loads). Its
differing runs are PINNED RESIDUALS of the port's frame model, each named in the check's notes (the menu program's own
use of `$7E:3000`, the reload's and the load's NMI-off frames, the door request's pre-existing two-frame lead); the end
lines are the exact grade. Re-pin only when one of those frame models is ported -- and then the end lines must still
read `same`. The drive `doorreload` of tools/menu_audit_cmp.py (`--ram 11CC8:32,5735:2,5835:2,5935:2`) is the same
reload through the menu audit's thumbnails; its WRAM compare reads bank `$7F` since `CT_DUMPWRAM` writes the flat
image whole.

### battle-enemy-census-mechanisms-vs-oracle (six ROM mechanisms of the enemy census, one enemy each)

disasm/notes/battle_ai_interp.md sec. 25. `python tools/battle_ab.py enemies 03,3C,F6,9A,3B,9F -j6`: each enemy's fight in GATO's
arena (synthetic: `$1111` poked on both sides), every monitored change for 1500 frames, against the rule's cartridge. One
enemy per mechanism: 03 the class-0 re-acquire's order (C1/3774 before C1/3779), 3C the `$AE6D` identity after FD/A982
plus the absent-enemy-target arm C1/8DBC, F6 the turn gate C1/84C0 (`$B247`), 9A the entrance facing pass C1/350F
through C1/2986 (`$9873`), 3B C1/4093's `$A0B3` (the script header's word 2) and C1/4844's third-upload gate, 9F the
physical's `$AE93` (C1/D6AE). Six mutations, each reverting one, all killed. ⚠ `battle_ab.py` writes a thumbnail per frame
per side (~130 MB per enemy): a FULL census (`enemies` with no ids) fills ~33 GB -- run it in chunks and delete
`build/_battle_ab` between them.

### field-dash-run-vs-logical-oracle (the lead's RUN = the Dash row, `$00F8` bit 1)

disasm/notes/field_dash_run.md. `python tools/dash_run_cmp.py` drives party3_field on both sides and compares the lead's
`$1802/$1882`, its velocity `$1D32/$1D33`, its anim mode `$1682` and the latched `$00F8` EVERY frame: `hold` (B held
over Left for 30 frames via CT_HOLDBTN, then Left alone -- run, then walk), `ctrun` (the headless CT_RUN hook, which ORs
B into the controller word while the drive holds a direction) and `remap` (`$2996` poked to 04 on both sides: Dash on
Y, so Y runs and B walks). All three are 0 frames differ; the run-frame lines name f5-f34 on both sides. Two mutations
kill it: the retired Shift binding (hold and remap walk) and a CT_RUN that holds no B (ctrun walks). Re-pin only when
the drives or the seed change.

### field-slot1-map-copies-vs-logical-oracle (obj0's slot-1 tile copies on the WRAM map)

disasm/notes/obj0_slot1_runner.md section 6. `python tools/slot1_map_copy_cmp.py` checks that the copies obj0's slot 1
makes with `E4` (C0/3D97 -> C0/AF4E) land on the freshly built `$7E:3000` map and stay there. The seed is loc 002's
curtain (`saves/field_re/loc002_curtain_ctl.state` / `.lakewram`, whose recipe is in regress_inputs.json). It runs two
drives:

- `reload` (X f4, B f60) compares the curtain rect on the five planes the `E4` writes EVERY frame, and prints the port's
  C0/0206 trail and the cartridge's C0/3D97 visits.
- `load` loads the location through each side's own loader (the cartridge's `--teleport` against the port's
  `--reentertest 2`) and compares the curtain and the parked rect, 110 rows.

Its one differing run (reload f21-f99: the menu program's own use of `$7E:3000` and the reload's NMI-off frames) is a
PINNED RESIDUAL of the port's frame model, the same one field-door-list-vs-logical-oracle names. The end lines are the
grade. Three mutations each kill it: the E4 without its WRAM copy, the reload's stage after C0/0206, and the load's stage
after CtSceneCreateIn.

### field-e5-copy-service-vs-logical-oracle (op 0xE5 and the `$0117` bit-5 service C0/1770)

disasm/notes/field_tile_copy_e5.md. `python tools/e5_copy_cmp.py` grades the queued copy against `CT_ORACLE_LOGICAL=1`:
op 0xE5 only stages `$013E-$0145`; a frame later C0/1770 copies the rect in the WRAM map (C0/1790's AF4E) and holds the
main loop in its style branch (2 frames, 4 for BG1+BG2) while the tilemaps are rebuilt. Two drives, every frame:

- `curtain` (`saves/field_re/loc002_curtain_ctl.state`, walk up + A: obj10's `E5 ..3C` then `E5 ..3B`) -- `$0117 $0138
  $013E-$0146 $0153`, obj10's cadence and ip, the layer words, and the curtain rect on the six planes, plus the picture
  (thumbnails, the port's P against the cartridge's P+2, from f5: f1-f4 differ in the lead's sprite rows at the seed
  either way).
- `intro` (`saves/field_re/loc002_intro_curtain.state`, the new game's opening: Mom opens the curtain) -- the same bytes;
  WRAM only, because that seed's port picture is black (a seed issue that predates this check).

Both read `0 frame(s) differ`; the `copies`/`held` lines name the frames. Re-pin only after re-measuring both drives on
the logical oracle. Four mutations each kill it: E5 as an immediate copy, the fitted 8-frame hold, style 3 shown on its
first upload, and the picture copied inside the render's own layers.

### field-e4-visit-end-vs-logical-oracle (op 0xE4 ends the object's visit)

disasm/notes/field_tile_copy_e5.md section 5. C0/3D97 (op 0xE4) copies the map at once and exits `CLC`, and the runner's
C0/5AB4 `BCC` ends the visit on it, so in a LIVE script the op after an E4 runs on the object's NEXT visit.
`python tools/e4_visit_cmp.py` grades that against `CT_ORACLE_LOGICAL=1` on scene 236's lever
(`saves/field_re/s236_lever.state` / `.lakewram`, the oracle's own `--teleport` from truce_market; the recipe is in
regress_inputs.json). A is pressed twice, once for each arm of obj9's fn1 (E5, E5, then E4, then a flag write and
`E3 01`). Every frame, both sides: obj9's ip and cadence, `$011F`, `$0117`, `$7F:00EC`, and the destination rows of all
six copies on the six planes. `wram ... 0 frame(s) differ` is the grade. The `e4-end` lines (f95 f199) name the visits
that stopped right after an E4, and `control-on` (f99 f203) names the next visits, which run the ops that follow.
Before the fix the port read `control-on f95 f199`. The picture is not graded here: it matches on every E4 frame, but
this scene shows an E5 style-hold residual (see the dossier). Two mutations each kill it: E4 continuing the visit, and E4
staged like E5. Re-pin only after re-measuring on the logical oracle.

### field-plane-survives-a-cutscene-vs-logical-oracle (the lead's plane `$0155` is one byte)

disasm/notes/field_plane_0155.md. User report 2026-10-09 (F5 `build/ct_debug_023.state`, loc 07B): after the soldiers'
table event Crono could only turn. The ROM writes `$0155` only at the load (C0/0C4C), the arrival tile (C0/9DC3) and the
step commit (C0/9D54); the port re-derived a host copy as `zb & 3` under a scripted lead and fed it to the probe.
`python tools/field_plane_cutscene_cmp.py` grades the meal against `CT_ORACLE_LOGICAL=1` from
`saves/field_re/s07b_table_seat.state` / `.lakewram` (the oracle's own `--teleport` with the capture's story page; the
recipe is in regress_inputs.json): A at the table, A through the boxes, op 0xD9 seats Crono at 0704,0C7F, control back at
f1099, then Left 30 / Right 60. Every frame, both sides: `$1802 $1882 $0155 $011F`; `wram ... 0 frame(s) differ` is the
grade. Before the fix 97 frames differ and the port's lead never leaves 0704,0C7F. One mutation (the old code, both
halves) kills it. Re-pin only after re-measuring on the logical oracle.

### field-nmi-tilemap-holds-cgram-vs-logical-oracle (a style tilemap takes the NMI: no CGRAM upload)

disasm/notes/field_tile_copy_e5.md section 2. The field NMI starts `EAD1 LDA $46 / BNE`: a tilemap the style branch left
in `$46` (1-4) is uploaded and the NMI `BRL EC15`s past C0/EB79, so C0/712E does not copy the page `$7E:2200` to CGRAM.
`python tools/nmi_cgram_cmp.py` grades it against `CT_ORACLE_LOGICAL=1` on scene 236's lever
(`saves/field_re/s236_lever.state` / `.lakewram`, A twice: four E5 copies of style 3). The room's lights (CGRAM 55-59)
flip bright/dim on the page every 2 frames. `no-cgram` names the NMIs that skip C0/712E, the cartridge's by
`--hookpc 712E` and the port's by its CT_XFERTRACE `nmi:` line. `page-held` names the frames on which CGRAM stayed behind
a changed page. `picture ... 0 frame(s) differ` compares the port's P against the cartridge's P+2 over the whole run.
Before the fix the port baked the page every frame: its P18-19, P57-58, P122-123 and P161-163 showed the dim lights.
Two mutations each kill it: the NMI always reaching EB79, and the bake reading the live page. Re-pin only after
re-measuring on the logical oracle.

### battle-fx-shape-window-sweep (`ct --sweepfxshape`: program ops 8A / 89 / AB / 8B)

The battle effect programs' SHAPE WINDOW: 8A sets a shape record (`$CAD1+k` shape, `$CAA6/$CAA8+k` centre, `$CAA4+k`
radius), 89 steps it, AB centres it on bound point 0/1, and 8B draws it -- the midpoint circle's octant CD/31AA, then one
of six shapes (CD:319E: three table builders through the `$2180` port, four placers and the unrolled copy CE/E1C7-E7C7)
into window k&1's pair of the window buffer not on screen. The sweep micro-executes the four handlers in the oracle on
8000 seeded cases (radii 00..FF, centres anywhere, shape 2 with cy = 0, records 0..3, both `$7C` parities) and compares
the whole 128 KB image. It is a sweep because the synthetic battle can only run the single techs (Haste, Napalm, Mega
Bomb, Area Bomb: shapes 0-2); shapes 3-5 belong to dual/triple techs. `refused` counts the port's STOP where the ROM
would jump into the copy outside its block -- the count is part of the pin. Six mutations, all killed. A FAIL with
mismatches is a port error in these routines; re-pin only if the seeding in main.c changed.
### battle-fx-ops-quad-tri-sweep (`ct.exe --sweepfxquad`, effect-program ops 85 86 A1 A3 A4 AC BD C3 D2 DA E0)

disasm/notes/battle_fx_program_census.md section 3. battle_fx_shapes.c's `battleFxOpsQuadTri` against the ROM's own handlers,
3000 seeded cases per op: each handler is read from the table CD:16B5 and entered as CD/16A6 enters it (M 8-bit, X/Y
16-bit, DB 7E, DP 0, `$43` = the slot, A = X = op << 1, Y = `$40` = the operands at $7E:0300) over a poisoned WRAM, and
all of WRAM past `$004F` (the battle NMI restores `$00-$2A` around the runner) and outside the stack is compared, plus
the `$40` the handler leaves (the op's length). The two rasterizers ride it -- CD/2466 + D1/F9AF (AC) and the triangle
fill CD/3685 (DA, A1) -- and CD/28D2's projection (A3). Seeded because, when they were ported, most of these ops sat
behind ops the port did not run yet (Fire 2's 85/86/C3 after 89/8A/8B, Luminaire's A1/A3/A4 after A2/A5/A6). Three mutations kill it (85
without its `STZ $CA3A`, CD/3DC3 never negating, D2 without `JMP CD/1004`). Re-pin only with the handlers re-read.
### battle-fx-program-ops-sweep (`ct --sweepfxops`: effect-program ops against the ROM's handlers)

Byte-exact against the ROM, no capture needed. Each graded op (88.01 88.02 80.00 80.13 C4 C5 A2 A5 A6 A7 B1 B9 D7 EA
82) is micro-executed through the runner's own dispatch CD/16A6 at one D1 site per distinct operand tuple the 148
programs hold, on 64 seeded fills of the whole WRAM, and all 128 KB (less `$40-$44` and the stack) plus the operand
pointer are compared with battle_fx_ops.c's `battleFleeProgOp`. `CT_SWEEPFXOPS_SEED=<128 KB WRAM>` replays one real visit
instead (a `ct --hookpc <handler>` + `CT_HOOK_DUMPWRAM` dump). A new op joins by adding its sites to the SITES list;
the line changes then, and that re-pin is legitimate. A mismatch on an op already listed is a port bug, never a re-pin.
### sweep-battle-fx-op88-subops (`ct --sweepfxops`, its second line `sweepfxops-88:`)

Op 88's four sub-ops through D1/FBCE's own table (X = sub * 2, as CD/29DA enters it): 00 D1/FCF4, 01 FC38, 02 FC96 and
03 D1/FBDA -- the one no program reaches, so no site-based line can grade it -- on 64 seeded whole-WRAM fills each (both
`$7C` parities), all 128 KB but the stack against battle_fx_ops.c `CtBattleFxOp88Mem`. Its own seed: the first line stands.
### battle-fx-obj-colour-math-{lightning2,heal}-vs-oracle (`ct --sweepfxcompose`, its second line `sweepfxcompose-obj:`)

The sprites' share of the effect rows' colour math (fight_fx.c `CtBattleFxObjMath`): the real frame's main layer and CGRAM
index per pixel (snes/ppu.c `g_ppuMainPix`) stand in for the port's sprite pass -- the OBJ colour pasted raw, then
FrontApply and ObjMath as field.c runs them -- and every OBJ pixel of a modelled row must equal the real frame. The line
also carries the non-sprite grade outside the battle V-IRQ's forced blank (lines 212.., drawn by nobody; the first line
keeps counting those rows as it was pinned) and each drawn row's CGWSEL / CGADSUB / COLDATA against the PPU's own
fields. Seeds: saves/battle_re/fx_lightning2_c920.state (Lightning 2: the fixed colour inside the colour window, GATO on
palette 5, Crono on 1) and fx_frog_heal_c975.state (Heal: BG3 on the sub screen added to Frog), battle_ab's GATO fight
under the rule. A difference is a port bug; re-pin only if the harness itself changes. fx_aura_whirl_c955.state is the
measured exception (not a check): records written mid-frame (disasm/notes/battle_effect_orbit.md 11).
### sweep-bganim-white-submodes (`ct --sweepbganim`, its second line `sweepbganim-white:`)

FD/E82C's sub-modes 0-6 (mode 4, toward white) against objslot.c on 4000 seeded record tables, its own seed.
### battle-fx-3d-objects-sweep (`ct --sweepfx3d`: effect-program ops A8 BA BC BE against the ROM's handlers)

Byte-exact against the ROM, no capture needed. The 3-D object ops -- A8 (CD/27CA: step + CD/2843's projection through
the rotation CD/3C8F), BC (CD/1E45: rotation steps), BE / BA (CD/1E27 / CD/1E91: a model of D1:EC5F rotated by
CD/1EAA, scaled toward the centre by CD/2173's CD/211B and filled into a window pair by CD/3685) -- run through the
runner's dispatch CD/16A6 at every one of the 68 D1 sites the programs hold them, on 64 seeded whole-WRAM fills each;
all 128 KB except `$00-$2A` (the NMI's scratch, restored around the runner), `$40-$44` and the stack are compared --
so the direct-page locals `$45-$51` the handlers leave (and CD/38B6's line base `$45/$47`) are graded -- plus the
op's length. Seven hand mutations (the rotation's last product, A8's scale add, CD/38B6's `$47`, CD/1EF7's 16-bit
`STY`, CD/211B's multiplier, BA's steps, BC's `$CAD8`) all fail it. `CT_SWEEPFX3D_SEED=<128 KB WRAM>` replays one real
visit (`ct --hookpc <handler>` + `CT_HOOK_DUMPWRAM`); the combos T41 T6B T70 T73, which the port's menu cannot reach,
were graded that way. The site list is the static decode's; a mismatch is a port bug, never a re-pin.
### battle-fx-misc-ops-sweep (`ct --sweepfxmisc`: effect-program ops D0 D1 D3 D4 D5 D6 DF E7 E8 E9 EE F0 F4)

Byte-exact against the ROM, no capture needed: the last ops of T3E T44 T3B T4A T5D T68 T71 (the computed jumps, the
shape-radius steps and branches, the anchor jitter, the BG3 split records, the band / point windows, the swaying quad)
micro-executed through CD/16A6 at the 23 distinct (op, operand) sites of the static decode, 256 seeded whole-WRAM fills
each; all 128 KB (less `$40-$44`, the stack, and for F4 D1/F9AF's `$00-$2A` scratch) and `$40` compared with
`battleFxOpsMisc`, the direct-page locals `$45-$4A` included. `CT_SWEEPFXMISC_SEED` replays a real visit
(`CT_HOOK_DUMPWRAM(_AT)`). Three mutations kill it (E7 FF resetting `$CD37`, EE 01 without its D4 cap, D1/F9AF's `$47`
lost). A new site or op changes the line (a legitimate re-pin); a mismatch on a listed op is a port bug.

### battle-fx-op80-family-sweep (`ct --sweepfx80`: ops 80.04 80.05 80.12 AF B3 B8 E3, and A1's shared raster)

Byte-exact against the ROM, no capture needed: the same harness as the sweep above, 256 seeded fills per site, over
all of WRAM except `$0000-$002A` -- the direct page the battle NMI saves and restores around the runner (D1/E7A9 /
D1/E885), where B8/A1's slope scratch `$00-$17` and CD/3924's `STZ $0020` die -- so the DP words above it the handlers
leave ($45-$4A: B3's counters and $49, CD/38B6's / CD/3B10's `$45` `$47`) are graded. A1 rides it because B8's fill
CD/3952 is the parametrized CD/3685 (battle_fx_shapes.c `battleFxTriRasterV`). Five mutations kill it (the wedge's corner, the
band loop's $45, CD/38B6's `STA $45`, B3's 16-bit `STX` high bytes, 80.12's D4). A new site or op changes the line
legitimately; a mismatch on a listed one is a port bug, never a re-pin.

### sweep-ai-condition-walk phases 4-5 / battle-enemy-turn-handlers-vs-oracle (the enemy AI's resolvers and turn handlers)

`ct --sweepaieval` grades, besides the condition walk (phases 1-3), C1/AC14 with every C1/B8BB resolver value 00-38
(phase 4; 06 07 17 18 excused: C1/2986's host positions) and every C1/B88D turn handler but 05 from C1/8D88's JSR
(phase 5; CD/0033 stubbed on the ROM side and its A compared, 02/12/15 stopped at C1/C1DD) -- all of WRAM, byte-exact;
FAIL when any value / handler is never graded. `python tools/battle_ab.py enemies 3A,3E,C0,04,0A,7B` grades what the
turn does with a handler's verdict in a running fight against the rule's cartridge (gato_wait.state, the id poked into
`$1111` on both sides): 0A's C1/AC57 at once, 07's no-seat miss, the message box holding a 0F turn, the 0B / 11 / 12
writes, an enemy tech's `$9877` from CD/5526. Every line must read IDENTICAL; a line that stops being identical is a
port bug, not a re-pin (disasm/notes/battle_ai_interp.md sec. 23).

### battle-module-tail-vs-oracle (the module's end tails, `python tools/battle_module_tail_cmp.py`)

battle_ab's GATO fight with Magus solo and his Black Hole (gato_wait.state, both sides from the same WRAM, the rule's
cartridge): the frame and the value of each write of the module's end chain -- C1/F93E's XP on the results' first frame,
then C1/83F9-8448 (`$29AD`, the C1/B442 sheet, CF/FC08's `$29B0` record) on the frame FD/AD17 returns, and the ack. The
values must read IDENTICAL (byte-exact); the frames are a pinned residual: +4 / +3 are the port's results machine
(battleResultsTick), -17 at the ack is the exit tail's (CF/FBE5's waits, CD/03B4). Re-pin a frame only when one of those
is fixed; a value that differs is a port bug (disasm/notes/battle_module_tail.md). (2026-10-03: the ack is +3 now -- the
exit from the tail to the ack is the cartridge's, frame for frame; the +3 is the results machine's, carried.)

### battle-defeat-exit-vs-oracle (the defeat's exit, `python tools/battle_defeat_exit_cmp.py`)

battle_ab's enemy B6 on GATO's arena (gato_wait.state, both sides from the same WRAM, the rule's cartridge) wipes the
party -- a scripted-loss continue ($2A1F bit5). Every change from f900 to f970 of the exit's bytes, on both sides: the
module's tail (`$29AD`, the RNG cursor), CF/FBE5's `$A4` loop, CF/FCCF's HP floor on Crono's and Marle's sheets, CD/03B4
(`$CE16`, `$CA25` 0C / 0E / 08), CD/0415-0438's waits and SPC poll before C0/1BE6 (`$1E10`), the ack (`$0118`). Every line
must read SAME (`8 / 8 quantities frame-exact`): a DIFFER is a port bug (disasm/notes/battle_defeat_flow.md).

### battle-status-colour-cycle-ends-with-the-fight-vs-oracle (`python tools/battle_status_palette_after_cmp.py`)

The Naga-ettes' fight on both sides (A mashed): Slow's colour cycle on Crono and Marle, then the victory. Crono's and
Marle's OBJ palette rows (OBJ5 / OBJ6) on the field after each side's ack must read SAME -- the victory's C1/356D puts
each seat's row back from the base page (C1/30B6). A DIFFER with colours 1 / 12 on a ramp value is the outline staying
on the field (disasm/notes/battle_status_render.md, last section).

### battle-enemy-area-band-vs-oracle (an enemy tech's area pass, `python tools/battle_ab.py enemies 09,BA,9E,76`)

Four enemies whose techs carry the area byte 08 (C1/C586 -> the band C1/25A3: the victims inside a 16-px strip from the
attacker toward the target), every monitored change over 1500 frames against the rule's cartridge in battle_ab's arena.
Each line must read IDENTICAL; a difference at an HP change of the wrong PC is the band (disasm/notes/battle_ai_interp.md
sec. 24).

### field-follower-on-op-af-follows-vs-oracle (a follower parked on op 0xAF)

Scene 129's Lucca loops on op 0xAF (C0/2FFD = `JSR C0/3002 / INX`), not on 0xB0: the same follower body, the ip one byte
past it. From the cartridge's own load of loc 081 (saves/field_re/lucca_af_s129.lakewram, party Crono/Lucca/Robo), the
port walks Up/Left/Right 40 frames each; the four pinned lines are the cartridge's `$1802/$1882/$1806/$1886` at its
f31/f63/f71/f128 (the monitors number one frame apart). A `$1806/$1886` that holds 8008/FF19 is the follower not
running (disasm/notes/party_follower_ring.md sec. 10).

### field-inn-wake-party-slot-calls-vs-rule-cartridge (`python tools/inn_wake_cmp.py`)

The 600 A.D. inn with Crono and Lucca (the user's saves/field_re/inn_lucca_007.state at "Register? Yes"): the bedroom
(loc 0x75), from each side's first lit frame, 800 thumbnails against the rule's cartridge. They must read `0 differ`.
obj0 wakes the party with the party-slot calls `05 00 13` / `07 02 13`, whose target is the object hosting the slot
(`$0197 + slot`, C0/61E9 / 6214), not 1 + slot / 2. A difference from about +60 with Lucca gone from her bed is that
mapping. The SPC is seeded under the rule (CT_AUDIO_SEEDSTATE), because the song load `EA 02` is 44 frames of SPC.

### field-tent-hostage-80pt-counter-switch-flames-vs-rule-cartridge (`python tools/tent_hostage_cmp.py`)

The tent of horrors' 80-point game (loc 1B2, scene 434) from saves/field_re/s1b2_hostage_lake.state (Crono + Marle,
Bekkler's choice 2 taken), two drives against the rule's cartridge: `lose` (nothing pressed: Marle sinks, the blue switch
shows, the flames, the fair) and `switch` (Crono walks to the left wall and presses A on the switch: she rises, then sinks
again). Per drive, nine regions (loc, the counter local[12] = $7F0224, local[19], Crono's and Marle's X/Y, obj8's IP and
$1B10) must read `identical` up to the cartridge's location change, and each event (counter starts, switch shown, switch
pressed, flames, loc 005) on the cartridge's frame. The counter is `72 12`, C0/6C85's SIXTEEN-bit INC: a counter stuck at
0 with every event 'never' is the live VM without that op (the user's report: the hostage below the fire, no switch).
The $1180 IP mirror and the fair's load after the change are not graded (the tool's docstring says why).
A third drive, `escape` (2026-10-09, the user's F5: "she changes a little after rising"), pushes the three monsters
back from f780 (A on obj13 / obj12 / obj14) and touches the switch at f1097, so fn8's RETURN (f1215) comes before the
catch (f1260) with the control open; `$1684` / `$1784` / `$011F` are graded in every drive (35 regions). The hostage's
pose `AA 09` must hold through the RETURN (`hostage off anim 9 ... never`): the ROM's RETURN C0/5F74 resumes fn7 and
touches no anim byte -- the port's RETURN-time reclaim (ct_vm.c, the stand-in for C0/3002's reset) put her on anim 0.

### ow-party-follower-walks-the-trail-vs-rule-cartridge (`python tools/ow_follower_cmp.py`)

Crono and Lucca leave the 600 A.D. cathedral and walk the overworld (south, east, back west and north). Each side's walk
starts the same number of frames after its own world init. Per frame the lead's block, Lucca's block (X/Y, +28, +02,
+0B) and the trail cursor `$1B5A` must read `0 differ`. Lucca is the class-$3AE2 follower C2/3AE2: she walks the lead's
ring of step arrivals (C2/3934), idles inside 16 px and re-decides every 8 frames on a cell edge
(disasm/notes/ow_party_followers.md). The first field to differ names the part: `ring` is the lead's push or reset,
`folAnim` early or late at the fidget is the idle counters `$02B1-$02B3` (zeroed by the world load).

### ow-party-follower-slot2-walks-the-trail-vs-rule-cartridge (`python tools/ow_follower_cmp.py 400 party3`)

The same walk with Marle poked into party slot 2 on both sides (`$2982 = 01`: PEEK_POKE on the cartridge,
saves/field_re/catedral_party3.lakewram for the port). Her block `$0E70` runs C2/3AE2 with slot 2's constants (the 32-px
box C2/3F27, the ring entry before Lucca's, `$02B3`); her X/Y, +28, +02 and +0B are compared beside the lead's and
Lucca's. Mutation: slot 2 given slot 1's 16-px box.

### ow-lead-and-camera-cells-on-the-walk-vs-rule-cartridge / ow-step-out-of-the-epoch-elsewhere-and-walk-vs-rule-cartridge (`python tools/ow_cells_cmp.py walk / step-out`)

The overworld's words the port keeps twice, in WRAM and in the host's structs, read from WRAM on every frame against the
cartridge: the lead's block (phase, place, velocity, facing, probe), `$0283`-`$0286`, `$0102` / `$0103`, the scrolls
`$20`-`$2B`, the tile cursors `$E3`-`$EA`, the camera step `$1BF1` / `$1BF3` and the entrance `$1B32`. `walk` is
ow_follower_cmp.py's walk in 600 A.D., with the mist drifting on BG3; `step-out` lands the Epoch away from its parking place
and walks the party from there. Each cell is counted by itself. KNOWN and pinned: `lead.velocity` and `lead.probe`, which the
port keeps outside the block. Another cell named as different is a defect: `place` or `lead.place` from the first step after
the ride is the mover starting from the wrong spot, `camstep` a step not stored, `bg3h` / `bg3v` the drift's write.
OW_CELLS_DUMP=1 prints each difference's first forty frames.

### ow-script-pan-moves-bg3-vs-rule-cartridge / ow-epoch-trip-to-2300-and-flight-vs-rule-cartridge (`python tools/ow_cells_cmp.py pan / trip-2300`)

The same cells (the lead's block aside) where a walk does not reach. `pan`: world 7 after a fight lost to Lavos, whose script
pans the map by op 32 -- 897 frames; `bg3h` / `bg3v` named as different is the pan's step missing from `$24` / `$2A`.
`trip-2300`: the time gauge from the flying Epoch, on to 2300 A.D. `gauge-return` is the way back from the gauge, where the ROM
skips the rebuild (C2/265E-266C): a scroll or a cursor there is the stash not put back. `flight-2300` flies over the drifting
dust: `camstep` is the Epoch's step not stored, `bg3h` / `bg3v` the drift.

### battle-roly-rider-death-recolor-is-its-own-palette-vs-oracle

The Roly Rider ambush (scene 119): the dying Roly's OBJ palette 4 on the port's live page, frame by frame from CF/FE20's
copy of its own colours (f442) to the end of CD/00A5's red fade record (f459), CT_BATTLE_MEMMON `2380:20,0598:C`. Every
value is the cartridge's (roly_rider_battle.state f324-f341). A FAIL with white colours is the copy gone; a FAIL with
the Hetake's colours is a baked recolor back. disasm/notes/battle_death_dissolve_gate.md PART 5.

### field-caption-plane-staff-roll-vs-rule-cartridge (`python tools/caption_plane_cmp.py`)

The endings' staff roll, BG3 written through WRAM (disasm/notes/field_caption_plane.md): from
saves/field_re/s5b_roll_f2280.state (the cartridge in scene 05B after `--teleport 91`, 30 frames before its exit) the port
runs 05B's exit, 05C's and 05D's loads and their rolls itself -- op 0x29's font DMA, C0/274D's clears and lines, the NMI's
uploads into its VRAM image, BG3 drawn from it -- and every frame of 05C (port f40-500) and 05D (f560-905) must be
pixel-identical to the cartridge's at that scene's offset d. d is the E1 exit's C0/3B71 spin (2 and 7 frames on the
cartridge, the port's next vblank; OPEN, the CPU-timing class): if it is ever ported, d moves to 0 -- re-pin then, after
checking the identical counts stay whole. A count below the whole with captions in the differing frames is the plane;
without, look at the fades and sprites first (05D after f905 has an NPC the port does not draw, which is why the span
stops there). Mutations: no 274D leg, the attribute's palette, the plane never flagged.

### field-caption-under-the-colour-window-vs-rule-cartridge (`python tools/caption_plane_cmp.py 057`)

An ending's credits over a lit rectangle, scene 057 (disasm/notes/field_caption_plane.md sec. 10): BG3 alone on the main
screen, the map and the people reaching the picture only through the sum the colour window allows. The same state as the
check above, with the location byte of 05B's exit changed on both sides (`E1 57`), so the port loads the scene itself. Port
f9-f900 must be the cartridge's f+2, the whole picture, at that one alignment. Letters missing over the rectangle: the
window's pass took them for the map (FIELD_COL_CAPTION). People outside the rectangle: the sub-screen sprite's arm is gone.
Letters alone one frame late: the upload before the picture is gone (CtVmCaptionNmi on the job left in `$46`). Mutations: each of the three,
and the letters' own colour math. The same rule in the frames between: `tools/native_fx_check.py lit`.

### field-sprites-on-a-caption-clear-vs-rule-cartridge (`python tools/caption_plane_cmp.py held`)

The NMI that uploads a caption's clear (`$46` bits 08 / 10) ships no OAM and no OBJ tiles: its picture has the sprites of
the frame before (disasm/notes/field_caption_plane.md sec. 11). Scenes 0FC, 02C, 0F0 and 056, entered by 05B's exit as 057
above, round seven such frames with something moving: 88 frames, all the cartridge's, and the upload queue's mark `$09A0`
with them (`CT_FIELD_MEMMON`; off with the pictures whole: the flush at the head of CtSceneTick). The end of each line is
read off the cartridge alone, its OAM and upload queue against its WRAM; if it changes, the run no longer meets the case.
Differing px on the frames it names: the pass's own sprites or tiles are drawn (field_nmi.c fieldNmiObjs); on the lines
after 0FC's clears: the sprites are kept too long. Mutations: nothing kept, the entries or the tiles alone kept, a line kept
too, either clear not kept, the queue's mark cleared on the clear.

### field-mods-on-a-caption-clear (`python tools/caption_plane_cmp.py held-mods`)

The port alone, the mods on such a frame: at 16:9 a figure walking beside the view (02C), on a 1920 x 1080 screen one across
the view's last line (0FC): no pixel may change into the clear's frame, where the ROM's own sprites stand. And 02C's frame
after a clear put back by the frames between's owners (CT_MOTCHECK): 7 px off, 445 when the clear's frame took the pass's
places. A new count into the frame after, or in the last line, with the zeros whole, is a change of the picture: re-pin
after looking at it.

### field-sprite-under-bg3-by-the-colour-window-vs-rule-cartridge (`python tools/caption_plane_cmp.py 0F6`)

Scene 0F6, a snow storm on BG3 over the lead, with `FF 97`'s circle poked on both sides, opening on him: outside the colour
window the storm alone shows, inside it the sum (disasm/notes/field_caption_plane.md sec. 10). 61 frames, all the
cartridge's. The lead showing outside the circle: the g_objSubDone half of field_window.c's rule is gone; 057 has the other
half (sprites on the sub screen alone).

### field-chest-box-closed-by-camera-vs-rule-cartridge (`python tools/chest_box_close_cmp.py`)

A chest's message box closed by the camera -- C0/274D's bit-5 arm C0/2758 (disasm/notes/field_caption_plane.md sec. 8):
from saves/field_re/s49_chest_walk.state (the cartridge below loc 031's chest (12,37)) A opens the chest and the lead walks
away with the box up; when the camera's top row reaches the chest's, the arm writes `$0129` = 0D and the box machine
ramps it out. Two lines grade the arm: the cartridge's `$0129` timeline (`--monitor 0129 --diff`, 0D at f280, 00 at
f291) and the port's (CT_TBTRACE, 0D at f281, 00 at f292: the +1 key alignment every earlier edge shows). The rest are
the whole picture f1-320 at P + 2 with their residuals PINNED (the chest box's typewriter and ramps -- the cartridge
draws it with C2/0003 --, a 1-px camera X while the lead stands at a wall; Marle's follower sprite was one of them until
2026-11-08, when the ring push's decoded gate and the song wait's kept `$1D32` made f246-320 identical: 230 -> 305/320): re-pin only when
one of them is fixed, after checking the frames against the cartridge. Mutations: the store, the 2753 branch, the tile
back in the collision RAM.
### lockstep-box-y-flips-the-window-vs-oracle / field-textbox-y-flip-and-menu-rerequest

The message window's side `$0126` under the buttons (disasm/notes/field_textbox_y_flip.md). Y (`$00F6` bit 0 = config
slot `$2998`, C0/1916 -> C0/1985) moves an open window to the other half (`EOR #03`); the X menu's C0/011B re-requests
the box (`$0129 = 1`, `$0126 = $0127 = 0`), so after the menu the window is re-resolved and retyped from the start.
The first check is the scene 7 talker's box projection against the oracle with Y at f40/f60 (`CLEAN over 149
frames`); the second is Taban's box in scene 8 with Y, then the menu, read through `CT_TBSIDE` (the side the host
draws) and the reveal count. A FAIL on the first is the flip; on the second, the flip, the window drawn from anything
but `$0126`, or the menu's head. Re-pin only after re-measuring the oracle's `$0126` timeline.

## Pinned baselines — what a FAIL means, and when to re-pin

Three different kinds of `expect` line exist. Know which one you broke:

1. **Oracle lockstep first-divergence frames** (`vmdiff-*`): `--vmdiff` seeds our VM
   from the oracle's WRAM and reports the FIRST scheduler divergence. The pinned
   frames are oracle baselines recorded across many commits (im_so_sorry f141, bedslide f51,
   DEMO8 f109 and S5 f114 when this was written; today im_so_sorry, bedslide and S5 are
   CLEAN and DEMO8 first diverges at **f132**). **An EARLIER first divergence is a
   regression** — full stop. A LATER divergence (or CLEAN) is an improvement: verify
   it against the oracle, then re-pin with `--pin` and say so in the commit.
2. **fnv32 render snapshots** (`render-scene1/5-snapshot`): the hash pins the whole
   composed 256x224 frame. They are **brittle by design** — canaries that trip on ANY
   render change. Re-pin via `python tools/regress.py --pin render-scene1-snapshot`
   **ONLY after an intentional, oracle-validated render change** (per the project
   mandate, "looks right" is not validation — compare against the oracle capture).
   Older baselines (scene 1 `7EAEEFD1`, scene 5 `38EA80E2`) are superseded history.
3. **Pinned residuals / baselines under investigation** (below): the pinned counts are
   the *currently observed* output, not a byte-exact claim. PASS means "unchanged",
   not "correct".

`--pin NAME` runs the check and rewrites its `expect` list from the full output lines
matching its `pin` regexes. It refuses to rewrite if any regex matches nothing.

### The playermove question (settled 2026-07-24)

`playermove-input-velocity` (`ct.exe --playermove`) was pinned on 2026-07-01 at a line with
shortfalls (`intX$2C 269/270 … accX$2E 222/270 accY$30 134/270 velX$32 269/270`) and treated as a
baseline under investigation, with two siblings pinned the same way. It was settled on 2026-07-24
(disasm/notes/movement_pinned_open.md; each check's notes): both shortfalls were mis-specified
comparisons, not engine divergence. The current pins:

```
intX$2C 270/270  intY$2D 270/270  velX$32 270/270  velY$33 270/270
```

- `playerframe-endtoend`: position 270/270, applied-velocity 269/270.
- `porttick-autonomous-mover`: 152/153 owned-actor frames -- the mode's scope-limited value (it
  owns the autonomous tick only), not a shortfall.

(`tile-prio-recompute` and `velocity-trig-circle`, which pinned two documented residuals here, were removed on
2026-10-24 with the six other checks that graded the oracle against a formula in the harness and ran no code of the
port: tools/regress_checks.json `excluded`, docs/MUTATION_AUDIT.md.)

## Missing-input checks (SKIP)

None. In a fresh clone, after `python tools/fetch_saves.py` and `python tools/fixtures.py make all`, every check runs
(clean-clone run of 2026-10-23: 953 pass). The last two that SKIPped, `ocean-palace-aftermath-chain-vs-oracle` and
`ow-1f5-wave-and-light-vs-oracle`, read `saves/field_re/pre_scene_19f.{state,lakewram}`, made by the recipe
`lg_ocean_palace_19f` since 2026-10-23 (`tools/private_captures.json` is empty).

The two checks this section used to list now read recipe-made inputs:
`follower-conga-2member` (`saves/field_re/two_member.state`, recipe `telepod_show`) and
`stairs-scene13-slope` (`saves/scene13_stairs.wram`, recipe `fxf_scene13_stairs`), both in
tools/fixtures/field.json.

Known-but-unseedable (recorded in `excluded`/notes, no suite entry possible today):
the Porre boat-ride oracle states (`Chrono_Trigger_USA_SNES.001-.009`) are absent, and
several per-commit interactive repros (candy shop, pillar bump) lack verbatim command
lines.

## Excluded candidates

`tools/regress_checks.json` `excluded` records what was triaged out and the observed
reason — 12 entries today: `--checksort` (a statefulness *experiment* that by design prints
1392/3780 known mismatches; no success signature exists), `--movetest` (an
interactive can-the-player-move diagnostic with no verdict line; ~101 s; superseded by
checkctrl/playermove/playerframe), `attract-race-abort-xlat-core-fallback` (2026-10-18:
Belthasar runs the attract's FF 60 / FF 63 on the native stages and links no translated $C3
program, so there is no translated stage left for it to grade), and the nine checks the owner removed on 2026-10-24
([MUTATION_AUDIT.md](MUTATION_AUDIT.md)): eight that graded the oracle against a formula in the harness or measured
the oracle itself (`npc-move-integration`, `oam-stage1-assembly`, `velocity-trig-circle`, `tile-prio-recompute`,
`field-camera-truce-inn`, `oracle-button-grammar`, `wram-loadcensus-clearlist`, `wram-loadcensus-natural-door`) and
`field-battle-cyclone-fx-not-replayed`, whose mechanism is gone.

## Determinism

Every included check produced an identical signature across two consecutive full-suite
runs at `--jobs 4` (2026-07-01). New checks must clear the same bar: run the suite
twice; a check whose signature differs between runs is excluded (or its unstable
fields dropped from `expect`).

## Micro-execution sweeps: the NMI trap

A sweep that MICRO-EXECUTES a ROM routine (set the CPU up by hand, `PC = C0/xxxx`, run to an RTS
sentinel) must clear `nmiWanted` / `irqWanted` / `intWanted` **before every opcode**, not just once
before the call. In LakeSnes the CPU advances cycles through its own memory accesses, so the PPU
keeps running *inside* the micro-call: an NMI can fire mid-routine, run the ROM's entire frame
handler, and clobber WRAM under the routine being measured. Whether it fires depends on the PPU
phase inherited from the previous combo, so the sweep silently becomes non-deterministic.

This was measured, not theorised: `--sweepclamp` reported **133 mismatches on one run and 118 on
the next** from the same binary and inputs, all of them on `$01EB` — the touch latch the NMI path
rewrites. With interrupts suppressed per opcode the same sweep is 16562/16562 byte-exact and
identical across runs. The 133 "port bugs" were entirely manufactured by the harness.

The older sweeps (`--sweepcollide`, `--sweepactor`, `--sweepacfd`, …) are not exposed only because
they micro-execute after **2 boot frames**, before the game enables NMI. Any new sweep that settles
a live scene first (`HarnessDriveScript` + N frames) is exposed and must suppress interrupts.

Related: pin the CPU's arithmetic flags too (`c`/`n`/`v`/`z`). Leaving them at the previous combo's
values makes the entry state depend on iteration order; `--sweepclamp` sweeps the entry carry
explicitly as an input dimension instead.

## Environment notes

- `field-newgame-pan` requires `CT_NAMEAS=Crono` and `TB_AUTOADV=1` (declared in its
  `env` — the runner sets them for you). Without `CT_NAMEAS` the naming screen never
  confirms and the check silently captures scene 0 instead of scene 2.
- An unknown or incomplete `ct.exe` flag fails hard (`ct: unknown or incomplete flag '…'`,
  exit 2; it used to be silently ignored and fall through to the default M0 harness) — keep
  `argv` exact in the JSON anyway.
- Timeouts (`timeout_s`) are set at roughly 5x the observed runtime (minimum 30 s);
  a TIMEOUT is reported as FAIL.
- One suite at a time in a tree: a second `regress.py` there (`--only` and `--pin` too) says who is running and
  exits with 2, because both would write the same captures. `--mutate` works in its labs, trees of their own, so it runs
  beside a suite; two of them are refused, and so is `--mutate-jobs 0`, which edits the tree itself, beside a suite.
  `--list` and `--ran` run nothing and are never refused. The lock is the system's and goes with the process
  (`tests/test_regress_lock.py`). To run two, use two worktrees.
  A suite killed outright (`kill -9`, the Task Manager) frees the lock but leaves the programs it had started, which go on
  writing the same captures: before the next suite, look for the Belthasar and ct processes with no parent and stop those
  whose path is in this tree, and no others.
- A check stopped by its limit, or by Ctrl+C or a signal to the suite, is killed with every program it started
  (`tests/test_regress_stop.py`; before 2026-12-25 Linux and macOS killed the check alone, and a Belthasar.exe writing
  pictures went on until the disk was full).

## Suite wall-clock (2026-09-06)

The suite is a few hundred independent subprocesses, so it is bound by the machine and by the slowest
single check. Three things were leaving most of that on the table; all three are measured, none of them
changes a single pinned byte:

| step | full tier |
|---|---|
| Debug build, `--jobs 4` (the old defaults) | ~500 s |
| `--jobs min(12, CPUs-2)` (regress.py default) | 252 s |
| `CMAKE_BUILD_TYPE=RelWithDebInfo` (tools/build.py default; `CT_BUILD_TYPE` overrides) | 135 s |
| `CT_NOPACE=1` on every non-`--selftest` Belthasar check | **102 s** |

- **Parallelism.** 4 jobs on a 20-core box. Measured on the quick tier: 4 -> 145 s, 12 -> 88 s, 18 -> 84 s;
  the floor is the slowest single check, and only 4% of the tier is the serial `exclusive` tail.
- **Optimisation.** The tree built `Debug` (`/Od`) -- every check is an emulator or engine run. RelWithDebInfo
  keeps full symbols and line info. The slowest check (`verifyframe-oam-ourlist`) went 57.2 s -> 21.6 s, and
  the whole suite stayed byte-identical: 374/374 with no re-pin.
- **Frame pacing.** The 60 fps governors in the render loops are gated on `!selftest`, so a check that drives
  with `--walkscript` + a probe instead of `--selftest` slept its way through 2270 frames at exactly 60 fps
  (that is also why the machine plays the game's music at normal speed while the suite runs).
  `CT_NOPACE=1` drops the governor and vsync; the loop is the same sequence of ticks.
  `field-battle-bat9-return`: 38.1 s -> 3.4 s, same output. `audio-pacing-no-drift` is deliberately excluded.

The rule of thumb after this (2026-09-06, a suite of ~374 checks) was `--quick` ~35 s, the full tier ~100 s;
the current timings are in "Speed" above. If a check suddenly costs ~60 fps worth of
wall clock (frames/60 seconds), it is missing `CT_NOPACE` or `--selftest`.

### battle-cyclone-every-victim-after-an-enemy-attack-vs-rule-cartridge (`python tools/cyclone_victims_cmp.py`)

Crono's Cyclone on two Blue Imps + a Roly (loc 070, saves/battle_re/loc070_imps_roly_pre_lake.state / .lakewram), the
target confirmed while a Blue Imp's attack runs. The dispatch's victim list (`$AD8E`, `$AD8D` of them) must read the
same on both sides and each victim must take damage (and die or not) as on the cartridge: `3/3 victims identical`. A
list of three where the port reads `took damage ... port no` for the Imps is the one-victim latch `$B1FC` bit 1 left
set by the Imp's attack (C1/99C2) -- the PC tech arm clears it (C1/BB66). The HP values are printed as
`cyclone-victims-info` and not graded. Before it the ambush (obj22's fn1 and the three enemies' walk up to the `D8`,
f130) must read `ambush 10/10 regions identical` and Crono be ready on f271 on both sides: an ambush 4 frames early is
op 0xDA without a follower not ending its visit (C0/3463 `INX / CLC`). disasm/notes/battle_multitarget.md sec. 9.

### battle-cyclone-victims-follow-the-target-cell-at-dispatch-vs-rule-cartridge (`python tools/cyclone_moved_target_cmp.py`)

Crono's Cyclone on the four Manoria Naga-ettes (saves/field_re/m81_nuns_lake.state / .lakewram, recipe
tools/recipes/fxr_m81_nuns.json), confirmed at f520 on cmb3 and (Up) on cmb4; the Naga-ette cmb3 steps from cell (9,5)
to (9,6) one frame before the dispatch (f584). Graded per case: the set the select lit (`$A62D`: `03 04` / `04 03`),
the dispatch's list (`$AD8D / $AD8E`: `03 06` / `04`) and which Naga-ettes took HP: `12/12 identical`. A dispatch that
reads the lit set on the port is the area pass C1/C586 skipped at the dispatch (the select's set held). The cartridge
hits a different set from the one it lit -- that is the ROM's behaviour, not a residual; re-pin only if the fixture's
walk changes on both sides. HP values are `cyclone-moved-info`, not graded. disasm/notes/battle_multitarget.md sec. 12.

### battle-radius-tech-victims-rebuilt-at-dispatch-vs-rule-cartridge (`python tools/radius_dispatch_cmp.py`)

gato_wait staged with Yakra (battle_sim's op 0x83), the party Crono / Lucca / Frog, ACTIVE mode: Crono's Fire Whirl
(tech 3C, group 12, area 03) confirmed on Yakra during Yakra's attack, then Frog's Slurp on himself before Fire Whirl
dispatches. Graded: the dispatch frame, `$99C0` at the dispatch (`03` on both sides -- the area pass C1/C586 ->
C1/C7A7 + C1/2701 rebuilds it from the action's target), the victims `$AD8D / $AD8E` (`01 [03]`) and, per combatant,
whether the span took HP: `7/7 identical`. `$99C0 ... port 02 00 01` is the old held table -- the Slurp's PC list --
and Fire Whirl striking the party (the user's report, 2026-10-15). HP values are `radius-dispatch-info`, not graded.

### options-free-sync-skips-the-hardware-waits (`python tools/sync_free_check.py`)

The FREE sync mode (settings `sync=free`, field.c `hostSyncFree`): the attract's first 3600 frames under both modes, every
location load listed. Graded: the same six loads in the same order, 6/38/16/31/37/23 black frames frame-perfect and none
free, the free run reaching the last load 158 frames sooner. What free drops: the song uploads that park the field's
scripts, a load's and the menu reload's black, the battle's boot / exit / in-fight upload stalls, the overworld's inline
sound JSL -- the SNES's busy time, not anything the game does.

### options-restart-goes-to-the-title-with-no-dump (`python tools/reset_ask_check.py`)

The F1 options' *Restart the game*, with `ct_assets.dat` alone: asked for in every kind of place the game has (and twice in a row), among them those where
L+R+Select+Start is not heard, each run must reach the title, with the title's light coming up as after every other reset. Where
the combo is heard it must give the same frames. Then the window itself, worked by a virtual controller: Yes resets; No, the back
button and the options button do not. The reset is graded against the cartridge by `field-soft-reset-lrselstart-vs-cartridge`.

### options-overlay-reads-the-settings-file (`python tools/options_overlay_check.py`)

The player's options: a `ct_settings.ini` written to a temp folder (4:3, window x3, integer scale, A on Space, sync
free) is read through `CT_SETTINGS` -- a headless run never reads the file on its own, so the rest of the suite cannot
depend on a player's saved options -- and `CT_OVERLAY_SHOT` draws the F1 overlay (Dear ImGui, src/platform/overlay.cpp) on the
Controls tab at f40 under the dummy video driver and saves the window. Graded: the window is 896x672, the picture fills
its width on the middle line, the overlay's tabs are drawn. Needs `third_party/imgui` (`tools/get_imgui.ps1`).

### options-no-sprite-limits-gives-back-zombors-thigh (`python tools/sprite_limits_check.py`)

A MOD check (outside the ROM mandate): with "No sprite limits" on, the picture of the attract's fight where the PPU's 34
slivers a line cut Zombor's right thigh (f9632, rows 88-89) holds the 50 px the pictures beside it have, and nothing else
changes; off, they are missing as on the cartridge. Set once by `CT_NO_SPRITE_LIMITS` and once by the settings file. It covers
the fight's pieces only: no picture of the demo has a line over the limit on the field, the world map, the title or a stage.

### options-fill-bottom-lines-fight-keeps-the-held-picture (`python tools/fill_battle_hold_check.py`)

A MOD check (outside the ROM mandate): with "Fill the bottom lines" on and the camera at a room's bottom the field holds
the picture's origin a line lower (src/app/field.c `fillHold`), and the fights must hold it too -- the owner, 2026-10-25,
saw the screen go up a line as a fight began and down as it ended. Two interactive attract runs (`CT_OVERLAY_SHOT`,
`CT_SETTINGS`), the mod on at 16:9 and the mod off, through the 0AD fight (its camera at its room's bottom). Graded: no
vertical step from f3806 to f3807 (the fight's first frame) nor from f4210 to f4211 (the field again), and four fight
frames equal to the mod-off picture one line lower on rows 1-210 (0 px: the combatants and effects moved with the arena,
`bRaise`). Re-pin only if the attract's 0AD moves; the step must stay +0.

### options-fill-bottom-lines-window-rows-follow-the-picture (`python tools/fill_window_rows_check.py`)

A MOD check (outside the ROM mandate): with "Fill the bottom lines" on, the window rows follow the picture. Two
interactive runs of scene 8's gate show (`CT_OVERLAY_SHOT`, `CT_SETTINGS`; `--selftest` so `CT_CALLFN` starts Taban's
show; the flags are the recipe fxf_scene8_taban_moving's), the mod on and the mod off. Graded: the gate's iris in 008
(f2000) and at the 600 A.D. arrival in 071 (f3500), and the picture above the lowered box (f2250), equal to the mod-off
picture one line lower (0 px: the iris moved down with the held origin, `fillWinRowsHold`); and the lines 131-143 the
lowered box uncovers equal to the same lines once the box has closed (f2310; 0 px: the picture, not the BG3 swirl the
box's window leaves, `fieldCh5Rows`). Before the fix: 3228 px and 126 px. A second pair of runs, scene 1 with `$0139` = 09
poked: `FF 9A`'s disc over BG3 (f260), one line lower too (`fieldBg3WindowRows`; before issue #435, 14 px). `the disc hides
294 px` is measured against a run with that window alone taken away: at 0 there is no disc and the line proves nothing. Re-pin
only if scene 8's drive moves.

### field-tutorial-line-fill-box-vs-rule-cartridge (`python tools/tutorial_cmp_fill.py`)

A MOD check (outside the ROM mandate, like the fill checks above): with "Fill the bottom lines" on, the combat
tutorial's text box keeps its channel-6 gradient under the yellow line (C0/21E1 entry 6). Seeded by the
`line` recipe (`saves/field_re/scene254_line_c960.state`, made by `tools/fixtures.py make all` from
`scene254_tutorial.state`); `CT_OVERLAY_SHOT` + a settings file with `fill_bottom_lines=1` make the headless
port interactive. Graded: the box band (mid +/- `$0127`, mid=171) of the port's fill frame equals the oracle's
band shifted down by dy=13 at k=28 (mid-open ramp), k=40 (full) and k=60 (settled) -- 0 diffs. The 13
lines the lowered box leaves above itself hold only colours of the room's rows just above them (0 px of others). The
rest of the frame is the mod's picture by design (the held origin moves the map), so it is not graded. Before the fix
the box's own rows took the picture's ch5 window and the colour window prevented the gradient on all of them (flat
box); a first version of the fix left 12 solid yellow lines above the box at k=28. Re-pin only if the line segment's drive moves.

### battle-enemy-census-defeat-exit-tail-hdma-vs-oracle (`python tools/battle_ab.py enemies 6E,E3,F4 -j3`)

Three enemies of the census in GATO's arena whose fights end in the party's defeat: every monitored change, `$AE93` (the
hand-back) included, against the rule's cartridge -- each line must read `IDENTICAL`. They grade the exit chain C0/1BE6
(five `JSL C7:0004`, the field's song among them) priced on the HDMA the battle's exit tail leaves: none until an NMI is
taken inside C7 (D1/F4C0's absolute `STA $420C` goes through the interrupted code's bank), then the field's six channels
on lines 0-210 (FD/C1EE's program, the tables the ROM's builder FD/C2C1 writes -- src/core/room/hdma_table.c -- and the V-IRQ's
cut at 211). With the battle's 8-channel mean the chain ended past a vblank and the hand-back came a frame late.

### battle-enemy-census-movers-vs-oracle (`python tools/battle_ab.py enemies 16,1B,4C,D8 -j4`)

Four enemies of the census in GATO's arena, the party idle, every monitored change against the rule's cartridge: each
line must read `IDENTICAL`. They grade the enemy walk: the stepper CF/F978 runs a segment in flight whatever the mode
(16, 4C: a no-action turn commits mode 00 mid-segment), the pending enemy keeps walking until C1/4058 counts `$A0FD`
up (1B), and CC/EC0B stages D8 / 94 / AD one pixel lower (D8). A span a few frames long or short is a walk that began
somewhere else (disasm/notes/battle_ai_interp.md sec. 25.3).

### battle-enemy-census-counter-eval-vs-oracle (`python tools/battle_ab.py enemies C1 -j1`)

Enemy C1 confuses the party; the line must read `IDENTICAL`. A forced (confused) attack on an enemy arms its counter
(C1/C011); when the counter takes no action, C1/881C's eval still runs on the same frame (C1/8C09, its draws). Without it
the RNG cursor runs one along and the next confused PC's target (FD/AB40) differs -- C1's fourth action walks to Lucca
instead of the enemy. disasm/notes/battle_ai_interp.md sec. 25.3.

### field-dragon-tank-bridge-vs-rule-cartridge (`python tools/dragon_tank_cmp.py`)

The Dragon Tank's bridge (loc 01C) from its arrival to its reward lines, port against the rule's cartridge on the same
drive (seed saves/field_re/tank/tele01c.state / .lakewram, made by recipe `fxr_tele01c`, tools/fixtures/rest.json). Six lines: the tank box at the arrival (c1440) and at the hurt flash (c2160), the railing at c7400 (the VRAM chips the WRAM map emptied, and its box), Crono's attack anims ($9877
whenever he acts: the far 0E of C1/4A71's walk test against the head and the grinder) and the reward lines (XP and Gold,
no TP line before Spekkio). The boxes are graded at the project's alignment (memory ct-frame-alignment-p2): the
arrival's port frame 1438 against the cartridge's 1440 (P+2, clean: 16384/16384 -- the field's WRAM is the cartridge's
frame for frame, so the "2-3 frames of lag" once pinned here was the same-frame picture compare), the flash's 2159 against
2160 (P+1: the fight's pad one frame behind). The flash count is a pinned residual (Crono's sprite frame, the HUD's top
rows), so its re-pin is legitimate only when it rises, never to absorb a fall. The anim and line signatures must stay as
pinned.

### battle-caster-radius-tech-victims-at-dispatch-vs-rule-cartridge / battle-caster-radius-empty-pass-plays-7b-then-drops-vs-rule-cartridge (`python tools/caster_radius_dispatch_cmp.py --skip|--only "walked out"`)

The techs whose radius is centred on a party member (groups 11 / 13 / 14 / 1B: Area Bomb, Tail Spin, Black Hole ..),
port against the rule's cartridge on gato_wait with four Hetakes staged around a lone caster (tools/battle_sim.py's op
0x83). The first check grades the select (C1/1F79 -> C1/224B / 22A4 / 22D3 -> C1/2701 -> C1/27E8: `$9609 $960C $A62D`
frame by frame, the hand's sprite positions, Down doing nothing, the veto with nobody in the radius), the record's target
`$9606` = `$A62D[0]` (C1/1703), and the dispatch's area pass (C1/C78D + C1/2701: the victims and who took damage). The
second moves the two Hetakes inside out of the radius between the confirm and the dispatch (timed pokes of their feet, both
sides) and grades C1/C66A's action 7B, its span and C1/BC5A's drop (`$AF23`, MP kept, the ATB reload). Both are
byte-for-byte against the cartridge: re-pin only if the fixture's frames move with an oracle-verified reason, never to
absorb a difference. disasm/notes/battle_multitarget.md sec. 11.

### battle-enemy-target-walk-order-vs-rule-cartridge (`python tools/target_nav_order_cmp.py`)

The enemy target cursor's walk on Up / Down / Left / Right, port against the rule's cartridge on the same four-Hetake
fixture (Crono alone): C1/1561 runs the group handler C1/1F79 before the pass's keys, and 0B-0D / 0F / 12 / 1A read the
pad themselves -- Cyclone's group 12 walks `$99C0` BACKWARDS on Down (C1/2814), the band group 0B steps forward on every
key -- while the Att (07) keeps C1/15F9's walk. Grades, for Cyclone (Downs, Ups, Right / Left), Slash and the Att, the
frames the select is held, the sequence of `$9614` and `$9614 $A62D` on every held frame. Byte-for-byte against the
cartridge: re-pin only if the fixture's frames move with an oracle-verified reason. disasm/notes/battle_target_nav_order.md. Runs the five
cases without ':' (`--skip :`); the gap / killed cases are the next check's.

### battle-enemy-target-cursor-indexes-the-list-vs-rule-cartridge (`python tools/target_nav_order_cmp.py --only :`)

`$9614` is the index into C1/2045's compacted enemy list `$99C0`, not an enemy slot: the same tool's 'gap' fixture
(three Hetakes in slots 0 / 2 / 3) and 'killed' fixture (cmb4 at 1 HP, killed by Crono's first Att; the next turn's
select) grade the Att's, Cyclone's and Slash's selects -- the held frames, the `$9614` sequence (the Att's Downs 0 1 2 0
where the slot was 0 2 3 0) and `$9614 $A62D` on every held frame. Byte-for-byte against the cartridge.
disasm/notes/battle_target_nav_order.md sec. 5.

### battle-sim-blue-shield-pack-staged-by-op83-vs-rule-cartridge (`python tools/battle_sim.py fight @048:9 hp=1`)

Any formation, staged the ROM's way on both sides: tools/battle_sim.py writes `83 id op2 / 8B x y / 89 20 / AA 03 / B2`
into gato_wait's script image ($7F:3000), points the non-party PC objects' IPs at it and takes GATO out, so the field's
own op 0x83 loads each enemy's sprite and palette (the port runs the seed's script image, ct_vm.c CtSceneSeedFromWram).
Here the Guardia prison's two Blue Shields (scene 048 obj9/obj10), both at 1 HP from f600 (PEEK_POKE_AT /
CT_POKEWRAM_AT), A mashed. Pins the staged ids, the death palette page's 37 states (the same sequence on both sides)
and, as a PINNED RESIDUAL, the deaths: the port 4 and 8 frames early, the same drift gato_wait's own unstaged fight
shows under the same mash (`fight native`). Re-pin the deaths only from a fix that moves them toward the cartridge.

### battle-sim-attack-confirmed-as-the-last-enemy-leaves-vs-rule-cartridge, battle-sim-attack-reopened-as-the-last-enemy-leaves-vs-rule-cartridge

A lone Side Kick (43) leaves the fight by its own action (turn op 0A) with Crono's hand on it: off the alive list `$AF02` at
f897, a target until its action closes at f1058. A at f930 queues the command; B at f930 and Attack again at f960 opens the
target select once more. Pins the whole monitored WRAM and the menu's bytes at +0. Re-pin only if the cartridge's side
changed. disasm/notes/battle_end_ui_teardown.md sec. 10.

### battle-action-stalled-by-a-sound-drops-nothing (`python tools/battle_stall.py -j4`)

The port alone: a 17-frame stall of the main thread on sixteen frames of an action (a PC's blow, tech and item, an enemy's
action). The script's trace is the same line for line, the close 17 frames later. The line counts and the frames move with
the actions of GATO's fight; "the script whole each time" must stay. disasm/notes/battle_action_clock_stall.md.

### battle-sim-next-action-on-the-cartridges-pass-vs-rule-cartridge (`python tools/battle_sim.py sweep 8F,02 hp=1 -j2`)

Census family 3 (disasm/notes/battle_queue_death.md, addendum 2026-10-16): the next action opens on the cartridge's own
pass. Cyrus (8F) KOs Crono at a close: his zeroed record stays in the confirm FIFO $99D4 and the executor's pass that pops
it runs nothing (C1/85C2), so Marle's command opens one pass later. The Terrasaur (02) counters Marle's attack: the
counter runs in the handler's tail with no C1/8120 head in between. Pins the whole monitored WRAM and +0 on every change;
a re-pin is never legitimate unless the cartridge's side changed.

### battle-sim-fallen-enemy-counter-vs-rule-cartridge (`python tools/battle_sim.py sweep 0F,9A hp=1 frames=1450 -j2`)

A fallen enemy's block-2 counter (disasm/notes/battle_counter_gating.md sec. 8): an enemy whose block 2 opens with
condition 20 fights back from the grave -- the counter loop lists it again (C1/86C3), its turn and action play, and only
C1/881C's death scan starts its routine. The Mud Imp (0F: tech 7F at once) and Azala (9A: tech 1F after its name box `43`),
each alone at 1 HP from f600, A mashed. Pins: the whole monitored WRAM sequence the cartridge's on both, every change at
+0 and the deaths on the cartridge's frames (the -4 they carried was census family 3, fixed 2026-10-16).

### battle-sim-boss-death-cd0e05-vs-rule-cartridge (`python tools/battle_sim.py sweep 90,CC,D1,D4 hp=1 mon=CCEA:1,5D9B:1,96F5:11 -j4`)

The boss deaths (disasm/notes/battle_boss_death_0e05.md; census family 5): CD/0043's arms after its `$CCEA` wait, on the
staging bytes they read -- `$A01D,X` (FD/B121), `$A08C,X` (CC/EBA4) and `$99D2` (CC/EC90, E1:DE00). Yakra (90) takes
`LDA #38 / JMP CD/0E05` (the effect load, program 3F, the teardown inside its loop); Giga Gaia (D1) and the Guardian (D4)
the dissolve and then effect 40; Lavos's core (CC) the plain death with no red record, two frames a dither level (CD/3ED2's
$400 packets). Each alone at 1 HP from f600, A mashed. Pins the whole monitored WRAM plus `$CCEA` / `$5D9B` / `$96F5` the
cartridge's on both sides at +0, the deaths, and the OBJ palette 4 page (190 / 1 / 2 / 2 states). Five mutations killed.
Byte-for-byte: re-pin only with an oracle-verified reason.

### battle-sim-walk-path-dry-last-wave-vs-rule-cartridge (`python tools/battle_sim.py fight @1BE:18 hp=1`)

The op-18 walker's path (C1/4A71's flood and C1/4B77's backtrace, battle_pc.c battlePcWalkArm): C1/4B4D tests the goal touch
before the frontier swap, so a pass that met the goal and wrote no new cell still traces the path from its own wave
minus one; with no touch the flood runs out at 1F and nothing is traced. Staged formation f1BE_18 (Roly Bomber + Outlaw):
the Roly Bomber stands in a solid row reached only from the last wave's cell, and the port used to start the backtrace
one wave low -- Crono walked off the arena for 600 frames. Pins the whole monitored WRAM sequence, the deaths (f1269) and
the death palette on the cartridge's frames; the `-1 x2` offset after the party's fall is a pinned residual of another
mechanism -- re-pin it only from a fix that brings it to +0.

### battle-target-hand-page-vs-rule-cartridge (`python tools/target_hand_page_cmp.py`)

The target hand, port against the rule's cartridge on tools/caster_radius_dispatch_cmp.py's fixture with each select held:
its secondary sprites (C1/1979 -> C1/1A7B: sprites 1-3 on the page of `$A62D` from `$960B`, C1/1AA2-1AF8) and its four OAM
entries as the menu pass placed them and the NMI shipped them. Cases: Area Bomb (group 11), Cyclone on an enemy with a
neighbour (group 12) and Cyclone with nobody near (the single arm: no turn), each confirmed; Area Bomb cancelled back to
the tech list; the Att cancelled back to the command row (C1/1577 parks the entries, the bracket returns on the next pass);
the Att confirmed with Marle already queued (C1/17DD writes nothing on the confirm's pass: the hand stays a pass).
Grades `$960B` on every frame either side holds the select (WRAM, the same frame) and the frames it turns on; and, from two
frames before the select to nine after it, the hand's shown sprites -- the cartridge's OAM entries 0-3 holding tile 00 /
attribute 32 visible by `$0900`, against the port's CT_BATTLE_HANDTRACE -- at the picture's alignment (port f = cartridge
shadow f - 1: the cartridge's picture N shows the shadow of N - 2, the port's picture in a fight is the cartridge's P + 1),
so the open and the close frames are graded. Byte-for-byte: re-pin only when the fixture's frames move with an
oracle-verified reason. `-v` prints every graded frame of both sides and the sprite match at every lag.
disasm/notes/battle_multitarget_cursor.md secs. 10-11.

### field-hdma-builder-native-vs-cartridge-census (`python tools/hdma_build_cmp.py`)

FD/C2C1, the field's HDMA table builder, native (src/core/room/hdma_table.c) against the rule's cartridge call for call. Ten drives
(the tent keeper's and the Naga-ette's boxes, Mom's box flipped to the top, the attract around loc 16E's wipe, the 07D demo
battle's exit tail, the End of Time's window wave, and four poked inputs the ROM then runs itself: `$0139` = 0C, `$1DF9`
under each box, `$7F:0351` odd); the oracle dumps the WRAM at every call's entry and RTL (`--hookpc FDC2C1`,
CT_HOOK_DUMPCALLS) and `ct.exe --hdmabuildcmp` grades each: 128 KB equal outside the stack page, and every byte the builder
writes (the tables and DP bytes poisoned twice) the cartridge's. The census line says what the calls exercised. A `wrong`
count is a builder defect; re-pin only when a drive's frame window is moved on purpose. disasm/notes/field_hdma_tables.md.

### field-hdma-builder-native-vs-translation-fuzz (`ct.exe --hdmafuzz 40000 1`)

The same builder against the ROM's own code on random WRAM images: CtXlatHdmaBuild (src/verify/seq_xlat.c, over the generated src/xlat/hdma_fd.c; ct.exe only) runs
whatever the translation lacks on the vendored core, so every path of FD:C2C1-D52C is the reference. Inputs drawn so every
reachable branch key of both sets' six handlers is hit (60 of 128: the rest are impossible combinations). Never re-pin a
`differ`.

### wipe-native-every-call-vs-cartridge (`ct.exe --wipeaudit boot 9200`, CT_ORACLE_VIRTUAL_BEAM=1 CT_ORACLE_LOGICAL=1)

The window wipe's routine C3/01E4 with its seed C3/02DD and the overworld's window object C6/E241 / E27E, NATIVE in
src/core/room/wipe.c (the playable host runs no translation of them), against every call the cartridge makes from power-on through
the attract: at each entry the native routine runs on a copy of the oracle's 128 KB WRAM (C3/01E4 with the cartridge's own
X and data bank; the window object with the target alone, so the port's X = 009C is graded too) and must equal the
cartridge's WRAM where its RTL lands, every byte but the 32 dead stack bytes below the caller's S. One line per call site
-- the field's C0/22FA, the world's C6/E241 and C6/E27E, the race stage's 7E/3D72 and 7E/6844 -- pins its calls, modes,
fills, ends and registers (1015 calls). Byte-for-byte against the cartridge: re-pin only when the attract's call count
moves for an oracle-verified reason, never for a difference. disasm/notes/field_window_wipe.md, "Native".

### build-refuses-tables-of-an-older-generator (`python tools/gen_stamp_cmp.py`)

`tools/build.py` compiles `src/data/*.h` only when today's generators made them (`tools/gen_stamp.py`). The check makes a
toy project in `build/_gen_stamp/` (five generators, one C file) and drives the real `build.py` through each state:
no tables, shapes, no stamp, a right stamp, a changed generator, a changed module two generators share, a changed
generator of a file another reads, a table that is not the one stamped, a `make` killed half way. What must build is compiled and run; what must be refused has to name the table and the command and
leave the folder as it was. No ROM needed.

### gen-shapes-match-generated (`python tools/gen/shapes.py check`)

Pins the fresh clone's bootstrap: the shapes in `tools/gen/shapes/` must still declare everything today's generated
`src/data/*.h` and `src/xlat/*.c` declare. A fresh clone has no generated file, so `tools/setup.py` builds its first
oracle from the shapes; a generator that gains a table without `python tools/gen/shapes.py make` breaks setup on every
platform while a developer's tree, which has the real files, never notices (5ebf30b's `ctMenuChromeExchTM`, PR #2). A
FAIL is fixed by `python tools/gen/shapes.py make` and committing `tools/gen/shapes/`, never by re-pinning. It SKIPs in a
tree with no generated files.

### setup-screen-says-the-data-is-another-versions (`python tools/setup_old_data_cmp.py`)

The setup screen on data folders the check makes itself, at the window's smallest size, with a stand-in for the setup: another
version's data (with and without the ROM) gives the reason and says that the save is not touched; no data, a container cut short,
a file that is none, and data a failed setup had already made new give none. It opens the screen by CT_LAUNCHER_SHOT, so it does
not grade that the screen opens by itself. Its lines are words, not measures: a re-pin is right only when the screen's pages change.
docs/ROM.md, "The player's start".

### battle-message-window-typed-boxes-sequence-vs-cartridge / battle-message-window-reward-line-sequence-vs-cartridge (`python tools/battle_msg_window_cmp.py typed-boxes | reward-line-comes-and-goes`)

How the battle's message window comes and goes, frame by frame (disasm/notes/battle_message_window.md sec. 6): the
window's 24 lines on EVERY cartridge frame of a span against the port's frame before it (a fight's picture lag), to
the pixel. `typed-boxes` is leg 117's first fight, the Att picker's target box twice (57 frames): the band opens empty
the frame after D1/FE70 installs its table, the name grows two glyphs' worth every other frame (CD/064B uploads one
half of the text tiles an NMI), and the second box is typed under an action's prologue, where C1/4841's return types
nothing. `reward-line-comes-and-goes` is the second fight's first reward line (226 frames): the window opens with half
its text, all of it a frame later, and comes down at the dwell's end -- CD/01B3's post, request and close in the
results machine. Both start from a cartridge state cut in the field before the fight (the route's own states). Re-pin
only with the cartridge's sequence in hand (`the cartridge's picture changes on ...` is the cartridge's alone).

### battle-typewriter-action-waits-vs-cartridge (`python tools/battle_typewriter_cmp.py action-waits`)

Where the typewriter CD/04DF does not step (battle_message_window.md sec. 6.3): the frames of leg 117's first fight
(f780-f4010) on which the cartridge's main thread returns from a wait without `JSR CD/04DF` -- counted with `--hookpc
CD04DF` -- against the frames the port holds its step on (`typeheld` under CT_BATTLE_TRACE). 46 on both sides, none
apart: the action's C1/405F, C1/4841 and close, the victory's three seat removals, the exit's CF/FCFB. `--span <leg> <a>
<b>` counts any other fight (its frames are the hook's: see the tool's note before reading a one-frame difference).

### battle-boot-fill-vs-cartridge (`python tools/battle_wram_cmp.py boot-fill`)

What the fight's boot fills with FF, byte for byte against the cartridge 217 frames into leg 117's first fight: `$AECC-$AEE2`
(FD/B78E-B799: the resolved-target list and the literal path's replay `$AED8`) and `$B242-$B249` (C1/80D8-80E2: every
enemy slot's re-eval mark). `tools/battle_wram_cmp.py` compares any named ranges of a fight's WRAM the same way (a case
is a leg, a cut in the field before the fight, a frame count and the ranges).

### field-battle-results-box-half-text (frame canary)

The reward window's first frame carries half its text (victory+70; the whole box is field-battle-results-box-onset's
+71, the box-free screen field-battle-results-box-not-yet's +69). The cartridge's own frame is graded by
battle-message-window-reward-line-sequence-vs-cartridge; this pins the same transient on the forest fixture.

### battle-message-window-target-name-vs-cartridge / battle-message-window-reward-line-vs-cartridge (`python tools/battle_msg_window_cmp.py <name>`)

The battle's message window against the cartridge, bytes and picture (disasm/notes/battle_message_window.md). Both sides
start from a cartridge state cut inside playthrough leg 117 in the field before a fight, so the port boots the fight
itself, and play the leg's pad to a frame where the window stands: `target-name` the Att picker's target box of the
first fight (message 0C of CE:EF11, the enemy's name typed a glyph a frame), `reward-line` the second fight's first
reward line ("Got 468 experience point(s)!", FD/AD26's number through the template's code 0F, a line that crosses the
strip's two halves). Graded: the boot's image of the window's tilemap rows (`$7E:7FFD`, 512 bytes -- `target-name`
only: the fight reuses the bytes later), the text strip the engine drew (`$7E:B400`, 1024 bytes), the engine's own block
and state (`$0200-$023F`), and the window's 24 lines of the picture -- all `0 ... differ`, with the count of the
cartridge's text pixels so an empty window cannot pass. The window used to be a lift of the field box and host-drawn
strings in fixed tones (996 px of the first frame). Seven mutations: no C2/0003 at the post, a wrong tile row in the image,
BG3's palette, the text through BG1's colour math, the number's low byte only, a sixteen-glyph call, the strip's upper row only.
Never re-pin a `differ`; the frame counts change only with the leg's route.

The older render fixtures of the same window keep their role with new mutations: `battle-results-band-24-lines` /
`-bottom` (the 24 lines and the ramp: channel 5's record per LINE, BG1's scroll record of the window's side; their
`msgbox=` line now also carries `row19=0,1,2 row20=0,0,0`, the two rows the lifted window had 2/31 too bright) and
`battle-results-text-origin` (the pen: `$0214` = 0, BG3's scroll record, the strip's right half). The whole-frame hashes
of `field-battle-cantflee-box`, `field-battle-flee-ranaway-box`, `field-battle-results-box-onset` and
`field-battle-results-autoadvance` were re-pinned on 2026-11-12: each changed in the window's rows 14-29 alone (the
text's colours and the frame's last lines).

### leg-window-offmap-mover-walls-under-the-masks-vs-cartridge (`tools/leg_window_cmp.py offmap-mover-walls-under-the-masks`)

A mover's wall test reads the cell under the map's masks (disasm/notes/field_mover_wall_masks.md): C0/ACFD's landing
test is `LDA $E0 / REP #30 / AND $1D1E / TAX / LDA $7E7040,X / BMI`, so an object outside the map tests the cell its
tile bytes wrap to. Crono's kitchen, leg 03 from frame 2, 236 frames: the hidden cat at tile (FF, FF) walls on the
map's solid corner (3F, 3F) every fourth frame and draws from `$01F8` each time, which decides the visible cat's own
bounces. The cells -- the cursor and the two cats' position words -- are the cartridge's step for step (`112 steps
compared, 0 differing`; 111 differed when the port tested the unmasked cell, and the cat ended up meowing at an A press
the cartridge's cat is out of reach of). Two mutations: the unmasked cell, the columns' mask alone. Never re-pin a
`differing`.

### leg-window-wait-starts-over-above-its-count-vs-cartridge (`tools/leg_window_cmp.py wait-starts-over-above-its-count`)

The wait ops count on the object's own counter `$7F0A01,X` (disasm/notes/field_wait_ops.md): C0/2F96 ends the wait when
the count is N, counts one more when N is above it, and when the count is ABOVE N -- left by a longer wait a call cut
short -- zeroes it and runs the op again (2FA6). Leg 78 from frame 660 (Reptite Lair's holes): the controller's three
`AD 06` between the party's falls are six visits each on the cartridge; the cells are its event PC and the three
characters'. `16 steps compared, 0 differing` (7 differed: the first wait ended at once and the room's exit came 24
frames early). One mutation. Never re-pin a `differing`.

### field-picture-load-function-spins-its-waits-vs-cartridge (`tools/field_picture_cmp.py load-function-spins-its-waits`)

The controller's function 1 at a load runs through its waits (disasm/notes/obj0_slot1_runner.md sec. 7): C0/595C
ignores the handlers' carry, so a wait op is dispatched again until its count is N and the ops after it run in the same
call. The Golems' room (loc 19E, leg 122 cut at f1400, the load at f1490): fn1 moves the light column's BG3 tiles
aside, waits two, and puts blank tiles in their place; 240 frames on, with the camera at the room's top, the picture is
the cartridge's (`0 px differ at port -2`; 1584 px when fn1 stopped at the wait). One mutation.

### leg-window-seed-inside-the-load-fade-vs-cartridge (`tools/leg_window_cmp.py seed-inside-the-load-fade`)

The HARNESS, not the game: a cartridge state cut inside the load's fade-in (C0/2848's loop -- `$0119` between 01 and
0E, the input dead, the scheduler under C0/00BF) carries the fact in the program counter alone, so a port seeded from
its WRAM ran its main loop from the first frame at the seed's brightness. tools/playthrough.py `seed_in_load_fade` asks
the cartridge (the state's first frame writes `$0119` at C0:284F; cached beside the state as `<state>.loadfade`) and
passes CT_SEED_LOADFADE=1, on which field_setup.c goes on with the ramp. Five legs start so (106, 119, 121, 122, 124). Leg
121 from its second frame, 170 frames: the brightness, the control byte and the lead's position words are the
cartridge's (`55 steps compared, 0 differing`; all 55 differed). One mutation, the port's resume (the harness's
answer is cached beside the state, so a mutation of the question is never run).

### seeds-inside-the-load-fade-say-so (`tools/seed_fade_check.py`)

Every check that starts the port from such a seed says so. No list of names: each `.lakewram` the suite gives the port is
read, `$0119` in 01..0E at a field location makes it a suspect, and the cartridge is asked as above. A check whose env lacks
CT_SEED_LOADFADE=1 and whose tool does not ask either is named and fails; a suspect with no `.state` beside it fails too. A
`.state` in the ramp given to a tool that writes its own `.lakewram` is not judged, but named and counted in the pin. A new tool
adds `playthrough.load_fade_env(state)` to the port's environment. Three mutations (two tools that stop asking, a check's key).

### leg-window-windows-side-follows-the-hand-vs-cartridge (`tools/leg_window_cmp.py windows-side-follows-the-hand`)

The battle windows move out of the target hand's way (disasm/notes/battle_hud_strip_position.md sec. 6): leg 113's
fight from the field before it, 2100 frames (the boot's frames free). An item's select opens on a party member low on
the screen and C1/1A53-1A76 clears the side byte `$EC`; the NMI's `$CA21` and the preset's `$CA22` follow on the next two
frames. The cells: the side byte, the layout's two, the one-hand flag `$960A` and the move count `$A4EE` (00 on every
row). Four mutations (the open's count, the threshold, the flag, the count's clear).

### leg-window-tile-animation-across-a-fight-vs-cartridge / leg-window-tile-animation-across-a-load-vs-cartridge (`python tools/leg_window_cmp.py <name>`)

The field's tile animation step by step against the cartridge (disasm/notes/field_bg_anim.md, "The IRQ across a fight
and a load"): FD/E022's run counter `$051D` (and `$0153` across the fight) in playthrough leg 95. Across the Vamps'
fight (f600 + 740: the transfer's frame steps the tiles as a field frame, the return's waits flip before line 211) and
across the door out of the room (f1740 + 70: no step on the commit's frame, on the load's, or on the first frame after
it). `0 differing` each; two mutations each.

### field-picture-run-off-closes-the-command-menu-vs-cartridge (`tools/field_picture_cmp.py run-off-closes-the-command-menu`)

Running away closes the command menu (disasm/notes/battle_flee.md, "The menu under the run-off"): leg 95's fight,
run away from, 136 frames into the run-off action. The run-off's loops call the menu pass C1/10FA like any action's,
and with no chooser left the first pass repaints the strip without the command list, the hand and the bracket.
`0 px differ at port +0`; with no pass under the run-off, 1007 px at every lag. One mutation.

### fight-lines-are-the-cartridges-registers (`tools/fight_lines_cmp.py`)

A fight is drawn from one record of its 224 lines (src/core/frame.h `CtFrameFight`), read once a picture from the HDMA tables
(battle_fx_lines.c `CtBattleLinesFill`). The check compares the record with the registers the cartridge's PPU drew each line
with, over lines 0-210, in four fights: the Lavos Core felling a party at 1 HP (windows opening and closing, then the exit's
tail, whose lines come from the FIELD's channels), the demo's Frog Squash (a colour ramp that goes on under the V-IRQ's blank),
the forest's flee (the mosaic, the line cuts) and Death Peak's (BG3 with a scroll of its own a line, in the one room whose field
has it). 0 of 597,763 lines unlike. Four mutations: the tail read from the fight's tables, a window's tables a picture early,
the mosaic's anchor, the line cuts. A picture check does not see a wrong register whose layer shows nothing there.

### battle-picture-seq-forest-flee-vs-cartridge (`tools/battle_picture_seq_cmp.py forest-flee`)

A fight's pictures frame by frame at ONE port lag (disasm/notes/battle_picture_lags.md): the forest recipe's fled
fight, the cartridge's f840-f1140, every whole picture against the port's one frame earlier. What the NMI uploads
(the OAM mirror the frame service composed, the strip's image) is a frame older on the screen than what HDMA reads
from the frame's own shadows (the mosaic, the bands); the port draws the combatants from the state its compose
copied and the next NMI head handed over (battle_nmi.c CtBattleOamShown) and the strip from the frame before.
`301 of 301 whole frames ... at port -1` (250 before). Two mutations (the combatants live, the strip live). The
single-picture checks cannot see this class: each takes its best lag. Re-pin only with every frame it loses
explained against the cartridge. `battle-picture-seq-gato-idle-vs-cartridge` is GATO's fight left alone, f600-f840:
the idle cells the main loop sets are a picture later than the feet (`241 of 241`, 104 before; one mutation: the
compose at the frame's end). `battle-picture-seq-forest-turn-pose-vs-cartridge` is a Hetake's turn, f436-f448: the pose
its animation script publishes is the main loop's too, and the ground shadow it switches on (`13 of 13`; two
mutations). `battle-picture-seq-forest-commands-vs-cartridge` is the command phase whole, f300-f840 (`541 of 541`, 486
before): the damage numbers' spawn and rise and the foot a script's teleport snaps are a frame late in the mirror like
the poses, and the victim's white flash ends with its mask (four mutations). `battle-picture-seq-forest-boot-vs-cartridge`
is the boot, f174-f300 (`127 of 127`, 97 before): the band's seed stands a whole frame (CD/04FD seeds after its wait),
the settled tables are the V-IRQ's install on an even `$7C` (D1/FE97 -> D1/FE4C: disasm/notes/battle_hud_band_anim.md
sec. 9), and the entrance ladder's poses are the main thread's (four mutations).
`battle-picture-seq-gato-first-attack-vs-cartridge` is GATO's fight left alone from its boot through his first attack,
f232-f1008 (`777 of 777`): a scripted action shows the published pose only -- the idle cell through the attack's
pre-roll, where the port's reconstructed rear-up ladder stood 23 pictures early (one mutation).
`battle-picture-seq-gato-song-vs-cartridge` is his song, f1009-f1315 (`307 of 307`, 121 before): the arena's priority
tiles are under the beam's colour math like every other BG pixel, and a fight's tile DMAs are held a frame as DMAs
(the pennants' steps on the frames the song fades the page) -- three mutations.
`battle-picture-seq-gato-song-end-vs-cartridge` is the song's teardown and the turns after it, f1300-f1420 (`121 of 121`):
a teardown frame's menu pass comes after its NMI (CD/3E75), so a rebuild request is consumed in the frame that raises
it and a gauge's repaint is on the next picture (one mutation). With it GATO's fight left alone is whole from its boot
on: f232-f1900, 1669 of 1669.
`battle-picture-seq-gato-won-vs-cartridge` is the same fight WON, A mashed (`1975 of 1975`, f232-f2206: the party's
attacks, the victory, the results, the exit): a damage number is laid at the head of its own combatant's entry
(CF/EE9F), behind the combatants in front of it; a script's point on an effect object (Marle's bolt taken back to
the bow) is a picture after a mover's; and the shot's spark is the script's effect objects, not a baked copy --
two mutations. disasm/notes/battle_picture_lags.md sec. 5.
`battle-picture-seq-party-falls-return-vs-cartridge` is Magus felling the whole party and the return to the field: the
fight's last pictures at port -1 (`111 of 111`, f890-f1000), the field's at port -2 (`200 of 200`, f1001-f1200). Two
mutations (the return's waits leave the palette records still; the field a frame early).
`battle-picture-seq-snow-after-a-fight-vs-cartridge` is Death Peak's blizzard after a fight, run away from (`41 of 41`,
f1000-f1040) and won (`41 of 41`, f2070-f2110), at the field's port -2: the snow falls where the cartridge has it. One mutation (the
field's page left alive under the fight). Of four fights won there with other pads, three come back in the cartridge's frame and
one a frame early (f2063 for f2064, the song upload's pace), a frame the port held by compensation before; the check's is one of
the three (battle_boot.md, "The field's page under the fight").
`battle-picture-seq-core-eras-vs-cartridge` and `battle-picture-seq-core-attacked-vs-cartridge` are the last battle's arena, from
the Lavos Core's room reached by play (recipe `lg_lavos_core_arrival`): left alone through the eras `$CD42` = 0, 3, 1
(`1867 of 1867`, f234-f2100) and 2 (`201 of 201`, f3700-f3900), and attacked through 0 and 3 (`1467 of 1467`, f234-f1700). Eras 4
and 5 are not in these two. Mutations: the palette records stand still; an era's packets out of order.

`battle-rows-gato-won-exit-vs-cartridge` (`tools/battle_rows_cmp.py`: a recipe's state under its pad, the named
cells of EVERY row of a span against the cartridge's `--monitor`) is that fight's exit, rows f2100-f2300 of
`$993A`, `$E5`, `$A4` and `$45` (`201 of 201`): CD/039E's fifteen waits are CD/3E75's, each ending in the menu
pass C1/10E3, so the rebuild request reads 00 through them where the port's counted up (56 of 201) -- one
mutation.

`field-picture-magus-is-drawn-from-his-raw-sheet-vs-cartridge` (`tools/field_picture_cmp.py`): playthrough leg 95,
f10500 of Magus's fight. His sheet pointer `$1C60` names the ROM (D2:0000, the raw sheet he has as a party member),
and the port, decompressing every enemy's sheet by its id, drew nobody (544 px). `0 px differ at port -1`; one
mutation. disasm/notes/battle_sheet_decomp.md sec. 6.

`field-picture-shadow-over-the-priority-floor-vs-cartridge`: the same fight at f15000. A ground shadow is the last OAM
entry of its combatant's entry (CF/E906 -> CF/EA8A) and carries the fight's OBJ priority; the port drew the shadows
unmarked beneath everything and its priority-tile pass painted the floor over Magus's (42 px on every picture from
f14190 on). `0 px differ at port +0`; one mutation. disasm/notes/battle_picture_lags.md sec. 4.

`field-picture-starfield-drifts-with-the-records-vs-cartridge`: playthrough leg 92 from its start, f37200 of Flea's
fight. The room's starfield drifts on BG2 under the fight (the field's C0/2C41, called by the battle's NMI after it
filled the scroll records), so the screen shows the counter of the frame before; the port placed the layer on the
live counter, a step ahead of the sprites (442 px at the best lag, 4362 at the fight's). `0 px differ at port -1`;
one mutation.

`field-picture-ladders-last-pass-is-not-uploaded-vs-cartridge`: playthrough leg 137 from its start, f9300. A seat
shows the tiles it has in VRAM, which the NMI's group upload CF/E3F8 sends, and the entrance ladder's 64th call is a
build pass with no upload after it: Magus's last ready pose (00) is not on the screen until the exit, 970 frames
later, where the port drew it at once (301 px). `0 px differ at port +0`; one mutation.
disasm/notes/battle_picture_lags.md sec. 6. (`tools/field_picture_cmp.py`: a leg played from its start, `at=0`, takes
the playthrough's own keys; it was given the pad's frame -1 as a first key and ran a frame behind.)

`field-picture-priority-tiles-shake-with-the-arena-vs-cartridge`: playthrough leg 102 from its start, f8400 of a
fight in the Tyrano Lair's hall whose arena shakes (the scroll records' Y is 0040 + 0..7, a new amount every two to
four frames). The skull door at the top of the hall is priority tiles; the port re-drew those over the sprites from the
unshaken place, so the door stood still while the floor moved (624 px on this frame). `0 px differ at port -1`; one
mutation. disasm/notes/battle_picture_lags.md sec. 7.

`field-picture-description-typed-on-the-pass-frame-vs-cartridge`: playthrough leg 59 from its start, f6000: the Tech
list open under an enemy's action, the hand just moved. An action's loops call C1/10FA -- the menu pass and THEN the
service whose end types a character -- so a description the pass posts is typed from that frame; the port made the
step before the pass on every frame and showed a character less (`Spi` for `Spin`, 43 px). `0 px differ at port -1`;
one mutation. disasm/notes/battle_message_window.md sec. 7.

`field-picture-status-icon-is-one-entry-vs-cartridge`: playthrough leg 119 from its start, f6600: two PCs under a
status whose icon is the blue ring. The icon is one 16x16 OAM entry; the port drew it with four calls of a blitter
that draws a 16x16 block a call and left 19 px of the ring's lower left beside each ringed PC (38 px). `0 px differ
at port -1`; one mutation. disasm/notes/battle_status_render.md, the 2026-11-14 addendum.

`attract-07d-effect-reaches-the-row-above-the-hud-vs-rule-cartridge`: the attract's Frog Squash under the top HUD,
port f6895 against the cartridge's f4828, the whole picture (a rectangle of the attract checks' shared run). The
battle's HDMA tables step to the next band on a band's last line, and the port asked the table's pointer whose row
it was: the last arena row above the HUD was left out of the effect's compose (134 px of row 7). `57344 / 57344
identical`; one mutation. disasm/notes/battle_picture_lags.md sec. 8.

`field-picture-an-item-is-not-the-swing-vs-cartridge`: playthrough leg 82 from its start, f23100: seat 0 uses an
item. Its script publishes the user's poses and the cartridge shows them (the arm raised, facing the screen); the
port drew seat 0's baked swing for every action of his that was not a tech (406 px). `0 px differ at port -1`; one
mutation. disasm/notes/battle_picture_lags.md sec. 9.

`field-picture-low-priority-sprite-is-the-sub-pixel-vs-cartridge` and
`field-picture-low-priority-reaches-the-mirror-a-frame-later-vs-cartridge`: playthrough leg 67 from its start, Masa &
Mune's tornado. A background program puts the enemy's cells at OBJ priority 0 (under BG1 / BG2) while the arena adds
the sub screen, OBJ included, to the BGs: the enemy is seen through the cave, added. The port drew it opaque (1948
px on f32401) and, once that was right, began the form a picture early (2044 px on f32381: the cells' priority is
in the OAM mirror a frame after its row). `0 px differ at port -1` each; a mutation each.
disasm/notes/battle_picture_lags.md sec. 10.

`field-picture-dust-begins-on-the-loaders-byte-vs-cartridge`: playthrough leg 48 from its start, f6600, on 2300
A.D.'s map. The dust's wave (C2/7759) reads its phase at $7E:01E2, a word the world never writes first: $01E3 is the
field's `$E3`, the sheet id the last allocating loader handed C0/5C90. The port's loaders did not store it and its
dust never met the cartridge's (1351 px). `0 px differ at port -1`; one mutation.

`field-picture-world-capture-seeds-the-dust-vs-cartridge`: playthrough leg 132, which begins on that map, f900. The
harness's world-capture start seeds the camera's BG3 scroll, drift and wave from the capture, and CtWorldCamSeed
keeps the 64-word table's top for the world that has one (4003 px, then 1045, then 0). `0 px differ at port -1`; two
mutations. disasm/notes/ow_bg3_animator.md, the 2026-11-14 section.

`field-picture-sub-screen-priority-tile-covers-the-fallen-vs-cartridge`,
`field-picture-a-number-over-a-covered-pc-keeps-its-pixels-vs-cartridge` and
`field-picture-held-tiles-stand-on-the-new-cells-vs-cartridge`: playthrough leg 43 from its start (f600, f660,
f1800), a fight in a room seen through BG3 (OBJ on the sub screen alone). A BG priority tile on the sub screen
hides a fallen PC (the port showed her, 391 px); a rising number's pixels over her stay in front of the tile (6 px:
the priority mask is stamped where a pixel is drawn); and after the victory ladder's last pass a PC is her old
tiles at the new record's cell offsets (279 px). `0 px differ` each; a mutation each.
disasm/notes/battle_picture_lags.md sec. 11 and 12.

`field-picture-close-status-loop-runs-with-the-wipe-vs-cartridge`: playthrough leg 95 (Magus), seeded at f600 and
played to f69600 -- about ten minutes, the fight cannot be seeded nearer. A status lands on Marle at an action's
close: the close runs its status loop (C1/411D-4131) on the wipe's frame and only then walks the victims, whose PC
entries wait three frames more, so her mark is 01 three rows before `$A013` clears. The port ran the loop with the
`STZ $A013` and the mark's colour ramp stayed three steps behind (142 px a picture). `0 px differ at port -1`; one
mutation. disasm/notes/battle_status_render.md, the last section.

`field-picture-combo-tech-shows-its-partners-hands-vs-cartridge`: playthrough leg 95 (Magus), seeded at f600,
f11648: Crono's Tech list with the cursor on a combo tech. C1/17FE -> C1/180F puts a hand on the chooser and one on
each partner present (`$9EE7`'s nibbles) in OAM entries 0-2; the port left them empty (267-274 px a picture while
the cursor stood on one). `0 px differ at port -1`; one mutation. disasm/notes/battle_multitarget_cursor.md, the
last section.

`field-picture-mosaic-block-makes-the-sprite-its-sub-pixel-vs-cartridge`: playthrough leg 65 (Denadoro, a room
under BG3's mist), seeded at f27600, before the fight the party runs from, f28105 of the run-off's mosaic. A block's
pixel is its first column's on the anchored row for every BG, so the mist's priority pixel covers its whole block
and the PC under it is its sub pixel -- half the colour once the mist has faded; the port read the sub-pixel mask at
each pixel's own place and drew her whole (400 px). `0 px differ at port -1`; one mutation.
disasm/notes/battle_flee.md sec. 12.

**The port's first key** (tools/playthrough.py `last_key`, 2026-11-14). The port's keys are the cartridge's + 1, so
the port's frame 0 takes the pad of the frame BEFORE the cut: the previous leg's last pad at a leg's start (it was
always an idle token), the leg's own previous frame at a mid-leg seed (field_picture_cmp.py, as before). A leg that
begins mid-walk goes on walking on the cartridge's frame 0; without the key the port's lead stood one frame and its
followers trailed apart for the rest of the leg (legs 87, 110 and 115 in the picture audit).

`field-picture-naming-portrait-of-the-epoch-vs-cartridge`: playthrough leg 108, f35700 of the Epoch's naming. The
portrait is read by the name id (C2/EC38: `$FFCE70,X`, `$FFCE78,X*2`) and the Epoch is id 7, its tiles sent by the
record C2:FC68; the port had the party's seven and left the frame empty (2295 px). `0 px differ at port +0`; one
mutation. The portrait is in the container (`pack_portraits`, eight entries): a container built before 2026-11-13
has seven and the check fails on it. disasm/notes/naming_screen_sfx.md, "The Epoch's portrait".

The same change moved a fight's picture to ONE diagonal, port P = the cartridge's P + 1: `battle-strip-upload-*`
grade the strip's thumbnails there (it was P + 2), `attract-087-ice-sword-afterimage-vs-oracle` and
`attract-battle-colours-entry-and-tech-vs-oracle` pair 07D at + 2067 and 0AD / 087 at + 2066.

### field-picture-run-off-mosaic-by-the-line-vs-cartridge (`tools/field_picture_cmp.py run-off-mosaic-by-the-line`)

The run-off's mosaic as HDMA feeds it (disasm/notes/battle_flee.md sec. 10-11): the forest recipe's fight
(`saves/battle_re/forest_holdleft_pre.state`, a recipe's state played under its own pad, not a leg), run away from,
on a frame the program raised the size -- the runs above line 64 keep the old size, each run anchors its own grid,
the canopies are blocks too, and the Hetakes stand where the frame service's walk stepper left them under the
"Ran away" box. `0 px differ at port -1`; 31844 px before. Five mutations (the cut, the anchor, the line above the
picture, the priority tiles, the stepper). Re-pin only with a whole-frame grade against the cartridge.

### field-picture-fight-sprites-through-the-mist-vs-cartridge (`tools/field_picture_cmp.py fight-sprites-through-the-mist`)

A fight's sprites under the room's screens (disasm/notes/field_bg3_wave_and_obj_under_bg.md sec. 8): Magus's castle,
loc 1BF, the Vamps' fight of leg 95, played by the port from the cartridge's state in the field before it (f600). The
mist is BG3's priority tiles, half-added to the sub screen, and the combatants under it are its sub pixels -- the lone
Vamp and Marle's head seen through it. `0 px differ at port +0`; plotted over the mist they were 408 px, at every
lag. Three mutations.

### field-picture-effect-lock-parks-the-colour-cycles-vs-cartridge (`tools/field_picture_cmp.py effect-lock-parks-the-colour-cycles`)

The effect lock stops the scene's colour cycles (disasm/notes/battle_effect_lock_park.md): D1/F426 zeroes every
colour-slot record whose mode has bit 7 or is 1x while `$CFFF` is set and puts the modes back after. Leg 117's second
fight, played by the port from the cartridge's state in the field before it (f5100): an action holds the lock at
f7364-f7485 and the lit floor's cycle stands still under it; 75 frames after, the picture is the cartridge's (`0 px
differ at port +0`). With the 1x records alone parked the floor stood 15 frames out of step (the line read `6 px
differ at port +4`: the lag where the two cycles happen to meet). One mutation.

`seq-entry5-vortex-picture-vs-rule-cartridge`: the vortex after Magus (sequence entry 5), its picture
(src/core/stages/seq_entry5pic.c) against the rule's cartridge through `ct.exe --racepiccmp` from the drive's state (leg 95 at
f83960, made from the route by tools/ending_stage_cmp.py `--picture 85`). The cartridge runs this stage in real time
(its main loop never waits), so each port picture is graded against the cartridge's state once its NMI has returned,
drawn the rule's way, and the warp pass by pass (the port's renderer on the cartridge's WRAM at each pass); 1158 frames,
0 px; 422 passes, 0 maps that differ; 3 RNG calls that read another open bus, named. Two mutations.

`field-picture-momentum-step-is-a-moving-lead-vs-cartridge`: playthrough leg 125 (the Blackbird, loc 171), seeded at
f183040 with the party standing, graded on f184200. On f183147 a script takes the control and the lead goes on 2 px on
his momentum: C0/881E runs with explore off and leaves `$1D33` 20, which the lead's B0 pushes and the followers' gap test
reads. The port moved him without publishing it; the followers stopped 2-3 px short and Marle was drawn where Lucca is
(419 px). `0 px differ at port -2`; one mutation. disasm/notes/party_follower_ring.md, the 2026-11-14 section.

`field-picture-full-name-keeps-the-arrows-on-its-last-letter-vs-cartridge`: playthrough leg 130 (the Black Omen, Magus's
name), played from the leg's start and graded on f10000, the name typed in full. C2/E34A puts the naming screen's arrows
at min(`$0F06`, 4): after the fifth letter the index is 5 and the arrows stay over that letter. The port drew them a
letter further right (292 px). `0 px differ at port +0`; one mutation. disasm/notes/naming_screen_sfx.md, the 2026-11-15
section.

`field-picture-exchange-opens-after-the-naming-resume-vs-cartridge`, `field-picture-exchange-cursor-hand-over-the-picked-vs-cartridge`,
`field-picture-exchange-close-fades-the-live-screen-vs-cartridge`: playthrough leg 130, the `C8 00` exchange after Magus's
naming, played from the leg's start and graded on f11407, f11650 and f11758. The first pins two things: the menu resume's
`$0119` (C0/2829) is the scene's brightness, so the exchange fades from the lit field (the port had opened it at once,
fifteen frames early), and the build's pose request is played on P itself (C2/F643's task). The second pins the hands'
order: the picked cell's second hand (`$0774`) is behind the cursor's (`$0770`). The third pins the close: C2/CC0E's fade
kills no task, so the wave and the sprites go on under it. `0 px` each; four mutations. disasm/notes/menu2_form_screen.md,
the 2026-11-15 section.

`field-picture-counter-box-before-the-teardown-vs-cartridge`, `field-picture-fallen-counterer-keeps-its-live-pose-vs-cartridge`:
playthrough leg 92, Flea?'s death counter "MP Buster" after Crono's tech, seeded at f32200 and graded on f33110 and
f33200. The first pins that the main loop's CD/0009 waits for the counters (the box from f33097) and that the tech's
effect teardown runs inside the counter's open (C1/4058 -> C1/10FA -> CD/0009, f33108-f33128); the second that the
relisted fallen enemy is drawn as the combatant, with the counter's poses, not as a corpse. `0 px` each; three
mutations. disasm/notes/battle_counter_gating.md sec. 9.

`field-picture-chest-message-indent-is-not-typed-vs-cartridge`, `field-picture-chest-box-closes-from-the-next-frame-vs-cartridge`:
playthrough leg 93, a chest's "Got 1 Dark Mail!", played from the leg's start and graded on f26084 and f26100. The
first pins that the treasure string's `06` token carries its three-space indent, drawn and never typed (30 typewriter
iterations, as the cartridge's); the second that the closing A only stores `$0129` = 0D and the ramp starts the box
machine's next frame. `0 px` each; two mutations. disasm/notes/textbox.md, the 2026-11-15 section.

`ow-epoch-time-gauge-vs-oracle` (re-pinned 2026-11-15): the gauge's pictures pair at P + 1 and are 0 px, the last line too,
since the mode-7 matrix tables are read at entry y for screen row y (world_pic.c OW_M7_HDMA_LINE, derived from the oracle's
HDMA timing; disasm/notes/ow_time_gauge.md sec. 6). One mutation (entry y + 1).

`field-picture-held-key-is-one-press-vs-cartridge`: playthrough leg 17, played from the leg's start and graded on f3000. A
walkscript `H` token raises an edge only for the keys the token before did not hold, as the cartridge's pad: the route's
`100:2,100:2` is one A held four frames. The port's second A probed an object while a box was closing and ran the queen's
scene forty frames early (20470 px). `0 px`; one mutation. 26 such pairs in 11 legs changed with it (the playthrough
check's re-pin of the same date).

`field-picture-flagged-enemy-number-takes-its-offset-vs-cartridge`: playthrough leg 94 (Ozzie's barrier), played from
f5500 and graded on f9600. C1/5B4D takes a damage number's origin at the foot plus `$9708/$9713` when the combatant's
`$A003` is set -- bit 5 of its graphics record (E4/F604 + id*10, CC/EBA0) -- so the Juggler's "147" stands 32 lines above
its foot (offset E0). The port rose it from the foot, under the battle window (117 px). `0 px`; one mutation.

`field-picture-removed-enemy-shown-again-is-drawn-vs-cartridge`: playthrough leg 94 (Ozzie's barrier), played from the
leg's start and graded on f18900. A fight's epilogue marks a defeated enemy with two bytes (`$1A81` 0, the `$1000`
pause); a script undoes them (op 0x0C, op 0x90) and the cartridge draws the object again -- the barrier's statues rise
from the pits. The port also set its `dead` (op 0x0A's kill), which kept them off the screen (1199 px). `0 px`; one
mutation.

`field-picture-bg3-disc-adds-the-sprites-under-it-vs-cartridge`: playthrough leg 137 (the summit's fight), played from the
leg's start and graded on f4640. On lines whose sub screen is the sprites alone (TS 10) the colour math adds the sprite
under a front BG3 pixel, or the fixed colour where none is: the purple disc of action 84 over the party (6353 px before).
`0 px`; one mutation.

`field-picture-corpse-level-ships-in-packets-vs-cartridge`: the same leg, graded on f9000. A corpse's dither level ships
in packets, one an NMI (CD/3ED2); the cells of the packets shipped are a level ahead (43 px before). `0 px`; one mutation.

`field-picture-enemy-afterimage-is-drawn-vs-cartridge`: playthrough leg 91 (loc 0A9's fight), played from the leg's start
and graded on f69900. The afterimage (`A4`, CF/ED18, CF/E92C) is any combatant's: the enemy's jump in action 7B leaves four
copies of its cells behind it (1005 px before). `0 px`; one mutation. Open: the record/draw coincidence frames (up to
415 px, every sixth frame), as for the PCs.

`field-picture-shadow-in-palette-5-is-drawn-vs-cartridge`: playthrough leg 95 (Magus's fight), played from the leg's
start and graded on f14400. A combatant's shadow takes the palette `$A5E3 | $9F46` names -- 5 while CD/1B8B holds `$9F46`
bit 3 (58 px before). `0 px`; one mutation.

`field-picture-redrawn-victim-is-the-scripts-target-vs-cartridge`: playthrough leg 29 (the fight from f778), played from
the leg's start and graded on f1800. When an enemy's chosen victim has fallen, C1/8DE4 draws a living PC and stores it as
the victim list's first and the animation's mask (C1/8DF7-8DFF); the ball then rolls to Marle, not to the fallen Lucca
(1378 px before). `0 px`; one mutation.

`field-picture-run-off-reloads-no-gauge-vs-cartridge`: playthrough leg 110 (Mt. Woe, a fight run away), seeded on the
field at f20400 and graded on f21000. The run-off's end reloads no ATB gauge (the flee leaves through C1/8212, not the
turn's close C1/BCE1): seat 0's stays full on the exit's pictures (224 px before). `0 px`; one mutation.

`field-picture-fight-boot-keeps-the-fields-oam-vs-cartridge`: playthrough leg 74 (a fight of four reptites on one foot
line), played from the leg's start and graded on f620, inside the fight's boot. Until the first compose is uploaded (the
band's arm frame's) the screen keeps the field's OAM, whose order is the draw list's -- cmb 6 in front of 5, 4, 3 --
not the compose's sort (162 px before, 54 pictures). `0 px`; one mutation.

### leg-window-doomed-pc-pose-vs-cartridge (`tools/leg_window_cmp.py doomed-pc-pose`)

Playthrough leg 29, a window of 1000 frames from the field at f700 through the ball's hit on Lucca (1 HP): her published
pose `$9908`, her HP `$5EB0` and the action's freeze `$A013`, step for step. The close's C1/41BE flags the seat the shown
damage fells and C1/416A publishes the fallen pose two rows before the HP is written (`$9908` 40 on f1656, the HP on
f1658). The fourth cell is `$A118`, which the close sets to 2 and the NMI (CF/E510) counts
down to the seats' tile upload. `13 steps compared, 0 differing`; two mutations (the pose with the HP write; no
countdown).

`field-picture-marle-keeps-her-published-pose-in-the-close-vs-cartridge` and
`field-picture-script-hop-reaches-the-mirror-a-frame-later-vs-cartridge`: playthrough leg 29's fight, played from the
leg's start, each graded at the fight's own lag (`lag=-1` in tools/field_picture_cmp.py: a still scene fits another port
frame too). f2117: in the close of Marle's Revive she stands at her own seat with the pose her script published -- not
the baked crossbow trajectory's pose at seat 1's anchor (837 px before). f3734: the enemy's hop in place, stepped by a
script's op C4 / C5 in the main loop, is on the picture a frame after a service's hop would be (676 px before). `0 px`
each; one mutation each.

`playthrough-leg-47b-race-won-vs-cartridge`, `leg-window-race-win-run-out-vs-cartridge` and the three
`field-picture-race-win-*-vs-cartridge`: Johnny's race WON (GitHub issue 10: the port's stage had none of the win's
tasks and never ended). The route's leg 47 loses the race, so the win is a BRANCH leg (`[branch of 46_johnny]` in
tools/playthrough/route.txt: it starts from that leg's end state and nothing chains from it; `cmp all` grades it and
`playthrough-legs-vs-rule-cartridge` pins its line). The leg: the locations 0DF 10F 0E1, the control byte and the end
picture. The window: twelve cells of the race from the bike to the frame before the END, 3527 steps, 0 differing --
the result, the fanfare's twenty frames of `$0388`, the lane, the lead's countdown, the positions, the script and the
camera. The pictures, each at the race's lag (`lag=-1`): f2985 the bikes standing under the fanfare's post, f2997 the
run-out on the cartridge's frame (the post priced against the race's own HDMA), f3700 the camera's sweep. Seven
mutations between them. disasm/notes/sequence_table.md sec. 12, "The WIN".

`race-overlay-tasks-all-native` (tools/race_task_census.py): the census that closes the class. The native stage skips a
task or a hook it has no `case` for, silently; this lists every one the race's overlay code and scripts CAN install
(the list routines' callers in $7E:3B48-$53BA, the scripts' `taskadd` / `hookadd`), played or not, and requires a case
for each: 20 tasks, 8 hooks, 0 without. One mutation (the run-out's case removed).

`field-picture-fire-adds-where-no-window-is-on-vs-cartridge`: playthrough leg 95, Magus's fire on f17380 (played from
the leg's f600). The effect's lines run TMW 17 against TSW 00 with no window enabled on any layer, so neither mask
hides anything and the sub screen is the main screen less BG3: the bursts are added over the hall and the party
(6069 px before). `0 px`; one mutation (the raw masks compared). disasm/notes/battle_effect_orbit.md sec. 10.

`field-picture-multi-pass-sprite-shows-its-templates-frame-vs-cartridge`: playthrough leg 48, loc 0E0's Octopods on
f5091 (`lag=-2`). A class-1 sprite commits its frame in the drain's pass 1 and gets its tiles and OBJ template in
pass 2, a visit later; the picture is the template's frame, so the turn is a picture later than `$0F01,X`'s
(861 px before). `0 px`; one mutation. disasm/notes/anim_drain_cad9.md sec. 17.

`field-picture-tile-snap-reselects-the-animation-vs-cartridge` and `leg-window-tile-snap-anim-vs-cartridge`:
playthrough leg 08, Marle's walk to the stall (`96 19 07`). On the target's tile the op snaps the object to the tile's
centre with C0/305D, which publishes its own velocity, and re-selects the animation on it (C0/5614): the diagonal
10 + 10 is a run for a character below 4. The picture on f1190 (`lag=-2`, 222 px before) and four cells over 100
frames (`$1906`, `$1986`, `$1686`, `$0F07`: 12 steps, 0 differing). One mutation each.

`field-picture-sprite-keeps-its-templates-priority-vs-cartridge` and
`field-picture-walker-keeps-its-templates-priority-vs-cartridge`: a sprite's pieces keep the OBJ priority their
template took; a pair the mover changed since shows from the object's next template. Leg 32 f7504: a standing guard
stays in front of the arch the scroll brings over his head (81 px before). Leg 21 f1500: a follower's feet stay hidden
four pictures after she left the tile that hid them (10 px). `lag=-2` each; one mutation, shared.
disasm/notes/anim_drain_cad9.md sec. 18.

The prison's fight (playthrough leg 34, loc 048, two guards and two hidden ones their action 7D calls in), five checks
from one cartridge state cut 75 frames before it (`at=15400`, `lag=-1`):
`field-picture-enemy-off-the-alive-list-stays-on-the-screen-vs-cartridge` (f15945: the caster is out of `$AF02` for
its action and stays on the screen), `field-picture-script-hide-reaches-the-screen-a-picture-later-vs-cartridge`
(f15963: the script's `29` shows three pictures on), `field-picture-called-enemy-in-sight-from-op-5d-vs-cartridge`
(f15968: op 5D clears `$9FF7` bit 7), `field-picture-hidden-enemy-dissolves-in-its-own-palette-vs-cartridge` (f16790:
the staging allocates a hidden enemy's palette, C0/72B4) and `leg-window-hidden-enemy-staged-record-vs-cartridge` (the
two hidden enemies' 12-byte records `$29D7` / `$29E3`: the stored on-screen pixel, the drain's FF, the palette). One
mutation each, two on the window. disasm/notes/battle_entry.md, battle_asc_ops_orbit_shake_offsets.md sec. 9.

`field-picture-latched-object-waits-for-its-template-vs-cartridge` and
`field-picture-staged-objects-show-one-by-one-vs-cartridge`: the draw gate. An object the camera's window latches is
drawn from its first staged template (C0/B701's carry: `$1B00,X` bit 7 after the draw pass), not from the latch.
Playthrough leg 63, Zenan Bridge, the state cut on f1530: three objects latched on f1543, two staged on f1544, the third
on f1545 -- the pictures of f1545 (none of them; the port showed three, 1100 px) and f1546 (two; 383 px). `lag=-2`; one
mutation, shared. disasm/notes/anim_drain_cad9.md sec. 19.

`leg-window-drift-holds-across-a-song-load-vs-cartridge` and `field-picture-gate-ring-after-a-song-load-vs-cartridge`:
a script's song load (`EA nn`) parks one iteration of the main loop inside the runner, and the iteration goes on from
the visit -- its camera leg, which ran before, does not run again on the return frame. Playthrough leg 11, the
Telepod's room: BG3's drift remainders hold for the 41 frames of `EA 1F` (the window, f1560 + 70) and the Gate's ring
-- BG3 between the iris and the swirl -- is the cartridge's 1700 frames later (f3274, 18 px before). One mutation,
shared. disasm/notes/song_load_freeze.md sec. 9.

`leg-window-overworld-walk-starts-on-the-events-last-frame-vs-cartridge` and
`field-picture-overworld-followers-after-an-event-vs-cartridge`: on the overworld the frame an event hands the walk back
(`$0280` 0, `$0281` still 1) is the lead's init AND its first input frame (C2/34F8 falls into C2/3567), and the
followers' init takes their spot from the lead after that step. Playthrough leg 68: the lead's and the followers' Y
over the first 60 frames (49 steps) and the picture on f300 (`lag=-1`, 78 px before). One mutation, shared.
disasm/notes/ow_party_followers.md sec. 7.

`song-park-holds-the-loops-head-vs-cartridge` (tools/song_park_cmp.py): the main loop's head across a script's song
load, from a poked cartridge state -- playthrough leg 11's f1560 with a brightness fade armed (`$0118` bit 1, target
05) and X pressed inside the park. The fade's `$0119` holds 0A for the 42 frames to the return and steps again on the
frame after; the press is not accumulated in `$0151`. Seven cells, 60 frames, 0 differing. One mutation.
disasm/notes/song_load_freeze.md sec. 9.

`leg-window-overworld-exit-stops-the-followers-vs-cartridge` and
`field-picture-overworld-followers-stand-on-the-exit-frame-vs-cartridge`: A on an overworld entrance stores `$027C` = 3
in the lead's own slot (C2/35EA), so the followers stand from that frame. Playthrough leg 76: `$027C`, the followers'
Y and +28 over f560 + 45 (27 steps) and the picture on f600, inside the fade (`lag=-1`, 192 px before). One mutation,
shared. disasm/notes/ow_party_followers.md sec. 8.

`field-picture-fight-boot-keeps-the-fields-priority-vs-cartridge`: through a fight's boot the OAM is the field's, with
the field's OBJ priority per cell; the fight's own (`$99B5 + cmb`) arrives with the first compose. Playthrough leg 61,
f2400 (`lag=-1`): an enemy's wing behind the foliage (62 px in front before). disasm/notes/battle_sprite_zorder.md.

`field-picture-seeded-object-keeps-its-sprite-vs-cartridge`: the test surface. A scene seeded from a cartridge state
takes each object's sprite from the state (`$1100,X` / `$1101,X`, the loaders' own record), not from the seed's own run
of the scripts on a fresh cartridge. Playthrough leg 56, f300 (`lag=-2`): loc 1D1's master is the level's (505-623 px
before). One mutation each.

`field-picture-fight-boot-installs-its-own-hdma-preset-vs-cartridge`: the fight's init stores the HDMA preset base
`$CA25` = 08 (D1/F290) and leaves the request counter `$CA24`; a fight entered with a leftover request (the field's
tilemap builders use those bytes) installs preset 09 on its first V-IRQ, not base-of-the-leftover. Playthrough leg 51,
f600 (`lag=-1`): the room's top 88 lines (5774 px torn before). One mutation.

`leg-window-fight-boot-palette-copies-land-on-their-frames-vs-cartridge`,
`field-picture-fight-staging-puts-the-base-palette-back-vs-cartridge` and
`field-picture-fight-boot-palettes-wait-for-the-upload-vs-cartridge`: entering a fight the base palette page is copied
onto the live one twice -- the field's staging (C0/0409) the frame before the module's init, the boot's stager
(CC/E6EC, with the boot's own colours) only after the song's upload -- and the room's colour records step in between.
Playthrough leg 51: `$229E`, `$2010`, `$235A`, `$237A` over f570 + 60 (15 steps) and the pictures f586 and f625
(`lag=-1`; 304 and 300 px before). Two mutations (no staging copy; the boot's palettes at the entry).
disasm/notes/battle_boot.md, "The palette pages at the entry".

`field-picture-door-opens-on-the-irqs-frame-vs-cartridge` and
`field-picture-chest-lid-opens-on-the-irqs-frame-vs-cartridge`: a door's block and a chest's lid are written by the
field's IRQ (C0/ED24, C0/EFD1) on a frame whose `$0153` bit 0 is clear -- the handler's or the next. Playthrough leg
26, f7248 (the door still shut; 568 px before) and leg 93, f26048 (the lid; 146 px before). One mutation, shared (the
jobs on either parity). disasm/notes/field_doors_occluders_decisionbox.md sec. 4.

`field-picture-lead-keeps-his-templates-priority-vs-cartridge`: the lead's pieces keep the OBJ priority his template
took, as every other object's do. Playthrough leg 26, f7272: walking into a door, in front of its frame's priority
tiles (23 px before).

`field-picture-object-with-a-zeroed-palette-row-is-black-vs-cartridge`: a palette row of zeros is drawn as it is.
Playthrough leg 127, f413: the Golem Boss before its fade-in's first step (1676 px in full colour before). One
mutation each.

`field-picture-park-shows-the-published-scroll-vs-cartridge`: the screen's BG2 / BG3 scroll is what FD/C2C1 last built
into the HDMA tables (`$7F:1510..$151F`), not the live counters `$1D8B..`: through a song upload's park -- the head
has stepped a layer, the build has not come -- the layers stand a step back. Playthrough leg 127, f730 (`lag=-2`): the
wing's clouds (4013 px a line on before). One mutation. disasm/notes/song_load_freeze.md sec. 10.

`field-picture-target-hand-under-the-mist-vs-cartridge`: the battle target hand (attr 32, OBJ priority 3) takes part in
the screens' colour math like every battle sprite: under Denadoro's BG3 mist (half-add) it is BG3 plus the hand, halved.
Playthrough leg 65, f37630 from the state cut on f36900 (`lag=-1`; 131 px opaque before). One mutation.

`field-picture-facing-latch-on-a-point-mode-vs-cartridge`: in the Flea fight (leg 92, f49200 from the field state cut on
f32400) Frog faces left as on the cartridge: anim-script op 72 stores the facing latch `$A2B4` even for its point modes 19-23
(C1/7639 / C1/764A compute a point and leave it; C1/6006 stores it all the same). 602 px with the point modes inert. One
mutation. disasm/notes/battle_enemy_anim_script.md (the mode table).

`field-picture-status-icons-gate-on-the-frame-before-vs-cartridge`: the same fight, f80400: the status icons leave the
picture three rows after an action's open, as the compose (before the main loop) reads the frame before's `$A013` / `$A0FE`
(CF/EDB8-EDC0). 181 px a picture early before. One mutation. disasm/notes/battle_picture_lags.md.

`field-picture-golem-boss-exit-poses-vs-cartridge` / `field-picture-hidden-boss-keeps-its-smoke-vs-cartridge`: leg 127, the
Golem Boss leaving the wing (from the state cut on f800). The anim-script pose engine names an enemy's tables by its staged
stat block, not by `$AF0D` (a removal clears it before the exit action: the boss rises with its arms spread, 00/01/02/01 from
f17066); and op 29's hidden flag drops only the combatant's cells (CF/EAD7), so its attached effect object 0 still draws the
smoke cloud (f17165-f17171). One mutation each.

`field-picture-lead-head-shake-on-its-own-slot-vs-cartridge`: leg 134 (Death Peak's wind, Ayla leading), f13800 from the leg's
start (this room lines up at -3): the lead plays the head-shake (anim 17) as on the cartridge -- C0/9E84 runs on the port's own
player page with `$97` = its slot. One mutation. disasm/notes/field_dash_run.md.

`field-picture-return-waits-out-the-songs-poll-vs-cartridge`: leg 58 (Heckran's cave), f4500 from the leg's start: the return
from fight 1 waits two frames in C7's poll for the song C0/0330 re-posts, before its segment's wait (the torches' step, obj0's
ambush and the formation as on the cartridge). One mutation. disasm/notes/field_load_cost.md.

`field-picture-boot-shows-the-fields-last-oam-vs-cartridge`: leg 35 (the Dragon Tank), f1720 from the leg's start: a fight's
boot keeps the field's last OAM upload (the tank's head and the Grinder in their field poses) until the band's seed. One
mutation. disasm/notes/battle_picture_lags.md.

`field-picture-menu-reload-clears-the-1d-page-vs-cartridge`: leg 55 (the End of Time), f4201 from the leg's start, after
Gaspar's exchange screen: C0/01A5's reload clears the `$1D` page (C0/7F7E) and rebuilds it as the location load does,
C0/0B28 builds the tables once more, screen `$07`'s close waits C2/82B2's second C2/83CA frame, and the NMI-off stretch
is 31 frames with obj0's slot-1 run priced as the VM runs it. Four mutations, one for each. An odd frame on purpose: the
wave builder reads `$1DFB & 3E`. `field-picture-naming-reload-prices-the-slot-1-run-vs-cartridge`: leg 49 (Proto Dome),
f12900, after Robo's naming screen: the same reload through C0/0D1C, its slot 1 with op 18 -- 37 frames, Robo's later walk
on the cartridge's pixel. One mutation. disasm/notes/menu_shell_timing.md sec. 12.

Six more from the picture audit's triage (2026-11-18), each with its mutations: `field-picture-lead-steps-from-its-own-words-vs-cartridge`
(leg 131 f3900, the Epoch's pilot seat: the free-roam step starts from the lead's `$1800/$1880`, so a script's `8D` on the
load ramp stands), `field-picture-world-load-frees-the-fade-mutex-vs-cartridge` (leg 96 f300, C2/23B4-23B7: 1F3 fades in;
disasm/notes/ow_objvm.md), `field-picture-absorb-record-is-positive-vs-cartridge` (leg 100 f15900, C1/DDAD-DDB6 + DE6F:
the green 676; battle_tech_effects_census.md), `field-picture-map-image-tail-seeds-the-strip-counter-vs-cartridge` (leg
111 f12600, C0/A33B's whole image at `$7E:B500`, fight 2's `$CE14` from its tail; battle_message_window.md sec. 6) and
`field-picture-item-overlay-asks-the-weak-pose-vs-cartridge` (leg 93 f27900, C2/AFED's pose 12 for a low-HP member; pinned
at 18 px, the bow's colour math, OPEN; menu2_item_rest.md) and `field-picture-idle-counter-counts-the-fights-waits-vs-cartridge`
(leg 125 f29400: a fight's C0/18A4 wait and its ack frame's C0/00EB count `$0158`, the blink on the cartridge's frame; two
mutations; player_anim_9e84.md).

`field-picture-exit-tail-nmi-is-d1-f4c0-vs-cartridge`: leg 67 f16200, the fight after the Masamune's: the exit tail's NMI
does D1/F4C0 alone (no `$CE14` count, no strip half; CD/09CE's CGRAM page only inside C7, DB = 0), so the typed box
keeps the cartridge's parity. One mutation (the CGRAM half is not graded by this picture). disasm/notes/battle_boot.md "The exit tail's NMI".

`field-picture-record-grid-is-the-sub-screen-added-vs-cartridge`, `-record-static-scrolls-both-layers-`, `-lavos-rain-falls-at-
random-places-`, `-magic-cave-beam-is-a-window-circle-`, `-blackbird-stands-in-the-map-packet-`: five overworld pictures (legs 44
f2400 / f2700 / f3900, 86 f15104, 115 f10200) -- the sub screen as every enabled layer's operand, the record's static
(C2/7A56: BG1 / BG2 scrolled a line at a time from ROM bytes, over C2/09C5's 36 columns), Lavos's rain (C2/7A0C / 7A31),
the Magic Cave's beam (C6/E000 + C2/7911) and the world's maps from the ROM's packets at every load (C2/295E-29E8; the
Blackbird in 1F4's BG1). One mutation each, two on the static. disasm/notes/ow_objvm.md "The natives of 2026-11-18".

`field-picture-lost-fight-that-continues-runs-the-return-epilogue-vs-cartridge`: leg 105 f43200, the Blackbird's deck after
Dalton's Golem wins: `$7F01EC` = 1 with `$2A1F` bit 5 joins C0/0304, whose C0/0715 runs whole (the Golem's object
dead-marked, the party on its battle cells) before C0/0738 stages the fallen pose. One mutation.

`field-picture-tech-open-resolves-on-the-next-pass-vs-cartridge` (leg 115 f4501: C1/12BC runs no grey pass / resolver, a
combo's partner hands a pass later) and `field-picture-park-shows-each-layers-own-word-vs-cartridge` (leg 110 f26099: under
a song park BG2 / BG3 are drawn at their own shown HDMA words). One mutation each.

`field-picture-gate-warp-opens-on-the-jumps-frame-vs-cartridge`: leg 105 f3300, inside its second gate's tunnel: the warp's
program opens on the jump's own frame (C0/3FD3), so the tunnel is the cartridge's at a stage's P+1. One mutation;
tools/gate_transition_cmp.py pairs the stage at P+1 and the arrival at P+2 since.

`field-picture-slide-bearing-is-the-objects-heading-vs-cartridge`: leg 95 f64190 (Magus): ops 11 / 12 store the bearing
as the effect object's heading `$A5B5` (C1/50C2), which an FF-angle orbit reads back. One mutation.

`field-picture-unplaced-chaser-draws-its-rolls-vs-cartridge`: leg 133 f45300, Crono's kitchen: an object no script placed
(a cat not yet won, at the init's FF00) still runs its chase op B5; its stalled issues draw from `$01F8` every fourth
frame (C0/AE27), which the placed cats' bounces read. One mutation.

`field-picture-enemy-colours-13-15-are-the-live-rows-vs-cartridge`: leg 95 f17100 (Magus): the enemy palette record holds
colours 1-12; 13-15 are the live OBJ row's, which his cells 042 / 044 index. One mutation.

`field-picture-teardown-entry-types-nothing-vs-cartridge` / `-teardown-return-types-twice-`: leg 65 f43176 / f43200, a
description typed while the main loop's CD/0009 takes an effect program down: no step on the frame CD/0453 is entered,
two on the frame it returns in (CD/3E89's and CD/04DB's). One mutation each.

`leg-cells-world-entry-zeroes-class-words-only-vs-cartridge` (tools/leg_cells_cmp.py: named WRAM cells on every frame of a
stretch of a leg, both sides): leg 84 over its 1F0 visit (f1260-f2760): C2/0471 zeroes each
object block's class word alone, so two field cells inside the page (`$1608` / `$160A`) keep their 01. One mutation.

`leg-cells-chest-alias-load-is-walked-vs-cartridge`: leg 100 f3550-f3620, loc 12F's load: the chest list's alias
(C0/A75D-A767) is priced by the load's cost walk, 41 black frames as on the cartridge. One mutation.
`leg-cells-load-post-*` / `leg-cells-*load-upload-*` (four checks): a sound JSL an init script makes inside a load. Its
wall time counts from the line it begins on (leg 78), it comes before the later objects' runner heads (leg 34), and a
song it uploads runs on the loader's quiet background -- no NMI, V-IRQ or HDMA (legs 47 and 63). One mutation each.
`leg-cells-world-exit-load-starts-at-the-worlds-nmi-off-vs-cartridge`: leg 64, 1F1 -> 08A: the load's stretch begins at
C2/246D, before the world's two exit posts. One mutation.
`leg-cells-field-upload-meets-the-rooms-hdma-vs-cartridge`: leg 84, the Gate's warp song: the JSL is priced on the
room's live HDMA channels (the mean plus its program's excess), so the field stands the cartridge's 19 frames. One mutation.

`leg-sound-*` (tools/leg_sound_cmp.py: a leg's sound commands -- the command byte and its first parameter, in order --
the port's CT_SNDPOSTS against the cartridge's stores at C7/0635 / C7/0A6E).
`leg-sound-equip-list-blips-when-drawn-vs-cartridge`: leg 39's three equips: the candidate list blips when its climb
ends (C2/A45A) and the commit's blip stays staged behind the $B5 (C2/9CE4). One mutation.
`leg-sound-action-script-sounds-after-the-menu-pass-vs-cartridge`: leg 42, f2249: a menu blip and a script sound of one
frame in the main thread's order (C1/10FA's pass, then the script). One mutation.
`leg-sound-naming-screen-turns-the-song-down-first-vs-cartridge`: leg 75: C2/CBAB's `81 08 01 01` before the task's
`14 3E`. `leg-sound-world-main-loop-stands-in-a-song-upload-vs-cartridge`: leg 72: no request and no exit while the
world's main loop is inside C2/0462's JSL. `leg-sound-no-script-runs-after-op-ff-vs-cartridge`: leg 72's Gate: no
object visited once op 0xFF < $90 has the frame. One mutation each.
`leg-sound-song-command-leaves-its-record-in-the-mailbox-vs-cartridge`: leg 29, all four bytes: `18 FF 80 07` after
`10 1B` (C7/0A39-0A51's record in `$1E02` / `$1E03`, kept by a load's queued JSLs).
`leg-sound-stage-driver-reset-keeps-the-fourth-byte-vs-cartridge`: leg 47's race: $7E:317E's `STZ $1E02` is 8-bit,
the reset's commands go out `.. .. .. FF`. One mutation each.
`leg-sound-all-party-target-has-no-cursor-vs-cartridge`: leg 122: C1/209A sets `$960C` = 80 for a whole-party target,
so C1/15F4 skips the navigation and its blip. One mutation.
`leg-sound-death-sound-after-the-menu-pass-vs-cartridge`: leg 100: CD/0043 posts the death's `18 95` after its wait
CD/3E75, which runs the frame's menu pass first. One mutation.
`leg-sound-menu-open-keeps-the-spc-with-the-cartridge-vs-cartridge`: leg 55: the menu shell's prelude stands 263,564
master cycles past the vblank and its open is two frames of SPC; the check sets the two SPC clocks side by side
(`apuc=True`). One mutation.
`leg-window-gate-warp-takes-over-on-the-fields-nmi-vs-cartridge`: leg 56 f1650+120: the play clock ticks on the Gate
warp's hand-off frame (the field's NMI) and FD/DB97's map over `$7F:0000` lands three frames after the flags' copy.
Two mutations.
`leg-window-op-ff-fade-keeps-the-table-set-vs-cartridge`: leg 54 f30800+60: op 0xFF's own fade never returns to the
main loop, so `$0153` is not flipped and the field IRQ steps the tile animation `$051D` every frame of the fade. One mutation.
`leg-window-vortex-opens-after-three-field-frames-vs-cartridge`: leg 95 f83960+40: C0/260E's three waits before entry 5's
JML tick the play clock, and `$010F` / `$0384` land on the last. One mutation.
`leg-window-left-out-seats-are-no-targets-vs-cartridge`: leg 124 f27100+800: seats a fight leaves out (`$AEFF` = FF)
keep ATB FF, resolver 06 names no target when its winner is one, and the move arm leaves `$9752` to C1/3742. Two mutations.
`leg-sound-action-end-after-the-menu-pass-vs-cartridge`: leg 116 +52800: C1/40D3's `18 FF` after the frame's menu blip,
and no blip on the field Tech's cast A (C2/B4DE). Two mutations.
`leg-window-death-routine-before-the-counters-vs-cartridge`: leg 116 f109900+5900 and f118200+4100: C1/B762 runs a fallen victim's whole
CD/0043 before the counter loop (no death counter, condition 20). Two mutations.
`leg-window-one-head-after-the-early-scan-vs-cartridge`: leg 116 f118200+4100: the action whose kill C1/B762
scans returns into C1/8120 once, after the counters it provoked (`$0027`, `$26`). One mutation.
`playthrough-leg-122-vs-rule-cartridge-on-its-clock`: route leg 122 whole on the cartridge's clock (`cmp --clock`): its
chains and end picture -- the exchange's close placing each slot (C0/1A6F-1A97), the reboot's load on the clock tape. One mutation.
`rom-free-picture-reward-names` (tools/rom_free_picture_cmp.py): leg 51's results without the dump against with it -- the
VWF's name pointers C2:5FD8 are in the pack (issue #11). One mutation.
`playthrough-leg-00-vs-rule-cartridge-on-its-clock`: the route's first leg from the port's own power-on (`--boot`), graded
from its first lit frame: the title, New Game, the naming and the opening over 1F0 on the world's own script, into 10F.
One mutation.

`field-objdata-*-vs-cartridge` (tools/field_objdata_cmp.py): the field's sprite DATA against the cartridge's, frame by
frame -- the OAM mirror `$7E:0700-$091F` and the OBJ tiles the visible entries use -- on four windows: leg 12's sparkles
(f2080-f2110), leg 26's door (from f7200), leg 127's boss fade-in (from f380) and leg 63 just after a load (f594-f605).
The gate of drawing the field's sprites from OAM + VRAM (stage 1). Mutations: the draw pass's stage-2 copy, C0/B262 on
a load, the object loader's sheet in the `$7F` heap. disasm/notes/oam.md "Stage 1 of the OAM renderer".

`attract-087-fight-return-shows-the-fights-last-pose-vs-oracle`: the attract's 087 fight returns with Lucca in the
fight's last pose, the field's sprites drawn from OAM + VRAM: three frames of her box against the
cartridge's (port = cartridge + 2066). It pins the fight's entry shipping the OBJ upload queue before C0/0918 saves the
object page (the field NMI of C0/038F's frame waits, C0/B1B2) -- without it C0/0905 restored a stale upload and the
pre-fight pose went up on the return (13 / 256 px for 11 frames). One mutation. disasm/notes/oam.md.

`attract-1f7-flash-is-pushed-by-the-next-nmi-vs-oracle`: the attract's 1999 A.D. explosion flash (loc 1F7) turns the screen
white and back on the cartridge's frames (f2920 / f2924 against port f4987 / f4991): the world compositors read CGADSUB, the
fixed colour, TM/TS and the window shadows from the NMI's latch (`owZp`), one pass behind the script that writes them. One
mutation. disasm/notes/ow_colour_math_per_world.md "The registers are the last pass's".

WRAM-seeded checks with the OAM renderer: a WRAM image carries no VRAM, so every check seeded from one whose recipe (or
capture) also has the same frame's oracle state passes it as CT_SEED_VRAM (Belthasar reads a `.vram` or a CTLS state's
VRAM, only with the switch on); the tools that seed through Python do it with `ctlib.lake.seed_vram_env`.

`leg-window-enemy-turn-behind-the-arrival-gate-vs-cartridge`: leg 51's second fight: C1/8461 runs whole on every odd pass
while a PC's turn is pending (`$B186` bit 0 kept by C1/860D), so an enemy behind C1/84B8's arrival gate takes its turn on
the first odd pass after C1/3833 sets `$9826,X` (f7074; the port: f7082). One mutation.
`leg-window-touch-latch-stands-through-the-camera-align-vs-cartridge`: leg 55, the End of Time's pillar: `$01EB` is
written only by C0/881E's head, which the camera's align loop (`$0138`) does not run; the lead's B0 calls the touch with
the standing hit on the frame the align ends (f212). One mutation.
`leg-window-enemy-slot-store-is-a-word-vs-cartridge`: the enemy loader's OBJ slot store `$0D00,X` is 16-bit (C0/47C6),
so `$0D01,X` -- the attribute half of every piece -- loses the last room's value. Playthrough leg 45, `$0D24-$0D27`
across the load into loc 0D9 (its black frames a free span). One mutation. Found by field_objdata_cmp.py.

`field-objdata-enemy-template-base-vs-cartridge` and `field-objdata-enemy-attribute-half-vs-cartridge`: the enemy
loader (op 0x83, C0/47AC-47D7) stores the slot's tile base as a word and the template base `$1700,X` = slot * 32.
Playthrough leg 57 f1500-f1560 and leg 45 f90-f160, the OAM mirror and the tiles in use on every frame.

### The end's fight on the public route: field-picture-core-* / shadow-attribute, playthrough-end-legs-fight-logic (2026-11-27)

Legs 138-160 take the route from the summit to "The End". `playthrough-legs-on-the-cartridges-clock` (`cmp all -j
--clock`, 166 of 166 legs SAME) is the whole route on the cartridge's clock, beside the plain list
(`playthrough-legs-vs-rule-cartridge`, 138 of 166 on the port's own clock: the 28 others are the SPC lattice's timing
class, disasm/notes/playthrough_leg_ledger.md). Six more checks pin what the end's legs found:

* `field-picture-fallen-pose-is-the-action-closes-vs-cartridge` (leg 154 f24300): a felled PC takes the fallen pose at the action close (C1/414E), not at the HP write.
* `field-picture-tech-caster-panel-keeps-its-drawn-hp-vs-cartridge` (leg 141 f50100): the Tech overlay's caster panel keeps the HP it was drawn with while the heal's number rises.
* `rom-free-picture-tech-screen-tm-lines` (leg 155 f28800): the Tech screen's TM record FF/BBDA comes from the pack
  without the dump (the port with and without it: 0 px).
* `field-picture-tech-screen-lines-without-obj-vs-cartridge` (leg 155 f28800): the Tech screen's lines 1-16 carry no
  OBJ (HDMA channel 2's TM record FF/BBDA): a cast pose's rows above the windows are not drawn.
* `field-picture-effect-sub-backdrop-follows-the-arena-rows-vs-cartridge` (leg 150 f7500): the effect layer's sub-screen backdrop follows the arena's rows (Spekkio's sweep, the white rim).
* `field-picture-orbit-depth-is-the-movers-on-its-own-picture-vs-cartridge` (leg 150 f27600): an orbiting effect object's depth is the mover's on its own picture (the flames round Magus).
* `field-picture-exit-tail-has-the-fields-hdma-vs-cartridge` (leg 137v f11030): while a fight's exit uploads the field's song the field's HDMA channels run over the fight's CGWSEL and WOBJSEL.
* `field-picture-number-row-loses-its-first-digit-vs-cartridge` (leg 137v f6321): on a line with 35 slivers a damage number loses its first digit, the row's lowest OAM entry (C1/5BFF-5CAB).
* `field-picture-fight-obj-line-limit-drops-the-front-slivers-vs-cartridge` (leg 153 f16200): a fight's line with more than 34 OBJ slivers loses the front entries' (two Synchrites and a smoke).
* `field-picture-iris-backdrop-is-out-of-the-colour-math-vs-cartridge` (leg 160 f10800): inside the Gate's iris the bare rim is the backdrop, outside the colour math.
* `field-picture-corpse-packets-follow-the-cells-names-vs-cartridge` (leg 143 f12600): a corpse's dissolve level
  reaches each cell with the $400 packet its own VRAM tiles are in.
* `field-picture-party-shudder-heading-is-the-whole-lists-vs-cartridge` (leg 158 f14700): op `85 hh` on the
  target-list track sets every target's heading; the hit's shudder lifts the party together.
* `field-picture-shadow-attribute-is-the-composes-vs-cartridge` (leg 157 f4241, `lag` 0): the ground shadow's attribute
  is the one the compose read, a frame behind `$9F46`.
* `field-picture-core-wave-top-rows-and-face-vs-cartridge` (leg 159 f76200): the Core's face cell (a sheet of 0x2E7
  tiles) and the tilemap's rows past the staged view under BG2's line wave.
* `field-picture-core-speed-lines-add-the-sub-screen-vs-cartridge` (f41200): TM 15 TS 13, BG3 adds a sub screen with
  one BG layer more than the main screen.
* `field-picture-overworld-mist-after-the-menu-vs-cartridge` (600 A.D.'s map, Down 30, the X menu and back): C2/2C9E's
  A925 in `$7E:A916`, the mist's wave from its first line again.
* `field-picture-core-revive-discs-and-fading-enemies-vs-cartridge` (f53600): the windows on the one arena layer the
  main screen carries, and OBJ priority 0 behind BG3's priority tiles.
* `field-picture-core-revive-enemies-behind-bg1-vs-cartridge` (f65380): OBJ priority 0 / 1 behind the arena's own
  BG1 / BG2 pixels, the low-priority tiles' too.
* `field-picture-core-collapse-disc-shows-bg2-vs-cartridge` (f103900): one of the two arena layers behind a window
  shows the other.
* `playthrough-end-legs-fight-logic-vs-rule-cartridge` (`cmp 138,150 --clock`): the maxHP clamp of every action's
  close on every combatant, and the fight loop's iteration counter `$0027` as the world map left it.

The picture cases carry `clock=True` in `tools/field_picture_cmp.py`: the port runs on the cartridge's clock, as
`playthrough.py cmp --clock` does (the leg's SPC stores off the cartridge, the loads' ends off its timeline). A fight
of 40,000 frames on the port's own clock drifts three or four frames (the SPC's lattice, the timing class) and its
layers' phases with it -- 470-593 px on these pictures, none of them behaviour. Each case plays leg 159 from its start
(a seed inside a fight does not start the port's), so the last one is a replay of 103,900 frames: timeouts 5400-7200 s.
Mutations: each rule's own line (nine in all).

### seq-sprite-limits-mod-leaves-the-stage-seed (`Belthasar --seqspritelimits`)

A `$C3` stage's random numbers (C3/02DD) read STAT77, whose flags say that the last frame had a line past the PPU's 32 sprites
or 34 slivers. The option "No sprite limits" draws the missing sprites and must not move those flags. No stage passes a limit
while it draws numbers, so the frame is made up. Pinned: the pixels the option adds, the flags and the seed with it off and
on, and the seed with no sprite (another one: the flags are read). `-> OK` never moves. Mutations: each flag made to follow
the option.

### stage-tables-read-once-a-frame / stage-tables-read-once-a-frame-every-stage (`python tools/stage_lines_check.py STAGE ...`)

The sequence stages' HDMA tables are read once a frame into per-line records (src/core/frame.h `CtFrameStageLines`) and the
picture is drawn from those (disasm/notes/seq_picture.md sec. 10). Each stage is played in the port from its recipe's
state. Pinned: the stage frames and the writes the records hold, that no frame's tables changed before its picture was
done (`0 frames whose tables changed under the picture` never moves), and how many frames are unlike the one before. The
quick check plays the race, entry 3 and the gate warp; the full one the other entries and the endings (entry 5, the vortex, by a poke of its request byte `$0139`: no recipe stands there). A change of a
stage's code or of its length moves the other counts: compare the pictures first (`--against` a build of main). That the
reading comes after the frame's code is graded by the pictures against the cartridge (a planted fault of
`attract-race-picture-native-vs-oracle`).

### seq-frames-between-entry3-with-its-art-past-the-edge / seq-frames-between-entry6-with-its-art-past-the-edge (`python tools/seq_between_art.py entry3|entry6`)

The frames between (a mod) of the two sequence stages that draw their own art past the 256 columns: the Blackbird's
(`FF 23`, with the scene adjustments) and the Epoch's (`FF 26`), the story's run into each at 16:9 through the port's own
present. Pinned: every stage frame redrawn at t = 256 is the frame shown, sides and all; how many move between; and that
the pictures of a run with the frames between drawn are those of a run without. Seeded by the recipes behind
`saves/blackbird_re/ff23_story_f18` and `saves/lavos_re/cockpit_1b0_f1700`. The `0 differ` counts never move; the others
move with a deliberate change of what counts as movement or of the art, and only then is a re-pin right. Mutations: the
record without its art, and the drawer refusing a frame with art. Not graded: the art given the frame's own lines again
after a draw between (seq_pic.c, the end of `betweenAt`) -- without it every picture of both runs is the same, so it is a guard
for a frame that sets none of the lines the art keeps.

### title-leaves-on-any-button-vs-rule-cartridge (`python tools/title_button_cmp.py`)

Power-on on both sides, one button (the twelve, two directions, none) held from f300, on the title: the locations and the frame
each begins on. Any button leaves the title; L or R goes to the demo, the others to a new game ($7E:5BA1, 5BAF). Not measured:
the title right after a game over. In the route's checks a leg whose party falls on the port alone prints the frame of the fall
in place of its end picture, which would be the title's or a new game's. The fall has to be proved by the port's own game over
(playthrough-leg-whose-party-falls-names-the-fall, leg 137h) or, after the last battle, by the Day of Lavos and its reset (legs 158 and
159; disasm/notes/sequence_table.md sec. 16); any other reboot prints WRONG REBOOT.

### button-map-on-the-field / -on-the-overworld / -in-a-fight-vs-rule-cartridge (`python tools/button_map_cmp.py field|world|fight`)

Config's Control Pad (Custom) outside the menus, port against the rule's cartridge under two maps: A and B changed over, and
none of the eight uses on its factory button. Each drive presses a use on its mapped button and, beside it, the factory's
button, so a reader that takes the raw word where the ROM takes the decoded one (or the other way round) acts at the wrong press.
The field and the overworld boot public battery saves (ctjackie ch20, ch09, ch24) with the map in their record, so the game's own
load brings it to `$2993`; the field also makes one on the Config screen (party3_field) and reads Marle's boxes
(s439_marle_choice); the fight is GATO's (gato_wait). Field and overworld: 0 frames differ in the watched bytes. Fight: the same
changes in the same order, within a menu pass, which is the port's offset under the factory's map too. A re-pin is right only
when a drive changes. The table of readers: disasm/notes/pad_readers.md.

**The worlds' scripts and the Black Omen after Queen Zeal** (2026-12-23). `world-scripts-reach-nothing-the-port-lacks` (quick) walks the eight
worlds' event scripts by control flow and fails on an op with no `case` or a missing op 34 / 4E routine.
`world-0-defeat-map-vs-cartridge` (full) grades world 1F0 after a defeat by Lavos, all 842 pictures with no dump, and the same visit
with the widescreen and the frames between on (disasm/notes/lavos_defeat_map.md). `black-omen-after-zeal-vs-cartridge` (full) follows 06B - 1F6 - 1D3 - 15B against the
rule's cartridge, the steps by frame and all 2341 pictures of 1F6, the port with no dump; seeded from the recipe
lg_end_core_defeated with the won fight's writes given to both sides.
disasm/notes/black_omen_after_zeal.md.

### ow-entrance-heckran-whirlpool-vs-rule-cartridge (`python tools/ow_whirlpool_cmp.py`)

Confirm on the overworld's one entrance whose destination is 1FF (C2/2417: a script of the world's, not an exit), port against
the rule's cartridge from the press to a step taken in the cave: the watched bytes on every frame, a picture every ninth. The
state is a public battery save (Jackie's ch04) edited by the tool -- the saved place and the story bit `$7F:01F0`. Three drives:
the bit set, the bit set with Confirm on B, the bit clear (nothing happens). A re-pin is right only when a drive changes.
disasm/notes/ow_event_cells.md sec. 6.

### start-pause-under-the-widescreen-and-the-frames-between (`python tools/pause_mods_check.py walk forest action`)

The pause with the 16:9 widescreen and the frames between on, the port alone: from its second frame on one picture at t = 0, 128 and
256 of every slot, and the sides at the view's half brightness. disasm/notes/start_pause.md, "Under the mods".

### start-pause-on-the-field / -in-a-fight-vs-rule-cartridge (`python tools/start_pause_cmp.py field|fight`)

Start's pause, port against the rule's cartridge: the watched bytes on every frame and the pictures on the frames sampled, from
before the pause to after it. Field: standing and walking (with the music's level), a box writing its text, a scene that holds
the control (no pause), an exit's fade and its black frame. Fight: the command row with a cursor press inside and Party held
across the end, a blow with its damage number moving, Start held down, Start pressed over and over from the boot, a demo's flag, and (`wake`) a
different key on every frame across the two ends of the stretch where the fight's NMI reads no pad.
The states are recipes' (party3_field, s439_marle_choice, scene7_talk_obj13, scene468_stairs_to_120, gato_wait). The victory: Start in the cheer, on the
first box and after it (GATO's last hit point poked on both sides). A re-pin is right only when a drive changes. disasm/notes/start_pause.md.
