# Art packs

An art pack is a folder of pictures that Belthasar shows in place of the game's own art. It is a mod: with no pack chosen
nothing of it runs, and the game itself does not change with one. Today a pack can hold the **figures of the field**
(the party, the townspeople, the enemies walking about) and the **combatants of a fight**, which are the same figures,
at up to four times the original resolution and in as many colours
as you like.

## For players

1. Put the pack's folder in a folder named `packs`, next to your `ct_settings.ini` (on Windows and Linux the game's data is
   there too; on a Mac it is `~/Library/Application Support/BelthasarProject`): `packs/<name>/pack.ini`.
2. In the game, press F1, tab *Video*, *Art pack*, and choose it. A folder that is not listed is named below the list, with the
   reason (most often a folder inside the folder, from the way it was unpacked).

The internal resolution is at least the pack's while one is on. A pack at 3x looks best at 3x: at 4x some of its columns
are drawn twice. The widescreen and the frames between work with a pack: the figures beside the view take its art too, and
so do those in the lines *The display's* widescreen adds above and below. Between two frames the art moves with its figure,
in steps of the enlarged picture's pixels.

What the pack does not have shows the game's art. So does a figure the port cannot draw from a pack yet: one that the scene
tints with the colour math (past the original view, every one in such a scene), one under a caption in a tinted scene, and in a
fight a defeated enemy while it dissolves and a figure under two lights at once. A fight's spell effects, shadows, numbers
and cursors are the game's own. A figure is always drawn whole from one or the other.

## For artists

*F1, Video, Export the party's art* writes `packs/original`: the field pictures of the seven characters from your own copy
of the game, enlarged four times. Copy that folder under another name and draw on the copy.

From a command line any figure can be exported, at any scale:

```
Belthasar --art-export <folder> [<sheet>[-<sheet>]] [<scale 1-4>]     (default: 0-6, at 4)
Belthasar --art-check <folder>                                        (reads every picture; names the ones refused, and why)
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
packs/<name>/field/<sheet>/<frame>.png      e.g. field/000/012.png
```

- `<sheet>` is the figure: 0 Crono, 1 Marle, 2 Lucca, 3 Robo, 4 Frog, 5 Ayla, 6 Magus, then the others up to 511. The
  number has three digits. A figure the pack does not name keeps the game's art.
- `<frame>` is one pose of it, facing included, as the game numbers them. A pack may hold only some: a pose that is missing
  shows the game's art, so a half-drawn pack switches back and forth as the figure moves.
- `scale` in `pack.ini` is the pictures' pixels to one of the game's, each way: 1, 2, 3 or 4, the same for the whole pack.

### The pictures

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

A refused picture is named with its reason under *Art pack* in the options, and by `--art-check`, which also names the
files the game never looks for (a folder `0` in place of `000`, a file `12.png`) and the pictures of frames the figure does
not have.

The exported pictures are the game's own art: they are for your work, not for passing on. A pack to share holds pictures
you drew.

## How it works

`src/artpack.c` reads the packs (`src/png.c` the pictures), `src/field_hd.c` (`src/battle_hd.c` in a fight) decides which
figures of a frame take them and `src/hdraster.c` draws those on the enlarged picture. The plan behind it is
[DECOUPLING_PLAN.md](DECOUPLING_PLAN.md), "P6, step by step". `tools/artpack_check.py` is the check:
a pack of the game's own art has to give the plain game's picture, saved in either way; a pack of random pixels has to land
each of them in its place; colours of their own, clear parts and changed palettes are held to the rules above.
