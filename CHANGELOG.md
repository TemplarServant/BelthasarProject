# Changelog

All notable changes to BelthasarProject are listed here, newest first.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/). Versions follow
[Semantic Versioning](https://semver.org/) with a `-preview` suffix until the game is verified playable from New Game
to "The End" (see "Versions and the changelog" in CONTRIBUTING.md).

Each entry is grouped by area, as the commit messages are (`battle:`, `field:`, `menu:`, `world:`, `audio:`, ...).

## [Unreleased]

### Battle
- A dissolving enemy blanks only its own tiles in the fight's sprite memory.
- A teleport keeps the movers' feet in the picture.
- A pose published on an action's last frame is shown, as on the cartridge.

## [0.30.0-preview] - 2026-11-30

The game data (`ct_assets.dat`) is the same as 0.29.0's: it can be copied across.

### Setup
- The progress bar steps through the recipe replay.
- A generator's output is read as UTF-8 on every system.

### Field and world
- The impact on 65,000,000 B.C. is drawn on the world map.
- Five picture fixes from the audit of playthrough legs 104-125.

### Battle
- Enemies and dissolving corpses are drawn from the tiles the fight's sprite memory holds.

### Tools
- `CT_SHOTS_VRAM` saves the video, work and colour memory beside each screenshot.

## [0.29.0-preview] - 2026-11-28

Make the game data again: `ct_assets.dat` gains one table of the Tech screen.

### Playthrough
- The graded route reaches "The End": legs 138-160, the whole route matching the cartridge on its clock.

### Battle, field and menus
- Seven picture fixes from the audit of legs 138-160, including the sprite line limits in a fight.
- Item use past the eighth record, the Tech list's stars, the target overlay's colours.

## [0.28.0-preview] - 2026-11-26

Make the game data again: `ct_assets.dat` gains the data of Lavos's last form.

### Battle
- Lavos's last form: the era backgrounds, the body's colours and its own end routine.
- Corpses leave the target lists; the results' first line plays its sound.

### Field and world
- The door test reads the ROM's exit plane; the Black Omen's marker on the world map.

### Playthrough
- Leg 00 starts from the port's own power-on.

## [0.27.0-preview] - 2026-11-22

Make the game data again: `ct_assets.dat` gains the characters' names for the battle's messages.

### Battle
- Counters: a fallen target with no death counter dies before the counter loop.

### Assets
- The name pointers of the variable-width font are packed (issue #11).

## [0.26.0-preview] - 2026-11-21

### Sound
- Sound commands inside loads, menus and fights follow the cartridge's order and timing.

### Battle and field
- ATB, the Gate warp's hand-off, the chase script ops.

## [0.25.0-preview] - 2026-11-18

- First tagged version in this changelog. Earlier history is in the git log.

[Unreleased]: https://github.com/TemplarServant/BelthasarProject/compare/v0.30.0-preview...HEAD
[0.30.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.29.0-preview...v0.30.0-preview
[0.29.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.28.0-preview...v0.29.0-preview
[0.28.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.27.0-preview...v0.28.0-preview
[0.27.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.26.0-preview...v0.27.0-preview
[0.26.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.25.0-preview...v0.26.0-preview
[0.25.0-preview]: https://github.com/TemplarServant/BelthasarProject/releases/tag/v0.25.0-preview
