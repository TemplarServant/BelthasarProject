# The SONG-LOAD FREEZE — `JSL $C7:0004` uploads a song with the field engine stopped

2026-09-02. Found by the gate-cutscene lockstep (`vmdiff-scene8-gate-cutscene`) once the anim family
completed on the ROM's bytes: the next divergence, f154, is obj11 stepping past `EA 18` while the
oracle's IP sits on it for 39 frames. NOT PORTED; this note holds the measurements, the two
transfer-cost models tried, the one that does not fit yet, and the design a port needs.

## 1. What the ROM does

`EA nn` (C0/3C2F) stores the song id to `$7E29AE` and `$1E01`, `$1E00 = $10`, and `JSL $C7:0004`
(C0/3C43). `$C7:0140` gates on `$1E05` bit 7 (driver idle), dispatches on the command, and for a
song load runs the loader ($C7:01A1, ported byte-exact in `src/audio/audio.c CtAudioLoadSong`): the
instrument-set diff, the sample blocks, the sequence block and the per-song block are pushed to the
SPC700 through the ports, THREE BYTES PER TOKEN HANDSHAKE (C7/06CD-06F3 + C7/09DA `STA $2140 / CMP
$2140 / BNE`), and the JSL does not return until the last echo. Nothing else in the field runs
meanwhile: NMI still fires (the frame counter, OAM DMA of the last frame, the joypad read), but the
main loop C0/0097-00DB is parked inside the op. When the JSL returns, the runner continues the
queue -- and stops at once on the raster gate (C0/5A5D `CMP $69`, `$0169 = $48`) because the
scanline is past 72 -- then A810/CA76/B271 run once for that frame.

## 2. Oracle measurements

| where | op / cmd | song | units (port count, seeded WRAM) | oracle cost |
|---|---|---|---|---|
| scene 8 gate cutscene, obj11 @029D | `EA 18` cmd $10 | $18 | 11152 handshakes, 33353 B, 13 blocks | f155 vPos 12 -> f194 vPos 169 = **39 frames + 157 lines = 39.6 f** (`--hookpc 3C43` / `3C47`) |
| same fixture, obj11 @0298 | `EA 00` cmd $10 | $00 (stop) | 95 handshakes, 206 B, 5 blocks | vPos 12 -> 117 = **105 lines = 0.40 f** |
| saves/field_re/im_so_sorry.state, obj18 | `EA 00` | $00 | (same) | vPos 20 -> 125 = **105 lines** (reproduces) |
| forest ambush, posted by the FIELD side C0/1BAB (`$1E10 = $FF` first) | cmd **$14** | $45 | 14079 handshakes, 42125 B, 16 blocks (the mode swap adds the `$2F00` SFX block; 12029 without it) | `--hookpc 1BCE` f174 vPos 141 -> `1BD2` f230 vPos 83 = **55 frames + 204 lines = 55.8 f** |

`--songload <id> [--from STATE]` now prints the transfer accounting (this session): token
round-trips, streamed bytes, command blocks, and the SPC700 cycles the emulated driver stepped.

## 3. The battle path, probed (2026-09-02, later the same day)

* `cmd $14` is NOT a different handler: the service's table at `$C7:0AD9` maps `$10/$11/$14/$15` all to
  the loader `C7/01A1` (`$12/$13/$16/$17` -> the epilogue `C7/0192`). The battle entry's poster is the
  FIELD side, `C0/1BAB`: `$1E10 = $FF` (C0/1BC1), `$1E01 = $FA` (the song), `$1E00 = $14`, `JSL` at
  C0/1BCE. Exact span on the forest ambush: `--hookpc 1BCE` f174 vPos 141 -> `--hookpc 1BD2` f230
  vPos 83 = **55 frames + 204 lines = 55.8 f**.
* **`$1E10 = $FF` is the driver MODE switch** (C7/04C2: `LDA $10 / CLC / ADC #FF / LDA #00 / ROL` ->
  0/1, compared with `$11`; a change bumps `$F3`, and `$F3 != 0` uploads the SFX-set block to ARAM
  `$2F00` -- `C7_SFXSET_A/B`, `cmd 03`). The port's loader already has it (`audio.c` "$C7:04C0"), so
  `--songload` gained `CT_SONGLOAD_CMD=<hex>` and `CT_SONGLOAD_1E10=<hex>` to stage the battle's exact
  post. Result on the forest WRAM: `$45` cmd $10 = 12029 handshakes / 35978 B / 15 blocks; with
  `$1E10 = $FF` = **14079 handshakes / 42125 B / 16 blocks** (+2050 handshakes = the SFX block).
  That is most of the gap the first two models could not explain.
* Per-handshake cost on the oracle: `$18` 674,700 SPC-cycle-equivalents / 11152 = **60.5**; `$45`
  950,700 / 14079 = **67.5**. A first-principles split: the 65816 side of one unit (C7/06CD-06F3 +
  the C7/09DA token, counted from the listing, FastROM) is ~91 CPU cycles = ~26 SPC-cycle
  equivalents; the SPC side is ~30 cycles (the port at CT_AUDIO_QUANTUM=4: 342,608 / 11152 = 30.7);
  plus poll latencies -> ~60 for `$18` (fits). `$45`'s extra ~7/unit is still unexplained (the
  `$2F00` block's own cost? bank-crossing `INC $14` arms?). Two candidates ruled in/out the same day:
  the ECHO-DELAY change is on the OTHER load -- the gate fixture's `$1EF0` is 04 and song `$18` sets 06
  (`sndCull` + the SPC re-inits its echo buffer at GO), while the forest's `$45` keeps 04 -- so it
  cannot be `$45`'s surplus; and **cmd `$14` itself costs the driver more**: on the forest WRAM with
  `$1E10` untouched the port's SPC count is 644,336 (cmd `$10`) vs 673,392 (cmd `$14`) at quantum 16,
  i.e. the SPC does ~4.5% more work for a `$14` (a stop/fade step before the load is the natural
  reading; the driver side needs an SPC700 disassembly to confirm). The residual after both is a
  fixed ~6 frames on the battle path, not a per-unit rate.
* ⚠ **The port's SPC clock is not a clock.** `--songload`'s stepped-cycle count depends on the polling
  quantum: `$18` = 595,840 at quantum 16, 342,608 at 4, and at 1 the handshake breaks (the 0x400-poll
  caps expire: every load reports 18,432). The emulated driver's per-unit PROCESSING is the
  quantum-4 figure; the rest is the port's own detection latency. Do not fit anything to quantum 16.

## 3b. Cost models tried before the probe (kept for the record)

1. **Linear in handshakes** from the two field points: T = 76 + 0.9288 lines/unit (0.9288 lines =
   1267 master cycles = ~60 SPC cycles per unit). Predicts `$45` at 42.7 f with the cmd-$10 unit
   count; with the mode-swap units (14079) it predicts 50.2 f against 55.8 measured.
2. **The port's own SPC clock** at quantum 16: `$18` 34.97 f vs 39.6, `$45` (mode swap) 45.84 vs
   55.8, `$00` 4.49 vs 0.40 -- see the quantum note above.

What a derived model looks like now: T = units x (CPU_unit + SPC_unit + latency) + per-block and
fixed overheads, with CPU_unit from the instruction listing and SPC_unit from the emulated driver
measured at a fine quantum with the poll caps raised -- no fitted constant. Not built yet.

## 5. MEASURED (2026-09-02, 'meca'): the load is three phases with three rates

Instruments: `--hookpc C709E5` (the instruction after the token echo: one visit per handshake, with the
CPU's PC at every frame boundary), `--monitor 7E1E20:32` (the resident-set table, which gains an entry the
frame a sample block starts), and `--songload` on the ORACLE'S OWN driver page (`CT_SONGLOAD_SEEDPAGE=1`
copies $1E00-$1FFF from the `--from` state, skipping the field loader's $81 pre-post that the event op
does not send). With the page seeded the port's transfer list matches the oracle's block by block:

| load | port plan (seeded page) | oracle phases (`--hookpc C709E5`) |
|---|---|---|
| `$18`, scene 8, `EA 18` (cmd $10) | 6 sample blocks 6693 units, dir/params 64, seq 944+13; defrag moved 10269 B | f155 3 tokens, f156 silent, f157 3 tokens, **f158-f164 silent (7 f)**, f165 142, f166-f189 **~266/frame**, f190-f193 ~257, f194 169 |
| `$45`, forest, `C0/1BAB` (cmd $14, `$1E10=$FF`) | 8 sample blocks 8402 units, dir/params 64, `$2F00` SFX 2049, seq 545+13; defrag moved 8964 B | f174-f175 silent, f176 3 tokens, **f177-f182 silent (6 f)**, f183 3 tokens, f184 silent, f185 96, f186-f229 **~249/frame**, f230 83 |

* **The silent phases are the DEFRAGMENTER's memmoves on the SPC** (the CPU parks in the C7/09DA spin
  after the move's third token): 10269 bytes in ~8 frames and 8964 in ~7 -> **~13.3 SPC cycles per byte
  moved**, consistent across the two loads. The cold-page port never defragments (nothing is
  resident), which is why the first cost models could not see this phase.
* **The streaming rate is per-scene**: 266 handshakes/frame in Leene Square, 249 in the forest = 64.2
  vs 68.6 APU-cycle-equivalents per handshake. The per-unit floor from first principles is ~52
  (the 65816 loop is 96 cycles = 720 master with SlowROM -- CT never writes $420D [WRONG: it does, C2/0026; see section 6] -- = 34.4
  APU-eq; the SPC's token->echo residual is ~13 once it has had >= 24 cycles since its last echo,
  its full loop is ~19; poll latencies ~4), i.e. ~328/frame with nothing else running. The rest is
  the frame's background CPU load -- NMI (OAM/HDMA/VRAM queue DMA), active HDMA channels, DRAM
  refresh -- which is scene-dependent: ~19% of the frame in Leene Square, ~24% in the forest.
* **The head**: the post's handshake plus the driver's own preamble, ~1-2 frames; cmd $14 makes the
  driver do ~4.5% more (a stop/fade step, port-measured); the tail (GO) is small.
* Song `$00` is a real load with an empty set: 95 handshakes, 105 lines, and it moves the echo
  delay (04 -> 05), which culls the topmost resident set through C7/0A12 (the fixture lost `$31`).

Model that follows (oracle-anchored the way copyFreeze is, nothing fitted to the port's own clock):

    frames = head + units_stream / R_scene + moved_bytes * 13.3 / 17038

with `units_stream` and `moved_bytes` from the port's loader on the live page (the two counters
`CtAudioLastLoadUnits` now reports), `R_scene` the scene's streaming rate (266 / 249 measured; its
first-principles form is 17038 / (52 + background)), and `head` ~2 frames. Checked: `$18` ->
6693/266 + 957/257 + 64/266 + 8.0 + 2 = 37.7 (measured 39.6); `$45` -> 8402/249 + 2049/249 + 558/249
+ 7.0 + 2 = 53.2 (measured 55.8). Both ~5% short, in the same direction: the per-block setup on the
SPC side (6 and 8 sample blocks) and the cmd-$14 preamble are the unmodelled remainder.

What blocks the port is no longer the rate: it is that `R_scene` needs the scene's background load,
which the port does not model at all (no NMI cost, no HDMA cost). Two honest options: pin R per
measured scene as a ratchet, or derive the background from the ROM's NMI/HDMA work per frame.
## 4. What a port needs (design, not built)

* **The freeze**: after a sound op's post, `K` whole VM ticks are lost, `K = floor((v0 + T) / 262)`
  with `v0` the visit's scanline (12-20 measured for the early-queue objects) and `T` the JSL's
  cost; the tick of the op runs its legs once (that is the ROM's resume frame), then the skipped
  ticks, then normal ticks. Both hosts: `CtSceneTick` early-returns while `soundFreeze > 0`; field.c
  skips its own per-frame work (player controller, camera input, box machine, the compose's anim
  tick) while the VM is frozen.
* **The raster cut**: any op costing more than ~60 lines ends the runner's queue for that frame
  (`$0169` = 72 lines). Even `EA 00` (105 lines) does. This is the C0/5A46 gate the port does not
  model at all; a sound-op cost is the first place it is measurable.
* **The cost**: needs a model that fits all three points before it can be pinned. Until then the
  gate-cutscene lockstep stays a ratchet at f154.
* `--vmdiff` needs an audio instance (or a WRAM-only planner) to price the post; `Belthasar` can
  read the units straight from the service it already calls synchronously (`fieldSoundPost`).

## 6. PORTED (2026-09-02, 'go ahead'): the loader clock, the suspended tick, the tail overrun

Two premises of sections 3-5 were wrong and are corrected here:

* **CT DOES write `$420D`.** `C2/0026: LDA #01 / STA $420D` at boot -- FastROM is ON, banks >= $80
  run at 6 master cycles a byte, and the loader (bank $C7 code reading bank $C7/$C8 data) runs at
  FastROM speed. The '96 cycles = 720 master, SlowROM' unit of section 5 was a SlowROM count. The
  real 65816 side of a streaming unit is **520 master cycles outside the poll loop** (the FAST loop
  C7/06F9: no per-byte bank test) or 574 (the C7/06CD loop, chosen at C7/06C1-06CB when Y + size
  carries, i.e. the block crosses a 64 KB bank; every byte then pays a taken `BNE ->` past `INC $14`),
  plus **42 per extra poll of `$2140`** (CMP 24 + BNE 18) and 36 for the first CMP and the fall-through.
  Measured on the oracle with a POLL BUCKET in the cycle-tag probe (`CT_HOOK_CYCLES=1`, bucket 5 = the
  CPU inside C7/09E0-09E3): gate cutscene f166-f171, main (outside the poll loop) = 520 +- 2 per unit,
  poll = 41.6 per CMP visit -- the listing, to the cycle.
* **The background is per ENGINE MODE, not per scene.** The cycle-tag probe splits every frame's
  357,366 master cycles into CPU-outside-interrupts / CPU-inside-NMI+IRQ / DMA / HDMA / DRAM refresh
  (snes.c `g_cycTagCycles`, dma.c tags its runs, main.c detects interrupt entry by `intWanted` and
  exit by the stack pointer). With the field's main loop parked: **NMI+IRQ 12,097 (+-100), DMA 0,
  HDMA 14,310 (+-200), refresh 10,480** -- identical on Leene Square and the forest field (the same
  six HDMA channels: ch0 $2107 m4, ch1-3 $210D/$210F/$2111 m3, ch4 $212C m4, ch6 $2131 m1, all
  indirect from $7F:1238+). In BATTLE mode (the forest ambush's cmd $14 is posted after the vector
  switch): NMI+IRQ ~27,600 with 5,434 of DMA in a 4-frame pattern, HDMA 17,904 (eight channels).
  'R_scene' was those two blocks; nothing in them is per scene beyond +-0.1% of the frame.

The per-unit SPC side is not modelled at all: the port RUNS the driver. Its response distribution
matches the oracle's mode for mode (`CT_HOOK_POLLHIST=1` on the oracle vs `CT_AUDIO_LDTRACE=1` on the
port, the $18 load: 16 > 15 > 14 > 13 extra polls, means 15.46 vs ~15.3; the long tail at 28-45 polls
is the driver's periodic tick landing inside a unit, on both).

### The loader clock (audio.c)

`CtAudioService` brackets every `JSL $C7:0004` with a master-cycle clock (`LdClock`):

* the 65816 side is charged instruction by instruction from the listing through the `I_*` macros
  (ROM 6, WRAM 8, B-bus 6, internal 6): the unit loops, the token handshake C7/09DA, the block
  open C7/0680-06CB, the two-byte pushes C7/03EF, the defragmenter's stores C7/025A-02DB, the post
  loop C7/0A5A (4 stores, 66 per poll, a re-post every $400), GO C7/0601, the raw-post path C7/061C
  (which DOES wait for the echo), the prologue/epilogue, and the DIFF C7/01B5-0257 + append
  C7/0326-037B **charged loop by loop as the port walks the same tables** -- the resident search is
  88 cycles a compare and the DIFF alone cost 20 lines (~27k cycles) on the $18 load
  (`--hookpc C701B5` line 17 -> `C7025A` line 37); charging it as a flat 3,000 was the 18-line
  shortfall the first build had;
* the SPC is caught up before every port access by the master cycles elapsed x apuCyclesPerMaster
  with LakeSnes's whole-opcode overshoot carried (`ldCatch` = `snes_catchupApu`); a port write lands
  at the END of the STA's B-bus cycle, a poll reads at the end of the CMP's (`snes_cpuWrite/Read`);
* the raster walks with the clock (`ldWalk`) and queues the background as STOLEN time the CPU sits
  out while the SPC keeps running: refresh 40 at hPos 536, the mode's HDMA share at hPos 1104 on
  lines 0-224, the mode's NMI+IRQ(+DMA) block when line 225 is reached;
* what comes out: master cycles, NMIs crossed (= frames the field loses), the return line, polls.
  `CtAudioSetEngineMode` (field.c sets battlePhase) picks the background, `CtAudioSetPostLine` the
  line the JSL begins on (12 = the runner's early queue, measured), `CtAudioLastPostRaster` reads
  the result; `CtAudioSeedFromApu` adopts a savestate's SPC/DSP/ARAM so the driver is in the
  oracle's state; the SPC time a clocked JSL ran is DEBITED from `CtAudioFrame`'s budget (the host
  freezes for those frames, and the emulated SPC must not run them twice). ⚠ WRONG, CORRECTED 2026-09-14:
  `CtAudioSamples` used to output SILENCE on a debited frame, 'which is what the SNES outputs' -- it is not.
  The CPU waits in C7's handshake; the SPC and the S-DSP keep running, and the voices keep sounding.
  Measured with the new streams (ct.exe --peek `PEEK_PCM`, Belthasar `CT_AUDIO_PCM`) on the attract's demo
  battle: the cartridge's output has sound on every one of the 14 frames of `70 01` (C0/1BDF) and the 11 of
  `70 00` (C0/1C89); the port had 14 and 11 silent frames -- the user's 'when battles start/end the
  music stutters'. And the samples the DSP emitted during the JSL were mostly LOST: dsp.c keeps a
  0x400-sample ring that dsp_getSamples reads the newest 534 of, fine for one frame of SPC between reads,
  not for 14. Now every SPC run in audio.c goes through `apuRun` (<= 16000 cycles a piece, then `audTake`
  moves the new ring samples into a FIFO) and each output frame is the next 534 samples of that stream.
  Check: battle-jsl-audio-keeps-playing (tools/battle_jsl_audio_cmp.py).

Results, seeded page + seeded APU (`--songload 0x18 --from scratchpad/s8_f153.state`; the id is
parsed with strtol base 0 -- `18` is decimal 18 = song $12, which is how one run 'refused'):

| load | port clock | oracle |
|---|---|---|
| `$18`, gate cutscene, from line 12 | 39.60 f, **39 NMIs, line 168** (SPC phase +-6 lines) | 39 NMIs, line 169 |
| `$45` cmd $14, forest ambush, battle mode, from line 141 | 55.90 f, **56 NMIs, line 115** | 56 NMIs, line 83 |
| `EA 00` (stop), from line 12 | 0 NMIs, line 116 | line 117 |

The port's block timeline matches the oracle's `$1E20` registrations frame for frame (+2.87 / 15.00 /
17.43 / 19.26 / 25.59 / 30.18 f vs +3 / 15 / 17 / 19 / 25 / 30); the two defrag moves land at 0.04 and
2.86 f (the oracle's second at f157 line 259 = 2.85 f): the SPC's memmove time is emergent, not a rate.

### The consumer (ct_vm.c) and the frame's real shape

`--hookpc` on the gate cutscene (frames 140-200) gives the field frame its actual layout: the main
loop head C0/0097 at line 239 (right after the NMI + handlers), the queue-build C0/59D9 at 254, the
runner C0/5A46 at 259 with its visits (C0/5AA3) spilling into lines 0-8 of the NEXT frame, the drain
C0/00D6 at 36-48, the draw pass C0/00DB at 35-70, and the NMI WAIT C0/EC60 entered at 69-102 (134-188
on heavy frames). So a 'tick' straddles two raster frames, and the vmdiff window w (vblank to vblank)
holds the tick that started at line 254 of hookpc frame w. The sink's `post` now returns
`frames*1024 + line`; after the posting visit the tick:

* SUSPENDS when frames > 0 (`sndWait`): pass 1 is skipped on the resume tick (the ROM's queue was built
  before the JSL and no cadence moves while the loop is parked), the eligibility snapshot is kept
  (`sndElig`), the op's ip commit is DEFERRED to the return frame (`sndSavedAddr`: the ROM stores the
  ip when the visit ends, so `$1196` reads 063D for the 39 frames -- the f154 divergence after the
  first build was exactly that), the queue runs on from `sndResumeN` -- it was CUT when the return line
  >= 72 (C0/5A5D) until 2026-09-27, when the runner's gate took the zelda3 model's fixed virtual beam (V = 0,
  the user's decision: the gate never cuts, on either side; anim_drain_cad9.md sec. 16); the legs run once
  on the return frame;
* loses ONE MORE window when the tail overruns the NMI: C0/EC60 is clear-then-wait (`INC $0152 / LDA
  $0152 / BNE`, the handler clears it), so a tail that ends past line 225 waits for the FOLLOWING NMI.
  Measured: the return at f194 line 169, the draw pass at 205, EC60 entered at 245; no C0/59D9 at f194
  254, the next at f195 -- window 194 had no tick. Rule: `return line + SND_TAIL_LINES >= 225`, with
  `SND_TAIL_LINES = 61` the normal tail (EC60 at 69 minus the runner's end at 8). The tail is emergent
  (heavy frames reach 134-188), so returns within ~20 lines of the boundary can go either way: that is
  why the clock had to land within a few lines of the oracle before the gate fixture could be CLEAN
  (its return line 169 sits 5 lines above the boundary);
* the same rule and cut apply to a post that costs no frame (the K = 0 path).

`--vmdiff` installs a sound sink whose `CtAudio` is seeded from the savestate's APU and advanced one
`CtAudioFrame` per oracle frame (`VMDIFF_NOAUDIO=1` restores the unpriced sink, `VMDIFF_SNDTRACE=1`
prints every priced JSL); the live host's VM sink (`fieldSoundPostVm`) returns the same price, and
`CtSceneSoundFrozen` gates the host's own legs (the followers) while a tick is lost.

**Graded**: `vmdiff-scene8-gate-cutscene` is CLEAN over 1500 frames (it was a ratchet at f154), and it
pins the two [snd] lines against the oracle's measured returns (117 and 169). Mutations declared and
killed: no suspension (f154), ip committed at the op (f154), no tail overrun (f197: obj13 activated a
frame early), SlowROM access costs (a frame late).

### Still open

* The host's OTHER posters are priced but not consumed: the location loader's song (C0/1B86, flushed
  by the per-frame catch-all service) and the battle entry's C0/1BAB post through the void battle
  sink -- `Belthasar` does not yet lose those frames (the location change is a black screen; the battle
  module would start K frames later). The init-pass posts (`runFunc`) ignore the price.
* `SND_TAIL_LINES` and the post line (12) are measured on one scene; a runner-position model would
  replace both.
* The clock's residuals: +-6 lines from the SPC's phase at the post, ~30 lines on the battle path
  (the battle background's 4-frame DMA pattern is charged as its mean).

## The unclocked handshake: poll step and settle

Outside the loader clock (the IPL upload in audio.c `uploadDriver`, `--audiotest`, any caller with no clocked JSL
running) the port drives the handshake with two numbers:

* the step (`ctStepCycles`, `CT_AUDIO_QUANTUM`, default 16 APU cycles) is the poll granularity while the CPU spins on
  an echo. Both sides spin during the IPL upload, so its result does not depend on the step.
* the settle (`sndSettle`, `CT_AUDIO_SETTLE`, default 32 APU cycles) stands for the CPU's time between an echo and the
  next unit's write. After the SPC echoes the token the 65816 finishes C7/09DA (BNE / INC / AND / PLP / RTS), stores
  the token, runs DEX three times and the branch, and only then does `LDA [$12],Y / STA $2141`: about 35 CPU cycles,
  on the order of ten APU cycles at FastROM. The port's spin returns the moment the echo appears, so without a
  settle it overwrites bytes the SPC has not read.

Measured with `--songload` at step 16, sweeping the settle (ARAM regions that match the oracle, of six):

| settle | 0 | 8 | 11 | 16 | 32 / 64 / 96 |
|---|---|---|---|---|---|
| regions | 3 | 4 | 4 | 6 | 6 |

The threshold is 16; 32 is used, twice the threshold. Open: the instruction count predicts ~10 APU cycles against
the measured 16. Counting the 09DA tail in master cycles against the emulator's `$2140` access timing would close it.
The clocked path (the loader clock) charges the listing's own costs instead and needs neither number.

## The loader clock's HDMA, from the channels

Where the host names the HDMA program (`CtAudioSetRuleHdma`), the loader clock prices the HDMA a clocked JSL meets
line by line from the channels and their tables in the host's WRAM, not from a per-engine mean (`LD_BG`).

Program 1 is the field's channels, set up by FD/C1EE (the field NMI's, and C0/0AFF's, which D1/F4C0, the battle's
exit tail, runs too): eight indirect channels; the DMAP, table bank and indirect bank are the immediates at
FD/C1F7-C262; the table set is chosen by `$0153 & 0F` (FD/C264: zero -> set A at FD/C26D's addresses, else set B at
FD/C297's); `$0128` enables them. The container keeps the same channel data (`CT_ASSET_SND_MISC` 1) so no ROM read
is needed.

What a frame costs, by LakeSnes's rules (cycles the CPU sits out):

* at line 0 h 16, the init: 8, and per enabled channel 8 for its line count and 16 more for an indirect address;
* at h 1104 of every visible line: 8, and per live (enabled, not terminated) channel 8 for each byte it transfers
  (doTransfer: an entry's first line, or every line of a repeat entry), 8 for the next count byte, and at an entry's
  end 16 for the next indirect address (8 when the table ended on the last live channel).

Each such run is also aligned twice by snes_syncCycles: to the 8-cycle master clock on entry and to the CPU's access
on exit. That depends on the absolute clock's phase, which the port does not have (the CPU-timing class), so it is
`LD_HDMA_SYNC` = 8 a run, a mean measured on the rule's oracle against the deterministic cost of the same frames:

* the scene-8 gate's `10 18` upload, poll-only frames f155-164: 14,478 each = 12,664 + 226 runs x 8.03; the unit
  frames' mean is the same;
* enemy 6E's exit chain, f7-f12: mean 14,182 = 12,416 + 212 x 8.33.

The phase is the master clock's against the CPU's accesses; it is not uniform (that would be 8.5 a run for a
56-cycle line). `CT_AUDIO_HDMASYNC=<mean>` replaces the constant with a fractional mean (measurement only);
`CT_AUDIO_HDMALINES=1` prints each line's cost. See also battle_exit_fade_poll.md for the residual on the exit upload.

The V-IRQ at `cutLine` (D1/FEB5, line 211) writes `$420C = 0` and ends the HDMA; with `nmiOn`, an NMI taken inside
C7 writes `$0128` to `$420C` (D1/F4E6's absolute `STA $420C`, DB = 0) and enables them.

## 9. The return frame has no head (2026-11-16)

Sec. 6's suspended tick ran the camera leg again on the return frame. The listing says it cannot:

```
C0/0097  pad latches / 00A1 JSR C0/18D9 / 00A4 JSR C0/0C76 / 00A7 JSR C0/881E / 00AA JSR C0/1AAC
C0/00AD  JSL C0/1F87 / 00B1 JSR C0/21E1 / 00B4 JSR C0/274D
C0/00B7  JSR C0/00BF:  C0/59D9, C0/5A46 (the runner -- the `JSL $C7:0004` is in one of its visits), FD/C2C1, FD/FFF7,
                       C0/A810, C0/CA76, BRL the draw
C0/00BA  JSR C0/EC60 / BRA 0097
```

The call parks ONE iteration, inside the runner, and the iteration goes on from the visit when it returns. MEASURED on
the rule's cartridge, playthrough leg 11 (the Telepod's room, loc 008, `EA 1F`): posted on f1569, `$1E00` 10 until
f1608 and 00 on f1609; BG3's drift remainders `$1D3F` / `$1D40` (5 / 16 and 6 / 16 a frame) 0C 0C on f1569-f1609 and
01 02 on f1610; `$0153` flips on f1609 and f1610. The port stepped the drift on f1609: one frame ahead for the rest of
the room, i.e. a pixel of BG3 off on three pictures in eight (the Gate's ring, legs 11 and 12: 3-21 px). ct_vm.c: the
resume tick does not call CtSceneCameraTick. Checks leg-window-drift-holds-across-a-song-load-vs-cartridge,
field-picture-gate-ring-after-a-song-load-vs-cartridge.

**The rest of the head, measured with a poke (the same day).** The port's tick also stepped C0/0C76's two fades and the
box machine C0/1F87 on every frame of the park, latched the pad (`TSB $51`), and ran the `$0117` drain and C0/21E1 /
C0/274D again on the return frame. The state is leg 11's f1560 with C0/1F24's fade armed (`PEEK_POKE`: `$0118` bit 1,
`$011B` = 05, `$011C` = 01) and X pressed on f1580-f1581:

    cartridge  $0119  0E 0E 0D 0D 0C 0C 0B 0B 0A | 0A x41 (f1569-f1609) | 09 09 08 08 07 07 06 06 05   ($0118 bit 1 off f1619)
    port       $0119  0E .. 0A                   | 09 09 08 08 .. 05 (f1578), off f1579
    $00F0 = 40 on f1581; $0151 stays 80 on the cartridge

So the whole head holds: ct_vm.c takes `parked` (a tick lost to the call, or the return's) once at the top of the tick
and every head leg tests it. Tool tools/song_park_cmp.py (60 frames, seven cells, 0 differing; 50 before), check
song-park-holds-the-loops-head-vs-cartridge. Not measured: a text box open across the call (the box machine is gated
on the same flag, by the listing).

## 10. The park's picture is the last table build's (2026-11-16)

Section 9: the JSL parks inside the runner, after the iteration's head. The head (C0/881E) has stepped the layers'
counters; FD/C2C1 -- after the runner, C0/00C7 -- has not built a table set from them. The screen's BG2 / BG3 scroll is
HDMA channels 2 and 3 (field_hdma_tables.md): one-entry tables pointing at four words a set, BG2 `$7F:1510` (set A) /
`$7F:1514` (set B), BG3 `$7F:1518` / `$7F:151C`, which the builder's tail copies from `$1D8B..$1D92`; the NMI programs
the set `$0153` names. So for the whole park the picture keeps the counters of the iteration BEFORE.

MEASURED on the rule's cartridge, playthrough leg 127 (the Blackbird's wing, BG2's clouds one line a frame; legs 126 +
127 played through, both sides' cells every frame):

    f712  $1D8D = F989, $7F:1510 = 0000 F989 (set A built, $0153 = 00)
    f713  $1D8D = F988, $7F:1514 = 0000 F988 (set B built, $0153 = 01)
    f714  $1D8D = F987 -- op `EA 29` ($29AE = 29, C0:3C39), the loop parked; no build, $0153 = 01
    ..    the tables and $0153 unchanged to f754 (the port's WRAM the same, to its f753)
    pictures f718-f755: the clouds at F988

The port's render read `$1D8D`: the clouds a line on for the park (4013 / 4207 px on every picture, the second number
with the tile animation's frame). ct_vm.c ctPubCounter: CtSceneLayerOffsetsOf takes the displayed set's words. Check
field-picture-park-shows-the-published-scroll-vs-cartridge. BG1 was already drawn at its shown word (field.c, `camx
-= sprDX`), so a shown layer is taken against BG1's SHOWN word: ctPubCounter returns the shown word plus BG1's
live-minus-shown difference. MEASURED, the chest walk of loc 031 (field-chest-box-closed-by-camera, the rule's cartridge):
`10 45` parks the loop f203-f244 with the camera on its way -- `$1D87` / `$1D8B` = 7200 live, `$7F:150C` / `$1514` = 7100
shown; BG2 against the live BG1 sat a pixel off on the 42 pictures (8388 px each), against the shown one 0 px.

Open beside it: this park is 41 frames on the cartridge (f714-f754) and 40 in the port -- `$0153` on the other phase
from f753, the fight's call a frame late (f894 / f895) and the fight after it another fight. Leg 11's `EA 1F` is 41 on
both. Not traced.

MEASURED 2026-11-16 (the oracle's `--hookpc C0/3C43` / `3C47`, the JSL and its return; the port's `CT_SNDTRACE`, from the
same cut states). Under the rule both sides START the JSL at line 228 (the port's ldStartRule: line 225 + the pad
latch's wait; the trace's `from line 12` is the legacy argument it overrides). Boundaries crossed and the return line:

    leg 127 `EA 29`   cartridge 40, line 238      port 39, line 140 (HDMA priced as the field's mean)
    leg 11  `EA 1F`   cartridge 41, line 168      port 40, line 179

So the port's clock runs short on both (about 100 and 250 lines). Leg 11's park still comes out 41 frames because the
VM's consumer adds the pre-rule tail overrun (`return line + 61 >= 225` -> one more frame), which the rule's infinitely
fast CPU does not have; leg 127's return line is too early for it. Tried and NOT kept: pricing the room's own HDMA
program for these posts (CtAudioSetRuleHdma with the field's tables, as the battle exit chain does) -- leg 127 then
returns exactly as the cartridge (40, line 238) but leg 11 falls to 40, line 157. The two errors (the clock's length
and the overrun rule) are to be fixed together; until then the park's length is this class's open item.

## 11. OPEN: a script's song park over the room's HDMA program (2026-11-18)

The picture audit's triage ranked first: a script's `JSL C7/0004` (op EA's C0/3C43) parks the main loop in the SPC
handshake, and the loader clock prices the background at the field's per-engine mean (audio.c LD_BG). Playthrough leg 127
(loc 16B, `EA 29`): the cartridge's park spans 40 boundaries ending on line 238; the port's 39, ending on line 140, and the
Golem Boss fight meets another ATB phase. TRIED: CtAudioSetRuleHdma(prog 1, on, nmiOn) around CtSceneTick -- the room's
FD/C1EE channels by `$0128`. Leg 127 came right (40 NMIs; from a cut at f600 the fight 0 px, 3602 before; leg 137 SAME), but
the full suite lost 69 checks matched to the cartridge (the attract's world 5 entry and every later attract pin, the textbox
rule on naga, the `$01F8` power-on seeds, leg 111): the walked program over-prices those rooms' parks where the mean was
right. Reverted. Not derived yet: what the raster really takes in a park (which channels run while the CPU sits in C7,
whether `$0128` is the mask at that point, the field IRQ at line 211's part); measure a few parks' cycles on the cartridge
(`--hookpc C70004` with CT_HOOK_CYCLES) against both models before trying again.

## 12. A song that comes back below line 211 leaves the field's IRQ ahead of the flip (2026-12-24)

FD/C2C1 flips `$0153` bit 0 once a pass, after the event runner; the field's IRQ of line 211 (C0/ECCC) reads it at C0/ECDB and
steps the animated tiles (FD/E022) on one of its two values. Normally the flip comes first: the pass ends at the top of the
frame. An op whose `JSL C7/0004` waits for the SPC can come back anywhere, and between line 211 and the vblank it comes back
after the IRQ: that frame's IRQ read the value the pass before left, and the tile animation stays one step apart from then on.

Measured in 0AC (`EA 41`, the port's f11012 of `endings_cmp.py 159`; `--hookpc FDC2C1`): the upload hands back on line 215,
`$051D` = 37 on the cartridge, 36 in the port, and the two flames are out of phase to the end of the scene.

The port: ct_vm.c knows the raster line the priced JSL comes back on, and says so (`CtSceneIrqBeforeFlip`, a static of the
tick: CtScene's layout is the .state's); field.c feeds it to `fieldIrqPreFlip`, which the battle's return already used.

The lines are 211-224: C0/ECEB holds the CPU to line 211's H-blank, so a return on 211 is already after the IRQ, and from
225 on the next IRQ is a whole pass away.

**On the cartridge's clock (`playthrough.py cmp --clock`) the line has to be the cartridge's too.** Route leg 89, 0A5's
`10 48`: both sides make the last store (`$2140` = E0) on line 223, at the same APU cycle; the cartridge then waits for the
echo, runs C7/0614-0616 with the cull C7/0A12 and is at C7/0192 on line 228, past the vblank. On the tape the port came back
on line 224: code runs free there (each store waits for its cycle), and what C7 runs after its last store has no store to
hold it. The pass resumed a frame early, and the test above took the IRQ for the earlier one: the 0A6's candle flames stood
two frames ahead (the leg's end picture at port -4 for -2). `tapeOwedRun` (src/audio/audio.c) prices that code at the JSL's exit,
less the time the SPC took to answer meanwhile: line 228, as on the port's own clock. The game never runs this mode.

**Route leg 94, whose pin moved with the rule**: the last `10 40`, after a fight. On the cartridge (`--peek`, PEEK_WRITEWATCH)
the last store falls on line 215 of f37730, `$0153` turns 01 after it in the same frame, and FD/E022 does not step `$051D` in
that frame (the next step is f37732's): so the IRQ of line 211 read the value before the flip. That order is deduced from the
writes; C0/ECDB itself was not logged there. The port returns on line 217. Over the leg's last 151 pictures, on the
cartridge's clock, the port is identical at a constant offset of -2; before the rule 65 differed at the best offset. The
pinned end picture went from port -1 to +0. The real offset is -2: the check grades the last picture alone and prints the
offset nearest 0 at which it fits, and that picture also stands at +0. `--hookpc` leaves a leg's timeline after its first
fight: measure there with `--peek`.

**Route leg 22, a field song (`10 16`)**: on the cartridge the last store falls on line 216 of f10473, `$0153` turns 01 after it
in the same frame, and `$051D` is not stepped there (it is in f10475 and f10477, whose IRQ reads 01): the order is deduced from
the writes here too. The port comes back on line 219 on the tape and on 220 on its own clock, and its 151 pictures around the
place are the cartridge's at a constant -2.

**The other legs where the rule fires.** Of the route's 215 legs on the cartridge's clock, it fires in 15. The last 151 pictures of
each were laid against the cartridge's, before the rule and with it, at the best constant offset. With it, 14 legs are identical
(22, 60, 61, 67, 82, 94, 95, 105, 125, 159, 137h, 137k, 137w, 137ag); before it 137k had 38 pictures that differed, 94 had 65 and
159 had 75. Leg 62 has 25 that differ both ways at one offset, and no wrong picture: each of the cartridge's 151 is one of the
port's, at -1 up to a room change and at -2 after it. The offset moves in the ~50 black frames of that load: load clock.
That covers each leg's end: a firing in the middle of a leg shows there only if its effect lasts that long.

**The port's own clock, the returns on 211-224 (2026-12-25).** Over the 92 legs that had a start state, 17,272 JSLs of every
engine, 47 come back on lines 211-224, and six of those belong to a field script's op. Each was laid against the cartridge's
`$051D` (`--peek`, PEEK_WRITEWATCH=051D:1), frame by frame for 400 frames from the op, with the test and with it switched off
(`$051D` of the port less the cartridge's, after the return):

| leg | op, the port's frame | the port's return | with the test | without it |
|---|---|---|---|---|
| 22 | `10 16`, f10437 | line 220, 35 vblanks | 0 | +1 |
| 60 | `10 37`, f5379 | line 212, 18 | 0 | -1 |
| 61 | `10 0C`, f14304 | line 218, 1 | 0 | -1 |
| 67 | `10 10`, f33591 | line 212, 19 | 0 | -1 |
| 82 | `10 46`, f518 | line 219, 41 | 0 | -1 |
| 82 | `10 46`, f28918 | line 211, 18 | **+1** | (enters the op 1 behind: the leg's first song) |

Leg 60's first song in 1,656 frames of both builds (f5370-f7025): three bytes of the 128 KB differ, `$051D`, `$05B1` and
`$05B6`, the tile animation's own -- no roll, position or script. Leg 89's `10 48` (f359) comes back on line 228 on the port's
clock, outside the range: 0 with the test and without it. Leg 92's two (`18 FF`, f29754 and f103123) are a location load's own
posts, not a pass of the runner: the test does not see them, and `$051D` is the cartridge's.

*Known wrong, left as it is: leg 82's f28918.* The port's last store is 180 APU cycles behind the cartridge's (under three
lines, after 18 frames), which puts its return on line 211 where the cartridge's is just above it: the test fires and the
cartridge's IRQ found the flip made. The two torches of the room stand one step ahead: at the constant offset of -2, 51 of 92
pictures are identical and the rest differ by at most 135 pixels, all in the two flames in the picture looked at. The pace of
an upload to a few lines is timing the port does not reproduce (CLAUDE.md); on the cartridge's clock the leg's end is identical (above).

*`--hookpc` is no measure of a leg:* it steps the machine on another timeline than the leg's `--peek`, so the lines it gave for
these returns were not the leg's.

**OPEN: leg 60's second `10 37` (loc 071, the port's f6409), the case of sec. 11.** Both sides begin it in step (4 APU cycles
apart at the first store), then the port loses about 170 APU cycles a frame, is 3,169 behind at the last store and comes back
on line 246, one frame after the cartridge; `$051D` stands 1 ahead from there, with the line-211 test or without it. The same
song in loc 1D0 (f5379) ends 30 behind. The room's HDMA, priced at the field's mean, is the suspect, not a finding. The pace of
an upload is not reproduced, so nothing was changed.

**OPEN, read in the code and not measured:**

1. *A JSL that comes back on 211-224 without crossing a vblank.* The runner's loop clears `sndPosted` before the test reads it,
   so only a resume (`sndResuming`) counts. Such a JSL would spend some 240 lines in C7 from the top of the frame; not looked
   for. Whoever closes this must first settle the line the test reads: a command that never touches the ports (`$1E05` bit 7
   clear, or one C7's dispatch drops) leaves CtAudioService early with no frames while `lastEndLine` still holds the PREVIOUS
   JSL's line, and fieldSoundPostVm hands that back as this one's. Harmless while only a resume counts; with same-frame returns
   counted, a song that came back on 211-224 would fire the test again on a later pass.
2. *The battle return's post.* The chain C0/0304 posts too (C0/0330's C0/595C) and its segments flip `$0153` like a pass, but
   the test is made in CtSceneTick alone.

Builds: the 92 legs ran on 3bccb076 (sha256 6ee6d77ce38f45dd19671103790979e09c386d956402946c4aa206a2b48e44e8); the `$051D`
columns on e052f39 with a switch for the test and the traces (measurement only, not kept; leg 60's
bytes 53e0ef19a12ac2952e14cb1cde4affaea0757739715fe76a6ff4cd41eed97469, the rest
bd8234b87bc33a27f1d59286149485af55392156c04f267d344f919e677b63f9).

## Source notes (moved out of the source, 2026-12-10)

Detail that stood as comments in `src/core/room/ct_vm.c` (the scene tick and its services); the code keeps the ROM reference
and points here.

* **The published layer counters (ctPubCounter)** (`src/core/room/ct_vm.c`, above `static int ctPubCounter(const CtScene* sc, const uint8_t* s, int live, int tab, int bg1, i`):

  ```
  The same read of a page kept elsewhere: during a battle the field's $0920-$1DFF is C0/0918's copy at $7F:2000
  (`page` = that copy - $0920, so page[$1D8B] is $7F:346B), which C0/2C41 keeps scrolling.
  THE PUBLISHED COUNTERS. The screen's BG2 / BG3 scroll is HDMA channels 2 and 3, whose one-entry tables point at four
  words a set -- BG2 $7F:1510 (set A) / $7F:1514 (set B), BG3 $7F:1518 / $7F:151C: H, V -- that FD/C2C1's tail fills from
  `$1D8B..$1D92` when it builds the set, AFTER the runner; the NMI's FD/C1EE programs the set `$0153` names (`AND #0F /
  BEQ` -> set A). So the picture shows the counters as of the last build, not the live ones. They are the same on every
  ordinary frame; they part when an iteration's head has stepped a layer and its build has not come: a song's upload
  parking the loop inside the runner. MEASURED on the rule's cartridge, playthrough leg 127 (the Blackbird's wing, the
  clouds on BG2; legs 126 + 127 played through): `$1D8D` F988 on f713 and F987 on f714, the frame op `EA 29` parks the
  loop; `$7F:1514` -- the set `$0153` = 01 shows -- stays F988 to f754 (the same bytes in the port), and the cartridge's
  pictures f716-f755 hold that step. The port read `$1D8D` live: the clouds a line on for the whole park (4013-4207 px
  on 38 pictures). Not for a channel the window wave owns (`$1DFD` BG2, `$1DF9` BG3: its table is the wave's lines,
  field.c), nor for a page kept elsewhere (a fight's copy), nor under the battle exit tail's `$0153` bit 7, nor before a
  builder has written the tables.
  The offsets below are against BG1's camera, and the host draws BG1 at ITS shown word too (field.c: `camx -= sprDX`,
  `$7F:1508` / `150A` + set), so a shown layer is taken against BG1's shown word: its counter is returned as the shown
  word plus BG1's live-minus-shown difference. MEASURED, the chest walk of loc 031 (`10 45` parks the loop f203-f244 with
  the camera on its way: `$1D87` / `$1D8B` = 7200 live, `$7F:150C` / `1514` = 7100 shown, both layers one shown step
  back): BG2 measured against the live BG1 sat a pixel off for the 42 pictures (8388 px each).
  ```

* **Each layer's own lag (CtSceneShownCounter)** (`src/core/room/ct_vm.c`, above `int CtSceneShownCounter(const CtScene* sc, const uint8_t* s, int L, int v, int* out) {`):

  ```
  A layer's own shown word (L = 1 BG2, 2 BG3; v = 0 H, 1 V), for a reader that places the layer by its counter alone (the
  tilemap ring, field.c): 1 and the word of the set on screen, or 0 where the live counter is the picture's (the gates
  above). Each layer has ITS lag: a park that caught BG1 / BG2 a step behind their counters leaves a BG3 that did not move
  where it is. MEASURED, the rule's cartridge: playthrough leg 110 f26097-f26100 (Mt. Woe's summit, the fog on BG3 under
  `10 45`'s park: BG1 / BG2 shown 61 for a live 62, BG3 shown 0 = live 0 -- taken back by BG1's step, the fog stood a
  pixel off for the four pictures, 8864 px each).
  ```

* **The tick's head and the park (CtSceneTick)** (`src/core/room/ct_vm.c`, above `const int e0cHold = gE0CWait != 0;`):

  ```
  C0/0097, the first instruction of the field frame: `LDA $00F0 / TSB $51`. $00F0 is the newly pressed
  button byte; $0151 accumulates it and ops 0x3F-0x44 consume bits with `TRB $51`.
  Note: the VM reads $00F0 but never writes it. The input bytes belong to the joypad routine (C2/84D2),
  which is the host's (field.c fieldPadNmi; --vmdiff uses CtSceneSetButtons).
  Only on a main-loop frame: C0/2848's ramp (see loadFadeIn) never reaches C0/0097.
  THE PARK. While a script's `JSL $C7:0004` waits inside the runner (C0/00C4 JSR C0/5A46) nothing of the loop runs, and
  on the frame it returns the iteration goes on from the visit: the head -- C0/0097's latches, C0/0C76 (the `$0117`
  drain and the two fades), C0/881E, C0/1F87, C0/21E1, C0/274D -- ran before the call and does not run again.
  MEASURED on the rule's cartridge (leg 11's `EA 1F`, f1569-f1609, with C0/1F24's fade armed by a poke: `$0118` bit 1,
  target 05, rate 01): `$0119` 0E .. 0A to f1568, 0A on every frame of the park and on f1609, 09 on f1610, 05 on
  f1618. The port's fade went on through the park (05 on f1578). song_load_freeze.md sec. 9.
  ...and so is a frame the main loop spends inside C0/21E1's entry 0C (C0/264F, ctEntry0CFrame): its 105 frames of
  `JSR C0/00DE / JSR C0/EC60` and the one its RTS returns into, which goes on from C0/00B4.
  ```

* **CtSceneMainLoopParked** (`src/core/room/ct_vm.c`, above `int  CtSceneMainLoopParked(const CtScene* sc) { return sc ? (sc->sndPostResumeFreeze || sc`):

  ```
  The main loop is parked; asked before this frame's tick (the host's legs run ahead of it). A sound op whose
  `JSL C7/0004` crosses N frames holds the CPU inside the main loop's VM visit, and until it returns no leg of the
  loop runs: not the player controller C0/8833 (inside the lead's visit, already spent), the A handler or the box
  machine. That is every frame the tick loses (sndWait > 1, or the overrun's window) and the return frame
  (sndWait == 1: the iteration resumes after the VM, at C0/A810).
  ...and a frame inside C0/21E1's entry 0C (C0/264F, the main loop's C0/00B1), or the one its RTS returns into.
  ```

Detail that stood as comments in `src/core/room/ct_vm.c`; the code keeps the ROM reference and points here.

* **The song-upload freeze (CtScene sndWait)** (`src/core/room/ct_vm.c`, above `int sndWait;                 // frames still to lose before the resume tick`):

  ```
  The song-upload freeze (song_load_freeze.md sec. 6). A sound op's `JSL $C7:0004` is synchronous: the main
  loop parks until the SPC has echoed the last unit, while the NMI keeps counting frames. The sink prices the
  JSL; the tick then suspends after the posting visit and resumes in the frame the JSL returns in, with the same
  queue (the ROM's queue was built before the JSL). The runner's raster gate C0/5A5D (`CMP $69`) reads the fixed
  virtual beam V = 0 (see docs/DECISIONS.md, the zelda3 model), so the return frame runs the rest of the queue.
  ```
