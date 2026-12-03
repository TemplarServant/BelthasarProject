# ROM coverage: what the cartridge runs that the port never names

`python tools/rom_coverage.py [legs ...] [-j N] [--report-only]` plays every playthrough leg on the oracle under the
rule (`ct.exe --shadow --census`, from the leg's start state with its own pad) and counts the target of every
JSR / JSL / JSR (abs,X) the cartridge executes. A routine is NAMED when a citation in `src/` (`C0/881E`, `$C2:8000`,
`CD/04B5-04C2` -- a range covers its whole span; a bare `9A3D` takes the bank of a citation on its line or the five
lines above) falls inside it -- at its entry or after it, before the next routine the run entered in that bank (at
most $400 bytes on). Registered shadow entries count as named (they are ported). Routines entered only by an interrupt
or a JMP table are not in the census. Per-leg results: `build/_romcov/<leg>.txt`; the report: `build/_romcov/report.txt`.
(The idea: a recomp's function map that must cover every byte the program runs -- akitaonrails.com, 2026-12-01.)

## First run (2026-12-02, build 7ddb20e's source)

    romcov: 165 legs, 2098 routines called (4756697593 calls); 1797 named in src/, 301 not named (90512053 calls)

The power-on leg (00) is not run (no start state). The most-called routines not named are per-frame field work the
port models without citing the address -- the map's column / edge builders C0/81A1, 81D6, 8218 (5.4M calls each, every
leg) and C0/944B-98C1 (the scroll's edge passes), the HDMA builder's inner steps FD/C439-C847, the overworld's C2/0553
and C2/1xxx -- and a WRAM routine 7E/3176 (33M calls in three legs from 104, a stage's own code). Each line of the
report is either a citation the source lacks (the port has the mechanism under another name: add the address where it
is modelled) or a mechanism with no counterpart (a place a difference from the cartridge can still hide). Work through
it from the top; rerun the report alone (`--report-only`) after adding citations.

## Second pass (2026-12-03)

A subagent triaged the 60 most-called of the first report: all 60 were ported -- the source named them without a bank
(`944B X+`), inside a range (`C0/5B63-5B8C`), or not at all beside the C function that does them. The tool now reads the
first two forms, and the missing citations were added (the world's op table C2/0F91, the object pass C2/0553, CD/3EB4,
the camera's committers and gates, the d-pad arms, FD/C4B5 / C52E / C439):

    romcov: 165 legs, 2098 routines called (4756697593 calls); 1976 named in src/, 122 not named (1456087 calls)

Next on the list: C0/95E3-9683 (the half camera's BG2 arm), C2/F20B (the menu's digit), C2/86A9 (the menu NMI's CGRAM
upload on `$0D15` -- the one the triage found with no counterpart: the port's menu has no `$0D15` flag), D1/EF63,
CE/E7C8 / E7CC, FD/CC5E.
