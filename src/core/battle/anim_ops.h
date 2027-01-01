// The instructions of a fight's animation scripts, by name (the table C1/7A6B, ROM_ANIM_OP_JT; battleAscOp runs them).
// The numbers are the ROM's and the tests of a range lean on their order.
#ifndef CT_ANIM_OPS_H
#define CT_ANIM_OPS_H

// The instruction. A track is one figure's script; the stored point and the sync counters are the action's.
enum {
  ASC_END_TRACK = 0x00,                   // ends this track
  ASC_END_ACTION = 0x01,                  // ends the whole action; waits while a damage number is up
  ASC_PLAY_ANIM_LOOP = 0x02,              // aa: play animation aa looping, go on at once
  ASC_PLAY_ANIM_ONCE = 0x03,              // aa: play animation aa once and wait for its end
  ASC_SHOW_FIRST_FRAME = 0x04,            // aa: show animation aa's first frame only, wait for it, go on
  ASC_SHOW_FIRST_FRAME_05 = 0x05,         // aa: same handler as 04
  ASC_SHOW_FIRST_FRAME_06 = 0x06,         // aa: same handler as 04
  ASC_SPEED_OWN = 0x07,                   // move speed := the combatant's own walking speed
  ASC_SPEED_QUARTER = 0x08,               // move speed 1/4 pixel a frame
  ASC_SPEED_HALF = 0x09,                  // move speed 1/2 pixel a frame
  ASC_SPEED_1 = 0x0A,                     // move speed 1 pixel a frame
  ASC_SPEED_2 = 0x0B,                     // move speed 2 pixels a frame
  ASC_SPEED_4 = 0x0C,                     // move speed 4 pixels a frame
  ASC_SPEED_8 = 0x0D,                     // move speed 8 pixels a frame
  ASC_SPEED_16 = 0x0E,                    // move speed 16 pixels a frame
  ASC_SPEED_32 = 0x0F,                    // move speed 32 pixels a frame
  ASC_SLIDE_TO_XY = 0x10,                 // xx yy: slide in a straight line to the point (xx, yy), wait for arrival
  ASC_SLIDE_TO_STORED = 0x11,             // slide to the stored point $5D9E/$5D9F, wait for arrival
  ASC_SLIDE_TO_TARGET = 0x12,             // tt: slide to the point resolver mode tt gives, wait for arrival
  ASC_HOMING_TO_XY = 0x13,                // hh xx yy: homing move to (xx, yy), start heading hh (FF = current); no case in the port
  ASC_HOMING_TO_STORED = 0x14,            // hh: homing move to the stored point, start heading hh (FF = current); no case in the port
  ASC_HOMING_TO_TARGET = 0x15,            // hh tt: homing move to resolve(tt), start heading hh (FF = current), wait for arrival
  ASC_WALK_TO_XY = 0x16,                  // xx yy: walk over the arena grid to (xx, yy)
  ASC_WALK_TO_STORED = 0x17,              // walk over the arena grid to the stored point
  ASC_WALK_TO_TARGET = 0x18,              // tt: walk over the arena grid to resolve(tt)
  ASC_TELEPORT_TO_XY = 0x19,              // xx yy: place at (xx, yy) at once
  ASC_TELEPORT_TO_STORED = 0x1A,          // place at the stored point at once
  ASC_TELEPORT_TO_TARGET = 0x1B,          // tt: place at resolve(tt) at once
  ASC_LINK_OBJECT = 0x1C,                 // rr: this effect object follows role rr (rr >= 9: effect object rr - 9) every frame
  ASC_UNLINK_OBJECT = 0x1D,               // kk: effect object kk stops following
  ASC_CALL_SUPER = 0x1E,                  // ss: call the bank CE subscript ss (one level deep)
  ASC_RETURN = 0x1F,                      // return from the subscript to the caller
  ASC_PAUSE = 0x20,                       // nn: pause this track nn frames
  ASC_RETURN_IF_STORED_Y_ZERO = 0x21,     // return from the subscript if the stored point's Y is 0
  ASC_WAIT_STORE = 0x22,                  // xx yy: wait until store byte $5D80[xx] == yy
  ASC_WAIT_SYNC1 = 0x23,                  // nn: wait until sync counter 1 ($5D9C) == nn
  ASC_WAIT_SYNC2 = 0x24,                  // nn: wait until sync counter 2 ($5D9D) == nn
  ASC_END_TRACK_IF_NO_TARGET = 0x25,      // nn: end the track if the target list has no entry nn
  ASC_SHOW_FRAME = 0x26,                  // aa nn: show frame nn - 1 of animation aa, wait for it, go on
  ASC_DRAW_IN_FRONT_ON = 0x27,            // the combatant is always drawn in front
  ASC_DRAW_IN_FRONT_OFF = 0x28,           // the combatant goes back to the normal draw order
  ASC_HIDE = 0x29,                        // hide the combatant (no body, shadow or afterimage)
  ASC_SHOW = 0x2A,                        // show the combatant again
  ASC_DRAW_OFFSET_CLEAR = 0x2B,           // both draw offsets of the combatant := 0
  ASC_REJOIN_FIGHT = 0x2C,                // the combatant is present again and back in the target lists
  ASC_EFFECT_LOCK_ON = 0x2D,              // set the effect lock $CFFF: the scene's colour cycles are parked
  ASC_EFFECT_LOCK_OFF = 0x2E,             // clear the effect lock $CFFF: the colour cycles run again
  ASC_END_ACTION_2F = 0x2F,               // same handler as 01
  ASC_STORE_SET = 0x30,                   // xx yy: store byte $5D80[xx] := yy
  ASC_SYNC1_SET = 0x31,                   // nn: sync counter 1 := nn; no case in the port
  ASC_SYNC2_SET = 0x32,                   // nn: sync counter 2 := nn
  ASC_SET_STORED_POINT = 0x33,            // tt: the stored point := resolve(tt)
  ASC_STORE_INC = 0x34,                   // xx: store byte $5D80[xx] += 1
  ASC_SYNC1_INC = 0x35,                   // sync counter 1 += 1
  ASC_SYNC2_INC = 0x36,                   // sync counter 2 += 1
  ASC_STORE_DEC = 0x37,                   // xx: store byte $5D80[xx] -= 1
  ASC_SYNC1_DEC = 0x38,                   // sync counter 1 -= 1
  ASC_SYNC2_DEC = 0x39,                   // sync counter 2 -= 1
  ASC_STORE_ADD = 0x3A,                   // xx yy: store byte $5D80[xx] += yy, wrapping at 8 bits
  ASC_SYNC1_ADD = 0x3B,                   // nn: sync counter 1 += nn; no case in the port
  ASC_SYNC1_ADD_STORE = 0x3C,             // xx: sync counter 1 += store byte $5D80[xx]; no case in the port
  ASC_SET_POINT_0 = 0x3D,                 // tt: point 0 ($5DA0) := resolve(tt), once
  ASC_SET_POINT_1 = 0x3E,                 // tt: point 1 ($5DA2) := resolve(tt), once
  ASC_SET_POINT_2 = 0x3F,                 // tt: point 2 ($5DA4) := resolve(tt), once
  ASC_SET_POINT_3 = 0x40,                 // tt: point 3 ($5DA6) := resolve(tt), once
  ASC_STORE_COPY = 0x41,                  // xx yy: store byte $5D80[yy] := $5D80[xx]
  ASC_STORE_FROM_SYNC1 = 0x42,            // xx: store byte $5D80[xx] := sync counter 1
  ASC_SET_STORED_POINT_OFFSET = 0x43,     // tt xx yy: the stored point := resolve(tt) + (xx, yy)
  ASC_SET_STORED_POINT_OWN = 0x44,        // the stored point := the track's own position
  ASC_SET_POINT_4 = 0x45,                 // tt: point 4 ($5DA8) := resolve(tt), once
  ASC_SET_POINT_5 = 0x46,                 // tt: point 5 ($5DAA) := resolve(tt), once
  ASC_BIND_POINT_4 = 0x47,                // tt: point 4 follows resolve(tt) every frame
  ASC_BIND_POINT_5 = 0x48,                // tt: point 5 follows resolve(tt) every frame
  ASC_STORE_ADD_CLAMPED = 0x49,           // xx dd: store byte $5D80[xx] += signed dd, held within 0..255
  ASC_SWAP_SYNC1_SYNC2 = 0x4A,            // swap sync counters 1 and 2
  ASC_END_ACTION_4B = 0x4B,               // same handler as 01
  ASC_END_ACTION_4C = 0x4C,               // same handler as 01
  ASC_SWAP_SYNC1_SYNC2_4D = 0x4D,         // same handler as 4A; no case in the port
  ASC_SWAP_SYNC1_STORED_X = 0x4E,         // swap sync counter 1 and the stored point's X ($5D9E); no case in the port
  ASC_SWAP_SYNC1_STORED_Y = 0x4F,         // swap sync counter 1 and the stored point's Y ($5D9F); no case in the port
  ASC_SHOW_DAMAGE_0 = 0x50,               // show the action's first set of damage numbers and wait for the popup
  ASC_SHOW_DAMAGE_1 = 0x51,               // show the second set (the MP after the HP) and wait
  ASC_SHOW_DAMAGE_2 = 0x52,               // show set 2 (a later hit of a multi-hit tech) and wait
  ASC_SHOW_DAMAGE_3 = 0x53,               // show set 3 (a later hit of a multi-hit tech) and wait
  ASC_SHOW_DAMAGE_4 = 0x54,               // same handler with set 4; no script the census walks carries it
  ASC_SHOW_DAMAGE_5 = 0x55,               // same handler with set 5; no script the census walks carries it
  ASC_END_ACTION_56 = 0x56,               // same handler as 01
  ASC_END_ACTION_57 = 0x57,               // same handler as 01
  ASC_END_ACTION_58 = 0x58,               // same handler as 01
  ASC_END_ACTION_59 = 0x59,               // same handler as 01
  ASC_END_ACTION_5A = 0x5A,               // same handler as 01
  ASC_END_ACTION_5B = 0x5B,               // same handler as 01
  ASC_END_ACTION_5C = 0x5C,               // same handler as 01
  ASC_SHOW_TARGETABLE = 0x5D,             // clear hidden bit 7: in sight, targetable and solid again
  ASC_HIDE_UNTARGETABLE = 0x5E,           // set hidden bit 7: hidden, out of the target lists and body collisions
  ASC_SKIP_BYTE = 0x5F,                   // nn: does nothing, skips its operand, spends the frame; no case in the port
  ASC_LOAD_EFFECT_PALETTE = 0x60,         // kk: load the animation's palette record kk (3 or 7 colours) into the live palette
  ASC_PALETTE_CYCLE_0_ON = 0x61,          // pp ff ll: start palette cycle 0: period pp, records ff to ll
  ASC_PALETTE_CYCLE_1_ON = 0x62,          // pp ff ll: start palette cycle 1
  ASC_PALETTE_CYCLE_2_ON = 0x63,          // pp ff ll: start palette cycle 2
  ASC_PALETTE_CYCLE_3_ON = 0x64,          // pp ff ll: start palette cycle 3
  ASC_PALETTE_CYCLE_0_OFF = 0x65,         // stop palette cycle 0
  ASC_PALETTE_CYCLE_1_OFF = 0x66,         // stop palette cycle 1
  ASC_PALETTE_CYCLE_2_OFF = 0x67,         // stop palette cycle 2
  ASC_PALETTE_CYCLE_3_OFF = 0x68,         // stop palette cycle 3
  ASC_FLASH_ON = 0x69,                    // pp: the combatant wears flash palette pp (the hit's white flash)
  ASC_FLASH_OFF = 0x6A,                   // the combatant's own palette comes back
  ASC_PALETTE_ROTATE_ON = 0x6B,           // xx: OBJ palette 4 rotates every xx frames (the arena part too when it wears it)
  ASC_BLINK_WHILE_STORE0 = 0x6C,          // pp nn: flash palette pp on and off every nn frames until $5D80 is 0
  ASC_PALETTE_ROTATE_OFF = 0x6D,          // stop the rotation 6B started
  ASC_SHOW_ALL_OBJECTS = 0x6E,            // show all eight effect objects
  ASC_HIDE_ALL_OBJECTS = 0x6F,            // hide all eight effect objects
  ASC_SHOW_OBJECT = 0x70,                 // show this track's effect object
  ASC_HIDE_OBJECT = 0x71,                 // hide this track's effect object
  ASC_SET_FACING = 0x72,                  // tt: face as facing mode tt says (a role, a point, a fixed direction)
  ASC_OBJECT_IN_FRONT_OF = 0x73,          // rr: this effect object is drawn in front of role rr's combatant
  ASC_OBJECT_BEHIND = 0x74,               // rr: this effect object is drawn behind role rr's combatant
  ASC_HEADING_COPY = 0x75,                // nn: heading := role nn's (nn >= 0A: effect object nn - 0A's)
  ASC_HEADING_FROM_TO = 0x76,             // aa bb: heading := the direction from resolve(aa) to resolve(bb)
  ASC_HEADING_TURN = 0x77,                // dd: heading += dd
  ASC_SOUND = 0x78,                       // id: play sound id by driver command 18, centre pan
  ASC_SOUND_CMD19 = 0x79,                 // id: play sound id by driver command 19, centre pan
  ASC_SOUND_AT_TARGET = 0x7A,             // id tt: play sound id by command 18, panned to resolve(tt)'s X
  ASC_SOUND_AT_TARGET_CMD19 = 0x7B,       // id tt: play sound id by command 19, panned to resolve(tt)'s X
  ASC_WEAPON_SOUND_1 = 0x7C,              // the attacker's weapon's first sound (CD/6D4C), panned to the attacker
  ASC_WEAPON_SOUND_2 = 0x7D,              // the attacker's weapon's second sound (CD/6DAC), panned to the attacker
  ASC_END_ACTION_7E = 0x7E,               // same handler as 01
  ASC_END_ACTION_7F = 0x7F,               // same handler as 01
  ASC_EFFECT_REQUEST = 0x80,              // n ..: hand n & 0F bytes (the count byte first) to the effect subsystem CD/001B
  ASC_BIND_POINT_0 = 0x81,                // tt: point 0 follows resolve(tt) every frame
  ASC_BIND_POINT_1 = 0x82,                // tt: point 1 follows resolve(tt) every frame
  ASC_BIND_POINT_2 = 0x83,                // tt: point 2 follows resolve(tt) every frame
  ASC_BIND_POINT_3 = 0x84,                // tt: point 3 follows resolve(tt) every frame
  ASC_HEADING_SET = 0x85,                 // hh: heading := hh
  ASC_END_ACTION_86 = 0x86,               // same handler as 01
  ASC_END_ACTION_87 = 0x87,               // same handler as 01
  ASC_END_ACTION_88 = 0x88,               // same handler as 01
  ASC_END_ACTION_89 = 0x89,               // same handler as 01
  ASC_END_ACTION_8A = 0x8A,               // same handler as 01
  ASC_END_ACTION_8B = 0x8B,               // same handler as 01
  ASC_END_ACTION_8C = 0x8C,               // same handler as 01
  ASC_END_ACTION_8D = 0x8D,               // same handler as 01
  ASC_END_ACTION_8E = 0x8E,               // same handler as 01
  ASC_END_ACTION_8F = 0x8F,               // same handler as 01
  ASC_END_ACTION_90 = 0x90,               // same handler as 01
  ASC_END_ACTION_91 = 0x91,               // same handler as 01
  ASC_END_ACTION_92 = 0x92,               // same handler as 01
  ASC_END_ACTION_93 = 0x93,               // same handler as 01
  ASC_END_ACTION_94 = 0x94,               // same handler as 01
  ASC_END_ACTION_95 = 0x95,               // same handler as 01
  ASC_END_ACTION_96 = 0x96,               // same handler as 01
  ASC_END_ACTION_97 = 0x97,               // same handler as 01
  ASC_HOP_TO_TARGET = 0x98,               // mm tt: slide to resolve(tt) in an upward hop of kind mm, wait for arrival
  ASC_HOP_TO_STORED = 0x99,               // nn (unused): slide to the stored point in an upward hop, wait for arrival
  ASC_DIP_TO_TARGET = 0x9A,               // mm tt: as 98 with the hop turned downward
  ASC_DIP_TO_STORED = 0x9B,               // nn (unused): as 99 with the hop turned downward
  ASC_BOUNCE_TO_TARGET = 0x9C,            // mm tt: as 98 in four hops, each a quarter of the way
  ASC_BOUNCE_TO_STORED = 0x9D,            // nn (unused): as 99 in four hops, each a quarter of the way
  ASC_END_ACTION_9E = 0x9E,               // same handler as 01
  ASC_END_ACTION_9F = 0x9F,               // same handler as 01
  ASC_END_ACTION_A0 = 0xA0,               // same handler as 01
  ASC_END_ACTION_A1 = 0xA1,               // same handler as 01
  ASC_FORWARD_UNTIL_BLOCKED = 0xA2,       // move along the heading until the arena blocks the way
  ASC_END_ACTION_A3 = 0xA3,               // same handler as 01
  ASC_AFTERIMAGE_ON = 0xA4,               // rr dd: the combatant leaves an afterimage: record every rr, draw every dd frames
  ASC_AFTERIMAGE_OFF = 0xA5,              // the afterimage stops
  ASC_END_ACTION_A6 = 0xA6,               // same handler as 01
  ASC_END_ACTION_A7 = 0xA7,               // same handler as 01
  ASC_FORWARD = 0xA8,                     // dd: move dd steps along the heading, wait for the end
  ASC_FORWARD_STOP_IF_BLOCKED = 0xA9,     // dd: as A8, but stops early at the arena's grid or another body
  ASC_END_ACTION_AA = 0xAA,               // same handler as 01
  ASC_END_ACTION_AB = 0xAB,               // same handler as 01
  ASC_END_ACTION_AC = 0xAC,               // same handler as 01
  ASC_END_ACTION_AD = 0xAD,               // same handler as 01
  ASC_END_ACTION_AE = 0xAE,               // same handler as 01
  ASC_END_ACTION_AF = 0xAF,               // same handler as 01
  ASC_END_ACTION_B0 = 0xB0,               // same handler as 01
  ASC_END_ACTION_B1 = 0xB1,               // same handler as 01
  ASC_END_ACTION_B2 = 0xB2,               // same handler as 01
  ASC_END_ACTION_B3 = 0xB3,               // same handler as 01
  ASC_END_ACTION_B4 = 0xB4,               // same handler as 01
  ASC_END_ACTION_B5 = 0xB5,               // same handler as 01
  ASC_END_ACTION_B6 = 0xB6,               // same handler as 01
  ASC_END_ACTION_B7 = 0xB7,               // same handler as 01
  ASC_END_ACTION_B8 = 0xB8,               // same handler as 01
  ASC_END_ACTION_B9 = 0xB9,               // same handler as 01
  ASC_END_ACTION_BA = 0xBA,               // same handler as 01
  ASC_END_ACTION_BB = 0xBB,               // same handler as 01
  ASC_END_ACTION_BC = 0xBC,               // same handler as 01
  ASC_END_ACTION_BD = 0xBD,               // same handler as 01
  ASC_END_ACTION_BE = 0xBE,               // same handler as 01
  ASC_END_ACTION_BF = 0xBF,               // same handler as 01
  ASC_ORBIT_TARGET = 0xC0,                // tt rr aa cc: circle resolve(tt): radius/direction rr, start angle aa, length cc
  ASC_ORBIT_STORED = 0xC1,                // rr aa cc: circle the stored point: radius/direction rr, start angle aa, length cc
  ASC_ELLIPSE_TARGET = 0xC2,              // tt rr aa cc: as C0 on an ellipse of half height
  ASC_ELLIPSE_STORED = 0xC3,              // rr aa cc: as C1 on an ellipse of half height
  ASC_DRAW_OFFSET_Y_MOVE_TO = 0xC4,       // xx yy: add yy to the vertical draw offset each frame until it is xx (float up)
  ASC_DRAW_OFFSET_Y_MOVE_TO_ZERO = 0xC5,  // yy: add yy to the vertical draw offset each frame until it is 0 (land)
  ASC_END_ACTION_C6 = 0xC6,               // same handler as 01
  ASC_END_ACTION_C7 = 0xC7,               // same handler as 01
  ASC_END_ACTION_C8 = 0xC8,               // same handler as 01
  ASC_END_ACTION_C9 = 0xC9,               // same handler as 01
  ASC_END_ACTION_CA = 0xCA,               // same handler as 01
  ASC_END_ACTION_CB = 0xCB,               // same handler as 01
  ASC_END_ACTION_CC = 0xCC,               // same handler as 01
  ASC_END_ACTION_CD = 0xCD,               // same handler as 01
  ASC_END_ACTION_CE = 0xCE,               // same handler as 01
  ASC_END_ACTION_CF = 0xCF,               // same handler as 01
  ASC_SHADOW_ON = 0xD0,                   // draw the combatant's ground shadow (INC $A5D8)
  ASC_SHADOW_OFF = 0xD1,                  // stop drawing the combatant's ground shadow (STZ $A5D8)
  ASC_ARC_TO_TARGET = 0xD2,               // tt: start the high hop-slide to resolve(tt) and go on (D4 to D6 wait)
  ASC_SLIDE_TO_ARC_MIDPOINT = 0xD3,       // start the slide to the midpoint D2 left in $AAF9/$AAFA and go on (D4 to D6 wait)
  ASC_WAIT_TIMER1_THEN_MOVE = 0xD4,       // wait out the arc's timer $AAFC, then as D6
  ASC_WAIT_TIMER2_THEN_MOVE = 0xD5,       // wait out the second timer $AAFE, then as D6
  ASC_WAIT_MOVE_DONE = 0xD6,              // wait until the track's own move has finished
  ASC_SET_STORED_POINT_TOWARD = 0xD7,     // nn tt: the stored point := nn steps toward resolve(tt); 0 when nn reaches it
  ASC_SHAKE = 0xD8,                       // rr pp nn: shake the combatant: radius rr, flip period pp, nn ticks
  ASC_PRIORITY_SET = 0xD9,                // pp: the combatant's or effect object's draw priority := pp
  ASC_PRIORITY_RESET = 0xDA,              // the draw priority goes back to its default
};

#endif
