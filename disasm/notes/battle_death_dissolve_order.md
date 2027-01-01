# SIMULTANEOUS DEATHS DISSOLVE **ONE AT A TIME** — the serial death-routine queue

User report (translated from Portuguese): *"the two enemies, when dying, did the dissolve at the same time; in the original game it is one at a time."*
When Cyclone's AoE kills two enemies on the SAME frame our engine started both dither-dissolves together;
the ROM runs one death routine, then the other. Derived from the **oracle** only, with a discriminating
experiment that separates the two candidate ordering rules.

**Base state.** `saves/battle_re/forest_holdleft_pre.state` + `$2837 |= 0x80` (the canonical Cyclone-learned
injection), the 3× Hetake forest formation. Cyclone hits the cursor primary + every alive enemy inside
radius² 9 (`battle_multitarget.md`), so slots 0+1 die together and slot 2 survives.

---

## 1 — THE MEASUREMENT

The signal is **`$96F5,X`** — the per-combatant presence byte the bank-CF death handler clears when a
corpse's routine *finishes* (writer **CF:FE7E**, the `STZ $96F5,X` at `CF/FE7B`; located while deriving
`battle_end_ui_teardown.md`, where it is also what gates the victory scan). `--monitor "96F5:11,AF02:4"
--diff` over the whole cast:

| run | driver | delist (`$AF02`) | 1st corpse done | 2nd corpse done |
|---|---|---|---|---|
| **A** primary = slot0 | `40:60,0:275,20:2,0:12,100:2,0:12,100:2,0:12,100:2,0:900` | f707 | **cmb4** f750 (+43) | **cmb3** f793 (+43) |
| **B** primary = slot1 | …`,10:1,0:12,100:2,0:900` (one Up on the target cursor) | f723 | **cmb4** f766 (+43) | **cmb3** f809 (+43) |

Both enemies are delisted from `$AF02` on ONE frame (the span-end apply loop, `battle_multitarget.md` §3.3)
— but their death routines complete **43 frames apart**, and the second starts when the first ends.

### 1.1 The discriminating experiment (this is the load-bearing part)

Run A's hit set is `$99C0 = 03 04 FF` (primary cmb3 first); run B's is `$99C0 = 04 03 FF` — the **reverse**.
If the order followed the hit set, run B would dissolve cmb3 first. It does not: **cmb4 finishes first in
BOTH runs**. So the rule is **descending combatant index**, not hit-set order. (One run alone cannot tell
the two apart — with primary = slot0 they happen to predict the same thing.)

### 1.2 The waiting corpse stays intact

Peeking the OAM through run A's window and counting each enemy's sprites/palettes:

| rel | slot0 @(120,63) | slot1 @(88,95) |
|---|---|---|
| 312, 318 | 6 spr **pal1**,5 | 5 spr **pal1**,6 |
| 324 … 364 | 6 spr **pal1**,5 (untouched) | 5 spr **pal4**,6 (recoloured, dithering) |
| 372 … 402 | 6 spr **pal4**,5 (now dithering) | gone |
| 408+ | gone | gone |

So the queued corpse keeps rendering **exactly as it did alive** (pal1, undissolved) until its turn — the
death recolour pal1→pal4 (`battle_dissolve.md`) happens at the *start of its own* routine, not at the kill.

---

## 2 — WHAT OUR ENGINE DID INSTEAD

`battleAdvanceDissolves` (`src/core/battle/battle.c`) advanced **every** `dissolveActive[slot]` in the same loop, and
`battleApplyDamage` arms one per victim on the span-end frame — so an AoE kill started N dithers together
and they finished together. Nothing anywhere serialized them.

---

## 3 — IMPLEMENTATION (shipped)

* `src/core/battle/battle.h` — `int dissolveRunning;` = the ONE slot whose dither is advancing (−1 = none).
* `src/core/battle/battle.c` `battleAdvanceDissolves` — if nothing is running, promote the **highest-index** active slot;
  advance only that slot; when it clears, release the token so the next corpse starts on the very next frame.
  The queued-corpse-renders-intact behaviour (§1.2) falls out for free: a queued slot's `dissolveStep` stays
  frozen at its `-CT_DISSOLVE_HOLD` arm value, and `battleDissolveRender` draws that as the live palette with
  no dither cleared.

**Validated** — opaque-pixel counts per enemy box across the forest AoE kill: slot0 holds a constant **621 px**
(fully drawn) through f770/f790/f800/f815 while slot1 falls 342 → 443 → 248 → **0**; only then does slot0
start, falling 463 → 170 → **0** by f860. One at a time, higher combatant index first. Pinned as
`field-battle-dissolve-serial` (shot f790: slot1 mid-dither, slot0 intact). Suite FULL 134/0/3 with **no**
re-pins — nothing else in the suite kills two enemies at once.

---

## 4 — OPEN

| # | item | what would close it |
|---|---|---|
| D1 | **The ROM side of the queue.** The serialization + order are measured; the actual death-routine dispatcher (which per-combatant slot it walks, and where the "one at a time" token lives) was not disassembled — the bank-CF handler around `CF/FE7B` is the entry point. | disassemble the CF death handler's caller and find the per-frame slot selector |
| D2 | **Three or more simultaneous deaths.** Both runs had exactly two victims. Descending index predicts 5→4→3, but that is an extrapolation from a 2-sample rule. | a 3-victim AoE kill (needs a formation where the radius covers three, or a stronger AoE tech) |
| D3 | **CLOSED 2026-10-15 (the last addendum).** ~~The 43 vs 41-frame length.~~ Each ROM death routine spans 43 render frames; our fixture is HOLD 9 + STEPS 32 = 41. The residual rides `battle_dissolve.md`'s bake, not this queue. | re-measure the dither step count against a per-frame OAM/fb capture |
| D4 | **Mixed death kinds.** GATO's anim-set-2 death *stands* instead of dissolving (`battle_death_dissolve_gate.md`); whether a standing death also occupies the queue slot (and so delays a dissolving one) is unexercised — no capture kills a stander and a dissolver together. | an AoE kill mixing anim-set 0 and anim-set 2 enemies |

---

# ADDENDUM — THE DEATH ROUTINE ALSO **FREEZES THE BATTLE TICK**

Follow-up user report (translated from Portuguese): *"the time, atb bars etc should not keep going while the two enemies have not
finished the dissolve animation."* Correct, and it is the same `$96F5` clock.

## A.1 Measurement (`--monitor "AFAB:3,A013:1,96F5:11,993A:1"`, same forest state)

**Two victims (Cyclone):**
```
f706  $A013 1->0   (span end)          $993A=01
f707  $AF02 = FFFF5EFF (both delisted) ATB reloads -> 48 0A FF
f708..f793   ATB *** 48 0A FF, UNCHANGED for 86 frames ***   $993A flat 00
f750  $96F5[4] -> 0   (cmb4's routine done)
f793  $96F5[3] -> 0   (cmb3's routine done)
f794  $993A=01 -> the tick resumes; f798 ATB 46 08, f804 43 05, f810 40 02 ...
```
**One victim** (primary = slot2, a single-target set — the same law, so it is not AoE-specific):
```
f720  $AF02 = 5E5EFFFF, ATB reloads -> 48 06 FF
f721..f763  ATB *** 48 06 FF, UNCHANGED for 43 frames ***
f763  $96F5[5] -> 0
f768+ ATB 46 04, 44 02, 42 00 ...
```
So the whole battle TICK — ATB, scheduler, dispatch, end-check — is held from the delist until the LAST
death routine completes. Note `$A013` is already **0** here: this is a *different* owner from the action
freeze, and it is the render side simply not producing `$993A`.

## A.2 What this explains, retroactively

`battle_end_ui_teardown.md` measured a delist→victory-scan gap that was **enemy-dependent**: 45/46 frames
for the dissolving ids but only **2** for GATO. That is not a property of the teardown at all — it is this
freeze. GATO's anim-set-2 death *stands* instead of dissolving, runs (almost) no routine, and so freezes
nothing. Modelling the wait here makes the teardown's own rule trivial again: the victory scan runs
immediately once it can see the win, exactly as `C1/8186 → C1/356D` does.

## A.3 Implementation (shipped)

`CtBattleTick`: `battleAdvanceDissolves` moved to the head of the simulation ticks (it owns the freeze), and
while `dissolveRunning >= 0`
* the enemy walk / think-dispatch / reactive-counter drains are skipped, and
* the function returns before the logic-tick accumulator — so no ATB decrement, no dispatch, no end-check.

The action-window FX and the dissolve itself keep advancing (they are render-frame work, like the popups).
The victory-side teardown gate collapses to `victoryHold > 0` — the freeze already guarantees the corpses
are done, so the two no longer encode the same law twice.

**Validated:** forest AoE kill — the next scheduler event moves f775 → **f855**, an 82-frame stall = the two
41-frame dissolves (oracle 86 = 2×43, the known dissolve-length residual). Single last kill — delist f1635,
hand closes the SAME frame, victory f1676 (+41), teardown f1677.

**Re-pin wave (all frame-axis, HP/attack-counts/field-fnv identical):** `field-battleloop-forest`
f1261→f1383 (+122 = 3 kills), `field-battle-forest-return` f1381→f1503 with the field fnv **unchanged**,
`field-battle-end-uiteardown`, and the two dissolve shots. ⚠ `field-battle-forest-lastkill-dissolve` had to
be RE-ANCHORED a second time (its kill moved f1017→f1100, so the old AT sat before the kill again);
`field-battle-ambush-generic-dissolve` legitimately changed content — that fight's first act-end kills BOTH
Beetles, so its shot now shows one dithering while the other waits, fully drawn.

---

## ADDENDUM (2026-08-23) — THE DEATH **SOUND** IS SERIALIZED TOO

User report (translated from Portuguese): *"when two enemies are killed with one cyclone, both do the dissolve animation,
but only one of them makes the sound"*.

The `#95` death sound is not a per-kill event fired at damage time. It is part of the DEATH
ROUTINE: `CD/0043` (vector #12, entered from `CF/FE76` with A = the dying combatant → `$CD00`) is
one corpse's whole death — the `$CCEA` wait, then `LDA #95 / JSR CD/3B71` with X = `$1D0C[$CD00]`
as the pan. Since the routines are serialized (this dossier), **so are the posts**.

The port armed the sound for every kill on the damage frame and fired all of them on the same
frame — two `#95`s into one driver tick, of which only one is audible.

### Measured

Same fixture and cast as the ordering runs above (`forest_cyclone = forest_holdleft_pre.state +
$2837 |= 0x80`), `--monitor "7E1E00:4" --writer --diff`:

```
f708   7E1E00=00955804      id 95, pan 58 = cmb4's screen X
f751   7E1E00=00957804      id 95, pan 78 = cmb3's
                            -> TWO posts, 43 frames apart
```

which lines up one-for-one with this dossier's own run A: `delist f707 → cmb4 done f750 → cmb3
done f793`. Each corpse posts one frame after its own routine starts, in the **descending
combatant index** order the dissolve already uses.

Ours, before and after:

| | first | second | gap |
|---|---|---|---|
| before | f565 cmb3 pan 78 | f565 cmb4 pan 58 | **0** (same frame, one audible) |
| after | f565 cmb4 pan 58 | f606 cmb3 pan 78 | **41** |

The fix is one gate in `battleDeathSfxTick`: a corpse whose dissolve is active but is **not the
one running** holds its countdown. A death with no dissolve at all (anim-set 2, the stand-in-place
corpses) never sets `dissolveActive`, so the gate is inert for it and its post keeps the timing it
already had.

Pinned by `field-battle-death-sfx-serial` (mutation: drop the gate → both posts collapse onto one
frame again, KILLED).

**Not closed:** our gap is 41 frames against the oracle's 43. The separation is `CT_DISSOLVE_HOLD +
CT_DISSOLVE_STEPS`, the run length pinned separately by `battle_dissolve.md` — so the two frames
belong to that constant, not to this gate.

## ADDENDUM (2026-10-13) — THE CORPSE STANDS STILL: THE SCAN STOPS ITS WALK, THE HEAD WAITS FOR THE SCAN

The user (translated from Portuguese): "after the final blow on an enemy, it moves a little before the dissolve".

**Measured**, the rule's cartridge, `forest_wait_ambush_active.state` with A held (`--monitor` of `$AF02`, `$98A7`, `$9819`,
`$A013`, `$A0FD`, `$1D0C`/`$1D23`, `$96F5`, `$0027`, `--writer`): the second Beetle (slot 2) and the Avian Chaos (slot 5)
die with a walk segment in flight (`$98A7,X = 01`). On the delist's frame (f819 / f1361) the segment flag reads 00
(writer CF:FE36), and the corpse's foot holds through the dissolve. `$A0FD` stays 01 from the action's open until
`C1:1076` zeroes it at f613 / f862 / f1404 -- the frame each corpse's `$96F5` clears (CF:FE7E), with `$0027`++ (C1:8124):
the loop's head runs when the scan returns, 43 frames after the delist.

**The ROM** (`romdis.py 0FFE20 0x65 1 0`): CF/FE20, X = 10 down to 3, for each `$AEB0,X` set:

```
FE28  LDA $9FF7,X / BNE FE7B
FE2D  INC $A0A8,X
FE30  STZ $AEB0,X
FE33  STZ $98A4,X        ; $98A7 + slot: the corpse's segment flag -- CF/F978 never steps it again
FE36  LDA $99B5,X / BEQ FE7B ... (the record's +7 bit 6, the palette copy) ... FE76 JSL CD/0024 (the routine)
FE7B  STZ $96F5,X
```

and CF/EFAF, the NMI's stepper, runs only while `$A013` and `$A0FD` are both 0.

**The port** kept the corpse's segment, so CF/F978 stepped it on: the Avian slid 7 px right, the Beetle 1 px right and
6 down, while they dissolved. Now `battleDeathScanStores` (CF/FE30-FE33) runs at each routine's start
(`battleAdvanceDissolves` picking it) or at the death for a corpse with no routine. Check
`battle-corpse-holds-its-foot-through-the-dissolve-vs-rule-cartridge` (tools/corpse_still_cmp.py): 0 of 3 corpses move;
before, 2 of 3.

**Not made, and why:**
- CF/FE2D `INC $A0A8,X`: the port's C1/2FBD store (`battleStatusScanStore`) already sets `$A0A8,X = 1` on the death's
  frame, which the cartridge does not (party3_field.state: `$A0AC` reads 00 until CF:FE30, then 01); the INC would leave 02.
- The head's wait: the cartridge's C1/1076 `STZ $A0FD` comes when the scan returns (43 frames from the delist), which stops
  EVERY walker through the routines; the port's head runs on the delist's frame (`$A0FD` 0 at once -- the living walkers
  step through the routine). Deferring it (the head pending while `dissolveRunning >= 0`) was tried: the forest fight held,
  but with the routine 3 frames short (D3: the port's `$A0FD` held 40 frames against 43) party3_field's next enemy turn
  chose another attack (`$9877` 04 against the cartridge's 05) and four pinned fights moved
  (battle-slow-doubles-reload-and-cuts-damage, field-battle-lucca-type2, field-battle-bat9-return,
  field-battle-solo-victory-no-marle). Do D3 first, then the head's wait.

## ADDENDUM (2026-10-15) -- NOBODY WALKS UNTIL THE SCAN RETURNS: the port's head still runs at the delist

The user (translated from Portuguese): "when a final blow kills more than one enemy, they keep moving a little before
the dissolve". Measured, the rule's cartridge against the port, `$A0FD` / `$98A7,X` / `$1D0C,X` / `$1D23,X` per frame:

- **The forest Cyclone** (forest_holdleft_pre.state, `PEEK_POKE=2837=80`, run A's drive): `$A0FD = 01` from the action's
  open (f380) through BOTH routines -- delist f691, `$96F5[4]` f734, `$96F5[3]` f777, `$A0FD = 00` f777 (C1/1073, the
  head after the scan). 86 frames = the 2 x 43 of the addendum above. No Hetake has a segment in flight here, so nothing
  can be seen to move on either side.
- **Loc 070, Cyclone on two Blue Imps + a Roly** (tools/cyclone_victims_cmp.py's drive): both Imps delisted f828 on both
  sides. Cartridge `$A0FD` 01 to f914 (86 frames); port 00 at f828. No segment in flight at the kill (cmb6's cleared by
  the scan, cmb5 and the Roly had none), and thumbnails every frame show the queued Imp unchanged until its dither on
  both sides (cartridge f873-883, port f869-877): nothing moves in this fixture either.
- **The forest ambush** (tools/corpse_still_cmp.py's drive), the second Beetle's death (cartridge f819 / port f825): the
  LIVING Avian Chaos (cmb8) has a segment in flight (`$98A7,X = 01`). Cartridge: (117,118) for all 43 frames, `$A0FD`
  01. Port: `$A0FD` 00 from the delist and the Avian steps on, (117,118) -> (117,125) at +7, +11, ... +31 -- 7 px during
  the dissolve.

So the movement the user sees is NOT canonical: CF/EFAF runs the stepper CF/F978 only while `$A013` and `$A0FD` are both
0, and the ROM's `$A0FD` (C1/4058's INC at the action's open) stands until the main loop's head C1/1073 runs, which is
when C1/006D's `JSL CF/FE20` returns -- after the LAST corpse's CD/0043. Nothing walks through any death routine: neither
the living enemies nor a queued corpse whose segment the scan has not yet cleared (CF/FE33 runs at its own turn in the
loop, inside the same held stretch). The port runs the head on the delist's frame (battleIterHead), so every walker
with a segment in flight steps through the dissolves -- in a multi-kill also the queued corpse, until battleAdvanceDissolves
reaches it and battleDeathScanStores clears its flag.

### D3 closed: the routine, frame by frame (CD/0043, `romdis.py 0D0043 0xD0 1 0`)

```
D0043  STA $CD00
D0046  JSR CD/3E75 / JSL CD/04AA / LDA $CCEA / BNE D0046   ; a frame at least, until $CCEA reads 0
D0093  ... LDA #95 / JSR CD/3B71                          ; the death sound (pan = $1D0C,X)
D00A0  $CD01 = 07; D00A5 the red fade record (CE:EFE1-EFE9 -> $CCD9.., $CCE5 |= 80)
D00BF  LDA #0A / JSR CD/3E3B                              ; TEN frames (CD/3E3B = n x CD/3E75)
D00C4  STZ $CCFE / STZ $CCFF
D00CA  JSR CD/010A x2 (one dither level ANDed out of the corpse's tiles in WRAM), CD/3ED2 (the upload;
       it waits on $CA26 for the previous one's NMI), JSL CD/04AA, INC $CCFE, until $CCFE = 20   ; 32 frames
D0109  RTL -> CF/FE7B STZ $96F5,X, and CF/FE20's loop goes on with the next corpse ON THE SAME FRAME
```

Measured, the rule's cartridge (forest_battle_3hetake.state, A mashed; `--monitor` of `$AF02`, `$993F`, `$CCFE`, `$96F5`,
`$1E00`, `$A0FD`, `$0027`, `$CA26`): delist + `$993F = 08` f152, the #95 post f153, `$CCFE` 00 at f163 .. 1F at f194, 20 with
`$96F5` 0, `$A0FD` 0 and `$0027`++ at f195. So from the delist D: palette copy D, post D+1, dither levels D+11 .. D+42, the
routine's return, the head and the next corpse's start D+43. The picture (PEEK_SHOTS every frame, the forest ambush's second
Beetle): the corpse's first level gone at peek D+13, the last pixel at D+44 -- the RAM + 2, the project's alignment.

The port had: palette copy D+1 (the census's family 1), post D+2, a 9-frame hold counted from D and 32 levels from D+9, the
return at D+40, the head at D.

### The fix (src/core/battle/battle.c)

- `battleDeathRoutineStart` = CF/FE20's pass for one corpse + CD/0043's entry, on the frame the scan reaches it (the delist
  for the first, the previous corpse's return for the next): the scan stores, the palette copy, the `$CCEA` wait armed, the
  dither at minus CD/00BF's operand (read from the ROM).
- `battleAdvanceDissolves`: no level while the routine waits on `$CCEA` (the post clears it); then one level a frame; past
  32 the return ($96F5), the next corpse at once, and when none is left, the pending head.
- `battleIterHead` defers itself (`headPend`) while a routine runs; `battleDeathHold` keeps the idle tick (walk dispatch,
  C1/3714, the think drains, the logic gate, frame A) off through the routines AND the head's own frame.

Graded, the rule's cartridge against the port, from each side's delist:

| fixture | event | cartridge | port before | port after |
|---|---|---|---|---|
| forest ambush, 3 deaths | palette copy / post / `$96F5` / head | +0 / +1 / +43 / +43 | +1 / +2 / +40 / +0 | +0 / +1 / +43 / +43 |
| forest ambush | `$0027` after the head | +45, +47, ... | +41, +43, ... | +45, +47, ... |
| forest ambush | port death frames against the cartridge's | | +10, +6, +2 | +10, +10, +10 |
| forest ambush, Beetle 2 | the living Avian's moves through the routine | 0 | 7 (7 px down) | 0 |
| forest ambush, picture | first level / gone (port P = peek P+2) | D+13 / D+44 | D+9 / D+40 | D+11 / D+42 |
| loc 070, two Blue Imps | `$96F5` / `$A0FD` | f871, f914 / f914 | f868, f909 / f828 | f871, f914 / f914 |

tools/corpse_still_cmp.py now grades the head's wait and the other enemies' moves (check
battle-corpse-holds-its-foot-through-the-dissolve-vs-rule-cartridge).

### Three more things the routine's frames carried (found grading the suite against the cartridge)

1. **The picture draws the uploaded level.** CD/3ED2 ships the ANDed tiles at the NMI, as CF/E3C0 ships the CGRAM page:
   the port drew the routine's live level (a frame ahead of its own colours, which it already took from the uploaded page).
   `dissolveStepShown` is copied in battleNmiHead beside `fxCgram` and battleDissolveRender draws it. Graded, the Roly
   Rider (tools/roly_dissolve_cmp.py, port +k against the cartridge's --peek +k+1, the fight's picture alignment): the
   fade's first frame and every dither sample are the cartridge's counts (427 427 449 465 452 342 195 48 16 0).
2. **The routine runs the menu pass.** Every frame of CD/0043 returns from a CD/3E75 (the `$CCEA` loop, CD/3E3B's ten,
   CD/3ED2's `INC $CA26 / JSR CD/3E75` per level), whose `JSL C1/0012` is C1/10E3 on `$993A`. Cartridge, the Day of Lavos's
   first mimic fight (saves/lavos_re/lavos_1d3_wait.state): `$993A` 00 from the last delist f1300 to the head f1343; the
   port counted 01..0A. Now the same 52 changes in the same order for the whole fight.
3. **A victory with no reward line returns on the stager's frame.** FD/AD17 with no line opens no box, so C1/83F9 runs on
   the frame C1/356D returns: V+3 when C1/35A9 skips the celebration (`$2989` bit 0). `--hookpc` on the same fight:
   C1/8186 and C1/356D f1345, C1/83F9 and CF/FBE5 f1348, CD/03B4 f1351. The port dismissed at the box's frame (V+7); the
   routine's 3 short frames had hidden it (the old binary: victory -> `$CE16` 10 frames, the cartridge's 6). With it the
   fight is the cartridge's +1 (the pad) to its end: `$26` 65 f1076 / f1075, the ack f1381 / f1380, 15A f1490 / f1490.
   The same frame is where C1/83D2-83F2 apply the rewards in every victory (the box follows 4 frames later): the module
   tail's XP (tools/battle_module_tail_cmp.py, Black Hole on GATO) moved f1426 -> f1422, the cartridge's.

The suite's re-pins (22 checks) are frame moves of +4 per death in the port's own drives (values unchanged), the dither's
pictures, and three cartridge checks that now match exactly (Blue Shield's deaths [818, 1030], the Roly's dissolve, the
mimic fight). One chain (tyranno-ff24) moved by the drive's fixed 30-frame A grid; see its check notes.

## A level ships in packets (2026-11-15)

CD/00CA-0107 ANDs a level into the corpse's tiles (CD/010A twice) and CD/3ED2 ships them: `$53` = CE:F156[`$967C`]
bytes from CE:F166[cmb] to VRAM CE:F17C[cmb] (the combatant's own tile base), `$400` a packet (`$1000` with `$CE0F` set),
`$CA27` += the packet and `$CA2A` += its words each time, one packet an NMI (`INC $CA26`, then frames until the NMI's DMA
clears it). So while a level is under way the shipped packets' tiles show it and the rest the level before. MEASURED on
the rule's cartridge, playthrough leg 137 (the summit's fight): slot 0's corpse (type 3: $1000 bytes, four packets)
steps `$CCFE` every four frames from f8974; on f9000 its cells 40-4E (tiles 40-5F, the first packet) have the dither-11
pixels cleared and the others not. The port drew the corpse at the level the last packet completed (33-44 px a picture,
f8972-f9100); fight_sprites_fx.c battleDissolveBlitCells now takes the packets the NMI shipped (h->dissolvePktShown). Check
field-picture-corpse-level-ships-in-packets-vs-cartridge.

## C1/B762: the death scan before the counters (2026-11-21)

C1/863D `JSR C1/B762` runs before C1/8640's counter test: a fallen victim (`$AEFF,X` = FF) not yet scanned (`$AE82,X`,
= the killed latch `$AE85,slot`), without `$AF12,X` bit 7, whose block 2 does not open with condition 20, is marked and
C1/B7D5 runs CF/FE20 at once -- its whole CD/0043 before the counter loop. Only a corpse with a death counter waits for
C1/881C's scan. Leg 116: kill f120987, CD/0043 f120988, 95 f121011, counter loop + 881C + 8C09 + head f121051.
battle.c battleEarlyDeathB762. Check: `leg-window-death-routine-before-the-counters-vs-cartridge`.

## C1/B762's scan and the action's one head (2026-11-21)

While the early scan runs, the handler has not reached C1/8640: the counter loop, C1/881C's tail and the return into
C1/8120 all follow the corpse's CD/0043. Leg 116's last fight: the kill at f120988 provokes two counters and `$0027`
steps once, 3F -> 40 at f122167, after the second counter's end. The port's close ran a head during the scan (parked
behind the routine) and the counter loop's return another (3F -> 41). The main loop itself keeps running its CD/0009
teardown through the scan (CD/0043's `$CCEA` wait needs it). Check: `leg-window-one-head-after-the-early-scan-vs-cartridge`.

## The corpse as a counter opens (2026-12-24): no difference in the game

`battle_sim` showed a felled Hetake whole again for one picture (port f1421, 174 px of the half-size picture) between the end
of its dissolve and GATO's counter. The game does not draw it: the run had no VRAM.

**What hides the corpse in the cartridge.** Its tiles, not its cells. MEASURED on the rule's cartridge (gato_wait, `fight
5E,92`, Lucca's Flare; `--peek`'s `.oam` / `.vram` a frame, `--monitor` of `$96F5` and `$A013`):

| cartridge | f1417 | f1418 | f1419 | f1420 | f1421 | f1422 | f1423 |
|---|---|---|---|---|---|---|---|
| bytes set in the corpse's tiles (VRAM words `$0400-$05FF`) | 136 | 98 | 64 | 32 | 0 | 0 | 0 |
| its four cells (names 40 42 44 46) in the OAM | yes | yes | yes | yes | yes | yes | no |

The table's frames are `--peek`'s; the stores below are `--monitor`'s, one frame earlier for the same event.
The 32nd level ships no pixel (CD/00CA-0107). CF/FE7B `STZ $96F5,X` runs on f1420 once CD/0024 returns, and the cells leave
the OAM two pictures later (the compose's gate CF/E845). The counter opens the action on f1422 (`$A013` = 01) and gathers only
the counterer: nothing builds the corpse's tiles again.

**The port** does the same from the fight's OBJ VRAM image (fight_obj_vram.c g_bObjVram). A WRAM seed without `CT_SEED_VRAM`
has no such image (`g_fieldVramReal` = 0): its enemies are drawn from their sheets, and on the one picture where the shown
copy still has the corpse present and its dissolve is over, it is drawn whole. With the VRAM seeded the same run is exact; with it
seeded and `CT_BATTLE_OBJVRAM=0` the 174 px are back. Only the seeded test modes (`--loadwram`, `--battletest`, `--menutest`) clear `g_fieldVramReal`.
The same holds for a type-3 enemy (`fight @108:8`, a Lavos Spawn's shell): exact with the VRAM, one wrong picture (f1179) without.

`battle_sim` takes `vram=1`. Graded so, every picture and `$A0A8`, `$96F5`, `$B188`, each HP and each death's frame are the
cartridge's: the case above with Marle felled by the counter; two enemies felled at once, a seat already down and the third
countering; the counterer then felled by a physical blow, to the victory; a corpse of a physical blow.

**A poke's timing.** The damage is computed at the turn's opening (f780), where a lethal hit marks the victim (`$AEB0,X`,
C1/DDF7). HP raised after that (`hpat=800`) leaves a living enemy marked: the cartridge's scan CF/FE20 then takes GATO out of
the target lists at the counter's end (`$A0AE` = 01 on f1635) and the next select closes itself; the port does not. Poke
the HP before the turn. No play reaches it: [battle_co_actor_ff_and_stale_mark.md](battle_co_actor_ff_and_stale_mark.md) sec. 2.

**Seen and not changed.** On the victory's frame (f1975) the cartridge's `$AEB2` reads 00 and the port's still 01.
Nothing reads it from there: the same note, sec. 3.

## Source notes (moved out of the source, 2026-12-10)

Detail that stood as comments in `src/core/battle/battle.c`; the code keeps the ROM reference and points here.


* **The dissolve's step (`battle_dissolve.md` part 2).** Paced by real frames like the action popups (through the
  $A013 span too), independent of the ATB tick gate. Deaths are serialized, one corpse at a time: when one action
  kills several enemies the ROM runs one death routine after another, by descending combatant index (not hit-set
  order). A waiting corpse stays drawn undissolved: only the running slot's step advances. One routine, frame by
  frame (CD/0043): `JSR CD/3E75` until $CCEA reads 0, the #95 post, then CD/00BF `LDA #0A / JSR CD/3E3B` (ten frames)
  and CD/00C4-0107, 32 passes of `JSR CD/010A` x2 (the next dither level ANDed out of the corpse's tiles) and
  CD/3ED2's upload, one level a frame. The routine takes the delist + 43 frames, and the next corpse's CF/FE20 pass
  (its palette copy) runs on the frame it ends.
* **D00FB `JSL CD04AA`, after the level's upload.** CD/0009's service, whose CD/04DB `JSR CD/04DF` types one more
  character on the frame -- the box steps twice then, CD/3E89's (the packet's CD/3E75) and this one. MEASURED on the
  rule's cartridge, playthrough leg 114 (Giga Gaia's fight, a corpse dissolving under Haste's description): every
  frame of f65778-f65800 runs CD:3E89, CD:04DF, C1:10E3, CD:3F6A, CD:04AA, CD:04DB, CD:04DF (`--lifetrace`), `$CCED`
  +2 a frame; the port typed one a frame, and the description dwelt 18 frames past the cartridge's close (6114 px on
  f65995). The cartridge's level k ends a frame after the port's (its CD/3E3B waits start after D0046's $CCEA turn:
  levels on f65761-f65792 for the routine of f65749), so the step is owed to the next frame (gDissolveOwe).
* **The scan waits for the counters.** The post-action death scan is C1/AC5E (`LDA $AEB2 / BEQ`, then `LDA #06 / JSR
  C1/0003` -> C1/006D `JSL CF/FE20`), and its caller is C1/881C -- the end of the counter loop C1/8671-8819, after
  every victim's counter turn C1/8780 `JSR C1/8CF9` has played its whole action. So a corpse's routine starts only
  once the counters the action provoked are over, the fallen enemy's own block-2 counter included (C1/8694-86C6).
  C1/863D `JSR C1/B762`, before the counter test C1/8640: every victim of the action ($B3AC, the $AD8E copy) that is
  an enemy now fallen (`$AEFF,X` = FF), not yet scanned (`$AE82,X`), without `$AF12,X` bit 7, and whose block 2 does
  NOT open with condition 20 (C1/B488, `$CC0000,X` != 20) is marked dying (`$AEB0,X` = `$AE82,X` = `$AEB2` = 1, `STZ
  $AE62,X`), and with any marked (and no demo) the death scan runs right there (C1/B7D5 `LDA #06 / JSR C1/0003` ->
  CF/FE20): each such corpse's whole CD/0043 -- the `$CCEA` wait, the 95, the dissolve -- holds the main thread
  before the counter loop starts. Only a corpse with a death counter (condition 20) waits for C1/881C's scan, after
  the counters. MEASURED on the rule's cartridge, route leg 116 (the Ocean Palace's last fight, f120987): CF/FE20 and
  CD/0043 on f120988, the `18 95` on f121011, the counter loop C1/8671 (`$26` D0 -> D2, `$B264` 00 -> 02) only on
  f121051; the port evaluated the counter on the kill's frame and never ran the death routine before the counter's
  own action.

Detail that stood as comments in `src/core/battle/battle.c`, verbatim; the code keeps the ROM reference and points here.

* **the death sound's branches, CF/FE2D and C1/AC5E** (`src/core/battle/battle.c`):

  ```
  The death-sound countdown (CD/0043's tail). The three branches, in the ROM's order:
      D0052  LDA $99D2 / BEQ 0083 / CMP #02 / BEQ 0083      ; $99D2 in {0,2} -> the plain path
      D005B  LDA $2A21 / AND #10 / BNE 0093                  ; staged flag bit4 -> the plain path
      D0062  LDA $A08C,X / BEQ 0083                          ; per-combatant $A08C set -> the dissolve, then #40 via CD/0E05
      D0083  LDA $A01D,X / AND #01 / BEQ 0093                ; per-combatant $A01D bit0 -> #38 via CD/0E05
      D0093  LDA $1D0C,X / TAX / LDA #95 / JSR CD/3B71       ; the plain death: id #95, pan = screen X
  The two CD/0E05 arms are battleDeathFxFrame's (an effect load and its programs, no #95 post); the bytes they read are
  staged at the boot -- $A01D by FD/B121 (stageAll), $A08C and $99D2 by CC/EBA4 / CC/EC90 (battleMoveInit).
  disasm/notes/battle_boss_death_0e05.md.
  CF/FE2D-FE33, the scan's stores for each dying combatant it reaches with `$9FF7,X` clear, before the `$99B5` gate and its
  routine: `INC $A0A8,X / STZ $AEB0,X / STZ $98A4,X` -- the last is the corpse's own segment flag ($98A7 + slot), so the
  NMI's stepper (CF/F978) never moves it again and the corpse holds its foot through the dissolve.
  C1/AC5E-AC73, the death scan's head (C1/881C): with `$AEB2` set, every enemy slot X = 0..7 whose death byte `$AEB3,X`
  (= $AEB0 + combatant) is set gets `$AE85,X := 1` -- the battle's "killed" list that FD/AAB0 hands to the field at
  the end. Idempotent: called before each store that clears a death byte (CF/FE30) and at the module's end (a death the
  scan never routines -- $9FF7, a demo -- keeps its byte to there).
  ```

Detail that stood as comments in `src/core/battle/battle_move.c`; the code keeps the ROM reference and points here.

* **C1/881C's eval waits for the death scan C1/AC5E.** C1/881C opens with `JSR C1/AC5E` -- the death scan, each
  corpse's whole CD/0043 holding the main thread -- and only then tests `$24` and evaluates: with a routine queued or
  running (and not C1/B762's early scan, whose corpses are gone before the counter loop) the tail waits for the last
  one's return (battleAdvanceDissolves). MEASURED, the ending's leg e13 (1D3, the fourth replica fight, f13782):
  C1/881C and C1/AC75 on the kill's close, C1/8C09 only on f13845, after the dissolve, with its draw on `$26`; the
  port evaluated on the close's frame.
