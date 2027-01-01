# BATTLE MODULE BOOT — RE dossier (GATO fight, loc 006, storyline 08)

Every claim below is anchored to a ROM disassembly address (tools/romdis.py, file-offset = (bank-0xC0)<<16|addr) or an observed oracle value (ct_probe.exe --peek/--monitor --writer/--trace from saves/battle_re/gato_press_action.state, btnscript "100:8,0:592"). Writer PCs from --monitor --writer are the PC *after* the store retires (verified: FD:AE83 reported for the STA $0000,Y at FD:AE80). All captures in the scratchpad (p000/p300/p600/p900.raw + .wram/.vram/.oam, p600.state, btl_trace.txt).

## 0. Handoff & boot timeline (frames after the A-press)

CT battles run IN PLACE on the live field scene (loc $0100 stays 006 the whole time; --followscene shows 1 row). The field engine calls the battle module SYNCHRONOUSLY:

- C0:188C..18CD: battle-request path: JSR C0:024C, JSL C0:2C41 (the field's layer scroll: one tick on C0/0918's copy -- see the end of this note), TSB/TRB $53 + JSR C0:00DE + JSR C0:EC60 (fade), then **JSL C1:0000** at C0:18A7 — the only field-side caller (byte-search 22 00 00 C1 → C0:18A7 + EB:F6EB) — and on return re-inits the field (C0:0B64/0B75, D=0100, C0:0283/28E1/E935/00EB).
- C1:0000 = the battle module's public jump table: +0→C1:001B→JML CF:FB65 (BOOT); +6→JML CF:FBE5; +9/+C→JML CF:E300 / CF:E58A (per-frame HUD upkeep blocks); +0F→JML CC:E000; +12→C1:10E3 (per-frame tick).

Observed boot timeline (--monitor "0500:8,AEFF:3,AF10:1,B163:8,9E:1,29C4:4,0D04:4,6130:4,5E30:4" --writer):
- f0: field NMI/IRQ trampolines at $7E0500/$0504 = JML C0:EA63 / JML C0:ECCC; event battle-pack already staged at $7E29C4 (`B3 00 40 02`).
- f221: C0:0504 consumes/clears the $29C4 pack (inside the C0:188C handoff).
- f223: CF:FB65 entered (STZ $9E at CF:FB7D); its JSL CD:0000 → **D1:F1D7 installs the battle interrupt trampolines**: $0500=JML D1:E77C (NMI), $0504=JML D1:FE97 (IRQ).
- f223-283: transition: battle OBJ gfx uploaded to VRAM, HDMA channels armed (CD:09F1), HUD strip map + font uploaded.
- f284: **battle working RAM $7E2D00-$7EACEB cleared** — CF:FB92-FB9C: `REP #20 / LDX #7FEB / STZ $2D00,X / DEX / DEX / BPL` (observed writer CF:FB9A); CF:FB9E-FBA5 also zeroes DP $80-$EA.
- f286-288: stat staging + copies (§2), writers FD:A989 (clear), FD:B274 (PC seats), FD:B2B7 (enemy id), FD:AE83 (PC block), FD:B475 (enemy HP).
- f289: turn queue $B163 FF-init (C1:FBD4).
- f310+: HUD build task loop: $9E set by `INC $9E` at C1:007E, cleared by CF:E77D, one task per ~5 frames; C1:0080 = `JSL CD:0036 / LDA $9E / BNE` pump.
- f374: turn-order shuffle written to $B163 = `05 0A 04 00 09 06 07 08` (C1:808B; a permutation, it does not tick), $B16E gets $AF0D ids (C1:80A1/8090).
- ~f400: first Att./Tech/Item window opens (Crono), ~f500 Marle's; f~510+ fully interactive (cursor responds).

Boot continuation: CF:FB65 reads config $7E2989 (bit1→$EC, bit5→$B31F, bit4|0x20→$A5E3) and $7F00BA/$7F00B4+charid→$A09B (per-PC battle settings), then JML C1:8000 → C1:8006: JSL FD:A982 (staging), turn-queue init C1:8030-80A7 from $AEFF/$AEC6/$AEC7 via C1:AF22.

## 1. VRAM map (diffs p000↔p300↔p600, byte offsets; PPU bases identical field/battle per --ppuregs: BG1 map w6000/chr w1000, BG2 w6800/w1000, BG3 w7000/w5000, OBJ w0000)

- 0x0000-0x1400 & 0x3000-0x3BFF (p000→p300): OBJ chr uploads = battle poses. OAM (ct.py oam p600.raw.oam): Crono battle pose = 16x16 tiles 008/00A/00C/00E pal5 prio3; **GATO = tiles 020/022/024/026 pal6 prio3, 32x32 assembly at (164..180, 63..95)** (GATO tiles live at bytes 0x400-0x4FF ✓ diff region 0x403-0x4FF); tile 0x199 (byte 0x3320) in the 0x3163-0x337F diff. p300→p600 adds bytes 0x1800-0x2FFE (menu-phase OBJ: effect/digit tiles).
- 0xB018-0xBFEE (p000→p300): BG3 chr tiles 0x100-0x1FF = **the battle HUD font**, uploaded from ROM $FF:8C60 (§4).
- 0xF000-0xF7BF (p000→p300) = words 0x7800-0x7BDF: **the HUD strip tilemap** — a 32x32 map whose rows spell the menu: row2 `1A0 1CD 1CD 1E8`="Att.", row4 `1B3 1BE 1BC 1C1`="Tech", row6 `1A8 1CD 1BE 1C6`="Item" (twice, one per PC window), hand cursor tiles 160-163, name/HP text 15D-17B — all pal2, prio set, tile index = 0x100 + CT text code. In-battle text updates = the small 0xF040-0xF558 diffs (p300→p600).
- 0x6180-0x6793, 0x8A00-0x8DF1 (p300→p600): BG1/2 4bpp chr region touches (window chips/digits). The BG1/BG2/BG3 field tilemaps (0xC000/0xD000/0xE000) are NOT rewritten — battle plays over the live field map.
- CGRAM: BG palette row 1 swapped to the HUD gray/white set (field `0000 0C63 18C6 739C 18E8 10A6 10C6 0843` → battle `0000 1483 4A51 7FFF 0000 2506 35AB 4A51`); OBJ pal5=party, pal6=GATO.

**Which BG holds the HUD windows — the split mechanism (byte-exact):** PEEK_ISOBG isolation at f600: BG1 = the gray window BODIES, BG3 = ALL the text + hand cursor, OBJ = GATO/party only. The trick is HDMA, armed at CD:09F1-0AA0 (7 channels, all indirect, A-bank $7E, header tables at $7E:C867/C894/C8C1/C8EE/C91B/C948/C975, data bands in $7EBC85-$7EC1xx):
  ch0 $4300=44 (indirect, mode 4 = 4 consecutive regs) B=$2107 → rewrites BG1SC/BG2SC/BG3SC/BG4SC; ch1/ch2/ch3 mode 3 B=$0D/$0F/$11 → BG1/BG2/BG3 H+V scrolls; ch4 mode 4 B=$212C → TM/TS/TMW/TSW; ch5 mode 4 B=$2130 → CGWSEL/CGADSUB/COLDATA/SETINI; ch6 mode 1 B=$2105 → BGMODE/MOSAIC.
  Decoded ch0 table from p600.wram: scanlines 0-159 data `61 69 71 00` (field maps), **scanlines 160-207 data `78 78 78 78` — all four map bases → word 0x7800**; ch4: TM 0x13 (BG1+BG2+OBJ) → 0x05 (BG1+BG3 only) in the strip; ch5 streams per-line $2130-33 (`00 01 E8 ..`) = the window gradient; BGMODE stays 0x09 (mode1+BG3prio). So ONE tilemap at w0x7800 is rendered TWICE in the strip: BG1 reads the tile indices as 4bpp window-body chips, BG3 reads the same indices as 2bpp font glyphs — text over body, no map writes to BG1/BG3 field maps at all.
- The battle IRQ (D1:FE97) is NOT the split (HDMA is): it waits H-blank ($4212 bit6), then **forces blank early ($2100=0x80) to extend vblank DMA time**, does frame-parity work ($7C&1: JSR D1:FE4C = a $CA21/$CA24-gated countdown via CE:EE6E, else JSL FD:FFFD), and seeds the mul/div regs $4202-06 from dp $77-$7B (D1:FE71).

## 2. WRAM battle regions (diff p000↔p600 + writer PCs)

- **$7E2D00-$7EACEB = the battle engine's working RAM**, zeroed at boot (CF:FB97). Matches the giant diff span $2D00-$ACEC.
- **$7E2600 (persists, field): character sheets, 0x50 B/char**: +0 char-id, +1/+2 flags, +3 curHP u16, +5 maxHP, +7 curMP, +9 maxMP, then stats; Crono `00 86 80 46 00 46 00 08 00 08 ...` (HP 70/70), Marle at $2650 (HP 65/65), Lucca $26A0, slot3 $26F0.
- **PC battle blocks $7E5E2D + seat*0x80** (seat 0-2): 0x50-byte copy of the sheet — loader FD:AE52: `LDA $AEFF,Y`(char-id, BMI=empty) → dest ptr from table **FD:A80B = 5E2D 5EAD 5F2D | 5FAD 602D 60AD 612D 61AD 622D 62AD 632D (ELEVEN entries: 3 PC seats then 8 enemy slots -- this line used to list only six)** → copy loop FD:AE7D-AE8B `LDA $2600,X / STA $0000,Y` (writer FD:AE83). So $7E5E30 = Crono curHP (70; dropped to 61 when GATO countered for 9 — observed pre/post attack).
- **Enemy battle blocks $7E5FAD + slot*0x80** (slot **0-7**, not 0-5 -- FD/B2A9's staging loop is `CPX #0060` over 12-byte records = 8 passes, and FD/B869 indexes FD:A811 = FD:A80B+6 by slot; GATO = slot 3 → base $7E612D): loader FD:B438: id from `LDA $AF0D,X`, record offset = id*24-id = **id*23**, then `LDA $CC4700,X`: rec+0/+1 → curHP $5FB0/B1,Y AND maxHP $5FB2/B3,Y (writers FD:B460-B475), rec+2 → $5FBF,Y, rec+3..7 → $5FCF+,Y, rec+8+ → the stat bytes at block+0x37 ($6164). Layout at $612D: +0 id (0x92), +3 curHP u16, +5 maxHP (0x4C/0x4C = **76/76**), +0x37.. stats `01 08 08 64 06 32 07 7F 04 04 04 04`. Empty slots: id FF, HP 1/1.
- **ROM provenance (byte-exact): enemy stats table $CC:4700, 23-byte records.** GATO = id 0x92 → $CC:541E = `4C 00 01 00 FF 00 00 00 01 08 08 64 06 32 07 7F 04 04 04 04 00 00 01` — HP and all 12 stat bytes match WRAM exactly. Id confirmed by the **enemy NAME table $CC:6500 (11 B/record)**: 0x92*11 → $CC:6B46 = "Gato" in CT encoding (A6 BA CD C8).
- **Staging** (built by FD:A982 chain): $7EAEFF+3 = PC seat char-ids (`00 01 FF`) copied from the active party $7E2980 (FD:B26C-B277); $7EAF0D+6 = enemy slot ids (`FF FF FF 92 FF FF`, writer FD:B2B4); counts $AEC5/$AEC6/$AEC7; aux $AF02/$AF15 (bit7=hidden, FD:B2C1-C6). Enemy source = the event-staged pack at **$7E29C4, 12-byte-stride records** (loop `ADC #000C / CPX #60` at FD:B2CD-B2D8; +1 byte BMI = empty slot; +2 read at FD:B2B7). Pack `B3 00 40 02` sat at $29C4 in the base state and is consumed at f221 by C0:0504.
- **Turn order**: $7EB163 (8 bytes) = shuffled order permutation (C1:808B at f374), $7EB16E = actor ids per queue entry (C1:80A1: `LDA $AF0D,X / STA $B16E,X`), $B1BE reverse map (FD:B29A), $B23A init FF (C1:809B).
- **Menu state**: $7E95DC = the Att/Tech/Item cursor row of the active window (0→1 observed on a single Down press — the ONLY WRAM byte >$2000 that changed). $CD02 = pause flag (START toggles it in the NMI, D1:E80C-E839), $CD03 = debounce; when paused CD:3E49 pushes sound cmd $F5 to $1E00/$1E01.
- **Per-frame tickers (1-frame diff pf1/pf2 + --writer)**: $7C = NMI frame counter (INX $7C at D1:E7E7); $CA20 = frame-sync, INC'd by the main thread (CD:3E7E), zeroed at NMI end (D1:E88D STA $7ECA20); $9E = HUD task flag (C1:007E / CF:E77D). D=$0500 dp page: $0520+n*0xC = anim-slot records ticked by FD:E3A9-E3CE (+4 tick INC vs +5 period, +3 counter; observed $0530/$053C cycling 0-7); dp $CE ($05CE) = BG-anim VRAM streamer accumulator (FD:E170-E18B: `ADC $7F04C0,X / STA $CE`, DMA ch7 feed from $7F04D0 table — the battle's chip-animation streamer). HUD upkeep counters (all in CF:E58A block): $A112 blink divider 12→1 (CF:E58D), $A4EF mod-62 (CF:E5AD), $233C = pulsing CGRAM gray ramp for the cursor highlight (0821→...→2104→0000, CF:E5DB), $96F1 (CF:E5F6), $9931 (CF:E73E), $A3D2 (CF:E7B2); $CE14 (CD:0653); joypad block $06B2-$06D5 by C2:84E4/85B3 (battle reuses the field's C2:8500 joypad reader). $7F3800-3DFF also becomes battle data.

## 3. The battle mainloop & interrupts

- **Interrupt vectors**: native NMI=$00:FF10 `JML $000500`, IRQ=$00:FF14 `JML $000504` (ROM 0xFFEA/0xFFEE) — WRAM trampolines. Field: NMI=C0:EA63, IRQ=C0:ECCC. Battle boot REWRITES them (D1:F1D7, from CF:FB65's JSL CD:0000): **NMI=D1:E77C, IRQ=D1:FE97**.
- **NMI D1:E77C**: re-entrancy guard $7F (lag path JMP D1:E891), MVN-saves DP $00-$2A to $7ECC65, force-blank + $2115, **JSL CD:0C95 / CD:0C89 = the vblank DMA queue drains (OAM/VRAM/CGRAM uploads)**, INX $7C, timed-effect counters $CCEB-CCED/$CA24, START→pause toggle ($CD02/$CD03, with SELECT-gated auto-unpause path E85B-E877), JSL D1:FE71 (mul/div seed), MVN-restores DP, clears $7F and $7E:CA20, RTI at D1:E898. ~One IRQ + one NMI per frame observed in the 40k-instruction trace (frames ≈ 10.7-12k instructions).
- **Main thread** (from btl_trace.txt segmentation + disasm): per frame CD:3E75 = `JSR CD:3E7D` (spin `INC $CA20 / LDA $CA20 / BNE` until the NMI zeroes it = wait-frame; also honors pause via CD:3E44's $CD02 gate) then **`JSL C1:0012` → C1:10E3 = the per-frame battle tick**: HUD/menu upkeep CF:E300 + CF:E58A blocks, enemy-AI poll (bank CC: CC:F06E/F071/F080/F11B hot in trace), timers FD:E1xx/E3xx, sprite-anim CD:0Axx-0Cxx + CE:F0xx, joypad C2:8480/8500, sound driver C0:2C00-2D80. Wrapper loop CD:0043: `STA $CD00 / JSR CD:3E75 / JSL CD:04AA / LDA $CCEA / BNE` (CD:04AA also runs CD:3B5F + pause-aware CD:3E44 + CD:04DF). Menu/action tasks run via C1:0080: `JSL CD:0036 (→CD:04A6→CD:3E44) / LDA $9E / BNE` — i.e. the action layer blocks on $9E while the per-frame chain keeps pumping.

## 4. HUD text: "Att./Tech/Item"

- **Strings (ROM)**: fixed-width 14-byte FF-padded records in bank CC: $CC:FA4A "Att.", $CC:FA58 "Tech", $CC:FA66 "Item", $CC:FA74 "Att.", $CC:FA82 "Comb", $CC:FA90 "Item" (CT text encoding: 'A'-'Z'=0xA0-0xB9, 'a'-'z'=0xBA-0xD3, '0'-'9'=0xD4-0xDD, '.'=0xE8, space=0xFF). ("Att." also appears in a menu text blob at $CC:4374.)
- **Renderer**: labels are drawn as map entries tile = 0x100 + text-code, pal2, prio, into the WRAM strip-staging row at $7E0D04+ (observed writers: CC:E4E6 clears at f291, C1:0509 and C1:07D5 write label text), DMA'd to the VRAM strip map w0x7800.
- **Glyph bitmaps (ROM)**: **the 2bpp font at $FF:8C60, 16 bytes/char, indexed by text code** (VRAM tile 0x1A0 'A' found byte-exact at $FF:9660 = base+0xA0*16; verified byte-exact for '.', 'T', 'a', '0'). The whole 0xA0-0xFF block is uploaded to BG3 chr words 0x5800+ (bytes 0xB000+) at boot, so map tile = 0x100+code needs no per-char rendering — it's a direct font, unlike the dialogue engine's variable-width tile compositor.

## 5. Repro commands (all from repo root, oracle copy ct_probe.exe)

- captures: `ct_probe.exe --peek saves/battle_re/gato_press_action.state out.raw --btnscript "100:8,0:N"` (N=292/392/592...; PEEK_SAVE for states; PEEK_ISOBG=0/1/2/4 for layer isolation)
- stat writers: `--monitor "6130:4,612D:1,5E30:4,5E2D:1" --from saves/battle_re/gato_press_action.state --input "100:8,0:592" --diff --writer` → f284 CF:FB9A clear, f288 FD:B475/B460/AE83
- boot timeline: `--monitor "0500:8,AEFF:3,AF10:1,B163:8,9E:1" ...` → f223 D1:F1D7, f286-289, f374
- mainloop: `--trace 40000 --from p600.state` (btl_trace.txt)
- damage probe: `--peek p600.state out --btnscript "0:20,100:4,0:476"` → $5E30 70→61 (GATO counter for 9); GATO's own HP unchanged over these runs (attack whiffed or 0-dmg — see open questions).

## Key addresses
- C0:18A7 JSL C1:0000 — the field->battle synchronous handoff (C0:2C41 = one tick of the field's layer scroll, fade C0:EC60 before; field re-init after)
- C1:0000 battle jump table: +0 boot->CF:FB65, +12 per-frame tick->C1:10E3, +9/+C HUD upkeep->CF:E300/CF:E58A
- CF:FB65 battle boot: zeroes DP $80-EA, JSL CD:0000 (transition+gfx, installs handlers), clears $7E2D00-$7EACEB (STZ loop CF:FB97), JML C1:8000
- D1:F1D7 installs battle interrupt trampolines at $7E0500/0504: NMI=D1:E77C, IRQ=D1:FE97 (field: C0:EA63/C0:ECCC; ROM vectors 00:FF10/FF14 JML $000500/$000504)
- D1:E77C battle NMI: DMA drains JSL CD:0C95/CD:0C89, frame ctr $7C, pause toggle $CD02/$CD03, clears frame-sync $7E:CA20, RTI D1:E898
- D1:FE97 battle IRQ: early force-blank $2100=80 (vblank extension), parity work D1:FE4C/FD:FFFD, mul-div seed D1:FE71
- CD:3E7D wait-frame spin on $CA20; CD:3E75 = wait + JSL C1:0012 (per-frame battle tick); C1:0080 = JSL CD:0036 while $9E (HUD task flag, set C1:007E, cleared CF:E77D)
- CD:09F1-0AA0 HDMA setup, 7 indirect channels, headers $7E:C867/C894/C8C1/C8EE/C91B/C948/C975: ch0 mode4 B=$2107 rewrites BG1SC-BG4SC (61/69/71/00 -> 78 78 78 78 at scanlines 160-207 = HUD strip at map word 0x7800 shared by BG1 bodies + BG3 text), ch4 TM 13->05, ch5 per-line $2130-33 gradient, ch6 BGMODE 09
- FD:AE52 PC battle-stat loader: $7E2600+charid*0x50 (0x50B sheet: +3 curHP,+5 maxHP,+7/+9 MP) -> $7E5E2D+seat*0x80 via ptr table FD:A80B {5E2D,5EAD,5F2D,5FAD,602D,60AD}; store FD:AE80
- FD:B438 enemy loader: id from $7E:AF0D+slot, offset id*23 into ROM $CC:4700 enemy-stats table -> $7E5FAD+slot*0x80 (+0 id, +3/+5 HP dup, +0x37 stats); GATO id 0x92 rec $CC:541E = 4C 00 ... (HP 76) byte-exact vs $7E612D block
- $CC:6500 enemy name table (11 B/rec): 0x92 -> CC:6B46 'Gato'
- FD:A982/FD:B24D-B2D8 staging: PC seats $7EAEFF<-party $7E2980 (FD:B274); enemy ids $7EAF0D<-event pack $7E29C4 (12B-stride records, consumed by C0:0504); counts $AEC5-AEC7
- $CC:FA4A/FA58/FA66/FA74/FA82/FA90 battle menu labels 'Att.'/'Tech'/'Item'/'Att.'/'Comb'/'Item' (14-byte FF-padded, CT encoding); drawn as strip-map tiles 0x100+code by C1:0509/C1:07D5 into staging $7E0D04+
- $FF:8C60 battle HUD 2bpp font, 16 B/char indexed by text code ('A'=FF:9660), uploaded to BG3 chr tiles 0x100-0x1FF (VRAM bytes 0xB000+); verified byte-exact A,T,a,0,'.'
- $7E95DC = Att/Tech/Item cursor row; $7EB163/$B16E turn-order arrays (shuffle C1:808B at f374); $233C CGRAM cursor pulse (CF:E5DB); $05xx dp-page (D=$0500) anim slots 0xC-stride ticked FD:E3A9+, dp $CE VRAM-anim streamer FD:E170-E18B

## Open questions
- The true ATB charge counter/decrement site is NOT pinned: $B163 seeds (05 0A 04 ...) are a static shuffle, none of the per-frame tickers reset at an action, and GATO idled 420+ frames with menus open (Wait-mode?); the window-pop cadence at boot is driven by the $9E task chain. Need a longer instrumented fight (hit GATO, watch $96xx-$A0xx per-actor HUD blocks with --writer at his action frame).
- GATO's own HP at $7E6130 never dropped in the attack runs (Crono's confirm-attack landed no damage — whiff or 0 vs his defense?); the damage-apply writer for the enemy block is therefore unobserved. Repro: longer battle with Marle attacks / crits, monitor 6130:4 --writer.
- Which event-VM op stages the $7E29C4 battle pack (B3 00 40 02) and the pack record semantics (+0 B3 = formation/pack id? +2 flags 0x40, +3 0x02) — the pack was already staged in saves/battle_re/gato_press_action.state and ct.py script 6 didn't surface a labeled battle op; need a pre-GATO state and a monitor on 29C4 during the event, plus the C0:0504 consumer context.
- How enemy id 0x92 reaches $AF10 given $29C4 is cleared at f221 (C0:0504 must latch the pack somewhere first — find the intermediate staging).
- The two-pass HUD label rendering (C1:0509 then C1:07D5 rewriting $0D04, lowercase-then-uppercase 'a'->'A') — window-open animation or draft/final pass?
- 'Comb'/second 'Att.'/'Item' records at CC:FA74-FA9E = dual-tech menu variants (inferred from adjacency only).
- GATO's OBJ graphics ROM source (enemy gfx/pose table feeding the 0x400-0x6FF VRAM upload) unexplored.
- HDMA strip band shows scanlines 160-207 with a 4-line revert at 208-211 in the sampled table, but the visible HUD extends to ~y223 — the header tables are rebuilt per frame (double-buffered bands at $BC85/$BE9B etc.); a per-scanline capture would pin the exact live band.
- $7F3800-3DFF battle region meaning + writer unidentified.

## C0/2C41 is the field's layer scroll, and it keeps running under the fight (2026-09-28)

Not a music cue (audio_commands.md sec. 3 refuted that). C0/024C's `JSR C0/0918` (at C0/0268) copies the field's object page
$0920-$1DFF to $7F:2000 -- over the script image, which C0/0304's `JSR C0/56D4` (032D) decompresses again on the way back --
and C0/2C41 (DP = $0100, DB = $7F) works on that copy: $7F:3415 is the field's $1D35 (bit 1 = BG2 drifts, bit 2 = BG3),
$3417/$3418 the BG2 speed ($1D37/$1D38, 4.4 a frame) added into the fractions $341D/$341E, the whole pixels onto the
position $346B/$346D ($1D8B/$1D8D) and into the battle's BG2 scroll $2C74/$2C76 (CD/0CC2 hands it to the arena); bit 2 the
same for BG3 ($3419/$341A, $341F/$3420, $346F/$3471 -> $2C78/$2C7A). The field side calls it once (C0/1895, right after
C0/024C); the battle's NMI once a frame (D1/E7E3 `JSL CD/0C89` = `JSL C0/0002` -> `BRL C0/2C41`, skipped with $CD02 like the
$7C count). And C0/0283's `JSR C0/0905` puts the copy back, so the field resumes from where the drift left it. MEASURED, the
attract's 0AD (saves/attract_cena_inicial.state, --monitor 7F3415:12,7F3469:10,7E2C70:12 --writer): the copy at f1744
(C0:0927) holds 02 02 20 10 and 025C/012E, then +2/+1 every frame (C0:2CD2/2CD6) -- Zeal's starfield drifting behind Flea.
The port kept the copy aside and never ran the routine (the starfield stood still for ~520 frames, the audit's item 2);
battle_nmi.c battleFieldScrollTick is it now, and the arena reads the field's layer offsets from the copy while the fight runs
(field.c, CtSceneLayerOffsetsOf).

## The fight's NMI starts on the third tick

The module's tick 1 is the field's C0/1895-18A4 (after C0/024C's staging, the entry frame): `JSL C0/2C41 / LDA #80 /
TSB $53 / JSR C0/00DE / LDA #80 / TRB $53 / JSR C0/EC60`: the layer drift, then FD/C2C1 (which flips $0153 bit 0) and
FD/E39C, under the field's own NMI. Tick 2 is C1/0000's first frame: D1/F1B0 installs the fight's NMI D1/E77C and IRQ
D1/FE97, zeroes $7C (D1/F253) and drifts once (D1/F1D7 `JSL CD/0C89`); its NMI is still the field's. Only from tick 3
does D1/E77C run ($7C++, the drift, the bank-CD service's FD/E39C). Measured on the rule's cartridge entering the 07D
fight (`--monitor 7E0520,7E007C,7E0153,7E0500 --writer` from fr/rule_s6452): c6610 `$0153 = 01 (C0:18A4)` and colour
record 0 stepped (FD:E3B3); c6611 the vectors (D1:F1D7), `$7C = 00 (D1:F256)`, the record not stepped; c6612 `$7C = 01
(D1:E7EC)` and the record stepped. Running the fight's NMI from tick 1 puts $7C two ahead for the whole fight (CD/0B16's
shake indexes C0:FE00 with it), the colour records one step ahead, and leaves $0153 at 00, so the field's IRQ never
takes the tiles after the return.

Both early NMIs are the field's C0/EA63, which reaches C0/EC15 `JSL C2/8002` whatever $0152 says: the pad latch and in
it C2/85AE, the play clock. From power-on into the 0AD fight (`--monitor 7E0400 --writer`, `--hookpc` C2/85AE / C0/1770
/ C0/1890 / C0/18A4 / C0/18A7) the clock ticks at the head of each of the four iterations after op D8 (op D8's, C0/1770's
bit-5 half, the iteration it returns into at C0/00A7, C0/188C's staging that waits at C0/18A4), the last in the frame
D1/F24D zeroes $7E; none from tick 3 on until the band's seed. C0/0C70 seeds the $01F8 cursor from that clock
(field_f8_cursor_play_clock.md).

From tick 3, D1/E7DA `JSL CD/0C95` = `LDA $7E / ASL / TAX / JSR ($0C83,X)`: with $7E = 1 or 2 that is CD/088D, the
service that ends in `JSL C2/8002` (CD/091A with $CD02 set, CD/09C6 without). $7E is 0 (CD/09F1, no latch) until the
boot's C1/0034 `JSL CD/0003` (CD/0399 `LDA #01 / STA $7E`), which lands the frame before the band's seed (CD:0512). The
rule's 0AD fight from c3898: $7C++ from f5, $7E = 01 at f34 (CD:039D), `$CA1E = FF` at f35 (CD:0512) and the first
C2:85BC tick at f35.

## The exit tail's NMI (D1/F4C0)

CD/043E `JSL C0/000B` (C0/1BE6's upload of the field's sample set) and CD/0444 run inside the battle, so its main loop
sits in the SPC handshake while its NMI keeps coming. That NMI is not the fight's: CD/0418-0420 install D1/F4C0 before
the upload. D1/F4C0 (romdis.py 11F4C0) uploads the CGRAM page from $7E:2200 (CD/09CE), runs C0/0005 -> C0/0AFF (FD/C2C1
twice with $53 bit 7, FD/C1EE: the field's HDMA tables and channels), INIDISP from $45, the scrolls from $2C70..,
`JSL CD/0C89` -> C0/2C41 with no $CD02 gate, and `JSL FD/FFF7` = FD/E39C (the objslot records), and has no `$7C++`.
Measured on the 0AD fight (`--hookpc` + `--monitor 7E2C74:4`): C0/1BE6 at c4306, CD/0444 at c4321, C0/18B9's ack at
c4322, and $2C74 += 2 every frame from c4306 through c4322 (C0:2CD6), the ack's own frame included. The 0AD tail's
`--cputrace` shows C0:0AFF, C0:2C41 and FD:E39C once in each of its seven frames; in the 07D fight $7C holds 9D from
c7280 to the ack while the field's colour records at $0520 step every frame.

Only that (2026-11-18, the picture-audit triage's rank 2): D1/F4C0 reaches none of the fight NMI's service -- no CD/0650
`INC $CE14` (the message strip's half by parity), no half upload, no CD/08A4, no D1/E7AF or CD/08B8-08EA latches, no OAM
DMA. And CD/09CE's stores are ABSOLUTE (`STZ $4377 / STZ $2121 / ... / LDA #80 / STA $420B`) while D1/F4C0 never sets DB:
under CD/0428-0436's fade poll and CD/044A's wait DB is $7E, so they land in WRAM $7E:2121 / 4370-4377 / 420B and CGRAM
keeps the shipped page; only an NMI taken inside C7 (DB = 0, the chain's uploads) ships it -- the same rule as its
`STA $420C`. The port ran the whole fight NMI head on each tail frame: an odd count flipped `$CE14`'s parity and every
later typed box revealed its halves on the other frames (leg 67 f16200 / f20100, leg 51 f3900). battle.c
CtBattleTailFrame(h, db0) now does D1/F4C0 alone (field-picture-exit-tail-nmi-is-d1-f4c0-vs-cartridge).

### The tail's picture (2026-12-22)

What the tail's NMI does with the HDMA is on the screen too, not only in the SPC's clock (battle_ai_interp.md, "The exit's
chain"). D1/F4CE clears it with a long store; D1/F4E2 `JSL C0/0005` builds the field's tables, points the channels at them
(FD/C1EE, bank $7F, the set `$0153 & 0F` names) and returns `$28`, the field's mask; D1/F4E6 `STA $420C` is absolute:

* **An NMI inside C7 (DB = 0, the chain's uploads): the field's channels run**, lines 0-210 (the V-IRQ D1/FE97 stores 0).
  They write the map bases, the three scrolls, TM / TS / TMW / TSW, window 1's edges, CGADSUB and COLDATA ($2107, $210D,
  $210F, $2111, $212C, $2126, $2131). **None writes CGWSEL, WOBJSEL or the other window selects**: the fight's stay.
* **An NMI under CD/044A's wait (DB = $7E): no HDMA**, and the registers hold what the last line left -- the HDMA's own.
  INIDISP (D1/F4ED, `$45`) and the six scrolls (D1/F4F8-F545, `$2C70-$2C7B`) are the NMI's long stores: they reach the PPU
  on every tail frame, whatever DB is, and BG3's scroll starts each picture from `$2C78` / `$2C7A`. That is the poll's
  frames before the song (CD/0428-0436) and one frame after it (CD/0446).
* The ack follows; the next NMI is the field's, which writes $2125 and $2130 itself (C0/EC28, C0/EC3A).

The fight's own scroll records ($BC89 / $BD09 / $BD89) are out of it too: CD/06B4 is the fight NMI's, so from the first tail
frame they stand as the last service filled them while C0/2C41 goes on moving `$2C74`-`$2C7A`. A room whose BG2 drifts
(`$1D35` bit 1 with a speed) shows it. MEASURED, the demo's 0AD (2026-12-26): records 0568 / 02B4 from f4198 on, the counters
056A / 02B5 .. 0580 / 02C0 on f4199-f4210; every cartridge picture has the starfield at the counters. CtBattleLinesFill
takes the scrolls of those frames from the field's channels over `$2C70`-`$2C77`; read from the fight's records, the difference passed for a shake of BG2 alone and held the stars for
12 pictures. Rooms with fights and a drifting BG2 at their first second (`$1D35`-`$1D3A` read in the port, 235 rooms):
064 065 06B 07E 0AD 16A 16B 179 1A0 1A6 1A7 1C1 1D3. Check: attract-0ad-fight-exit-the-sky-goes-on-vs-rule-cartridge.

So a room whose colour math stands in a window gets it over the whole screen while the song uploads. MEASURED on the
rule's cartridge, playthrough leg 137v (loc 10C, the Mother Brain): `$0BE0` = 17, COLDATA (8,8,0), the beam's shape in
channel 5's edges; in the field CGWSEL and WOBJSEL keep it to the beam. After her fight f11024-f11037, 14 pictures, are
yellow all over (50188 px against the port's): WOBJSEL = 00 and CGWSEL = 02 are the fight's. The first 13 are the upload's
frames, the last the CD/044A wait's. Their NUMBER is the SPC handshake's (C0/1BE6; battle_exit_fade_poll.md: the port's
upload is 14 frames on this exit, so its field comes back a frame later); the colour is register state.

The port: CtBattleTailFrame sets `gBattleTailHdma`: 2 on the poll's frames (CtBattleLinesFill runs no channel: the registers its
last picture left, BG3's scroll from the words the NMI stored), 1 with DB = 0 (it walks the field's tables through the bits
of `$28` instead of the fight's, and the arena's bake takes TM / TS and CGADSUB from the same place, field_nmi.c). Leg 137v
f11004-f11042 are the cartridge's, 0 px. **The port draws no picture of the one CD/0446 wait after the song**: its upload is a
frame longer than the cartridge's here, and the frame that would show the wait is the ack's, drawn as the field
(field_frameloop.c). So the f11030 check proves the frames inside C7, and the last yellow picture of the cartridge falls on
the port's last upload frame.

## The field's page under the fight: cleared by the stager, given back at the return (2026-12-25)

C0/0918 copies the field's `$0920-$1DFF` to `$7F:2000` at the entry and C0/0905-0914 copies all of it back at the return. In
between, the stager CC/E2E4 clears `$1D00-$1DFF` (CC/E2FD-E309 `TDC / LDX #00FF / STA $1D00,X / DEX / BPL`) and the fight uses it:
the feet `$1D0C-$1D16` / `$1D23-$1D2D`, the OAM compose's lists. The window wave's switches `$1DF9` (BG3) and `$1DFD` (BG2) go with
the page, so the exit's tail (D1/F4E2 `JSL C0/0005`, FD/C2C1) builds the field's tables with ONE scroll a layer, from the fight's
counters. The port gave the page back whole but never cleared it: battleBootPalettes does now, in three stretches, because the
port seats the feet at the entry, before this point (the ROM clears, then seats: CC/E944-E95D).

MEASURED on the rule's cartridge, Death Peak's blizzard (loc 0F6, `$1DF9` = 1; fx_death_peak_snow), running away:

* `$1DF9` = 00 from CC/E308 to C0/0914, frames f215-f995; the page is the cartridge's on f996-f1003 after the return.
* HDMA a frame of the exit's upload: the cartridge 13,964-14,328 (the frames read), the port 14,112 now and 20,872 before (the
  wave's bands, which the cartridge does not build there).
* The hand-back: the cartridge f996, the port f996 now and f997 before. The wave's phase `$1DFB` stands still from the entry to the
  hand-back while the snow's scroll goes on, so one frame puts every flake elsewhere (~20,000 px a picture).
* Four fights won there (the enemies' HP at 1, A pressed from f300, f306, f313, f321): the pictures after the return are the
  cartridge's in three. From f300 the port hands back a frame EARLY (`$1DFB` = FD on f2063, the cartridge's f2064), where the old
  price landed on the right frame by compensation. Those pictures match the cartridge's at no lag, because wave and scroll stand a
  frame apart from each other; the next lines say why that is the return's frame and nothing else.

The wave against the scroll. The scroll is `$7F:346F` / `$7F:3471`, the entry copy's `$1D8F` / `$1D91`: the battle NMI's C0/2C41
(D1/E7E3 `JSL CD/0C89`; C0/2DAA stores it) steps it -1 / -2 on EVERY frame, the song's wait included, up to the hand-back's. The
wave's phase is the copy's `$1DFB` (`$7F:34DB`): nothing steps it between the entry and C0/0914, which gives both back. From there
the field steps the two each frame again. So their distance is how long the fight took. Read on the cartridge at the hand-back,
`$1DFB` = FD every time (04, less 8 from C0/9766-976C, plus 1 from the table's build):

| the cartridge returns on | f2060 | f2064 (two fights) | f2066 | f2068 (three) | f2073 |
|---|---|---|---|---|---|
| `$1D8F` / `$1D91` | F70A / EE14 | F706 / EE0C | F704 / EE08 | F702 / EE04 | F6FD / EDFA |

The port gives F70A / EE14 on f2060, F702 / EE04 on f2068 and F707 / EE0E on f2063: the same line (`$1D8F` = F70A - (f - 2060)).
Any distance is one a fight can end on; the port's is another fight length, a frame shorter. Before the fix the port had the same
mechanism, and a distance a frame off wherever it returned a frame late: the run away, f997 for f996.

* The song's JSL ends on line 179 on the cartridge and 162 on the port, in the same frame of the run away: ~23,000 master cycles
  short of 12.1 million. The chain then ends on line 227 against 216, on either side of the vblank: 36 frames of upload against 35.

BY SIZE, not measured here: that shortfall is the one of battle_exit_fade_poll.md sec. 3 (the exit's restore, ~-720 master cycles a
frame, an exit without a wave: 33 frames x 720 = 23,760), the uploads' pace the user decided not to reproduce (2026-11-07).

PROOF THAT IT IS THE RETURN'S FRAME AND NOTHING ELSE (2026-12-26). The same binary, the five fights again, with the port's sound
processor fed the cartridge's own stores (CT_APUTAPE, the clock of tools/playthrough.py `cmp --clock`). The hand-back's frame,
`$1DF9` = 01 again:

| the fight | cartridge | port, its own clock | port, the cartridge's clock |
|---|---|---|---|
| run away from | f996 | f996 | f996 |
| won, A from f300 | f2064 | f2063 | f2064 |
| won, from f306 | f2068 | f2068 | f2068 |
| won, from f313 | f2060 | f2060 | f2060 |
| won, from f321 | f2068 | f2068 | f2068 |

`$1DFB` and `$1D91` there are the cartridge's in all five. Won from f300, pictures f2070-f2110: 0 of 41 the cartridge's on the
port's clock, 41 of 41 on the cartridge's. Playthrough leg 135 the same: control comes back on the port's f5312, the cartridge's
f5313; its end picture is 0 px on the cartridge's clock.

THE PICTURE AT THE CHANGE (f997 run away from, f2065 won from f300). The picture of the hand-back's own frame N is equal (f996, f2064).
The next, N + 1, is the cartridge's last picture OF THE FIGHT: the frame N's NMI is still the fight's, and what it uploads is on the screen
a frame later. MEASURED, the registers its PPU drew with (PEEK_LINES, BG3 of the snow, h / v): f996 821 / 618, f997 820 / 616, f998
823 / 612; f2064 777 / 530, f2065 776 / 528, f2066 779 / 524: N + 1 goes on with the fight's step (-1, -2), N + 2 is the field's first. The port
draws the field on N + 2's number less two, the fight on its number less one (battle_picture_lags.md: a fight's pictures are a frame
nearer than the field's, in every fight), so the two pictures meet and the port goes from the fight's N straight to the field's
first. Every picture the port shows f990-f1002 is the cartridge's, whole and in order; the one it does not show lasts one frame. No register,
no tile and no state of it is wrong: it is the host's distance to the screen, not a drawing, and it is not the page's nor the snow's. Main has it
without either: at 3756a86b, Magus felling the party, the pictures stand at port -1 to f1000 and at -2 from f1001, and
`battle-picture-seq-party-falls-return-vs-cartridge` pins them; at the entry it is the other way round (port -2 to f172,
-1 from f173, one picture shown for two frames).

What the fight writes in the page and the port does not keep there: `$1D7F,X` (the cells' byte count, CC/E962 and CC/EA7E; the
compose reads it as `$1D73,X`), and the compose's own work: the sort list `$1D8A` / `$1DA1` (CF/E87B-E8A3), `$1D2E-$1D4C`, `$1DC5`,
`$1DC9`. Who reads them, MEASURED: every CPU read of `$1D00-$1DFF` on the cartridge during the fight run away from and one won. Bank
CF alone reads them, the OAM compose that writes them (D = 0000 or 1D00). The other readers take the feet, which the port keeps
(C1, CC, CD; D = 0000), and `$1DF9` / `$1DFD` in the exit's tail (FD/C32B, C4B5, C52E, C887; D = 0100). Once the compose has
stopped, no read of those bytes is left before C0/0914 puts the field's over the page. Statically: the battle's banks give D
the constant 1D00 at CF/E83E, CF/EE9D and CF/EFAD only; their other constants are 0000 and D1/F10C's 0A00, which do not reach
the page's bytes through an 8-bit operand; the values taken from a register or the stack are covered by the measurement alone.
The port's compose keeps its lists in C.

Rooms where it shows: `$1DF9` is loc 0F6's and loc 1D0's (no fight there: Spekkio's is loc 1D1), `$1DFD` loc 0AC's alone, set
after Magus's fight. Check: battle-picture-seq-snow-after-a-fight-vs-cartridge.

## The palette pages at the entry: two copies, each on its frame (2026-11-16)

Entering a fight the base page `$7E:2000-$21FF` is copied onto the live page `$2200` twice.

1. THE FIELD'S STAGING. C0/038F = `JSR C0/039B / JSR C0/041A / JSR C0/04ED / BRL C0/066D`; C0/039B copies the two
   collision windows (C0/03A4-0407) and ends `0409 LDX #2000 / LDY #2200 / LDA #01FF / PHB / MVN $7E,$7E / PLB / SEP #20 /
   RTS`. It runs in the iteration that waits at C0/18A4 -- the module's tick 1 in the port's frames -- before that
   iteration's C0/00DE (FD/C2C1, FD/E39C).
2. THE BOOT'S STAGER. C1/0000 = `JML CF/FB65`: `STZ $9E / $9F / $A0 / $98CA`, `$EC`, `JSL CD/0000` (= `JSL D1/F1B0`, the
   module's init -- and in it the song's upload), then the WRAM clears (`$2D00..$ACEB`, `$80..$EA`), `$A5E3`, `JML
   C1/8000` .. C1/0023 `JSL CC/E2E4` (the stager: CC/E6B7 / E6C6 / E6D5 the base page's boot colours, CC/E6EC the copy,
   CC/E710-E753 the weapon colours on the live page), C1/0027, C1/002A, C1/002D `JSL CC/ED87` (CC/EF07 `$999F`, `$235A`,
   `$237A`). Everything from CF/FB92 on is AFTER the upload.

MEASURED on the rule's cartridge, playthrough leg 51 (the factory; frames of the leg; `--monitor 7E229E:2,7E2298:2,
7E0117:1 --writer` from the state cut on f570, and the cells of both sides):

    f581  $0117 = 21 (C0:3AA8, op D8)        f582  $0117 = 01 (C0:177D); $229E = F106 (FD:E475, the colour record)
    f584  $229E = B607, the base's (C0:0416: the staging's copy)
    f585  $CA25 = 08 (D1:F295), $7C = 00: the module's init          f586  $7C = 01; the record's step (B607 again)
    f590 F106, f594 0C02, f598 4701, f602 0C02, f606 F106, f610 B607, f614 F106, f618 0C02 -- every four frames
    f622  the record writes 4701 and the stager's copy puts B607 back; $2010 = 0000 8314 514A FF7F (630C C618 9C73 before),
          $235A = FF7F DF02 C90C (3C6B 343A D65A), $237A = FF7F 2B7E 0310 (9415 181E FF32), $999F = 47 19 FF 7F (80 x4);
          $98CA = 01 .. 04 on f622-f625
    f626  the band's seed ($CA1F = 17); $229E = 0C02 (the record)

The port made ONE copy -- CC/E6EC's, in CtBattleBegin, with the boot's other palette stores -- at the entry (its f583):
close to the staging's (a frame early: 304 px on picture f585), nothing on f622 (the record's 4701 on pictures
f624-f627, 300 px each: the room's lights), and the boot's colours 13-15 of OBJ rows 2 and 3 under the field's sprites
through the whole upload (not on screen in leg 51). battle_boot.c: battleBootPalettes (the stager's and CC/ED87's stores) runs
at the end of the tick `battleBootResumeFrame` -- the band's arm - 4 under the rule -- after that frame's colour
records; the staging's copy is on tick 1, before them. Leg 51 f584-f640, every frame: 0 px.

Checks: leg-window-fight-boot-palette-copies-land-on-their-frames-vs-cartridge,
field-picture-fight-staging-puts-the-base-palette-back-vs-cartridge,
field-picture-fight-boot-palettes-wait-for-the-upload-vs-cartridge.

OPEN (data only, nothing on screen found): CtBattleBegin still makes the REST of the boot's work at the entry -- the
WRAM clears and every store of CF/FB92-C1/0034 -- where the cartridge makes it after the upload (`$999F` 00 from f583
in the port, 80 to f621 on the cartridge; `$7E` reads 01 on f603-f624 where the cartridge's is 00), and the staging itself
(C0/024C) at the consumer's frame, one before the cartridge's (`$7C` = 00 on f583 for f585). Splitting the boot at the
upload is the structural fix.

## Source notes (moved out of the source, 2026-12-10)

Detail that stood as comments in `src/core/battle/battle.c`; the code keeps the ROM reference and points here. Each entry is
the comment as it stood.

* **(0) FD/B2DE, the demo battle's character sheets (`battleStage`, src/core/battle/battle.c).**

      (0) FD/B2DE, the demo battle's character sheets -- the first call of the boot's staging (C1/FA8F
      `JSL FDB2DE`, then C1/FA93 `JSL FDB22E` = (i)/(ii) below). `LDA $2989 / BIT #20 / BNE`: a battle whose
      flags byte has bit 5 (the attract's) does not fight with the party's own sheets:
        FD/B33F  STZ $AF1D / LDA #03 / STA $AEC5 / copy CC:0000..022F -> $2600..$282F (the eight base sheets)
                 / $2400,X := X for X in 0..01FF (8-bit A: 00..FF twice)
        FD/B2EC  X = FD:[B99C + $29AC*2]; for each of the 8 sheets (Y += $50): $260B,Y = $260E,Y = $23,
                 $260C,Y = $80, and four 16-bit words from FD:X -> $2603/$2605/$2607/$2609,Y (HP cur/max, MP cur/max)
      No writer of $29AC is known (read only, at C1/B743 and FD/B2EC); it reads 00 in the attract.

* **The staging's clear span and the shadow's attribute bytes.**

      The span includes $AE91..$AE9B, the action-command bytes CC/F156 turns into the script's roles. An
      item's roles 1/2 read this clear: no item path writes $AE97/$AE98 (the writers are C1/8D1F, C1/BFC8,
      C1/9A77/A086/A2CE and C1/C76F/D6C3), so they stay 00.
      The two bytes CF/EA8A ORs into the ground shadow's OAM attribute: CF/FBAE `LDA $2989 / AND #10 / ORA #20
      / STA $A5E3` (the OBJ priority) and CC/E37D `LDA #02 / STA $9F46` (palette 1). Not ported: CD/1B90's
      `EOR #08` that flips it to palette 5 inside an effect program.

Detail that stood as comments in `src/core/battle/battle.c`; the code keeps the ROM reference and points here.


* **The seats' formation points, CE941-CE978** (Y = 0..2, X += 5), for every seat, present or not: $1D0C,Y = $96A4,X
  << 4 + $96A6,X and $1D23,Y = $96A5,X << 4 + $96A7,X (CE944-CE95D), $1D7F,Y := 0F (CE960), $A4DC,Y := $96A8,X
  (CE965), $96DB,Y := 0 (CE96B). The bytes in $1D0C..$1D7F are not written by the port there. They sit in the field's
  page $0920-$1DFF, which the ROM parks at $7F:2000 (C0/0918) during the battle, but the port's field still renders
  from the live $7E ($1D0C is its camera box). The port keeps a combatant's $1D0C/$1D23 in h->mvLiveX/Y;
  battleMoveInit stages every seat there (an absent seat's formation point included, which program op AF reads).

Detail that stood as comments in `src/core/battle/battle.c`, verbatim; the code keeps the ROM reference and points here.

* **battleBootPalettes (CC/E6B7, CC/EF07)** (`src/core/battle/battle.c`):

  ```
  The boot's palette writes, in ROM order. They are the stager's (C1/0023 `JSL CC/E2E4`: CC/E6B7-E753) and C1/002D's
  `JSL CC/ED87` (CC/EF07-EF33), and the boot reaches C1/0023 only after CF/FB8E's `JSL CD/0000` returns -- that is, after
  the song's upload (C0/1BAB's `JSL C7/0004`) inside the module's init. Through the upload the pages are the field's:
  the fight's NMI keeps uploading the live page and FD/E39C keeps stepping the room's colour records on it.
    E6B7  $2010..$2017 := $FF:9C68..6F      E6C6  $2018..$201F := $FF:9C70..77   (OBJ-less row 0, colours 8..15)
    E6D5  $213A..$213F := $FF:9E0A..0F      (OBJ palette 1, colours 13..15)
    E6EC  LDX #01FF / LDA $2000,X / STA $2200,X / DEX / BPL -- the whole base page onto the live page
  so a PC's battle row is the field's own row for that seat's slot (the loader's colours 1..12, and C2/8358's
  weapon colours on the base page), and the live page gets the weapon colours again from the ROM below. The
  palette is the seat's, not a per-character table.
  MEASURED on the rule's cartridge, playthrough leg 51 (the factory's fight; the module's init on f585 -- `$CA25` -- the
  band's seed `$CA1F` = 17 on f626): `$2010` 0000 630C C618 9C73, `$235A` 3C6B 343A D65A, `$237A` 9415 181E FF32 and
  `$999F` 80 80 80 80 -- the field's -- through f621, and the boot's values (0000 8314 514A FF7F / FF7F DF02 C90C /
  FF7F 2B7E 0310 / 47 19 FF 7F) from f622; the room's colour record steps `$229E` 0C02, F106, B607, F106, 0C02 every
  four frames through the upload and writes 4701 on f622, where the copy puts the base's B607 back (0C02 again on
  f626). The port made every one of these writes in CtBattleBegin, at the fight's entry: the record's 4701 stayed for four
  pictures (300 px each, the room's lights), and OBJ rows 2 and 3 had the fight's colours 13-15 under the field's
  sprites through the upload.
  ```

* **the fight's common OBJ sheet (CC/EE8C)** (`src/core/battle/battle.c`):

  ```
  CC/EE8C-EECB, in the same JSL CC/ED87, before its palettes: the fight's common OBJ sheet into the wiped mirror --
  sixteen 2bpp tiles `$D1:4C80` (16 bytes each, then 16 zeros: `LDA #10 / STA $80`, EE97 `LDA $D14C80,X / STA $2F00,Y`
  x 16, EEA8 `TDC / STA $2F00,Y` x 16) at $7E:2F00-$30FF, then `$D1:3900` x $800 (EEB7 `LDA #40 / STA $80`, 32 bytes a
  pass) at $7E:3100-$38FF. The boot NMI's step 3 (CC/E1B0, `$98CA`) ships $7E:2D00 x $0C00 to VRAM word $1800: OBJ
  tiles 180-1DF (field.c fieldBootObjSheet). MEASURED on the rule's cartridge, playthrough leg 111 (Mt. Woe, the fight
  booted on f8131: PEEK_WRITEWATCH=2D00:C00 -- CF:FB9A's clear, then CC:EE9E / CC:EEAC 256 stores each and CC:EEC6
  2047 on that frame; `$98CA` 01 02 03 04 on f8131-f8134 and VRAM $1800-$1DFF = $7E:2D00.. from f8134).
  ```

* **the boot's preset base (D1/F290)** (`src/core/battle/battle.c`):

  ```
  D1/F290 `LDA #08 / STA $CA25`: the preset base of the V-IRQ's service (D1/FE5E `LDA $CA25 / ADC $CA22 / ADC $CCEC /
  JSL CE:EE6E`), which runs whenever the request counter `$CA24` is not zero -- and the init leaves `$CA24` alone (D1/F1F7
  is `STZ $CA23`), so the field's leftover there is a request on the boot's first IRQ. MEASURED on the rule's cartridge,
  playthrough leg 51 (the fight from f585): `$CA24` / `$CA25` = 3A / 29 before it (the field's tilemap builders'),
  `$CA25` = 08 on f585 (D1:F295) and the service installs preset 09, the closed band's tables (`$C867` = 70 85 BC ..).
  Without the store the port installed preset 29 + 01 = 2A -- thirty bytes of something else as HDMA headers: the top 88
  lines of the room torn for the boot's 38 pictures (5774 px each).
  ```

* **the HDMA data blocks (D1/F2C2)** (`src/core/battle/battle.c`):

  ```
  D1/F2C2-F37A, the same routine's HDMA DATA blocks -- the bytes the nine preset tables point channels 4/5/7 at:
    `LDX #7878 / STX $BE9B / STX $BE9D`, `STZ $C863 $C864 $C865`, `LDX #0000 / STX $BE9F $BEA3 $BEA7 $BEAB $CA02 $CA06
    $CA0A $CA0E $CA12`, `LDX #FF00 / STX $C151 $C153 .. $C15F` (the top window records), `STZ $C861 $C862`,
    `$2A21 bit 0 -> LDA #FD / STA $CD46`, `LDA #09 / STA $C14F / STZ $C150`, `LDX #0077 / STX $BEA1 $BEA9`,
    `LDX #FFDF / STX $BEA5`, `LDX #FF27 / STX $CA04`, `LDX #00D7 / STX $CA08 $CA0C`, `LDX #000D / STX $CA10`,
    `LDX #00BD / STX $CA14`, `LDX #0505 / STX $C02B $C02D`. (D1/F2D5 JSR D1/EA01 and D1/F2DD's objslot pass: below.)
  ```

* **the per-line scroll buffers** (`src/core/battle/battle.c`):

  ```
  The per-line scroll buffers the HDMA channels 1-3 read:
    C0/06CE-0712 (the field side of the transition): $2C70..$2C7B := the six scroll counters $1D87..$1D91
    CD/0CC2-0CF0: for X < $80 step 4 -- $BC89/$BC8B := $2C70/$2C72 (BG1), $BD09/$BD0B := $2C74/$2C76 (BG2),
                  $BD89/$BD8B := $2C78/$2C7A (BG3): the arena lines' scrolls
    D1/F388-F3C2: for X < $C0 step 4 -- $BEAB := 0, $BF6B := 0, $BEAD := v, $BF6D := v - 0098; v = FFFC for 19
                  lines, then +4 every 12: the HUD band's BG3 lines
  (C0/06CE-0712 stores each counter twice, `STA $7E2C5A / STA $7E2C70` .. `STA $7E2C64 / STA $7E2C7A`: the copy at
  $2C5A-$2C65 too. CD/0CA1-0CBF, the stager's head: the arena's map bases for channel 0, `$BC85 := $2C56`,
  `$BC86 := $2C57`, `$BC88 := $2C59`, and `$2A21` bit 0 clears $BC86's bit 0.)
  ```

* **the init's HDMA staging** (`src/core/battle/battle.c`):

  ```
  ...and the same routine's HDMA staging:
    D1/F1DF `LDA $EC / AND #01 / STA $CCA1 / STA $CA21 / STA $CA22`   the band layout (D1/FE4C compares the two)
    D1/F1F1 `STZ $CA17`                                                 no tilemap upload pending
    D1/F3C4 `LDA #00FF / STA $C161,X / STA $C4E1,X` for X < $380      both window buffers: every line empty
    D1/F3D8 `STZ $BB05,X` for X < $180                                  the per-line colour-data records
    D1/F3E2 `LDA $2030,X / STA $CCEE,X` for X < $10                    CGRAM words 24-31 saved (BG3 palettes 6-7)
    D1/F3F4 `LDA #08 / JSL CE:EE6E`                                     the boot preset
  ```

* **the effect machine's clears (D1/F1EE)** (`src/core/battle/battle.c`):

  ```
  D1/F1EE-F244, the same run's effect-machine clears (TDC / TAX, then STZ / 16-bit STX 0000): $CA16 $CA23 $CD23
  $CCB0 $CD29 $CD2D $CCB8 $CCC0, $CCA4..$CCAF, $CD2E $CCE5, $CD07, $99D2/3, $CD0A/B, $BB01..$BB04, $CD0C $CE11,
  $CAD3, $7C/$7D (the NMI counter CD/0AEE and the window buffers' parity count from here), $CD44/5, $CDC7/8,
  $CD3C $CD43. (The HUD band's and the NMI's own bytes of the run -- $7E $7F $CA25 $CD27 $CE0A..$CE19 -- are not
  taken: the port's band keeps its own staging.)
  ```

* **the objslot pass (D1/F2DD)** (`src/core/battle/battle.c`):

  ```
  D1/F2DD-F2F6, the objslot pass: unless `$2A21` bit 1, each of the first eight palette-effect records whose range
  starts in the OBJ palettes (`LDA $0521,X / BPL`) is switched off (`STZ $0520,X`) -- a field effect on a sprite's
  colours does not run on into the fight; the BG records go on. MEASURED on the rule's cartridge, playthrough leg 117
  (Kajar, the fight from f18437): record 1 (`$052C` = 50 A0 0F 08 .., a mode-5 fade on OBJ palette 2) reads 00 from
  f18441 and the palette stays as it is; records 0, 2 and 3 (ranges 38, 28, 62) run on. The port faded the statue's
  palette to 18/31 and back (676 px a picture, f18441-f18496).
  ```

Detail that stood as comments in `src/core/battle/battle.c`; the code keeps the ROM reference and points here.

* **C0/2C41 under the battle, per axis (`battleFieldScrollAxis`).** C0/2C41: the field's layer scroll, still running
  under the battle (disasm/notes/battle_boot.md, "C0/2C41 is the field's layer scroll"). D1/E7E3 `JSL CD/0C89` -> `BRL
  C0/2C41` with DP = $0100, DB = $7F, on the copy of the field's $0920-$1DFF that C0/0918 left at $7F:2000: $7F:3415
  bit 1 = BG2 drifts, bit 2 = BG3. Each axis: `ADC` the 4.4 speed into the fraction; the whole part (`LSR` x4, of its
  negation when negative) onto the 16-bit position, which also goes to the battle's scroll word $2C74/$2C76 (BG2) or
  $2C78/$2C7A (BG3); the fraction keeps its low nibble (sign-extended by `ORA #F0` when negative, 0 when it is 0).
  Only BG2's X has the `BEQ` that skips a zero fraction whole (2C70). The first step is the field's (C0/1895, right
  after C0/0918), which is the port's first battle tick.
* **The entry's HDMA build runs with `$53` bit 7 set (C0/1899-18A0).** C0/1899 `LDA #80 / TSB $53`, C0/189D JSR
  C0/00DE -> FD/C2C1, C0/18A0 `LDA #80 / TRB $53`: the build of the fight's entry runs with $53 bit 7 set, so mode 0
  ends in the battle tail (FD/C401 / C95D: the scroll words of C0/0918's copy at $7F:3467) and NOT in FD/C5E2 / C732
  -- the wave's phase $1DFB does not step and this set's wave words stay the ones its last field build wrote. MEASURED
  on the rule's cartridge, playthrough leg 136 (Death Peak's snow, the fight from f804): $0153 00 -> 01 and $0158 78
  -> 79 on f804 with $1DFB held AD; the port's plain build stepped it to AE and rewrote the set's wave (19240 px on
  the boot's two pictures).
* **The boot's resume frame after the song's upload (`battleBootResumeFrame`).** The frame the boot's main thread is
  back from the song's upload (CF/FB8E's `JSL CD/0000` returns) and runs on to its next wait: the WRAM clears,
  C1/8000, the stager C1/0023 `JSL CC/E2E4`, C1/0299, C1/283D, CC/ED87. Under the rule it is the frame after the
  upload's last, four before the band's arm (the arm's `2 + apu + 3 + 1`: the NMI's step machine `$98CA` reads 1, 2,
  3, 4 on the four frames between -- leg 51, f622-f625, the seed on f626). Without the rule the eighteen setup passes
  are a frame each (sequence_table.md 11.10) and the stager's pass among them is CPU time: the first of them stands
  for it there.
* **C0/0409, the staging's page copy before the fight (`battleTickBody`, tick 1).** C0/0409, the tail of the field's
  staging C0/039B (C0/038F, in C0/024C): `LDX #2000 / LDY #2200 / LDA #01FF / MVN $7E,$7E` -- the whole base page onto
  the live page, in the iteration that ends at C0/18A4 (tick 1 here), before its C0/00DE steps the colour records.
  MEASURED on the rule's cartridge, playthrough leg 51 (`--monitor 7E229E:2 --writer` from f570): op D8's `$0117` = 21
  on f581, `$229E` F106 (the record's, FD:E475) on f582 and B607 -- the base's -- on f584 by C0:0416, the frame before
  the module's init (`$7C` = 00 on f585); the record's next write is f586. The port had no such copy: the boot's own,
  CC/E6EC (battleBootPalettes), stood in for it at the entry.

From `src/app/field.c` (the boot's OBJ sheet over the field's sprites).

* **OBJ tiles 180-1DF through a fight's boot.** CC/E1B0 ships `$7E:2D00` x $0C00 to VRAM word $1800 (battle.c
  battleBootPalettes: CC/EE8C fills the mirror) on the NMI at the head of the frame before the band's arm, while the
  field's OAM still stands. A field sprite on those names shows the sheet's tiles from there (blank ones, mostly), and
  after the fight too until the field's drain uploads its frame again (C0/CC78 -> C0/B1B2): the words stay in the field's
  VRAM. MEASURED on the rule's cartridge, playthrough leg 111 (Mt. Woe, loc 189's sparkle on tiles 18C / 18E; the fight
  booted on f8131): VRAM $1800-$1DFF takes $7E:2D00.. on f8134, the sparkle is blank on c8134-c8135 (the boot's last two
  pictures) and on c10851-c10857 after the fight (its frame uploaded on f10858, words $18C0 / $18F0 / $1980); the port
  drew it on all nine (20 px).
