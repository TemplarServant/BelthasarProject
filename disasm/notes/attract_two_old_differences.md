# The demo against the cartridge: two old differences, cause not found yet (2026-12-26)

The whole demo, the cartridge under the rule against the port (`tools/attract_divergence.py`), at f819bb6e and at 4b3bdbac
(0.40.0's tree, where the port's 11,401 thumbnails are the same bytes): of the cartridge's 9,110 thumbnails (128x112, 2x2 pixels
averaged), 9,104 have one equal on the port, with no tolerance. The six that have none:

| cartridge | port | where | what |
|---|---|---|---|
| f1837-f1840 | f3904-f3907 | 0AD, the fight opens | 183 pixels a picture, sec. 1 |
| f2144 | none | 0AD, the fight's last picture | known: the cartridge has one picture more there (battle_picture_lags.md) |
| f7785 | f9852 | 087, a fade out | 170 pixels, sec. 2 |

The tool's own report shows only f2144: the other five are under its threshold. Both differences below are in the published 0.39.0
too: 13519956, which came before it, gives the same counts at full size. No sound and no option of the overlay was compared.

## 1. The time gauges of the second and third members

MEASURED at full size, port = cartridge + 2067. f1836 and f1841: 0 pixels. Between them, the same 183 pixels in each of the four pictures:
x 208-238, lines 33-35 and 45-47, the insides of the second and the third gauge. The port has one flat grey there, (140, 148, 148);
the cartridge still has the empty gauge, (16, 24, 33) to (57, 66, 74). The first gauge is empty on both. On f1841 the three are
full on both.

So the port shows a fill in two gauges four pictures before the cartridge shows any. NOT KNOWN: which write makes it, and whether
every fight opens so or only this one.

## 2. One picture of a fade in 087

MEASURED at full size: 170 pixels at x 164-255, lines 63-92, on that picture alone (f7784 and f7786 are equal in the thumbnails). The
colours are the same three in another turn, on both sides: where the cartridge has (51, 51, 51), (44, 39, 44), (41, 33, 41) the
port has (44, 39, 44), (41, 33, 41), (51, 51, 51). It looks like a colour cycle one step apart; NOT CHECKED in the palette.
