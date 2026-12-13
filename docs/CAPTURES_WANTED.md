# Captures wanted

**None.** No state is wanted from the owner any more. Every state file a check reads is made from power-on by a recipe
(`tools/fixtures/`, `python tools/fixtures.py make all`) or is a public battery save (`python tools/fetch_saves.py`,
`tools/third_party_saves.json`); `tools/private_captures.json` has been empty since 2026-10-23
([ROADMAP.md](ROADMAP.md#11-checks-still-on-private-captures-l)), and the check `inputs-come-from-recipes-or-sources`
(`tools/input_provenance.py`) fails on a check that reads a state from anywhere else. A new check that needs a game
moment gets a recipe, not a capture.

To turn a snes9x savestate someone does supply (a bug report's repro, say) into an oracle state, follow the
`capture-oracle-state` skill (`.claude/skills/capture-oracle-state/SKILL.md`, `tools/s9x_to_lake.py`); a state that a
check is to read still needs a recipe twin.

## History

In August 2026 this page listed the snes9x captures the owner was asked for, each with a machine condition checked on
arrival by decoding the state's WRAM. All of them were delivered, replaced by recipes, or no longer needed:

- **A party of three in the field** (`saves/battle_re/party3_field.state`, delivered 2026-08-30): the entered Form
  screen, the party-slot table (`field-party-slot-table`) and the third follower. Recipe-made since 2026-10-22
  (`tools/fixtures/party3.json`).
- **A game saved to the cartridge** (delivered 2026-08-15): the used Save slot. It also forced `tools/s9x_to_lake.py` to
  splice the cartridge SRAM, not only WRAM and the CPU.
- **A lost fight**: the defeat is graded against the oracle now (`battle-lost-fight-continues-vs-oracle`,
  `battle-defeat-exit-vs-oracle`, `field-gameover-reboots-to-title`).
- **A status inflicted by an enemy**: the `CT_STATUSTEST` / `CT_CHARMTEST` gates it was to retire are gone from
  `src/`.
- **Vehicles** (the Epoch, the era flights): ported and graded against the oracle (the `ow-epoch-*` checks).
- **The gulls' atlas**: derived by pixel identity from `saves/ow_w0.state`, never captured.
