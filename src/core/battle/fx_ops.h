// The instructions of a fight's effect programs, by name (the table CD/16B5; battleFleeProgOp runs them).
// The numbers are the ROM's and the tests of a range lean on their order.
#ifndef CT_FX_OPS_H
#define CT_FX_OPS_H

// The instruction.
enum {
  FXOP_IDLE = 0x7F,                     // one byte: spends the frame doing nothing; 00-7E are not ops but BG3 tile-block numbers to show
  FXOP_MISC = 0x80,                     // 80 s: runs sub-instruction s (00-1C), the FXOP_MISC_* set
  FXOP_SET_DIVIDER = 0x81,              // 81 n: the slot runs once every n frames, counter reloaded now
  FXOP_STEP_OFFSET = 0x82,              // 82 b: moves the slot's point by (b & 1F)+1 pixels in direction b >> 5
  FXOP_LOOP_START = 0x83,               // 83 n: starts a counted loop of n+1 passes
  FXOP_LOOP_END = 0x84,                 // 84: back to the loop's start until the passes are spent
  FXOP_BLOCK_LOOP_START = 0x85,         // 85 n: as 83, and the tile-block offset goes to 0
  FXOP_BLOCK_LOOP_END = 0x86,           // 86: as 84, each pass shows tile blocks one number higher; offset 0 at the end
  FXOP_HDMA_PRESET = 0x87,              // 87 n: requests HDMA band preset n ($CA25 = n, INC $CA24)
  FXOP_WINDOW_FILL = 0x88,              // 88 s: fills the window buffer being drawn, sub-code s (00-03), the FXOP_WINDOW_FILL_* set
  FXOP_SHAPE_STEP = 0x89,               // 89 k dx dy dr: moves and grows shape record k
  FXOP_SHAPE_SET = 0x8A,                // 8A b x y r: shape record b & 1 = kind b >> 4, centre x y, radius r
  FXOP_SHAPE_DRAW = 0x8B,               // 8B k: draws shape record k into its window
  FXOP_LINE_ANGLES_SAVE = 0x8C,         // 8C n: copies the slot's angle word $CA77 to work word n of $CA7A (not ported, no program uses it)
  FXOP_LINE_ANGLES_LOAD = 0x8D,         // 8D n: copies work word n of $CA7A back to the angle word $CA77 (not ported, unused)
  FXOP_PALETTE_ANIM = 0x8E,             // 8E b0..b6: starts a palette animation in record b5 & 7 (mode, colours, limits, step, period)
  FXOP_LINE_WAVE = 0x8F,                // 8F b0 amp step: per-line scroll wave; b0 = rate mask and the layers it bends
  FXOP_MOSAIC = 0x90,                   // 90 b: low nibble (layers) = b >> 4, mosaic size grows or shrinks by b & 0F (bit 7 = shrink)
  FXOP_CALL = 0x91,                     // 91 lo hi: calls the subroutine at the word, one level deep
  FXOP_RETURN = 0x92,                   // 92: returns to after the last call
  FXOP_COLOUR_MATH = 0x93,              // 93 ts cgwsel cgadsub: sub-screen layers and colour-math registers in one go
  FXOP_W12SEL = 0x94,                   // 94 b: window select of BG1 and BG2; bit 3 picks the top line's record
  FXOP_W34SEL = 0x95,                   // 95 b: window select of BG3 and BG4
  FXOP_WOBJSEL = 0x96,                  // 96 b: window select of the sprites and the colour window
  FXOP_HALF_PLANE = 0x97,               // 97 angle step b: sets (b bit 7) or turns the rotating line and fills one side of it in a window
  FXOP_WBGLOG = 0x98,                   // 98 b: window logic of the backgrounds; the high bits pick the top line's record
  FXOP_WOBJLOG = 0x99,                  // 99 b: window logic of the sprites and the colour window
  FXOP_CGWSEL = 0x9A,                   // 9A b: colour-math control register
  FXOP_CGADSUB = 0x9B,                  // 9B b: colour-math layers register, under the layer mask
  FXOP_COLDATA = 0x9C,                  // 9C a b: fixed colour = a when b is 0, else its intensity += b, saturating
  FXOP_MAIN_SCREEN = 0x9D,              // 9D b: layers of the main screen (TM), under the layer mask
  FXOP_SUB_SCREEN = 0x9E,               // 9E b: layers of the sub screen (TS), under the layer mask (not ported, unused)
  FXOP_MAIN_SCREEN_WINDOW = 0x9F,       // 9F b: main-screen layers the windows cut (TMW), under the layer mask (not ported, unused)
  FXOP_SUB_SCREEN_WINDOW = 0xA0,        // A0 b: sub-screen layers the windows cut (TSW), under the layer mask
  FXOP_TRIANGLE_FILL = 0xA1,            // A1 o: fills object o's triangle into its window
  FXOP_OBJECT_INIT = 0xA2,              // A2 o x y r: 3-D object o at x y with radius r and default angles
  FXOP_OBJECT_STEP = 0xA3,              // A3 o dx dy dr dsx dsy da: steps object o (place, radii, scale angles, vertex angles) and projects it
  FXOP_OBJECT_VERTICES = 0xA4,          // A4 o a0 a1 a2 r0 r1 r2: sets object o's three vertex angles and radii
  FXOP_OBJECTS_SAVE = 0xA5,             // A5 k: saves the 3-D object block to slot k
  FXOP_OBJECTS_RESTORE = 0xA6,          // A6 k: restores the 3-D object block from slot k
  FXOP_OBJECT_ROTATION_SET = 0xA7,      // A7 o a b c: sets object o's rotation; depth 0, full scale
  FXOP_OBJECT_STEP_3D = 0xA8,           // A8 o dx dy dz dr da db dc ds: steps object o in space and projects its triangle
  FXOP_LOOP_UNTIL_FLAG = 0xA9,          // A9 i d: branches back d bytes while the script's store $5D80[i] is 0
  FXOP_ANCHOR_AT_POINT = 0xAA,          // AA k: puts the slot's anchor (BG3) on the script's bound point k
  FXOP_SHAPE_AT_POINT = 0xAB,           // AB b: centres shape record (bit 7) on the script's bound point b & 7F
  FXOP_BEAM_ROTATED = 0xAC,             // AC n k: fills a beam along point pair k, turned by the angle of pair 1, into window n
  FXOP_TRIANGLE_CENTRE = 0xAD,          // AD o: object o's centre = where its triangle's medians meet, full scale; no fill
  FXOP_TRIANGLE_FILL_SCALED = 0xAE,     // AE o: fills object o & 1's triangle, pulled toward its centre by its scale
  FXOP_TRIANGLE_FROM_PARTY = 0xAF,      // AF o: object o's triangle = the feet of the three party members
  FXOP_BGMODE = 0xB0,                   // B0 b: background mode register
  FXOP_OBJECT_SCALE_STEP = 0xB1,        // B1 o d: object o's scale += d
  FXOP_WINDOW_CARRY = 0xB2,             // B2 w: copies window w's lines from the shown buffer into the one being drawn
  FXOP_SCROLL_WAVE_TABLE = 0xB3,        // B3 b: builds the per-line BG3 scroll table from two sines; b is read and unused
  FXOP_TRIANGLE_CENTRE_ANCHOR = 0xB4,   // B4 o: as AD, then the slot's anchor goes on object o's centre (not ported)
  FXOP_BOX_WINDOW = 0xB5,               // draws a box into window 1: x and half-width from shape record k, y and half-height from record 0 (not ported)
  FXOP_BOX_WINDOW_2 = 0xB6,             // B6 k: the same handler as B5 (not ported, unused)
  FXOP_BLOCK_QUADRANT = 0xB7,           // B7 q: screen quadrant the next tile block is uploaded to
  FXOP_WEDGE_FILL = 0xB8,               // B8 o: fills the right triangle on object o's edge 0-1 and the band above it
  FXOP_PALETTE = 0xB9,                  // B9 id: loads effect palette id
  FXOP_MODEL_SPIN = 0xBA,               // BA o: turns object o one step and draws model o << 4
  FXOP_MODEL_DRAW = 0xBB,               // BB o: draws object o & 1 as model o << 4, without turning it
  FXOP_OBJECT_ROTATION_STEP = 0xBC,     // BC o da db dc dz: steps object o's rotation and depth; no drawing
  FXOP_SHAPE_KIND = 0xBD,               // BD b: shape record b & 1 takes kind b >> 4
  FXOP_MODEL_DRAW_20 = 0xBE,            // BE o: draws object o as the model at table offset 20, without turning it
  FXOP_LOOP_WHILE_PALETTE_ANIM = 0xBF,  // BF d: branches back d bytes while a palette animation record 8-11 is live
  FXOP_SHAKE = 0xC0,                    // C0 b0..b7: arms the x and y screen shake, or stops it when b0 has bit 7
  FXOP_WAIT_LINE = 0xC1,                // C1 n: waits for scanline n inside the frame
  FXOP_OBJECT_RADII_STEP = 0xC2,        // C2 o cap d0 d1 d2: steps object o's three radii, each only while below cap
  FXOP_INC_STORE_0F = 0xC3,             // C3: the script's store $5D8F += 1
  FXOP_WOBBLE_AT_CENTRE = 0xC4,         // wobbles the anchor around (80, 87) hex; b = 0 fixed amplitudes, else amplitudes that grow every fourth frame; flipped on odd frames'.
  FXOP_WOBBLE_AT_POINT = 0xC5,          // C5 b: wobbles the anchor around the script's point 0 with amplitude row b
  FXOP_OBJECT_ROCK = 0xC6,              // C6 o da db dc a b c: object o's rotation swings as sines around a b c
  FXOP_OBJECT_Y_TO_ENEMY = 0xC7,        // C7 o: shifts object o's y to the first enemy's height
  FXOP_OFFSET_Y_TO_ENEMY = 0xC8,        // C8 b: shifts the slot's y offset to the first enemy's height; b unused
  FXOP_FLIP_SPRITE_PALETTES = 0xC9,     // C9: every combatant's sprite palette number n becomes n ^ 4
  FXOP_JUMP = 0xCA,                     // CA lo hi: jumps to the word
  FXOP_JUMP_IF_ARENA_1 = 0xCB,          // CB lo hi: jumps to the word when the boss arena's kind is 1
  FXOP_SEGMENT_ANGLE = 0xCC,            // CC b: stores a point pair's angle; X is the dispatcher's, not b (not ported, unused)
  FXOP_BOUNCE_START = 0xCD,             // CD n: arms the slot's eased up-and-down drop, step FFFF / n
  FXOP_BOUNCE_STEP = 0xCE,              // CE b: one step of the eased drop on the slot's y; b unused
  FXOP_WINDOW_MIRROR_1_TO_2 = 0xCF,     // window 2 being drawn = window 1 shown, mirrored left to right; n = a start offset in two-byte pairs, 0 for all lines (not ported, unused)'.
  FXOP_JUMP_TABLE_LOW = 0xD0,           // D0 i words: jumps to entry (low nibble of store $5D80[i]) of the table that follows
  FXOP_JUMP_TABLE_HIGH = 0xD1,          // D1 i words: the same with the high nibble
  FXOP_PALETTE_FROM_STORE = 0xD2,       // D2 b: loads the effect palette named by the script's store $5D8A; b unused
  FXOP_RADIUS_GROW = 0xD3,              // D3 k: shape k's radius += store $5D8C, at most $5D8E
  FXOP_RADIUS_SHRINK = 0xD4,            // D4 k: shape k's radius -= store $5D89, at least 0
  FXOP_LOOP_UNTIL_RADIUS_ZERO = 0xD5,   // D5 k d: branches back d bytes while shape k's radius is not 0
  FXOP_LOOP_UNTIL_RADIUS_FULL = 0xD6,   // D6 k d: branches back d bytes while shape k's radius is not the limit $5D8E
  FXOP_RANDOM_DRIFT = 0xD7,             // D7 b: rolls six random steps (bit 7), or moves the slot's point by a pair of them (bit 6 = add)
  FXOP_ADD_STORE = 0xD8,                // D8 i n: the script's store $5D80[i] += n, or 0 when i has bit 7
  FXOP_BEAM = 0xD9,                     // D9 n k: fills a beam along the script's point pair k into window n
  FXOP_CONE = 0xDA,                     // DA n k: fills a triangle from point 2k widening to point 2k+1 into window 0; n unused
  FXOP_WINDOW_COPY_1_TO_2 = 0xDB,       // DB b: window 2 being drawn = window 1 shown; b not read (not ported, unused)
  FXOP_SOUND = 0xDC,                    // DC id: plays sound id in the middle
  FXOP_TRIANGLE_FROM_POINTS_2 = 0xDD,   // DD o: object o's triangle = the script's points 0-2 (same result as E3, other routine)
  FXOP_FREEZE_SPRITES = 0xDE,           // DE b: non-zero holds the combatants' sprites and poses as they stand
  FXOP_ANCHOR_JITTER = 0xDF,            // DF x y mask: anchor at x y plus random amounts under mask
  FXOP_KEEP_SPRITES = 0xE0,             // E0 b: non-zero makes the frame service skip its clear of the sprite table
  FXOP_SWAP_SPRITE_COLOURS = 0xE1,      // E1: swaps the colours of sprite palettes 1-3 and 5-7
  FXOP_LINE_WAIT_OFF = 0xE2,            // E2 b: non-zero makes the frame service skip its wait for line 64
  FXOP_TRIANGLE_FROM_POINTS = 0xE3,     // E3 o: object o's triangle = the script's bound points 0-2
  FXOP_SOUND_AT_POINT = 0xE4,           // E4 id: plays sound id panned to the x of the script's point 0 (not ported)
  FXOP_INC_STORE = 0xE5,                // E5 i: the script's store $5D80[i] += 1
  FXOP_EFFECT_LOCK = 0xE6,              // E6 b: sets or clears the effect lock $CFFF, which holds the palette animations
  FXOP_BG3_SPLIT_SHIFT = 0xE7,          // shifts BG3's upper half one way and its lower half the other, b further each time (FF keeps the shift, 80-FE resets it)'.
  FXOP_BAND_GROW = 0xE8,                // E8 d: the horizontal band's half-height += d, then draws it as window 1
  FXOP_BAND_INSET = 0xE9,               // E9 d: the band's left edge += d, its right edge mirrors it
  FXOP_BACKDROP_COLOUR = 0xEA,          // EA lo hi: colour 0 = the word
  FXOP_SCROLL_SINES_BY_FRAME = 0xEB,    // EB d: per-line scroll of two sines around the slot's point, phase from the frame count
  FXOP_SCROLL_RAMP = 0xEC,              // EC b: per-line y scroll counting up toward the top, one line shorter each visit; b unused
  FXOP_SCROLL_SINES_LINE_BASE = 0xED,   // as EB, phase from the frame count, but each line's x is around its own base $E500 and the y amplitude is half'.
  FXOP_POINT_BAND_GROW = 0xEE,          // EE b: a growing band through the script's point 0, upright (b = 0, window 1) or level (window 2)
  FXOP_PALETTE_ANIM_TIMEOUT = 0xEF,     // EF: counts a visit; at 256 turns palette animation records 8-11 off
  FXOP_RADIUS_FROM_STORE = 0xF0,        // F0 k: shape k's radius = the script's store $5D8F
  FXOP_LOOP_WHILE_BG_SWAP = 0xF1,       // F1 d: branches back d bytes while the background swap is not served
  FXOP_BG_SWAP = 0xF2,                  // F2 n: asks for era background n
  FXOP_SCROLL_SINES_BY_VISIT = 0xF3,    // F3 d: per-line scroll of two sines around the slot's point, phase advancing a step each visit
  FXOP_SWAYING_BEAM = 0xF4,             // F4 n: fills a beam from the swaying top of the screen to the script's point 0 into window n
  FXOP_LAYER_MASK = 0xF5,               // F5 b: AND mask for the layer bytes of 93, 9B and 9D-A0
  FXOP_LOOP_UNTIL_RELEASE = 0xF6,       // F6 d: branches back d bytes while the release flag $CE10 is 0; clears the flag
  FXOP_LASTFORM_STAGE = 0xF7,           // F7 b: forces the last form's palette stage (bit 7 = on)
  FXOP_COPY_COLOUR = 0xF8,              // F8 a b: colour b = colour a on both palette pages
  FXOP_POKE_BYTE = 0xF9,                // F9 v lo hi: writes v to the WRAM address; only 3 bytes are stepped over (not ported, unused)
  FXOP_END = 0xFF,                      // the program slot goes inactive ($CA32,X = 0)
};

// FXOP_MISC's first operand (the table CD/2A51).
enum {
  FXOP_MISC_COLOUR_RAMP_FULL = 0x00,       // 80 00: the per-line fixed-colour ramp on BG3 at full strength at once (fade-in count := 0)'.
  FXOP_MISC_COLOUR_RAMP_ROTATE = 0x01,     // 80 01: the ramp's per-line colours move up by one line record
  FXOP_MISC_TRIANGLE_LINE = 0x02,          // 80 02: object 0's triangle = the closed line down the middle column (80,00)-(80,D4)
  FXOP_MISC_TRIANGLE_WIDEN = 0x03,         // 80 03: object 0's points 1 and 2 move apart by 2 pixels each way
  FXOP_MISC_CLEAR_LINE_TABLE = 0x04,       // 80 04: zeroes line buffer A and the line wave's phase
  FXOP_MISC_TRIANGLE_ROTATE = 0x05,        // 80 05: object 0's three points each take the previous one's place
  FXOP_MISC_TRIANGLE_SIDE = 0x06,          // 80 06: object 0's triangle = (00,01) (00,9F) (C0,50), from the left side
  FXOP_MISC_TRIANGLE_NARROW = 0x07,        // 80 07: object 0's points 0 and 1 close in by 2 lines each
  FXOP_MISC_VERTEX_ANGLES_ZERO = 0x08,     // 80 08: both objects' vertex angles = 0
  FXOP_MISC_SPRITE_CLOUD = 0x09,           // 80 09: puts the slot's cloud of 16 sprites at its point, older ones trailing
  FXOP_MISC_BOB_ADD = 0x0A,                // 80 0A: the slot's y offset += the next step of the bob table
  FXOP_MISC_BOB_SUB = 0x0B,                // 80 0B: the slot's y offset -= the next step of the bob table
  FXOP_MISC_EDGE_WAVE_BUILD = 0x0C,        // 80 0C: builds a sine of amplitude 0C in $0A00-$0AFF
  FXOP_MISC_EDGE_WAVE_ADD = 0x0D,          // 80 0D: adds that sine to the edges of the windows being drawn
  FXOP_MISC_COLOUR_RAMP_FADE_IN = 0x0E,    // the ramp of 80 00, one step brighter each visit until full
  FXOP_MISC_DEAD_PRIORITY_ZERO = 0x0F,     // 80 0F: the dying combatant's sprite priority = 0
  FXOP_MISC_COLOUR_RAMP_BLACK = 0x10,      // 80 10: every per-line fixed colour = black (E0)
  FXOP_MISC_ARENA_PALETTE_RANGE = 0x11,    // ..
  FXOP_MISC_CLAMP_POINT_Y = 0x12,          // 80 12: the script's point 0 y kept within 31..D4
  FXOP_MISC_COLOUR_RAMP_SPRITES = 0x13,    // 80 13: the ramp on BG3 and the sprites; store $5D9A = 1
  FXOP_MISC_SCROLL_SINES_RESET = 0x14,     // 80 14: $CD3A = 60, $CD3B = 0 and the frame count = 40: amplitude 0 to begin ED / F3
  FXOP_MISC_LINE_BASES_CLEAR = 0x15,       // 80 15: zeroes the lines' own x bases and their picks ($E500-$EB9F)
  FXOP_MISC_LINE_BASES_DRIFT = 0x16,       // 80 16: picks three random lines; every line picked so far has its x base -= 10 hex
  FXOP_MISC_BG_ROWS_LOAD = 0x17,           // 80 17: loads BG palette rows 2-4 from D0:FD00 and copies palette records 0-2 to 3-5
  FXOP_MISC_BG_ROWS_MOVE = 0x18,           // 80 18: moves BG palette rows 2-4 to 5-7, clears them, and puts the palette records back
  FXOP_MISC_RELEASE = 0x19,                // 80 19: raises the release flag op F6 waits on
  FXOP_MISC_WHITEN_BG_AND_SPRITES = 0x1A,  // BG palette rows 2-7 and sprite rows 1-3 = white
  FXOP_MISC_HIDE_ENEMIES = 0x1B,           // 80 1B: raises the eight enemies' hide flags
  FXOP_MISC_WHITEN_SPRITES = 0x1C,         // 80 1C: sprite colours $21A0-$21FF (the rows E1 calls 5-7) = white
};

// The operand of the window fill, 88 (the table D1/FBD2).
enum {
  FXOP_WINDOW_FILL_EMPTY_BOTH = 0x00,  // 88 00: both windows empty on every line
  FXOP_WINDOW_FILL_EMPTY_1 = 0x01,     // 88 01: window 1 empty on lines 0-223
  FXOP_WINDOW_FILL_EMPTY_2 = 0x02,     // 88 02: window 2 empty on lines 0-223
  FXOP_WINDOW_FILL_ALL_1 = 0x03,       // 88 03: window 1 covers the whole of lines 0-223
};

#endif
