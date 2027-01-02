# Packs

A pack is a folder of pictures, songs, sound effects and words that Belthasar shows and plays in place of the game's own. It is a mod: with no pack chosen
nothing of it runs, and the game itself does not change with one. Today a pack can hold the **figures of the field**
(the party, the townspeople, the enemies walking about), the **combatants of a fight**, which are the same figures, and the
**scenery** both stand in, and the **techs**, their sprites (the sparks, flames and blades of techs, items and attacks) and their backgrounds, at up to four times
the original resolution. The figures may have as many colours as you like. It can hold
**songs**, **sound effects**, the **dialogue** and the **words** of the menus, the fights and the maps too ("The songs", "The sound effects",
"The dialogue" and "The other words" below), with pictures or without.

## For players

1. Put the pack's folder in a folder named `packs`, next to your `ct_settings.ini` (on Windows and Linux the game's data is
   there too; on a Mac it is `~/Library/Application Support/BelthasarProject`): `packs/<name>/pack.ini`.
   A pack that came as a .zip may stay one: put the file in `packs` and, in the game, press F1, tab *Video*, *Unpack <file>*. Its folder is
   made and the pack put on; only a pack's own files are taken out. A pack of that name which is there already stays as it is: to have a newer one in its place,
   delete or rename its folder first
   (`Belthasar --pack-install <file.zip> <folder of packs>` does the same without the game). On Android choose the .zip in the app's file
   screen ([ANDROID.md](ANDROID.md#packs)); on the Switch `packs` is beside `Belthasar.nro` ([SWITCH.md](SWITCH.md#packs)).
2. In the game, press F1, tab *Video*, *Pack*, and choose it. A folder that is not listed is named below the list, with the
   reason (most often a folder inside the folder, from the way it was unpacked).

The internal resolution is at least the pack's while one is on. A pack at 3x looks best at 3x: at 4x some of its columns
are drawn twice. The widescreen and the frames between work with a pack: the figures beside the view take its art too, and
so do those in the lines *The display's* widescreen adds above and below. Between two frames the art moves with its figure,
in steps of the enlarged picture's pixels.

What the pack does not have shows the game's art. So does a figure the port cannot draw from a pack yet: one that the scene
tints with the colour math (past the original view, every one in such a scene), one under a caption in a tinted scene, and in a
fight a defeated enemy while it dissolves and a figure under two lights at once. A fight's shadows, numbers and cursors are the
game's own, and of its effects what is light and no drawing: beams, circles, flashes ("The sprites of the techs" and "The backgrounds of the techs" below).
A figure is always drawn whole from one or the other.

The scenery is replaced a tile at a time: a pack may hold a floor and leave the walls. It is drawn in the widescreen, in the
lines above and below, between two frames and in fights. The game's art stays

- on the overworld and in the special sequences (the race, the Epoch's flights), which are not the field's map;
- where a figure is mixed with the scenery behind it (a gate's light, a ghost): the figure is the pack's, what shows
  through it the game's;
- in a fight, while the picture breaks into squares as the party flees;
- in the Steam release's margins, and in the few tiles whose place in the game's files is not known.

Which part of a figure the scenery hides follows the shapes of the game's own tiles.

## For artists

*F1, Video, Export the party's art* writes `packs/original`: the field pictures of the seven characters from your own copy
of the game, enlarged four times. *Export the scenery*, beside it, adds the tiles of every place and of the fights to the same
folder: 202 pictures with their texts, 30 MB ("The scenery" below). *Export the techs' art* adds the 240 sheets of the techs' sprites and the 109 of their backgrounds, 7 MB. Copy that folder under another name and draw on the copy.

From a command line any figure can be exported, at any scale:

```
Belthasar --art-export <folder> [<sheet>[-<sheet>]] [<scale 1-4>]     (default: 0-6, at 4)
Belthasar --art-check <folder>                                        (reads every picture; names the ones refused, and why)
Belthasar --art-export-map <folder> location|sheet <n>[-<n>] [<scale 1-4>] [row <0-7>]     (the scenery: "The scenery" below)
Belthasar --art-export-tech <folder> [[bg/]<sheet>[-<sheet>]] [<scale 1-4>]     (the sprites of the techs, or with bg/ their backgrounds; default: all of both, at 4)
```

An export writes the frames the figure has. Before 2026-12-24 it wrote more for most of them: after Crono's `247.png`, Marle's
`240`, Lucca's `243`, Robo's `198`, Frog's `244` and Magus's `253` came chopped-up or empty pictures, which the game never shows.
They are safe to delete, and `--art-check` names them in a pack made from such an export. (A few townspeople keep a frame that looks
chopped up: their animations ask for it, and the game can draw it that way.)

An export never writes over a picture that is there, so a figure can be added to a pack you are drawing. It keeps the
pack's own scale, and says so if you ask for another. To have an original back, delete the file and export again.

While the game runs, pick the pack again in the list to see the files you have changed.

### The files

```
packs/<name>/pack.ini                       scale=4
packs/<name>/field/<sheet>/<frame>.png      e.g. field/000/012.png        (a figure)
packs/<name>/map/<sheet>.png                e.g. map/109.png              (the scenery)
packs/<name>/map/<sheet>.row<row>.png       e.g. map/109.row3.png         (the same in colours of your own)
packs/<name>/tech/obj/<sheet>.png           e.g. tech/obj/218.png         (the sprites of the techs)
packs/<name>/tech/bg/<sheet>.png            e.g. tech/bg/000.png          (the backgrounds of the techs)
```

- `<sheet>` is the figure: 0 Crono, 1 Marle, 2 Lucca, 3 Robo, 4 Frog, 5 Ayla, 6 Magus, then the others up to 511. The
  number has three digits. A figure the pack does not name keeps the game's art.
- `<frame>` is one pose of it, facing included, as the game numbers them. A pack may hold only some: a pose that is missing
  shows the game's art, so a half-drawn pack switches back and forth as the figure moves.
- `scale` in `pack.ini` is the pictures' pixels to one of the game's, each way: 1, 2, 3 or 4, the same for the whole pack.

### The pictures of a figure

- **PNG**, of any kind but interlaced.
- **The size is the exported one.** It is the frame's box at the pack's scale; the figure does not move when it is redrawn, so
  keep the picture where it is on the canvas. A picture cannot reach past that box yet.
- **Parts of the canvas never show.** The game builds a figure of 16x16 pieces, and only what lies on one of them is drawn;
  most frames have corners with no piece. An outline a little wider than the original's is fine on a piece and cut where
  there is none. `--art-check` counts the pixels painted there.
- **The colours**, in one of two ways, a choice for each picture:
  - *The figure's own twelve.* The exported files are indexed: a palette, and each pixel a place in it. A picture that keeps
    the palette's colours in their order is drawn in the figure's colours of the moment, exactly as the game's art is.
    The game does change them as it runs: a fade, a tint, a townsperson in other clothes. Entry 0 is transparent, as in
    any indexed file that says nothing of transparency. (An
    editor that fills the palette up to 256 entries does no harm, as long as the pixels use the first ones.)
  - *Colours of your own.* Any other PNG: full colour, a palette of up to 256, soft edges (part-transparent pixels). They show
    as you drew them. When the game changes the figure's palette, each pixel follows the nearest of the colours the
    game's art of that pose has, and keeps its distance from it, less as the palette goes dark or white. A fade to black
    or to white comes out right whatever your colours are; a tint and other clothes come out close, not exact. Under a layer
    of light the game lays over a scene (a sunbeam, fog), a pixel has the original's 32 steps a colour.
- **The weapon.** The last three entries of the palettes of Crono, Marle, Lucca, Frog and Magus are the weapon's colours.
  The file has them black, because the game takes them from the weapon in use. In the first way they are places like the
  others, and you may give them any colour to see what you are doing. In the second, a pixel you leave black on the game's
  weapon takes the weapon's colour; one you paint keeps yours. (Sheets 94, 95, 505 and 506 use them too.) Everywhere else
  they are nobody's: a picture that uses them is in colours of its own.

### The scenery

The game builds its places from tiles of 8x8 pixels, kept in sheets of up to 256 (most have 128). A
picture of `map/` is one such sheet: 16 tiles a row, at the pack's scale. A place uses up to nine of them, and most sheets
serve several places, so a tile you draw changes everywhere it is used.

`Belthasar --art-export-map packs/mine location 12` writes the sheets of location 12; `sheet 109` or `sheet 100-120` those
sheets; `location 0-511` everything (202 pictures), as the button in the options does. Beside the pictures it writes texts, which the game does not read:

- `map/list.txt`: every sheet with the locations that use it, and every location with its sheets. A location has the name
  the world map gives it; the rooms behind it have a number alone.
- `map/<sheet>.txt`: which layer the sheet is for, the locations that use it, and **the palette rows each tile appears in**.

**The colours** follow the game's, or are your own, as a figure's. A sheet has none itself: the game keeps eight rows of 16 colours for a place (the front or back
layer, BG3, has eight rows of 4), and each tile on the map says which row it takes. The same tile may be a green bush in
one corner and a brown one in another. So the exported file is indexed, its palette those eight rows, one after the other,
as they are in the first location that uses the sheet; each tile is shown in the row it takes most often there. What the
game reads back is the colour's *number in its row*: colour 5 of any row is colour 5 of the row the map says. Draw a tile in the row
it is shown in and look at its text for the others it will appear in. The first colour of each row is transparent.
Fades, the time of day and every other change of the palette apply by themselves.

- Keep the file indexed, with the palette as it is (one filled up to 256 entries does no harm). Any other PNG of that name is
  refused, by name and reason.
- Keep the size: 128 pixels times the scale, by the sheet's rows.
- An animated tile has all its pictures in its sheet; each is replaced by itself.
- A tile whose text says `-` is on no map; `--art-check` names sheets painted only there.

**Colours of your own.** A picture with a palette row in its name, `map/109.row3.png`, may be any PNG and shows the colours you
painted. `... sheet 109 row 3` exports the sheet that way, every tile in row 3 as the first location that uses it has that row.

- In that place, and in the tiles the map shows in that row, the colours are yours exactly. Where the row's colours are
  others (a fade, night, another location) each pixel follows the nearest of the colours the game's art of that tile has, by the
  rule of the figures above; the same goes for the tiles the map shows in another row.
- A tile that is green in one row and brown in another wants a picture for each: a sheet may have one for every row, `row0` to
  `row7`. A row that has none takes the picture of the lowest row that is there.
- With a picture of this kind the sheet's `109.png` is not read.
- A pixel less than half opaque is clear, any other solid: the scenery has no soft edges.

### The sprites of the techs

What a tech, an item, a weapon or an enemy's attack throws about is built from sheets of 32 tiles of 8x8 pixels, two rows of 16. A picture
of `tech/obj/` is one such sheet: 128x16 pixels times the pack's scale.

- **Which sheet is whose**: `tech/list.txt`, written beside them, has every sheet with the techs, items, weapons and attacks that
  load it, and every one of those with its six sheets. Loading a sheet is not using it all: many load four and draw a few tiles.
- **A sheet is shared.** What you draw in it shows in everything that loads it. 44 of the 240 have
  one user, the others several; look at the list before you begin.
- **The colours are the effect's.** Keep the file indexed: the game reads only the *number* of each pixel, 0 to 15, and the effect
  gives it a colour, which often changes as it runs. The same sheet may be a yellow fire in one tech and a blue one in another.
  The file has the colours of the first that loads it, to see what you are doing, and grey for a number that one does not set;
  changing them changes nothing. **Beware of an editor that renumbers**: saving with the palette "optimised", reduced or sorted keeps the picture as you see it and gives its
  pixels other numbers, so the game shows other colours. Turn that off; `--art-check` tells of sheets that look so. Number 0 is clear, and no pixel is part transparent. Another kind of PNG is refused, by name and reason.
- **Draw inside the tiles.** The game places the tiles one by one, turned and mirrored, large pieces being two rows of two. A shape
  cannot grow past the tiles the effect shows, and two tiles side by side in the sheet are not always side by side on the screen.
- **What stays the game's**: how the pieces move, for how long, and their colours; beams, circles and
  flashes, which are light and no drawing; the numbers, the hand, the shadows, the signs of a status; a piece while the enemy it covers
  dissolves, and where two lights cross it. In the widescreen, what flies past the original view. After a saved moment is loaded in the
  middle of a tech, the tiles that were already there.
- A sheet no tech, item or attack loads (16 of the 256) is not exported, and `--art-check` names a file that has its number.

Between two frames the new art moves with its piece, as the game's does.

### The backgrounds of the techs

The large pictures of an effect, those no figure could hold (Frog Squash's frog, a wall of water, a bolt across the screen), are a
background of their own, built from sheets too: a picture of `tech/bg/` is one, 128x16 pixels times the pack's scale, 32 tiles of 8x8.
What is said above of the sprites' sheets holds, with these differences:

- **Four numbers**, 0 to 3, and not sixteen: 0 is clear. The export has the three colours the first user begins with; the game often changes them as
  the effect runs, or line by line, as in the frog's rainbow.
- **Which sheet is whose**: the part BACKGROUNDS of `tech/list.txt`, and the numbers after `+ bg` in the line of a tech. Only the
  sheets with a tile in somebody's picture are there, 109 of the 128; 22 have one user.
- **Large shapes cross sheets.** The game lays these tiles in squares of 16x16 pixels: the two rows of a sheet are the upper and the lower half.
- The game mixes a background with what it covers (added, halved, or taken away) and cuts it with its windows. Your art takes the same
  mixing and the same cut, over the sprites and under them. A beam or a circle that is such a window filled with one colour has no picture.
- **What stays the game's**: in the widescreen, the figures past the original view where a background crosses them, and the few
  backgrounds the port carries on past that view by scattering their pieces; all of it while the picture breaks into squares.

A refused picture is named with its reason under *Pack* in the options, and by `--art-check` (`--pack-check` is the same command), which also names the
files the game never looks for (a folder `0` in place of `000`, a file `12.png`) and the pictures of frames the figure does
not have.

The exported pictures are the game's own art: they are for your work, not for passing on. A pack to share holds pictures
you drew.

### Sharing a pack

Make a plain .zip of the pack's folder, the folder included: its name is the pack's. The game unpacks it by itself, and says why if it cannot.

- **A pack must not carry the game's own recordings, pictures or texts**, nor anyone else's you have no right to share. What the exports write is
  the game's: take out of the folder every file you did not change, and the lists (`list.txt`, `where.txt`) too.
- Only a pack's files are taken out: `pack.ini`; PNG in `field`, `map` and `tech`; WAV in `music` and `sfx`, and OGG in `music`; the texts; and, beside `pack.ini`, notes of
  yours (.txt, .md). Anything else in the archive is left out. Capitals in
  their names and folders become small letters, but for the notes'.
- One pack an archive, with none of its files beside its folder, packed the usual way, with no password, under 2 GB and no file over 128 MB. Names
  have to be fit for Windows too: none with `< > : " | ? *`, ending in a dot or a space, or called `CON`, `NUL` and the like. (In the name of the
  pack's own folder the game puts `_` for such a letter.)
- Letters with accents are best kept out of names. Some programs, Windows' own `tar` among them, write them in a way that does not say which letters
  they are: the pack is installed with `_` in their place in its name, and a note named so is left out.

## The songs

```
packs/<name>/music/<song>.wav          e.g. music/069.wav            (plays round and round)
packs/<name>/music/<song>.once.wav     e.g. music/058.once.wav       (plays once)
packs/<name>/music/<song>.ogg          e.g. music/069.ogg            (the same as an OGG; and <song>.once.ogg)
```

- **To start**: F1, tab *Video*, *Export the songs* writes the game's own, 82 of them, to `packs/original/music`, each where a pack's
  goes. It takes some minutes and 1.3 GB, with the menu open: closing it stops the export, and the next one goes on from there.
  (From a command line: `Belthasar --songs-export <folder> [<song>[-<song>]]`.) A song that goes round has its loop points, one that
  ends is a `.once.wav`. Seven are sounds of a place that never come round the same: of those the file has three minutes.
  Used as a pack, an exported song is the game's sample for sample up to the loop's end; the game's own waves and tremolos then
  go on a little differently each time round, the file's do not.
- `music/where.txt`, written with them, says **where the game plays each song**: the places, the scripts and the world maps that ask for it.
  (Alone: `Belthasar --sounds-where <folder>`.)
- `<song>` is the song's number, 000 to 082, three digits. To find it by ear, choose any pack and play until you hear the song: the options
  say under *Pack* which number is playing, and whether it is the pack's or the game's own.
- **A WAV file** of 8, 16, 24 or 32 bits, or 32-bit float; mono or stereo; 8,000 to 192,000 Hz. Any sound editor saves one.
  The sound is mixed at 32,040 Hz, the console's own rate, so nothing above 16 kHz is heard.
- **Or an OGG file**, about a tenth of the size: OGG Vorbis (not Opus, which may also be called .ogg), mono or stereo, at the same rates, under 512 MB,
  one song a file (a cover picture in it does no harm). MP3 and FLAC are not read, and the sound effects are WAV only. One song has one file: with a WAV and an OGG of the same number
  the first one found plays and the other is refused.
- **The loop.** The whole file repeats, unless it has loop points of its own (a `smpl` chunk, which most editors write as "loop" or
  "sampler loop"): then it plays from the start to the loop's end and goes back to the loop's start. Use `.once.wav` for the
  short tunes that end (a fight won, a night at the inn): such a file never repeats.
- **The loop of an OGG** is in its tags (comments), whole numbers of samples at the file's own rate: `LOOPSTART`, where the song goes back to, with
  `LOOPLENGTH`, how many it repeats, or `LOOPEND`, **the sample after the last one played** (`LOOPSTART` + `LOOPLENGTH`; a WAV's loop end is the last one
  itself). `LOOPSTART` alone repeats to the song's end, and with none of them, or all of them 0, the whole file repeats. Tags that do not agree, do not fit the song, or
  leave `LOOPSTART` out are refused. They count from the first sample of the file there is: after cutting its beginning off, set them again. An editor of tags writes them; so does `ffmpeg -i mine.wav -c:a libvorbis -q:a 6 -metadata LOOPSTART=441000 -metadata LOOPLENGTH=2646000 069.ogg`.
- **A file that cannot be played** is refused, and the game's own song plays: the options say how many and the first one's reason, and `--pack-check`
  (below) names them all. An OGG with a damaged part anywhere is one of them, and the reason says at which second; one that only ends early plays.
- **The loudness** is the file's own. When the game fades its music, lowers it, pauses it or goes back to mono, the song does the same.
- After a fight the song goes on from where the fight cut it, as the game's does.
- The sound effects no longer take two of the music's voices while one of the pack's songs plays.

The game does not know of the file: it goes on playing its own song unheard, and a scene that waits for its music waits for the
original's. So a recording of about the same length and pace fits best where the picture follows the music (the opening, the ending),
and a song the game sends to another part of itself by a command does not follow it: the file goes on.

A pack with songs, effects or texts and no pictures needs no `pack.ini`. Do not pass on recordings of the game's own music, nor of anyone
else's you have no right to share.

## The sound effects

```
packs/<name>/sfx/field/<effect>.wav    e.g. sfx/field/000.wav     (the menu's cursor; everywhere but in the fights)
packs/<name>/sfx/battle/<effect>.wav   e.g. sfx/battle/042.wav    (in the fights, where the same number is another sound)
```

- **To start**: F1, tab *Video*, *Export the sound effects* writes the game's own, 379 of them, to `packs/original/sfx`, each where a
  pack's goes, with `list.txt`: the numbers, the seconds, and which go on until the game stops them; `where.txt` says which places play each one of `field/`. (From a command line:
  `Belthasar --effects-export <folder>`.) Listen, and put your own sound under the same name in your pack. With a pack that has
  effects on, the options also say the number of the last one played.
- **A WAV file** as a song's is, up to a minute long. An effect with no file stays the game's.
- **How it plays**: once, from the moment the game's starts, to the file's end, even where the game's is shorter. The game cuts it as it
  cuts its own: when another effect starts on the same two voices, when it stops them (a fight's action does as it ends), when
  a song starts. So a long tail is not always heard whole.
- **One that goes on** (an engine, a wind) needs loop points in the file (a `smpl` chunk): the loop repeats for as long as the game's
  effect lasts, and the rest of the file follows. Without them it plays once and is silent until the game stops it.
- **The loudness** is the file's own, at the middle. The game's place from left to right, its fades, its pause and the race's rising
  engine apply to it. The echo a song adds to the game's effects does not.
- While a pack with effects is on, the music keeps its voices, as with the option of that name: on the console an effect takes two.

The exported effects are the game's own sounds: they are for your work, not for passing on.

## The dialogue

```
packs/<name>/texts/<table>.txt         e.g. texts/18D000.txt      (the boxes of one of the game's 26 tables)
packs/<name>/texts/1EFF00.txt          the three boxes of a treasure: 0 an item, 1 gold, 2 empty
```

- **To start**: F1, tab *Video*, *Export the texts* writes the game's own, 4,344 boxes and the other words below, to
  `packs/original/texts`. (From a command line: `Belthasar --texts-export <folder>`.) Copy a file to your pack and change the words; delete the boxes you do not change, or
  leave them. A box that is not in the pack stays the game's.
- **A file** is plain text, saved as UTF-8:

```
# 221
[002]
{marle}: There!
   There it is!
---
{crono}, look!
```

- **`#`** begins a remark, which is not shown: here the places that show the box. **`[002]`** is the box's number in the table; keep it.
  Its first page follows, four lines at most; **`---`** begins the next page.

- **Names and numbers** the game fills in: `{crono}` `{marle}` `{lucca}` `{robo}` `{frog}` `{ayla}` `{magus}`, as the player named them;
  `{first}` `{second}` `{third}`, the party's; `{hero}`, `{epoch}`, `{item}`, `{number1}` to `{number3}`.
- **Letters**: the game's font, and over its letters the grave, the acute, the circumflex, the tilde, the diaeresis, the ring, the
  caron and the cedilla: á à â ã ä å č ç ñ; also ¡ and ¿. Other alphabets are not drawn.
- **A line** holds 240 points, about 40 letters. Lines are not broken for you.
- **The pages stay the game's**: as many, in the same order, because the scene goes on with its own text: a page of yours types in the time
  the game's takes, faster if it is longer. A page too many is never shown; for a page missing, the game's own appears.
- **A choice**: each answer stays on its line, with the six spaces before it, where the hand points.
- `Belthasar --pack-check <folder>` names every line that would be cut or not shown, with its file and number.
  A line with names in it is measured with the widest a player can give.
- **An item the pack renames** (below) has its new name in the dialogue too, where the box takes it from the game: where the exported file has
  `{item}`, in the boxes you leave to the game as well. Many boxes spell an item's name in plain letters: those keep it until you change the box.

The exported texts are the game's own: they are for your work, not for passing on.

## The other words

The names of items, techs, enemies and places, and the words of the menus and the fights, are nine files beside the dialogue's, in the
same folder; *Export the texts* writes them too, 1,217 entries.

| `texts/` | An entry is | It holds |
|---|---|---|
| `items.txt` | the name of an item; its icon stays | 10 letters |
| `item_descriptions.txt` | the line that tells of it, in the menus and the shop | 208 points |
| `techs.txt` | the name of a tech | 11 letters, 10 after a star |
| `tech_descriptions.txt` | the line that tells of it; 118 to 120 are the names of the Tech screen's tabs | 208 points, a tab's name 136 |
| `enemies.txt` | the name of an enemy | 11 letters |
| `enemy_techs.txt` | what the window over a fight says as an enemy acts | 240 points |
| `battle_messages.txt` | that window's other messages: what a fight gives, a level, a flight | 240 points |
| `places.txt` | the name of a place of the overworld, and the label of its map | 96 points |
| `menus.txt` | every other word of the menus and of a fight's strip | told at each |

```
# 10 letters
[012]
Machado
```

- **A file** is written as the dialogue's: UTF-8, `#` a remark, `[012]` the entry's number, the same letters and accents. An entry has **one line**.
  Over each the export says how much its place holds and, in `menus.txt`, where it stands. The numbers of `menus.txt` never change: they
  are this project's, not the game's. The words go on the line **below** the number, never beside it.
- **The blanks before a word count.** The titles of the saves (`menus.txt` 090 to 116) and their eras (120 to 127) stand in the middle only by the
  blanks in front of them: count yours anew for a longer or a shorter title.
- **Signs the game adds**: a `:` after `menus.txt` 022 to 024, a `#` after 038. Leave them out; the export tells where.
- **Leave out what you do not change**, or leave it as it is: an entry that is not there, or is the game's own, leaves the game's drawing alone.
- **Letters and points**: most names stand in the small font, a cell a letter, accents included (a capital is pressed down a little to make
  room for its accent). That font has no heart, note or infinity sign. Lines and places are in the dialogue's font, about six points a
  letter. What does not fit is cut at a whole letter; it never leaves its place.
- **Words in braces**: `battle_messages.txt` has `{name}` (the character the message is about), `{enemy}`, `{tech}`, `{item}` and
  `{number1}` to `{number3}`, each only where the game's own line has it; you may put them in another order.
  `tech_descriptions.txt` has the characters' names, `places.txt` those and `{epoch}`. The other files have none.
- **Two entries the game spells alike** (some items, techs and words of `menus.txt`) cannot have different words: the first one you change is shown for
  both, wherever they are named. Enemies, descriptions and places can.
- **Only the picture changes.** The game counts, types and waits by its own words: a line of yours is typed in the time the game's takes. A name the player
  chose stays, whatever it is.
- `Belthasar --pack-check <folder>` names every entry that would be cut, is not the game's, has a letter the font lacks, misses a word in
  braces or has its words beside its number, and a file that is not UTF-8. *Pack*, in the options, counts the entries read and tells the first remark.

Not words but pictures, so not in these files: MISS and the numbers of a fight, the HP and MP over the party there and the MP over a tech's cost, the titles of the panels, the plate of a member's element in the
Equip menu, the signs of the eras, the screen that asks for a
name and the one that picks the battle mode (its texts are), the captions and the credits. Twenty-seven names in the
game's list of places that no place of it uses are not in the player's data, and so not in the export.

## How it works

`src/mods/artpack.c` reads the packs (`src/mods/png.c` the pictures), `src/app/field_hd.c` (`src/app/battle_hd.c` in a fight) decides which
figures of a frame take them and `src/mods/hdraster.c` draws those on the enlarged picture. The plan behind it is
[DECOUPLING_PLAN.md](DECOUPLING_PLAN.md), "P6, step by step". The scenery's part is `src/mods/artmap.c` (the files) and `src/mods/maphd.c`,
`src/app/field_maphd.c` (the drawing): beside the frame the map is composed again at the pack's scale, by the steps the frame
took, once with the pack's art and once with the game's; where the finished frame still shows the second, the enlarged
picture takes the first. `tools/artmap_check.py` is its check. The sprites of the techs are `src/mods/arttech.c` (the files and the list): a fight's
picture of the sprites' memory (`src/render/fight_obj_vram.c`) remembers which sheet each tile came from, and `src/app/battle_hd.c` takes the same tile of
the pack's. Their backgrounds are drawn with the scenery, by `src/app/field_maphd.c`: `src/render/fx_sheets.c` says which sheet each tile of the effect came
from, and `src/render/fight_fx.c` does a line of it with the pack's numbers in place of the game's. The songs: `src/mods/soundpack.c` reads the files (an OGG by `src/mods/oggfile.c`, which guards xiph.org's decoder from a damaged one:
`tools/ogg_song_check.py`), and `src/sound/keep_music.c` puts
them in place of the second sound machine, which plays the game's song beside the one the game talks to (`tools/song_pack_check.py`,
`ct.exe --keepmusic files`); `src/audio/song_takes.c` plays the game's own alone and finds the loop, `src/mods/songs_export.c` writes them
(`ct.exe --keepmusic songfiles`) and `src/mods/sounds_where.c` the lists of where each is used. The effects are read there too and take the place of the first machine's voices that play them,
which go on unheard; `src/audio/effect_takes.c` plays the game's own one by one and `src/mods/effects_export.c` writes them (`ct.exe --keepmusic effectfiles`). The dialogue: `src/mods/textpack.c` changes the words of the box after the
game has laid it out and before it is drawn (`tools/text_pack_check.py`). The other words: `src/mods/wordpack.c` has the game's lists of them and changes the
copy of a menu that is about to be drawn; `src/mods/fightwords.c` does it in the picture's copies of a fight's strip and message, and `src/mods/mapwords.c` in the overworld's
sprites. A .zip is read by `src/mods/packzip.c` (`tools/pack_zip_check.py`). The accents of the small font are made by `src/render/marks8.c` (`tools/word_pack_check.py`). `tools/artpack_check.py` is the check of the figures:
a pack of the game's own art has to give the plain game's picture, saved in either way; a pack of random pixels has to land
each of them in its place, in a tech's sprites and its background too; colours of their own, clear parts and changed palettes are held to the rules above.
