# Changelog

All notable changes to BelthasarProject are listed here, newest first.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/). Versions follow
[Semantic Versioning](https://semver.org/). The versions before 1.0.0 carry a `-preview` suffix: 1.0 is the main story verified from
New Game to "The End" (see "Versions and the changelog" in CONTRIBUTING.md).

Each entry is grouped by area, as the commit messages are (`battle:`, `field:`, `menu:`, `world:`, `audio:`, ...).

## [Unreleased]

### Packs
- A pack can hold songs: WAV files played in place of the game's music, looping, fading and pausing as the game's do and going on after
  a fight from where it cut them. The options' *Art pack* is now called *Pack* and says the number of the song playing. The guide is
  docs/ART_PACKS.md. *Export the songs*, in the options, writes the game's own 82 to start from, with their loops (1.3 GB), and a list of
  where each song and each effect plays.
- A pack's songs may be OGG files too, a tenth of the size of a WAV, with their loop in the tags LOOPSTART and LOOPLENGTH, or LOOPEND.
- A pack can hold sound effects too: a WAV file for each of the game's 379, outside the fights and in them. *Export the sound effects*, in
  the options, writes the game's own to start from, with a list.
- A pack can hold the dialogue: text files shown in the game's boxes in place of its words, with accented letters, in the time the
  game's own take. *Export the texts*, in the options, writes the game's 4,344 boxes to start from, the treasures' included.
- A pack can hold the game's other words too: the names of items, techs, enemies and places, their descriptions, the messages of a
  fight and every word of the menus, 1,217 in nine files, accents included. What does not fit its place is cut, and `--pack-check`
  says so. Nothing but the picture changes.
- A pack can hold the art of the techs, the items and the attacks too: 240 sheets of their sprites and 109 of their backgrounds, drawn in
  the effect's own colours. *Export the techs' art*, in the options, writes the game's own to start from, with a list of who uses each.
  Beams and circles of light stay the game's.
- A pack can be installed from a .zip: put the file in `packs` and press *Unpack* under *Pack* in the options, or use `--pack-install`.
  On Android, choose the .zip in the app's file screen (press and hold the icon, *Choose files*); if the pack is there already it asks before replacing it.
  A damaged or foreign .zip is refused with the reason, and leaves nothing. To put a newer version of a pack in place, delete or rename its folder first.

### Audio
- With *The music keeps its voices* on, the music could lose a few notes when the game asked again for the song already playing.

### Under the hood
- The code is being put in order, by part of the game: the rules of the rooms, the doors, the menus, the fights' start and end and the
  world map no longer live beside the window and the controller. Nothing looks or plays differently.
- The game's memory is read by name nearly everywhere, no longer by address. Files saved with F5 by 1.0.0, and its battery saves, are checked
  to open and go on as they did there.
- The game no longer carries the emulator it is checked against. F5 and F9 work as before; of a debug snapshot made with
  `CT_AUDIO_SPC=ref`, the sound is not restored any more.
- A guide for who wants to change the game, docs/MODDING.md: 138 questions, each with the pack or the option that does it, or the place in
  the code.

## [1.0.0] - 2027-01-01

The main story plays from New Game to "The End" as on the cartridge: one route of 161 parts and 62 side branches was played on both
and compared, picture by picture where each part ends.

**The game's data changes.** On Windows and Linux the setup screen opens by itself the first time, says why, and asks for your ROM
once more (about 10-30 minutes). On Android, copy the new `ct_assets.dat` made by this version to the phone and choose it in the
app. Your saves and options are kept.

### Options
- An option is saved as you change it, not only when the options' menu closes. On Android, an app swiped away with the menu open
  keeps the last change.
- The options' file is replaced whole: a stop in the middle of a write no longer leaves it cut.

### Under the hood
- The last three colours of the menus that were in the program are read from your own game data: the program carries none of them.
- The game decides each picture first and draws it afterwards, in rooms, fights, the world map, the special scenes and the menus.
  Nothing looks or plays differently: it makes the drawing easier to change, for art packs and mods to come.

### Known
- Side quests, other parties and the other endings were compared with the cartridge in part, not all of them.
- After some fights the game goes on a frame or two away from the cartridge, and the dice fall differently from there, as they do
  between two plays on the console.
- In widescreen, the widest shock rings of some enemies end where the game's own picture does.
- With the frames between on, Aura Whirl's ring grows at the game's own pace, not in between.

## [0.41.0-preview] - 2026-12-31

The techs of a fight fill the whole wide picture, the sides of many rooms are put right, and F1 can restart the game. The game's
data does not change: coming from 0.39.0 or later, nothing is asked and nothing has to be made again. Your saves are not touched.

### Options
- F1 has *Restart the game*, the console's RESET button: back to the title, after a question. Saves stay; what was not saved is
  lost. Where the game cannot restart at once it says it is about to, and does so within two seconds.

### Widescreen and frames between
- The shapes of battle techs keep their form at the sides of the picture: Aura Whirl's ring, the Flare's disc and the other
  circles stay round, and the beams of Lightning 2 go on along their own line. They turned into flat bars past the game's own
  picture. In the taller picture they close above the game's own lines too.
- A ring or a disc of light that grows goes on until it has left the wide picture: Aura Whirl's stopped, thinned and vanished
  inside it (Aura Beam, Ice 2, Fire 2, Slurp Kiss, Cure Wave, Rocket Roll, Fire Zone and Frog Flare too). The first line of the
  picture takes the effects as well, and the ring's colours run on beside the windows: a broken line crossed it.
- A tech's light has no unlit line across it where the game's own picture begins, as the Flare's disc had in the forest, and the
  colours of Aura Whirl's ring go on above and below that picture: they ended in black there.
- The discs of Antipode 3 and the blasts of Fire 2 spread over the sides of the picture too, with places of their own: the sides
  showed copies of the game's. One that crosses the edge of the game's own picture is whole there.
- The bolts of Shock and Supervolt and the tail of Dino Tail stand once; the sides showed copies of them. Fire and hearts that
  cover the screen still cover the sides.
- The beams of the enemies' techs keep their slope to the edge of the wide picture, Falcon Hit's trail crosses all of it, a fighter
  thrown over the top no longer shows at the bottom of the sides, and the black past a narrow room takes the light of a tech as
  the room does. The widest of the enemies' shock rings no longer has arcs of its mirror beside it.
- For one frame of Lightning 2, where a beam passes the level, the whole side lit up; it no longer does.
- With the battle windows at the top, the rings of light keep their colours beside them: Aura Whirl's was one flat dark patch
  there.
- A fighter, a weapon or a spark that crosses the edge of the game's own picture in a fight is drawn whole: Crono comes in from
  the side in Falcon Hit, where he was cut at the edge.
- With the frames between on, the thin line of sky or black that blinked at the very edge of the wide picture, as a room's side
  left it, is gone.
- With the frames between on, a gate's disc opens and closes smoothly, at the pace of the figures inside it: its edge moved a whole
  pixel at a time, ahead of them.
- With the frames between on, the fog of a fight glides as it does in the room: it moved a whole pixel every eight frames.
- What stands past a room's edge has the room's own light and tint: the fog of the ruined domes and of the Denadoro Mountains,
  the snow of Death Peak, the light of Mt. Woe and the waves round Lavos no longer change at the edge.
- A flash of the whole screen, as when Marle vanishes in the castle, reaches the sides too: they stayed black.
- With the Steam margins, the flying Epoch's rooms have no plain strip beside the water, the room in Zeal's palace has no black
  corners at the bottom, and Spekkio's room is black all round.
- Truce Canyon: the bird that carries an imp no longer hangs in the picture on the way back, nor stays there after the fight.
- The Dragon Tank rolls in whole: its body vanished for ten frames as it began to move, and its wheel for one.
- With *Scene adjustments* on, the Dragon Tank waits a little farther out on the bridge, its head clear of the tower's wall, and
  rolls into the fight from there: its head stood drawn over the wall.
- The Epoch's first take-off shows the shaft it runs down, as on the SNES: pieces of the hangar and black bars jumped past.
- The winged Epoch over the sea has water at both sides, and no second pair of wings to its right.
- The sides, *Fill the bottom lines* and the taller picture no longer show pieces of another room of the same map: the cells
  beside the prison's, a second bridge under the prison's, the top of the next room in the Geno Dome and in the Arris Dome.
- In the gate's tunnel the rays go on into the sides, and above and below the picture: they folded back at the edges of the old
  picture. The tunnel opens and closes as a circle to the end: its last frame was a band from side to side. Between two frames
  the circle is round as well.
- On the Day of Lavos the rain of fire falls in the sides too, and the static that ends the record covers the whole picture.
- In the trial, with *Steam margins* and *Scene adjustments* on, the public past the room's edge moves with the public in the room:
  it sat still while the others jumped.

### Battle
- As a fight of the demo opens, the time bars of the second and third characters are empty, as on the cartridge: they stood full
  and grey for four frames.

### Field
- A leader who opens the menu on a ladder stands up when it closes, as on the cartridge: he stayed frozen in his last step, or in
  the middle of a run.
- L + R + Select + Start pressed in the opening starts it from its beginning again: the game went on to the demo instead.
- L + R + Select + Start does nothing in the last frames of a fight nor as the Bekkler race opens, as on the cartridge: it reset
  the game there.
- L + R + Select + Start, or Start alone, pressed on the very frame a room begins to load does nothing, as on the cartridge: it reset
  the game, or paused it in the next room.
- After a reset from the Load screen, the demo's scenes have their black lines at the bottom again.

### Docs
- The project has a Ko-fi page, <https://ko-fi.com/templarservant>: linked from the README and the repository's Sponsor button.

### Known, to be fixed in a later version
- In widescreen, the widest shock rings of some enemies end where the game's own picture does.
- With the frames between on, Aura Whirl's ring grows at the game's own pace, not in between.
- On Android, close the options' menu before you swipe the app away from the recent apps: with the menu still open, the last
  option changed can be lost. The save is not touched.

### Coming from 0.38.0 or earlier
The game's data changes. On Windows and Linux the setup screen opens by itself the first time, says why, and asks for your ROM
file. On Android the screen that chooses the files opens and asks for the new `ct_assets.dat`: make it on a computer with this
version's Windows or Linux package, and copy it to the phone. **Do not uninstall the app or clear its storage: that erases your
save.**

## [0.40.1-preview] - 2026-12-26

A fix to the speed of the world map. Coming from 0.39.0, 0.39.1 or 0.40.0, nothing is asked and nothing has to be made again:
the game's data does not change. Your saves are not touched.

### World map
- The world map takes less time to draw than in 0.39.1, in the game's own shape and in the widescreen: 0.40.0 had made it slower.
  The picture is the same.

## [0.40.0-preview] - 2026-12-26

Fixes to the fights, the Android app and the F9 key. The game's data does not change: coming from 0.39.0 or 0.39.1, nothing is
asked and nothing has to be made again. Your saves are not touched.

### Battle
- The coloured light a technique spreads over the screen (Frog Squash) begins with the right shade in the first lines, as on the
  cartridge: they were a shade off.
- With *Fill the bottom lines* on (a mod) and the fight's windows at the top, a technique's circle, wave and colours go on to
  the bottom of the screen: under Fire Whirl's red disc a column stood there, and other techniques' rings ended the same way.
  With *The display's* taller picture the circle closes below the screen too.
- A very strong elemental attack does the damage it does on the cartridge: Spekkio's strongest attack takes 9999 from each
  of the three, not about 5500.
- When a character pushed past the top of the screen chooses a command, the corners of the frame around them that reach the
  screen show, as on the cartridge: they were missing.
- The ground shakes under one attack of Lavos's second form, as on the cartridge: it stood still.
- The Son of Sun's flames circle in the places they have on the cartridge.
- An enemy that turns in the middle of its attack (Atropos XR) turns when the cartridge's does, not at the start.
- In the last fight with Lavos, pieces of a figure no longer flash about the screen when its helpers come back.
- Everyone vanishes for the instant the cartridge hides them in the white flash of Queen Zeal's strongest attack: they stayed on
  the screen.
- After a fight in Death Peak's blizzard, the snow goes on falling where the cartridge has it.

### Sound
- With *Instant music loading* on (*Ignore the SNES's limits* turns it on too), the music no longer skips 0.2 seconds when a fight
  that keeps the song begins or ends, as in the opening demo.
- With it on, the map's music no longer stops with a click when a fight's music takes its place: it dies away under it.

### Video options
- Frames between (60+ fps): a figure behind something in the foreground stays behind it. The Chancellor was drawn over his table
  whenever anyone in the room moved, and the bats before Magus's Lair over the dead trees.
- Frames between: at the End of Time, the edge of a moving figure is no longer cut where it is seen through the light.
- Frames between: the leader no longer jumps aside for an instant when a scene moves them to another spot.
- With "Steam margins" on and a `ct_wide.dat` from another version, the game says so over the picture, and how to make it again.
  Before, the margins were missing and nothing said why.

### Android
- Closing the app from the recent apps and opening it again no longer crashes. It crashed on the first try and worked on the
  second.
- Changing the phone's font size or display size with the game open no longer closes the game.
- Press and hold the app's icon to open the screen that chooses the files again, to change the data, the Steam margins or the save
  (Android 7.1 or later). If the game is open, it asks before closing it.

### The F5 and F9 keys (a capture of the moment, and back to it)
- F9 pressed at the opening, the title or during the demo's story scenes now loads a room where everything moves. Crono could walk
  in it before, but the people, the scenes and the play clock stood still.
- F9 no longer breaks the game when it is pressed in a fight, a menu, a shop, a door, a gate, a race or an ending: it says that
  it cannot load there, and changes nothing. While a song loads it waits for it.
- F5 still writes its capture anywhere, but only one made in a room becomes the one F9 loads. A notice says so.

### Coming from 0.38.0 or earlier
The game's data changes. On Windows and Linux the setup screen opens by itself the first time, says why, and asks for your ROM
file. On Android the screen that chooses the files opens and asks for the new `ct_assets.dat`: make it on a computer with this
version's Windows or Linux package, and copy it to the phone. **Do not uninstall the app or clear its storage: that erases your
save.**

## [0.39.1-preview] - 2026-12-26

**This version changes only the Android app.** On Windows and Linux the game is 0.39.0's: if you already play that one there,
there is nothing to gain by updating.

**On Android, if 0.39.0 stopped you after updating from 0.38.0 or earlier: install this one over it. Do not uninstall the
app or clear its storage: that erases your save.**

### Android
- After an update that changes the game's data, the screen that chooses the files opens again and says why the old data no longer
  serves. In 0.39.0 it refused the old data on every start and did not open, so the game could not start; the only way back was
  clearing the app's storage, which erases the save. Your save stays as it is.
- The data has to be made again on a computer: use this version's Windows or Linux package, or take the `ct_assets.dat` that
  0.39.0 made. Copy it to the phone and choose it in the app.
- The app takes the `ct_wide.dat` (the Steam margins) that the setup makes today. Since 0.36.0 it refused it.

### Known, to be fixed in the next version
- With "Fill the bottom lines" on (a mod), a technique's circle can still end as a column when the fight's windows are at the
  top of the screen (Fire Whirl). Put the windows at the bottom, or turn that option off.
- With the frames between on (a mod), a character standing behind a table can be drawn in front of it, in the frames between.
  Turning the frames between off avoids it.
- F9 (load the F5 state) pressed during a fight or in a menu leaves the game in a broken state. Use it only while walking in a
  room.
- On Android, if you swipe the app away from the recent apps and open it again at once, it can close by itself. Open it once
  more and it starts. Going to the home screen and back is fine.

### Coming from 0.38.0 or earlier
The game's data changes. On Windows and Linux the setup screen opens by itself the first time, says why, and asks for your ROM
file. On Android the screen that chooses the files opens and asks for the new `ct_assets.dat`. Your saves are not touched.
Coming from 0.39.0, nothing is asked.

## [0.39.0-preview] - 2026-12-25

The game data changes: the setup opens by itself, once, the first time you start this version, says why, and asks for your ROM
file. Your saves are not touched.

New here: New Game + on the Load screen, Start pauses the game, the world map and the Epoch's time gauge are right with the
widescreen and the frames between (#473), and one tab in F1, *SNES limits*, lifts the console's limits.

**If an earlier version damaged a save, load it in this one, read the message, and save.** Without a ROM file beside the game,
0.36.0 and 0.37.0 could lose story events (Marle never joined at the Millennial Fair, among others) and 0.25.0 to 0.37.0
could lose the Masamune. The Load screen now repairs the cases listed under "Without a ROM file" and keeps a copy of the old
file. Nothing else is repaired: a save stopped at the escape from Guardia's prison, the bike's key in 2300 A.D., the Northern
Ruins or the Black Omen's elevator, or whose gold the Blackbird took, stays as it is. Go on from an earlier save there.

### Without a ROM file
- With the last of Config's eight windows, a dialogue box and its text have the right colours after a load or after the menu
  closes; the field kept the colours it had.
- When a new version has to make the game's data again, the setup screen says so, and that your save is not touched. In 0.38.0
  it opened with no reason given.
- A save damaged by 0.25.0 to 0.37.0 is repaired when it is loaded from the Load screen: the Masamune goes to the bag, the
  characters' numbers and attack are right again, and the Millennial Fair, the queen's rescue and the return from 600 A.D.
  can go on. A message says what was repaired. The file changes only when you save, and a copy of the old one is kept
  beside it. New Game + from such a save puts the characters' numbers and attack right too.

### Field
- Start pauses the game, on the field and in a fight, as on the cartridge: the picture darkens and everything stops until Start
  is pressed again. On the field the music plays on; in a fight it fades out and comes back.
- In the widescreen, the sides of a fight go dark as evenly as its middle when the picture fades: they went twice as dark.
- L+R+Select+Start (the console's reset) during a race goes to the title, where it went back to the room; it does nothing in the
  title's first second, in a gate's journey and in the first second of a fight, as on the cartridge.
- Buttons pressed in the first second of a fight, before the windows come up, do nothing, as on the cartridge: Party moved the
  windows to the other side.
- Party pressed as a fight begins moves its windows to the other side as they come up, as on the cartridge. The press was late,
  or lost if the button was let go.
- In the endings: the people under the credits' letters show through them as on the cartridge, the fireworks
  follow the music to the frame, torches keep their step after a song change, and a scene that cuts to black does so at once.
- A question answered on the very frame its text ends takes the answer: it needed one more press.
- An ending's scene that opens under the captions' letters shows those letters in its lights through the fade in, as on the
  cartridge.
- In the widescreen, a character standing beside a dialogue box no longer disappears while the box is open.
- A save can no longer damage the save file: if the game or the computer stops while it is being written, the old file is still
  there, whole. If a save cannot be written (a full disk, a read-only file), the game says so; before, it said nothing.

### World map
- With the frames between or a widescreen on (mods), the world map (Select) and the Epoch's time gauge are drawn right: they
  came up as loose blocks of the world, or with blocks at the sides. Their sides are black, and they move at the game's own
  rate (#473). With the frames between on, the world breaks into blocks as the map opens and closes, as it does without them.

### Battle
- Lavos's inner form: its tech "Engaging main body" lasts as long as on the cartridge and turns its colour; it ended
  four seconds early, with nothing on the screen.
- A character felled by poison just before a chosen command starts: the item goes back to the bag (it was lost), and a dual or
  triple technique is called off for everyone in it, as on the cartridge.
- Magus's Black Hole pulls in every enemy it catches: from the third on they stayed where they stood.
- Water II, and the other techniques that draw something over each target, draw it in front of the sixth target too.
- The triangle of light between three enemies is drawn: the Guardian's counter while both Bits stand, and the same technique in a
  fight with Lavos.
- When the last enemy leaves a fight by itself while you are choosing a target, the button no longer makes the character strike
  with no command given: it confirms the command, as on the cartridge.

### Endings
- After a defeat by Lavos, the map that turns in perspective with its red markers is the cartridge's; the ordinary world map stood
  in its place.

### Menu
- In Config's button editor Start brings the factory's buttons back, as on the cartridge. It did nothing.
- New option (F1, Controls), off by default: erase a save with one controller. On the screen that loads a game, hold Select and
  Start for one second and the game asks "Erase old save?", with the hand on No.
- A second controller is the console's controller 2. The game listens to it in one place, as on the cartridge: on the screen that
  loads a game its Select + Start asks "Erase old save?", and controller 1 answers.
- New Game +: once the game is finished, the Load screen offers it beside New Game, asks which save to use, and starts the
  story again with that save's levels, techs, items, names and gold, as on the cartridge. A battery brought from another
  emulator with a finished game has it too.
- On the Load and Save screens, every pixel of a dimmed save's title is dimmed; a few stayed bright on a save made with
  another window colour.
- On the Load screen, A pressed together with Up or Down takes the row next to the hand, as on the cartridge: beside an empty slot
  it loaded a save the hand was not on. A save erased there and picked this way loads, and so does a slot no save was ever
  in, with whatever it holds: an empty room, the title, or a black screen the game does not come back from. The saves are not
  touched. On New Game +'s question it can start a plain new game, as on the cartridge.
- The Save screen tells a used slot from an empty one as the cartridge does, by its signature and its checksum. A save
  with no one in the leader's place, which 0.38.0 calls "No data", shows the others from the top line.

### Mods
- Art packs: a pack's scenery costs less than half the time to draw, for the same picture.
- Art packs: *Export the scenery* (F1, Video) writes the tiles of every place and of the fights to `packs/original`, as
  `--art-export-map` does.
- Fights on the wide screen: with an art pack, a frame of magic costs less than half to draw, for the same picture.
- "Fill the bottom lines": in a fight, a technique's circle, wave or rainbow goes on down to the window (Fire Whirl, Water,
  Aura Whirl) when the windows are at the bottom of the screen: its last line was repeated, and a circle ended as a column.
- The frames between, in a fight: a frame with something moving costs half the time to draw, for the same picture. On a fast
  screen the frame rate fell on a critical hit.
- New: *No sprite limits*. Every figure is drawn whole; the SNES drops pieces of a big enemy or of an effect when a line of the
  screen needs more than 32 sprites or 34 pieces of 8 pixels (Zombor's thigh blinks in the demo, as on the cartridge).
- The music keeps its voices: the bass in the cathedral's rooms no longer stops when the menu's cursor moves, nor does any song
  lose its bass, its melody or its vibrato to a sound effect. On the console an effect takes two of the song's eight voices, and
  many effects also make the song fall behind (48 ms in 40 seconds, measured in those rooms); the mod's does not. Off by
  default (F1, *SNES limits*: *The music keeps its voices*).
- F1's *Sync* tab is now *SNES limits*: *Ignore the SNES's limits* turns on, at once, no loading waits (the free sync), instant
  music loading, the music that keeps its voices, no sprite limits and the filled bottom lines. Each can still be set alone, and all are off by default.
- Fights on the wide screen no longer slow down for a moment each time an animated tile or colour of the
  place changes.

### System
- When the system has no memory left for the game, or a room cannot be loaded, the game shows a message, writes the details to
  `ct_crash.txt` and stops, with your saves untouched. It closed without a word on entering a room, or crashed. The message was
  tried on Windows in a window and in full screen, and in full screen with OpenGL and Vulkan too; if it does not show, look in
  `ct_crash.txt`.
- The game no longer asks for the map's memory again at each room of another size.

### Under the hood
- Five small tables of the game (the Load screen's cursor, a new game's settings, the leader's poses on the world map, the shop's
  comparison, New Game +'s worn pieces) are read from the data the setup makes from your ROM; the programs no longer hold them.
- Tests: the game with no ROM file is checked on its own: every instruction of the rooms' scripts, each of the 512 locations
  as it opens, the special scenes and the reboot after Magus's fight is lost; a part of the recorded story that asks for
  something `ct_assets.dat` lacks now fails.

## [0.38.0-preview] - 2026-12-24

The game data changes: the setup opens by itself, once, the first time you start this version, and asks for your ROM file.

**If you played 0.36.0 or 0.37.0 without a ROM file beside the game, the story could stop or go astray**: a new game stopped at
the Millennial Fair because Marle never joined, and so did the queen's return, the way back from 600 A.D., the escape from
Guardia's prison, the bike's key in 2300 A.D., the Northern Ruins and the Black Omen's elevator. The Blackbird could also lose
the party's gold. From 0.25.0 on, Frog lost the Masamune the same way. This version no longer does any of that, but it does not
repair a save that already has the damage: go on from an earlier one, or keep it, as a later version may be able to repair it.
Keep a copy of your saves.

### Known problem
- With the frames between or a widescreen on (mods), the world map (Select) and the Epoch's time gauge are drawn as loose blocks.
  Turn both off in F1 while you look at them; the fix is ready for the next version (#473).

### Without a ROM file
- A scene that clears one story flag clears only that one. Since 0.36.0 it cleared the eight flags kept in the same byte, so
  events already done could count as not done, and the loss went into the save: Marle never joined at the Millennial Fair.
- The Epoch over the Black Omen shows its name and can land on it from as far as on the cartridge; without a ROM file the name
  was missing and the Epoch had to come twice as close.
- Frog takes the Masamune at the Magic Cave, and the Blackbird takes the party's equipment, as on the cartridge. Since 0.25.0
  the game played without a ROM file lost the Masamune and left Frog his old sword, and the Blackbird left everyone their
  equipment and the menu a wrong attack for Marle, Lucca and Ayla. A save made after either scene keeps the error.

### Field
- The ending's credits over a lit rectangle (scene 057) are the cartridge's: the letters show over the map as well as
  over the black, the people show only inside the rectangle, and each screen of credits comes and goes on the right frame.
  The same holds for the captions of scenes 026, 03C, 056, 05F, 0F0, 0FC, 10E and 1CC, which came and went a frame late, and
  for the layer over the map that 02E, 18E and 18F wipe as they open.
- On the frame a caption is wiped, the figures on the screen stand still for that frame, as on the cartridge; they moved on a
  frame early.
- The stained glass over Guardia's throne has all of its pieces: four of its tiles are not in the room's own graphics, the
  cartridge shows what its video memory holds there, and the game left them out.
- Frames between (a mod): the map no longer flashes outside that rectangle.
- Where one character hides another and the scenery hides both, the scenery takes a flash's colour like the rest of the
  map (#430). No room is known to show the difference.
- The buttons chosen in Config (Control Pad: Custom) hold outside the menus too: running, talking, the menu, the party and the
  map on the field, on the overworld and in the Epoch, and every command of a fight. Running from a fight stays on L and R, and
  a few scenes ask for a button by name, as on the cartridge.
- Party and Menu pressed on the same frame open the party screen, as on the cartridge.
- The title screen leaves on any button, and L or R there starts the demo, as on the cartridge; only Start, A and B worked.
- A scripted jump whose target is 128 tiles or more away goes the right way, and objects in four scenes move as on the
  cartridge.

### Menu
- The Power Meal is the cartridge's: it feeds one character, and what it restores is drawn each time (50 HP, 30 MP, all HP,
  or all HP and MP). It restored everything to the whole party.
- A renamed character keeps the name after a saved game is loaded: the menus, the save's summary and the dialogue showed
  the game's own names again (a fight already showed the right one). Names with quotes print right in all of them, and so
  do the six tech descriptions that begin with a name.
- The list of who can use an item has its second column in place; it stood 8 pixels to the right.
- An arrow held down in any menu repeats at the cartridge's pace: the second step came 32 frames after the first instead of 5.
- An arrow held while a menu, a shop or the Load list opens moves its cursor from the first frame, as on the cartridge.
- Two buttons on one frame in the menus do what they do on the cartridge: Confirm wins over Cancel, one arrow of two counts,
  and a page with an arrow leaves the cursor on the right row.
- START held with an arrow runs through a long list a row a frame, and only while it is held; the lists went on jumping
  without their slide after it was released.
- The menus and shops obey a Custom control pad (Config): they always took A as Confirm and B as Cancel. A held L or R goes on
  turning pages in the shop too.
- The Tech list slides when it scrolls, L and R turn its page, and its scroll arrow points the way there is more.
- The Load and Save screens show the tens of the hours (a save of 16:19 read 06:19) and 99:59 past a hundred hours.
- The last line of the Load screen's third save is drawn in window colours other than the first.
- With the cursor memory on, the menu opens on a member who is still there: after the party changed, the Equip preview
  could show nobody selected and the gear of someone who had left.
- The Triple tab of the Tech screen no longer freezes the game for Marle, Robo and Frog: their list looked for its end
  past the last tech.
- On the overworld, the menu opened after changing the party (Y, then X) no longer plays the party screen's song nor stays
  black for half a second more.
- Opening the menu on the overworld no longer moves the map on: the clouds, the dust of 2300 A.D., the sea and the walkers
  went a few frames further with every menu. The sea starts again from its first colours when the menu closes, as on the
  cartridge.
- L+R+Select+Start resets the game from inside the menus and the shop too, and during the fade into them. After a reset with
  the world map open, the demo no longer goes astray.
- On the overworld, the party exchange screen no longer starts one frame early after the menu was closed on its third or
  fourth tab, and its cursor's member walks even when nobody can be exchanged.
- Closing the menu inside the flying Epoch no longer shows one frame with wrong tiles.
- On the overworld, the menu opened just after the music changes from one region to the next no longer loses the new song.
- On the overworld, X opens the menu only when the party stands on a step of the map's grid, as on the cartridge. It used
  to stop the party between two steps, walking on the spot, and to open the menu in the middle of a scene.
- In 600 A.D., the mist over the overworld sways on the cartridge's lines after a menu too; it went out of step once the party
  had walked up or down.
- The naming screen shows a closing quote typed into a name as a closing quote; it showed the opening one.
- The naming screen's windows take the window colour chosen in Config; they were always in the first colour.
- The Load screen leaves the era's line blank for a save made in a place without an era until a save of another era has
  been shown, as on the cartridge; it showed "???" at once.

### Widescreen and larger pictures (options)
- A few frames of some figures (Frog's walk among them) past the 4:3 view no longer have 8x8 pieces upside down.
- Losing a fight with the widescreen on no longer writes outside the picture's memory, which could freeze or close the game,
  and near a room's edge the party stays on the ground where it fell.
- A spell's figure is drawn once: Frog Squash showed a second frog beside the first and another upside down above it,
  and Ice 2, Lightning 2 and a dozen dual and triple techs repeated theirs (#374).
- Running from a fight, the picture breaks into blocks beside the fight's box, on the lines a lowered box leaves and
  above the view, as it does in the middle (#371).
- A character standing outside the original view is no longer drawn behind the furniture in front of which they sit: the
  Elder of Porre had no head (#375). Nor is a glow the room covers drawn over it there.
- Scenes that count on the original screen's edge no longer show it beside the view: the soldiers who arrest Crono, the enemies
  of Heckran's cave and the bones on Zenan Bridge come in from the edge of the picture instead of appearing, a knight, Ozzie
  and a figure in the Denadoro Mountains walk out of it instead of vanishing, and Truce Canyon's bird is there from the start (#50).
- Something a scene has recoloured no longer changes colour at the edge of the original view: a sparkle in Magus's castle, two on Mt. Woe,
  and the Sun Keep's stone (#404).
- Figures beside the original view take the scene's light, as in the middle: the coloured lights of the fair at night stopped at them
  (#421). Two that overlap there are no longer drawn in the wrong order (#423).
- In the picture that fills the display, a character at a corner no longer loses the part that stands in the extra lines.
- In the extra lines of that picture, the circles and windows that cover part of a scene stand where they do in the lines next
  to them. "Fill the bottom lines" moves the black disc over the sun with the rest of the picture (#435). A character who
  stands across the first or the last line of the original view is whole inside a circle, and hidden by the disc (#440).
- With that picture on, a window much taller than wide (700 x 1400, say) no longer crashes the game: the picture stops at 448
  lines, black above and below it (#439). Nor is the title sequence flattened to half its height in windows of some sizes.
- With that picture on in a window taller than wide, the world map shows the era's name ("1000 A.D.") once, at the bottom left; it
  could show twice, only near the top, or not at all. A bird that crosses the edge of the game's own lines is no longer cut
  there. In a fight, a spell's fire and light and the blocks of a run-away fill the extra lines in such a window too (#446).
- With the frames between on, on a display faster than 60 Hz, a scene's light falls on the figures too: the lights of the fair
  at night, those of Frog's Burrow and of the Sun Keep of 65,000,000 B.C. They were left out of it. In the last talk at
  Leene Square the background no longer takes the light twice (#422). Where Lavos wakes, the moon shows only inside its
  circle, and the black disc covers the sun (#429). In the widescreen the circle that opens in Magus's hall no longer takes
  away the layer behind the one it hides (#438). With the Steam margins, a character at the edge of a room is no longer
  cut where the margin begins, and the Black Omen's sky has no dark line at the horizon (#441).

### Endings
- The Black Omen can be finished: after Queen Zeal's last form the party goes on to Lavos. The game started that fight again, and further on
  it stood on a black screen. The light under the Omen as it falls is the cartridge's too.
- The developers' room now ends: once everyone in its last room has talked, the fast credits roll and "The End" stays,
  as on the cartridge. The game stopped on a held screen there.
- "The End" of the main ending plays its last song, half a minute in: it stayed silent.

### Battle
- A berserk character turns red, as on the cartridge, and waits in step with it.
- A character who can no longer choose (berserk, asleep, stopped ...) loses the turn that was waiting when an attack ends, as on
  the cartridge, and the command window goes to the next one.
- The frame around the character who is choosing keeps up with one who walks.
- A character felled by the blow that ends the fight lies down whole; the body was drawn in pieces, with the tiles of the
  pose before the fall, until the victory pose.
- The same body in pieces no longer shows for 6 to 8 frames when a character falls in the middle of a fight.
- After a fight that began under a scene's own light (the Mother Brain's beam in the Geno Dome) the light goes out, as on
  the cartridge; it stayed on until the party left the room.
- When a line holds more sprites than the console can draw, a damage number loses its first digit there, not its last.
- The screen takes the room's tint for the moment the fight's exit loads the field's song, as on the cartridge.

### Mods
- Frames between: in a fight with an effect over the fighters, the pixels a fighter moves off are no longer dark, and the
  fighters under the effect's light move between two frames too (#444).
- Frames between: where a fighter moves off two overlapping pixels of another one, the upper one shows.
- Art packs: a folder of PNG pictures shown in place of the figures of the field and of the fights, at up to four times the original resolution
  (F1, Video, *Art pack*; off by default). *Export the party's art* writes the seven characters' pictures from your own
  copy as a pack to draw on. In as many colours as you like, soft edges included; in every widescreen and in the frames between too
  ([docs/ART_PACKS.md](docs/ART_PACKS.md)). An export holds the frames a figure has: the chopped-up pictures after a figure's
  last frame, in packs exported by earlier builds, are no longer written, and `--art-check` names them, safe to delete.
- Art packs hold the scenery too: the tiles of the field and of the fights, a picture a sheet, in the game's colours, with every fade and tint, or in your own.
  `--art-export-map` writes the sheets of a place from your own copy, with lists of the places and the colours that use each.
- Frames between: the Blackbird's and the Epoch's special sequences move smoothly in the widescreen too, where their sides
  are drawn past the SNES's edge; until now they were shown at the game's own rate.

### World map
- After Heckran, Confirm on the whirlpool in 1000 A.D.'s sea takes the party back into the cave, as on the cartridge; it did
  nothing.

### Under the hood
- Tests: two planted faults no test could see now have one that does (a tree's canopy over a fighter while the party runs
  away; the character who leaves the party's second place), and script op D6 is compared with the ROM byte by byte.
- Tests: the title screen is checked button by button against the cartridge, and a leg of the route whose party falls is no
  longer graded on the picture that follows.
- field: the draw pass writes down which object each sprite piece belongs to, as a list of its own (no picture change).
- battle: so does the fight, with the combatant and the kind of piece, and its picture takes each piece's tiles by that list
  (no picture change).
- battle: the icon of a status over a character's head is drawn from the sprite table and the fight's sprite tiles, like the
  rest of the fight's sprites (no picture change).
- battle: the critical hit's flash is only the crit script's palette records, as on the cartridge; the port's own
  fallback lerp, which never ran, is gone (no picture change).
- field: the script's move commands run one body, the one the tests grade against the ROM; the second copy of their state
  is gone (#30).
- Tests: a planted fault whose text is no longer in one place of its file turns the quick tier red, one cut by the time limit
  no longer counts as caught, and the Windows build checks the SDL2 download before it unpacks it.
- The widescreen's sides ask the field's draw list which objects the game itself draws, no longer the port's own paint order;
  the list is emptied wherever the game wipes it. No picture changed in what was measured.
- Each tile of the field's map knows which picture of the ROM it shows, for the tiles of an art pack later; nothing on the
  screen changes. The backgrounds the Lavos Core changes to are named too. `CT_TILECHECK=1` checks it, the widescreen's
  sides and the extra lines included, and `tools/tile_census.py` counts the pictures.

## [0.37.0-preview] - 2026-12-20

The game data is the same as 0.36.0's: keep the `ct_assets.dat` you have (the setup does not open by itself).

### Battle
- The fight's sprites are drawn from the sprite table the game ships each frame, through the fight's own sprite tiles and
  colours, as the console draws them. The first pictures of a fight that starts with a party member other than the
  field's lead now show what the cartridge shows (Marle's heal at the start of a fight: 409 pixels were wrong).
- Magus's Lightning 2 no longer ends 5 frames early: a spell with five targets now plays its fifth target's pose.
- An enemy turn that finds no target runs no action, as on the cartridge (C1/8E23); the port attacked a party member
  drawn again instead (found in the Geno Dome).

### Field
- A lead that lands on a conveyor belt (the Geno Dome) no longer starts moving a frame early.
- The Geno Dome, played through on the cartridge and the port side by side: its entrance, conveyor, charge, the door to
  the second room and the first doll match frame for frame.

### Under the hood
- The decoupling plan: the engines read the game's memory by name instead of by address (P1), and the picture is built
  from frame parts -- sprites, windows, the screen wipe, the map, brightness, the palette, the text box, the caption
  plane and the battle's sprite pieces (P3) -- every picture identical to before. The four engines' sound hooks go
  through one sound port (P4, first step).
- Tests: the checks a change can reach are selected from a coverage map, the route's saved states are keyed on the
  oracle's source text (a rebuild that changes nothing no longer replays the route), and a fight's replay keeps its first
  state and gives up after 20 minutes.

## [0.36.0-preview] - 2026-12-18

The game data is made again: the extractor's files changed, so on its first start this version opens the setup by
itself and makes `ct_assets.dat` from your dump once more (as 0.35.0 does when the data is another version's).

### World map
- Back on the 600 A.D. map after Fiona's Villa, a sprite no longer shows another sprite's colours: the world loader
  copies the story's flag block before it loads the palettes, as the ROM does (C2/23BA before C2/2C93).

### Nintendo Switch
- A Nintendo Switch homebrew build (experimental): `Belthasar.nro`, data-free like the Android app, reads the player's
  own `ct_assets.dat` from the SD card; built by devkitPro's toolchain and checked by the `Switch` workflow
  (docs/SWITCH.md).

### Battle
- Lavos Core's fight: while the wave moves the background, the two columns of pixels at each edge of the screen show
  the background's own tiles again, as on the cartridge (the known difference of 0.35.0). A fight's background 32
  tiles wide wraps around at the screen's width; only a wider one shows its hidden columns there.

### Field
- A sound that an object plays when the party walks over it is played on every step the cartridge plays it, also
  while the screen already fades to the next room (the Sunken Desert's last room, on the way out: the third of three
  was missing).

### Options
- The frames between move a stage's mode 7 plane (the race) finer than a step between two frames.
- The frames between move a sequence stage's layers and sprites finer than a pixel at the internal resolution: a slow pan
  no longer steps a whole pixel at a time between two frames (ROADMAP X1).
- The frames between draw a sequence stage's fades part of the way: the brightness steps no longer hold between two
  frames (ROADMAP X1).
- "The display's" widescreen carries a fight's spell effects into the extra lines: a fire or a flash that covers the
  screen goes on above and below it (ROADMAP X13 R6).
- The gate warp's tunnel fills the widescreen's sides and "the display's" extra lines: its texture goes on with no seam
  (ROADMAP X13 R6).
- "The display's" widescreen draws the title's extra lines: the pendulum's plane goes on above and below the game's 224
  lines (ROADMAP X13 R6).
- "The display's" widescreen draws the special sequences' extra lines: in the race and the endings the stage's layers go
  on above and below the game's 224 lines, each with its nearest line's effects (ROADMAP X13 R6).
- "The display's" widescreen draws the fights' extra lines: the arena goes on above and below the view, and the HUD strip
  and the message window stand in proportion of the taller picture (ROADMAP X13 R6).
- "The display's" widescreen draws the world map's extra lines: the map goes on above and below the view, and the era
  placard keeps its place at the picture's bottom left (ROADMAP X13 R6).
- "The display's" widescreen places the dialogue boxes in proportion of the taller picture: the top window near its top,
  the bottom one on its last line, and the world under the box's old lines shows (ROADMAP X13 R5).
- "The display's" widescreen carries the per-line effects into the field's extra lines: the iris, the windows, the colour
  math and BG3's line-by-line scroll (a wave) go on above and below the view, each line taking the nearest game line's
  rule (ROADMAP X13 R4).
- "The display's" widescreen draws the objects in the field's extra lines too: a sprite crossing the view's top or
  bottom edge goes on whole, and the people above and below the view are there (ROADMAP X13 R3).
- "The display's" widescreen draws the field's extra lines: above and below the game's 224 the room's map goes on, the
  view held inside the room as the sides hold it. Past a room's top or bottom the lines show what the sides show past an
  edge, or black (the new option "Past a room's top and bottom", `extra_lines_past_edge`). The per-line effects, the
  fights, the world map and the menus come next (ROADMAP X13, R4-R6).
- The frames between draw a sequence stage's fixed colour part of the way, on a line whose fixed colour changed between
  two frames (ROADMAP X1).
- Steam margins: `ct_wide.dat` (format 4) now carries the cases the Steam release's own builder applies to some rooms
  instead of drawing their margins straight from the files (the Black Omen's glow band, the backgrounds of 25 groups
  of rooms). Make the Steam margins again from the setup to get them.
- Steam margins: outside the Black Omen (06B) the air's band is added to the planet in the sides as in the room; it no
  longer hides the planet behind a grey step beside the view, and the glow ends in the band.

### macOS
- The folder chooser takes a folder that holds `ct_assets.dat` alone: the game does not need the ROM beside the data.

### Tools
- The setup replays its recipes side by side on Python 3.11 and 3.12 too (the Linux package runs the player's own
  `python3`): `tools/recipes.py` read the names after `--progress` as an error there, and every recipe was then
  replayed one at a time.
- A crash report: if Belthasar crashes, it writes `ct_crash.txt` in its folder (the version's path, the game data's
  revision, the fault and where, the frame, the location and what the game was doing), a snapshot of the scene
  (`ct_crash.state`, as F5 writes) and on Windows a small minidump (`ct_crash.dmp`). Attach the `.txt` to a bug report.
  `CT_CRASH_REPORT=0` turns it off.

## [0.35.0-preview] - 2026-12-13

Make the game data again: `ct_assets.dat` now carries a revision stamp, and five captured battle tables nothing read
any more are gone. Belthasar checks the stamp when it starts and opens the setup by itself when the data was made by
another version.

### Battle
- Ayla's Charm shows its message and holds the turn as on the cartridge, and a stolen item reaches the bag.
- The last sparkle of Frog's tech 24 goes a frame before the wipe, as on the cartridge.
- Dual techs 5B and 61 and triple 74: an effect object newly linked to another moves with it from the next frame, as
  on the cartridge. Triple 71's rings arm as on the cartridge.
- Duals 4A, 56 and 47: the picture's edges match the cartridge.
- GATO is drawn like every other enemy (no visible change).

### Field
- Soft reset: holding L+R+Select+Start restarts the game in the field, on the world map and in a fight, as on the
  cartridge.
- The screen layers and windows a picture shows follow the game's next step, as the console's video chip reads them:
  the last column of a curtain wipe in the opening demo, the first picture of the Lavos sequence on the summit and a
  window over Magus's hall now match the cartridge.
- After a fight the field keeps the parts of its map the fight did not touch: a one-pixel column at the left edge in
  Ozzie's hall now matches the cartridge.

### Audio
- Sound command $30-$3F (play song 0-15) is handled as the sound driver does.

### Options
- Widescreen: a new size, "The display's", fits the picture to your screen in whole pixels with no border (1080p shows
  480 x 270 at 4x); the lines above and below the game's 224 are black for now.
- A new video option follows your screen's refresh (VSync on a screen within 1.25% of 60 Hz): one frame per refresh,
  with the sound resampled to match, so no frame is dropped or repeated by the two clocks' beat. Off by default; not
  yet tried on a real display.
- Frames between (60+ fps) now also smooths the sequence stages (the gate warp, the attract's race and panorama).
- Widescreen: the Flare's fire reaches the sides; in the attract's pan Zombor no longer blinks; the shake after the Ice
  Sword no longer draws a stripe where the 4:3 view meets the sides.
- Fill the bottom lines: the lines a lowered text box uncovers show their sprites again.

### Linux
- The package links gcc's OpenMP runtime statically and lets it sleep when idle (it spun a core before).

### Tools
- `tools/chronoret.py` looks up a ROM routine's name and notes in [ChronoRET](https://github.com/ThisIsAkill/ChronoRET)
  (ThisIsAkill's matching disassembly, MIT; credited in CREDITS.md), and `tools/romdis.py` prints those names beside its
  listings. A reading aid for reverse engineering; the ROM and the oracle stay the reference.
- The playthrough route reaches Ozzie's Fort as a side quest, end to end.
- The playthrough route plays the Rainbow Shell to its end: Toma's grave, the Giant's Claw, the trial and Yakra XIII.
- The playthrough route plays the Northern Ruins with Frog to their end: Cyrus's grave and the Masamune, the east
  wing repaired, and the pendant's boxes in 600 A.D. and 1000 A.D.
- Large internal reorganisation of the field's and the battle's code into smaller files (no behaviour change).

## [0.34.0-preview] - 2026-12-09

### Battle
- Enemies a run-off hides leave the screen on the cartridge's frame, not one picture early (Keeper's Dome).

### Field
- After the X menu the field keeps the words the menu's own screens left in its background maps (the Equip screen's
  panels and lists): after a menu on the way to Ozzie's fort the map's left edge differs from the cartridge's in a
  one-pixel column only.
- A scrolling column ships the map image's own words past the ones it builds, as on the cartridge.
- A party member whose script returns to its idle keeps its looping animation: on the bridge of switches the party's
  walk is no longer a step behind the cartridge's.
- A moving object that walks into a wall keeps counting down its step, as on the cartridge: its next move starts on
  the cartridge's frame, and the game's memory holds the same step counters.
- After a fight the field shows the fight's last effect graphics where the map's lowest characters live, as the
  cartridge does: the one-pixel column at the left edge in Ozzie's hall now matches.

### Options
- A room that costs more than a frame to draw on your machine now runs a little slow instead of dropping to a few
  pictures a second: climbing Death Peak in 16:9 widescreen fell to about 3 FPS (issue #66). The game stops skipping
  pictures when skipping does not catch up, the widescreen no longer rescans the whole room each frame for a hidden
  background, and the frames between (60+ fps) no longer start a picture that would end after the frame's time.

## [0.33.0-preview] - 2026-12-08

Make the game data again: `ct_assets.dat` gains one table of the world map (the launch velocities of its objects, C6:F640).

### Field and world
- The party's followers take their step and animation inside their own turn of the scripts, as on the cartridge: an
  object that draws a random number after them draws the cartridge's (Death Peak).
- An object brought back by a script keeps its own countdown to its next turn: Marle and Frog take the cartridge's poses
  after the exchange at Frog's joining.
- The lead's animation keeps the cartridge's beat when a script hands him back his own control at the End of Time, and the
  sparkles there change on the cartridge's frame.
- After a menu the animated tiles start again from the tileset's own graphics, as on the cartridge (Truce's fountain
  after the shop).
- A menu's entry fade draws the field's own picture from its first frame: the colours that step on that frame show,
  as on the cartridge (the flames in the End of Time's shop).
- After the menu, the room's background keeps the menu's blank cells in the tilemap's last column, as on the cartridge
  (the left edge of Arris dome).
- While a song loads, the screen keeps the colour effect the console last shipped, as on the cartridge (the red flash on
  the bridge before the Black Tyrano).
- When a script hands control back to the player, the leader's idle animation keeps its step, and the animations of
  the characters around him with it, as on the cartridge (the R-series before their fight).
- On the world map, A pressed as a step ends enters the location on the leader's next frame, as on the cartridge: the
  fade out begins on the cartridge's frame (the Keeper's Dome road in 2300 A.D.).
- A message box stops typing while the screen fades into a menu, as on the cartridge (`Got 1 Lapis!` before Algetty's
  shop).

### Battle
- The hands over a combo tech's partners blink in the cartridge's colours (Ice Sword in the Geno Dome's elevator).
- While a fight boots with sprites on the sub screen alone, a sprite of the lowest priority stays under the sub screen's
  layer (the Naga-ette under the carpet in Manoria's cathedral).
- At the end of an effect, the room's colours come back a picture later, after that frame's palette upload, as on the
  cartridge (the light in Medina's inn).
- A script's reset of a combatant's draw offsets is on the picture a frame later, as on the cartridge (the Flea's
  orbit around Frog).

### Menu
- In the party exchange screen the characters' weapons keep their colours, as on the cartridge (a white pixel on Crono's
  foot).
- With the items confiscated (the Blackbird), going back from the Item screen to the ribbon leaves the item window
  empty, as on the cartridge.
- The party panels show each member's own attack icon, not the weapon's: it stays with the weapons confiscated. An empty
  equipment slot's name is blank instead of a number.
- While a Tech's target is being picked, the list's scrollbar arrows stop blinking and pick up where they stopped, as
  on the cartridge.
- Picking a Tech while its description is still being typed holds the description for one frame as the target window
  opens, as on the cartridge.
- Opening the equipment list again on the same piece types its description again from the start, as on the cartridge
  (it showed the whole line at once).
### Field, battle and world (the full-frame audit)
- In a fight, the selection bracket around a character an enemy's move has just displaced follows on the next menu
  refresh, as on the cartridge (it jumped four frames early).
- In a fight, a multi-part enemy's pieces (the Dragon Tank, Zombor) and an enemy that circles its target (Masa & Mune,
  Flea, Dalton's ball) take a move the script makes on the next picture, as on the cartridge (they jumped a frame early).
- After the fight with Magus, the castle's wavy background and the closing circle play for their 106 frames before
  Marle speaks, and Magus's pose loop is back in step with the cartridge.
- A room change during a slow fade shows full brightness on its first frame; a figure that appears under a colour fade
  shows its own colours for one picture; the frozen Marle in the Lavos scene faces away, as on the cartridge.
- The Config screen finishes typing the old value before the new one; the Equip screen's way back slides in the clock
  it showed before; moving off Item on the menu ribbon keeps the scrolled list until the next screen.
- Leaving the menu after changing the party puts the followers back on their trail, as on the cartridge (they took
  other steps until the next room).
- The 2300 A.D. map's drifting dust keeps its phase across a second visit, as on the cartridge.
- A fight that starts over a waving field (Death Peak's snow) keeps the field's wave still on its first pictures, and the
  fight's own sprite graphics arrive on the cartridge's frame (Mt. Woe), as on the cartridge.
- A room's background no longer flickers with stale cells after a load (the Guardian's room).
- In a fight, the menu's gauges, the command hand, a technique's description and the HUD digits change on the
  cartridge's frame around an action's start and the results lines; "Can't run away" goes up on the cartridge's frame.
- The party is no longer drawn white through Death Peak's flash, and the lead no longer stands a pixel low after a room
  change in the wind.
- A defeated enemy's body no longer shows for one frame as it dissolves; the Lavos scene's fixed circles mask the sky.
- The Black Omen map's sprites show their own graphics; the lead's first step on Ozzie's way lands on the cartridge's
  frame.

## [0.32.0-preview] - 2026-12-03

The game data (`ct_assets.dat`) is the same as 0.31.0's: it can be copied across.

### Battle
- The last form's exit (the Core) waits out its effect teardown's last frame before the exit tail, as on the cartridge:
  the field's animated tiles and the play clock come back in step.
- A layer on the sub screen alone takes its own line scroll: the Core's scene waves over the vortex in its collapse.
- After a fight, the lead waits for the return's last frame before walking, as on the cartridge.
- A layer on the sub screen is not drawn when the colour math takes the fixed colour (the Core's green rays).

### Field and world
- The lead keeps the animation a script gave him when he goes back to his own control (Crono's nod to the queen).
- The fade before the race keeps the bottom lines black.
- A world object spawned with the object table full restarts the last one, as on the cartridge (the Day of Lavos record).

### Tools
- `tools/rom_coverage.py` reads bare and ranged ROM citations; the source now cites the routines and addresses its
  coverage map found ported but unnamed.

## [0.31.0-preview] - 2026-12-02

The game data (`ct_assets.dat`) is the same as 0.30.0's: it can be copied across.

### Battle
- A dissolving enemy blanks only its own tiles in the fight's sprite memory.
- A teleport keeps the movers' feet in the picture.
- A pose published on an action's last frame is shown, as on the cartridge.
- An afterimage's copies are drawn at the points just recorded, and behind the objects drawn after their combatant
  (the Flea's jump, the attract's Ice Sword, the Core's fight).
- An effect object, the selection bracket and the target hand keep their own sprite priority.
- A fight's boot shows the colours the console ships every frame, and stops the field's sprite palette effects
  (Kajar's statue).
- A fight's sprite uploads send the whole zeroed runs, so an absent combatant's slot is blank (the Blackbird).
- An effect object linked to a teleporting leader keeps the leader's point on the teleport's frame.
- The fight's exit: the first four sprites leave the screen, a corpse with no routine waits for the whole action, the
  victory message types one more letter on its first frame, and the scroll counters are stored before the drift.

### Field and world
- A sprite on both screens adds its own colour to itself, as on the console.
- A room's load keeps the tilemap half it does not rewrite.
- The lead's walk animation starts on the frame the d-pad starts the walk.
- A menu's entry fade is drawn live; the field menu's video memory is kept in the tilemap image.
- The dialogue's decision hand is the menu font's characters, in the text's palette.
- The window wave's text box takes the colour window per pixel.
- The diagonal walk starts from the lead's own position.

### Menu
- A sale's close restarts the shop scrollbar's blink.
- The Tech list's cursor wraps when the list has no scroll range.

### Tools
- `tools/no_drift_lint.py`: the simulation reads no host clock or random source.
- `tools/rom_coverage.py`: the ROM routines the cartridge calls along the playthrough that `src/` never names.

### Project
- A changelog, a security policy, a code of conduct, issue labels, CODEOWNERS and a proposal template.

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

[Unreleased]: https://github.com/TemplarServant/BelthasarProject/compare/v1.0.0...HEAD
[1.0.0]: https://github.com/TemplarServant/BelthasarProject/compare/v0.41.0-preview...v1.0.0
[0.41.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.40.1-preview...v0.41.0-preview
[0.40.1-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.40.0-preview...v0.40.1-preview
[0.40.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.39.1-preview...v0.40.0-preview
[0.39.1-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.39.0-preview...v0.39.1-preview
[0.39.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.38.0-preview...v0.39.0-preview
[0.38.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.37.0-preview...v0.38.0-preview
[0.37.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.36.0-preview...v0.37.0-preview
[0.36.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.35.0-preview...v0.36.0-preview
[0.35.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.34.0-preview...v0.35.0-preview
[0.34.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.33.0-preview...v0.34.0-preview
[0.33.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.32.0-preview...v0.33.0-preview
[0.32.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.31.0-preview...v0.32.0-preview
[0.31.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.30.0-preview...v0.31.0-preview
[0.30.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.29.0-preview...v0.30.0-preview
[0.29.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.28.0-preview...v0.29.0-preview
[0.28.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.27.0-preview...v0.28.0-preview
[0.27.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.26.0-preview...v0.27.0-preview
[0.26.0-preview]: https://github.com/TemplarServant/BelthasarProject/compare/v0.25.0-preview...v0.26.0-preview
[0.25.0-preview]: https://github.com/TemplarServant/BelthasarProject/releases/tag/v0.25.0-preview
