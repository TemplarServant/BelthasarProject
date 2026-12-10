# Comment claims to check against the ROM

The comment pass of 2026-12-10 (the long blocks of `src/battle*.c` and the host files moved to these notes) only
shortened comments; it verified nothing. Its readers flagged the claims below as inconsistent with another comment or
with the code under them. None was checked against the ROM or the oracle; each is a pointer for `re-derive`, not a
finding. Line numbers are battle.c's before the pass; the originals are in `source_comments_archive.md`.

## battle.c

* **`battleH12TailRest`** -- the comment ended "Returns 1 when the sweep stopped on a lifeline revive", but the function
  is `static void`. The sentence probably belongs to `battleH12Tail`.
* **The death-sound branches (C1/…, `$99D2`)** -- the table labels `$99D2 in {0,2}` as "the plain path", but that branch
  goes to D0083 (the `$A01D` test, #38 via CD/0E05), not to D0093's plain #95.
* **`battleFbe5Begin` (CF/FBE5)** -- most of the block above it describes the CD/01B3 results machine; it reads like two
  blocks merged.
* **The strip's enemy-name list header** -- `CC/ECB2-CED86`: the end address has five hex digits (CC/ED86?).
* **The linear slide** -- one comment says the slide runs "through an 8.8 accumulator seeded 0x80"; the comment at C1/63C9
  ("the accumulators start at zero") and `sequence_table.md` say seeded 0.
* **`$95DB`** -- one comment calls it "the action gate" and says `$95D5` reads 0xFF through the span; another says `$95DB`
  is the command sub-mode, the gate is `$A013`, and the window does not park `$95D5`.
* **The `$A017` store** -- cited as `CF/F18A-F198`; the routine is CC/F156-F1C9 (CC/F186 elsewhere), so probably bank CC.
* **The loader range `C1/4562-1459B`** -- a file-offset slip; the pass wrote `C1/4562-459B` in the code.
* **The action pre-roll** -- "Not ported: U per sheet; CT_PC_ACT_PREROLL stays 21 ... 3 frames early" stood next to a
  comment that counts U. The sentence was dropped from the code as stale (it is in `battle_enemy_anim_script.md`).
* **The mover modes** -- "The other seven modes are not driven from this table by the port" may be stale: modes 4 and 7
  are driven just below.
* **`battleTargetCancel`** -- the block above it opened by describing the select's tick ("Leaves the chosen seat in
  h->itemTgtSel. Returns 0 when it cancelled") over a `void` function; the paragraph looks left over from another
  function.
* **The CD/0E05 comment** ("Returns 1 while CD/0E05 runs") sits above the `battleRoleVictims` prototype and
  `battleRolesAtOpen`, not above a function that returns that value; the effects cut may have displaced it.
* **C1/D74F** -- `CC/253B[CC/1BF0 + k][id * 11] & 7F])` has an unbalanced bracket.
* **The OAM compose** -- one comment says it "runs in the V-IRQ chain ... at vPos 13"; another measures CF/E83A at line
  225 inside CD/0997's `JSL C1/000C`. The vPos-13 sentence left the code (it is in `battle_picture_lags.md`).
* **The max-HP restore** -- "Not modelled: the max-HP restore" in one place, `battleMaxHpRestore` cited as implemented
  in another.

## battle_move.c

* **The approach handler (mode 1, C1/379A)** -- one comment says it "tests arrival (box overlap)"; the class 1 block says
  "no box-overlap arrival: the distance law decides".

## battle_draw.c

* **The combatant pass's hide flag** -- the `CF/FE28` citation was dropped from the short comment because the later
  "hidden combatant" block says that citation was wrong; the original wording is in `battle_sprite_zorder.md`.

## field.c

Comments the earlier file cuts left over code they do not describe (to move or delete after a look):

* the C2/2C93 costs block sits over an empty `#ifndef CT_OW_2C93_REST / #endif`;
* the world map's picture block sits over an empty `#ifndef OW_MAP_FIXLINE / #endif`;
* a block opening with the ATB selector's drawing sits over the menu SFX tallies;
* the C0/1B53 location-song block ("Returns the song id") sits over `g_fieldAudio` / `menuPreludeSpc`;
* the VM's JSL sink lines are fused with the CT_FIELDLOCK header;
* the CT_AUDIO_SEEDSTATE block ("returns it") is fused with CT_SEED_VRAM over `fieldSeedVramFromEnv`;
* the `JSL $C7:0004` sound routines / C0/A415 paragraph sits above `static int g_fieldVramFillPending`;
* the CT_EQUIPDEMO paragraph sits directly above the `if (getenv("CT_TECHDEMO"))` code;
* the CT_BAGDUMP description sits above the CT_OBJDUMP code;
* a block whose second half (C2/8133, the config unpack, the nav table at `$7E:9380`) sits above the `menuStash` memcpy.

Claims:

* The origin code is cited as `C0/03A4-0407` in a header whose body starts it at `C0/039B`.
* The `$0117` handler's half is `C0/16F0-176F` in the header and `16E5 STZ $61, 16F0-1701` in its last sentence.
* The menu's entry and resume fades: two blocks (menuPhase, the shop) say the field picture is frozen; later blocks say
  those frames are drawn from the live field (`fieldResume` / `fieldEntry`).
* The shop fade's colour-record call is FD/E39C in one block and `JSL FD/FFF7` in two others (vector and target?).
* A block describes C0/1927's slot first and C0/1916's second while the code runs the 1916 Y-flip first.

Code, not comments: `g_fieldVram[0x8000]` is declared three times and `g_mot` twice at file scope (tentative
definitions of one variable); the still-long widescreen / frames-between / map-edit blocks belong in `docs/WIDESCREEN.md`.
