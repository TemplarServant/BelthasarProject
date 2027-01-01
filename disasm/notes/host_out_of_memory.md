# The host out of memory: a room's load refused (2026-12-24)

Host only: no ROM routine is involved, and the game's behaviour is the same with the change as before it.

## What was seen

On 2026-12-24, at 06:20-06:37, a 48,592-frame run of Belthasar (Zeal's palace to the throne room) ended early with no output about it, no
crash report and nothing in Windows' event log. Its last frame was the one before a room change (1A6, frame 12638). Its exit
code was not kept. Windows warned that memory was low at 06:51. The same input then ran to its end nine times.

**A lack of memory is the probable cause of that run's end. It is not proven.**

## What was reproduced

The port's own process was limited to its size at that moment plus a little (a Windows job object) and played the same input:

- twice it closed with exit code 0 and no word, on the first frame of a new room (1D3 at 46616, 06B at 45446);
- once it crashed on entering a fight (1A6, frame 24852, src/app/field.c:3258): it read the room's composed map through a pointer to
  memory already released.

Both come from src/render/map_layers.c `canvasSize`. The buffer of a room's composed map (15 bytes a pixel, up to 16 MB) was released
and asked for again at every room of another size. Refused, `fieldLoad` failed, and src/app/field_flow.c only stopped the main loop.
(That this is the block refused in the crash is read from the code; the run did not name it.)

## What it does now

- The composed map's buffer is asked for once, at the first room, for the largest map a header can name (64 x 64 tiles, its
  size bits): 16 MB for the whole run. A larger one, which no header can name, would grow it.
- What a room, a fight or a decompression cannot do without comes from `CtNeed` / `CtNeedZero` (src/assets/ct_need.h), which never
  return NULL. Refused, they call `fieldStop` (src/app/field.c), once: `ct_crash.txt`, a message box in a game with a window, exit
  code 5. It releases a 1 MB reserve first, so the message has what it needs.
- A room that cannot be loaded for another reason takes the same way out.
- The rule for a new block: without it, does the game still show the right room, or nearly? `CtSpare`, which may return NULL;
  otherwise `CtNeed`. `CtSpare` serves the layers apart and the Steam margins (mods), a still backdrop (a mod), the tilemap's own
  cells (`rovMask`), the chips a tile copy holds (`held`) and the look-ahead of the per-line tables (ct_vm.c `gAheadKeepMv`:
  refused, it returns before `gAheadOf` is set, so the picture reads the live tables; what it had copied is its own, and is
  copied again on the next frame). The other pictures of the options still ask `malloc` and go without.
- A layer of a room (`sceneGrid`) stays with `CtNeed`: a room missing a whole layer misleads the player.
- The save file: nothing on the way from the save's answer to the closed file asks `CtNeed` for a block, so a refusal leaves the
  file as it was or whole.
- Only the main thread calls `CtNeed`: the parallel loops draw pictures and the sound's thread runs its driver; neither loads a
  room or decompresses.

## Not seen

The message box itself: the check reads the output and the report. Android and Switch were not run. On Android SDL shows its own
dialog; on Switch there is no `ct_crash.txt` (src/platform/crash_report_nx.c), and whether SDL shows a message there is not known.

## Memory over a long run

Private bytes, before the change: the demo over and over, 300,000 frames and 768 room changes, starts at 107 MB (102 without the
ROM), steps up to about 135 MB in its first quarter and returns to one floor, 134,984 KB (131,368), to the end. With the
change, 200 visits to the menu from the overworld (109,310 frames) hold 120,648 KB from the first to the last. It does not leak.

## Refused and gone on

`layers`, `ring`, `held` and `ahead` over the whole demo in 16:9 (the check). `margins` by hand, 4,000 frames of it: the file it
needs comes from the player's own Steam copy. `still` was not refused in play: only `CtComposeScene` uses it, and Belthasar's map
no longer goes through there (src/render/map_layers.c), except to be compared with it.

## Check

`no-memory-tells-the-player` (tools/no_memory_check.py): `CT_ALLOCFAIL=n` refuses the nth block, `CT_LOADFAIL=<loc>` a room.
