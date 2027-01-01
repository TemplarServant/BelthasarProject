// The instructions of a room's scripts, by name (the table C0/5D6E; disasm/notes/events.md).
// The numbers are the ROM's and the tests of a range lean on their order. An operand is named in the
// order it follows the instruction.
#ifndef CT_FIELD_OPS_H
#define CT_FIELD_OPS_H

// The instruction. An IF_ goes on when its condition holds and jumps when it does not.
enum {
  FOP_RETURN = 0x00,                       // End of function: resume the saved function of the next lower urgency; at level 7 park here
  FOP_INVALID_01 = 0x01,                   // Not an instruction: shared error stub (LDX #1639 / BRL C0/2E1E, the halt)
  FOP_CALL = 0x02,                         // Call obj's function: obj, level:4|function:4; never waits (skipped if busy, parked if less urgent)
  FOP_CALL_WAIT_START = 0x03,              // Call obj's function: obj, level|function; waits until the call is accepted, then goes on
  FOP_CALL_WAIT_END = 0x04,                // Call obj's function: obj, level|function; waits until the called function has finished
  FOP_CALL_PARTY = 0x05,                   // FOP_CALL on the object of a party slot: slot*2, level|function (empty slot: skipped)
  FOP_CALL_PARTY_WAIT_START = 0x06,        // FOP_CALL_WAIT_START on the object of a party slot: slot*2, level|function
  FOP_CALL_PARTY_WAIT_END = 0x07,          // FOP_CALL_WAIT_END on the object of a party slot: slot*2, level|function
  FOP_REFUSE_CALLS = 0x08,                 // Set this object's busy flag $1C01: other objects' calls are refused or wait
  FOP_ACCEPT_CALLS = 0x09,                 // Clear this object's busy flag $1C01: calls are accepted again
  FOP_REMOVE_OBJECT = 0x0A,                // Despawn and hide another object: obj*2
  FOP_PAUSE_OBJECT = 0x0B,                 // Stop an object's script ($1000 bit 7): obj*2; on itself it ends the visit
  FOP_RESUME_OBJECT = 0x0C,                // Let a paused object's script run again: obj*2
  FOP_SET_COLLISION_FLAGS = 0x0D,          // Set what this object collides with: flags (bit 0 the map, bit 1 solid objects)
  FOP_SET_SNAP_FLAGS = 0x0E,               // Set this object's snap on arrival: flags (bit 0 tile centre, bit 1 when moving to an object)
  FOP_FACE_UP = 0x0F,                      // This object faces up (facing 0)
  FOP_JUMP_FORWARD = 0x10,                 // Jump forward: distance, counted from the operand's own address
  FOP_JUMP_BACK = 0x11,                    // Jump back: distance, counted from the operand's own address
  FOP_IF_LOCAL_BYTE = 0x12,                // Go on if local byte <cmp> value, else jump: var, value, compare mode, distance
  FOP_IF_LOCAL_WORD = 0x13,                // Go on if local word <cmp> value, else jump: var, value(2), compare mode, distance
  FOP_IF_LOCALS_BYTE = 0x14,               // Go on if local byte <cmp> local byte, else jump: var1, var2, compare mode, distance
  FOP_IF_LOCALS_WORD = 0x15,               // Go on if local word <cmp> local word, else jump: var1, var2, compare mode, distance
  FOP_IF_GLOBAL_BYTE = 0x16,               // Go on if global byte <cmp> value, else jump: index, value, mode (bit 7 = page 1), distance
  FOP_FACE_DOWN = 0x17,                    // This object faces down (facing 1)
  FOP_IF_STORY_BELOW = 0x18,               // Go on if the storyline byte is below a value, else jump: value, distance
  FOP_RESULT_FROM_LOCAL = 0x19,            // This object's result word = a local word: var
  FOP_IF_RESULT_EQUALS = 0x1A,             // Go on if this object's result byte (a decision's choice) equals value, else jump: value, distance
  FOP_FACE_LEFT = 0x1B,                    // This object faces left (facing 2)
  FOP_RESULT_FROM_GLOBAL = 0x1C,           // This object's result word = a global word: offset(2); the handler takes 3 bytes
  FOP_FACE_RIGHT = 0x1D,                   // This object faces right (facing 3)
  FOP_OBJECT_FACE_UP = 0x1E,               // Another object faces up: obj*2
  FOP_OBJECT_FACE_DOWN = 0x1F,             // Another object faces down: obj*2
  FOP_GET_LEAD_CHARACTER = 0x20,           // Local = the character id of the first party slot ($7E2980): var
  FOP_GET_OBJECT_TILE = 0x21,              // Two locals = an object's tile column and row: obj*2, varX, varY
  FOP_GET_PARTY_TILE = 0x22,               // Two locals = a party member's tile column and row: slot*2, varX, varY
  FOP_GET_OBJECT_FACING = 0x23,            // Local = an object's facing: obj*2, var
  FOP_GET_PARTY_FACING = 0x24,             // Local = a party member's facing: slot*2, var
  FOP_OBJECT_FACE_LEFT = 0x25,             // Another object faces left: obj*2
  FOP_OBJECT_FACE_RIGHT = 0x26,            // Another object faces right: obj*2
  FOP_IF_OBJECT_ACTIVE = 0x27,             // Go on if an object is active ($0F00: shown and in or near the camera window), else jump: obj*2, distance
  FOP_IF_OBJECT_IN_VIEW = 0x28,            // Go on if an object is inside a box of the camera's view, else jump: obj*2, distance
  FOP_CAPTION_BEGIN = 0x29,                // ..
  FOP_CAPTION_CLEAR_PAGE_0 = 0x2A,         // Ask for the caption plane's first tilemap page to be cleared ($0154 bit 2, VRAM $7000)
  FOP_CAPTION_CLEAR_PAGE_1 = 0x2B,         // Ask for the caption plane's second tilemap page to be cleared ($0154 bit 3, VRAM $7400)
  FOP_SET_BG3_SCROLL = 0x2C,               // Set BG3's scroll position and clear its fractions: x/8, y/8
  FOP_IF_ANY_INPUT_HELD = 0x2D,            // Go on if any configured action button or direction is held, else jump: distance
  FOP_PALETTE_COLOR_EFFECT = 0x2E,         // By the operand's high nibble: 4x/5x timed effect on a colour run, 8x copy inline colours, else nothing
  FOP_CAPTION_SET_POSITION = 0x2F,         // Set where the next caption line goes: column, row
  FOP_IF_DASH_HELD = 0x30,                 // Go on if the configured dash button is held, else jump: distance
  FOP_IF_CONFIRM_HELD = 0x31,              // Go on if the configured confirm button is held, else jump: distance
  FOP_CAPTION_WRITE = 0x32,                // Ask for the next caption record to be written line by line ($0154 bit 4)
  FOP_SET_SELF_PALETTE = 0x33,             // Take over palette allocation, give this object an OBJ palette row and upload its colours: row (0-7)
  FOP_IF_A_HELD = 0x34,                    // Go on if the A button is held, else jump: distance
  FOP_IF_B_HELD = 0x35,                    // Go on if the B button is held, else jump: distance
  FOP_IF_X_HELD = 0x36,                    // Go on if the X button is held, else jump: distance
  FOP_IF_Y_HELD = 0x37,                    // Go on if the Y button is held, else jump: distance
  FOP_IF_L_HELD = 0x38,                    // Go on if the L button is held, else jump: distance
  FOP_IF_R_HELD = 0x39,                    // Go on if the R button is held, else jump: distance
  FOP_INVALID_3A = 0x3A,                   // Not an instruction: shared error stub C0/5F6E
  FOP_IF_DASH_PRESSED = 0x3B,              // Go on if the configured dash button was newly pressed (consumes the press), else jump: distance
  FOP_IF_CONFIRM_PRESSED = 0x3C,           // Go on if the confirm button was newly pressed (consumes the press), else jump: distance
  FOP_INVALID_3D = 0x3D,                   // Not an instruction: shared error stub C0/5F6E
  FOP_INVALID_3E = 0x3E,                   // Not an instruction: shared error stub C0/5F6E
  FOP_IF_A_PRESSED = 0x3F,                 // Go on if A was newly pressed (consumes the press), else jump: distance
  FOP_IF_B_PRESSED = 0x40,                 // Go on if B was newly pressed (consumes the press), else jump: distance
  FOP_IF_X_PRESSED = 0x41,                 // Go on if X was newly pressed (consumes the press), else jump: distance
  FOP_IF_Y_PRESSED = 0x42,                 // Go on if Y was newly pressed (consumes the press), else jump: distance
  FOP_IF_L_PRESSED = 0x43,                 // Go on if L was newly pressed (consumes the press), else jump: distance
  FOP_IF_R_PRESSED = 0x44,                 // Go on if R was newly pressed (consumes the press), else jump: distance
  FOP_INVALID_45 = 0x45,                   // Not an instruction: shared error stub C0/5F6E
  FOP_INVALID_46 = 0x46,                   // Not an instruction: shared error stub C0/5F6E
  FOP_SET_ANIM_DEADLINE = 0x47,            // Set the scanline past which the animation pass stops ($016B): line
  FOP_LOCAL_PEEK_BYTE = 0x48,              // Local = the byte at a 24-bit address: address(3), var
  FOP_LOCAL_PEEK_WORD = 0x49,              // Local = the word at a 24-bit address: address(3), var
  FOP_POKE_BYTE = 0x4A,                    // Write a byte to a 24-bit address: address(3), value
  FOP_POKE_WORD = 0x4B,                    // Write a word to a 24-bit address: address(3), value(2)
  FOP_POKE_LOCAL_BYTE = 0x4C,              // Write a local's byte to a 24-bit address: address(3), var
  FOP_POKE_LOCAL_WORD = 0x4D,              // Write a local's word to a 24-bit address: address(3), var
  FOP_COPY_BYTES = 0x4E,                   // Copy inline bytes to WRAM: address(2), bank, length+2 (2), the bytes
  FOP_LOCAL_SET_BYTE = 0x4F,               // Local byte = value: value, var
  FOP_LOCAL_SET_WORD = 0x50,               // Local word = value: value(2), var
  FOP_LOCAL_COPY_BYTE = 0x51,              // Local byte = another local's byte: from, to
  FOP_LOCAL_COPY_WORD = 0x52,              // Local word = another local's word: from, to
  FOP_LOCAL_FROM_GLOBAL_BYTE = 0x53,       // Local byte = a global byte: offset(2), var
  FOP_LOCAL_FROM_GLOBAL_WORD = 0x54,       // Local word = a global word: offset(2), var
  FOP_LOCAL_FROM_STORY = 0x55,             // Local byte = the storyline byte: var
  FOP_GLOBAL_SET_BYTE = 0x56,              // Global byte = value: value, offset(2)
  FOP_LOAD_CRONO = 0x57,                   // Make this object Crono (char id 0), if he is in the party
  FOP_GLOBAL_FROM_LOCAL_BYTE = 0x58,       // Global byte = a local byte: var, offset(2)
  FOP_GLOBAL_FROM_LOCAL_WORD = 0x59,       // Global word = a local word: var, offset(2)
  FOP_SET_STORY = 0x5A,                    // Storyline byte $7F0000 = value: value
  FOP_LOCAL_ADD_BYTE = 0x5B,               // Local byte += value: value, var
  FOP_LOAD_MARLE = 0x5C,                   // Make this object Marle (char id 1), if she is in the party
  FOP_LOCAL_ADD_LOCAL_BYTE = 0x5D,         // Local byte += another local's byte: from, to (not ported; only its cycle price is)
  FOP_LOCAL_ADD_LOCAL_WORD = 0x5E,         // Local word += another local's word: from, to
  FOP_LOCAL_SUB_BYTE = 0x5F,               // Local byte -= value: value, var
  FOP_LOCAL_SUB_WORD = 0x60,               // Local word -= value: value(2), var
  FOP_LOCAL_SUB_LOCAL_BYTE = 0x61,         // Local byte -= another local: from, to
  FOP_LOAD_LUCCA = 0x62,                   // Make this object Lucca (char id 2), if she is in the party
  FOP_LOCAL_SET_BIT = 0x63,                // Set a bit of a local byte: bit number, var
  FOP_LOCAL_CLEAR_BIT = 0x64,              // Clear a bit of a local byte: bit number, var
  FOP_GLOBAL_SET_BIT = 0x65,               // Set a story flag: bit number (bit 7 = page 1), offset
  FOP_GLOBAL_CLEAR_BIT = 0x66,             // Clear a story flag: bit number (bit 7 = page 1), offset
  FOP_LOCAL_AND_BYTE = 0x67,               // Local byte &= value: value, var
  FOP_LOAD_FROG = 0x68,                    // Make this object Frog (char id 4), if he is in the party
  FOP_LOCAL_OR_BYTE = 0x69,                // Local byte |= value: value, var
  FOP_LOAD_ROBO = 0x6A,                    // Make this object Robo (char id 3), if he is in the party
  FOP_LOCAL_XOR_BYTE = 0x6B,               // Local byte ^= value: value, var
  FOP_LOAD_AYLA = 0x6C,                    // Make this object Ayla (char id 5), if she is in the party
  FOP_LOAD_MAGUS = 0x6D,                   // Make this object Magus (char id 6), if he is in the party
  FOP_INVALID_6E = 0x6E,                   // Not an instruction: shared error stub C0/5F6E
  FOP_LOCAL_SHIFT_RIGHT = 0x6F,            // Local byte >>= count: count (0 = 256 times), var
  FOP_INVALID_70 = 0x70,                   // Not an instruction: shared error stub C0/5F6E
  FOP_LOCAL_INC_BYTE = 0x71,               // Local byte += 1: var
  FOP_LOCAL_INC_WORD = 0x72,               // Local word += 1: var
  FOP_LOCAL_DEC_BYTE = 0x73,               // Local byte -= 1: var
  FOP_INVALID_74 = 0x74,                   // Not an instruction: shared error stub C0/5F6E
  FOP_LOCAL_SET_ONE_BYTE = 0x75,           // Local byte = 1: var
  FOP_LOCAL_SET_ONE_WORD = 0x76,           // Local word = 1: var
  FOP_LOCAL_SET_ZERO_BYTE = 0x77,          // Local byte = 0: var
  FOP_INVALID_78 = 0x78,                   // Not an instruction: shared error stub C0/5F6E
  FOP_INVALID_79 = 0x79,                   // Not an instruction: shared error stub C0/5F6E
  FOP_LEAP_TO_TILE = 0x7A,                 // This object leaps in an arc to a tile and waits to land: column, row, gravity
  FOP_LEAP_BY_SPEED = 0x7B,                // This object leaps in an arc and waits: speed x, speed y, gravity, frames (not ported, only priced)
  FOP_SHOW_OBJECT = 0x7C,                  // Show another object: obj*2
  FOP_HIDE_OBJECT = 0x7D,                  // Hide another object: obj*2
  FOP_HIDE_SELF_FOR_BATTLE = 0x7E,         // Hide this object with $1A81 = $80: not drawn, but still eligible as a hidden enemy of a fight (0x91 writes 0: not eligible)
  FOP_LOCAL_RANDOM = 0x7F,                 // Local byte = the next entry of the random table C0/FE00: var
  FOP_LOAD_PC = 0x80,                      // load playable character `id` if in the party, else hide the object
  FOP_LOAD_PC_AS_NPC = 0x81,               // load sprite `id` of the PC table as an NPC, whoever is in the party
  FOP_LOAD_NPC = 0x82,                     // load NPC sprite `id`
  FOP_LOAD_ENEMY = 0x83,                   // load field enemy `id`, `slot` (bit 7 selects state 6)
  FOP_SET_SOLID = 0x84,                    // solidity byte $1B01,X = operand
  FOP_SET_SCRIPT_PERIOD = 0x87,            // the object's script runs every n+1 frames ($1000/$1001,X)
  FOP_OBJ_COLOR_EFFECT = 0x88,             // object palette effect by mode: 00 restore, 20/30 rotate, 40/50 ramp, 8x inline colours
  FOP_SET_SPEED = 0x89,                    // move speed $1A00,X = operand
  FOP_SET_SPEED_LOCAL = 0x8A,              // move speed from script variable `var`
  FOP_PLACE_AT_TILE = 0x8B,                // place the object at tile x y
  FOP_PLACE_AT_TILE_LOCAL = 0x8C,          // place the object at the tile held in two script variables
  FOP_PLACE_AT_POS = 0x8D,                 // place the object at raw 1/16-pixel position words x y
  FOP_SET_SPRITE_PRIORITY = 0x8E,          // sprite priority byte $0F80,X = operand (bit 7 = taken from the tile)
  FOP_WALK_TO_PARTY_OR_VIEW = 0x8F,        // walk to party `slot` until adjacent or well inside the camera view
  FOP_SHOW = 0x90,                         // show the object
  FOP_HIDE = 0x91,                         // hide the object
  FOP_WALK_HEADING = 0x92,                 // walk along `heading` for `frames`, turning and animating
  FOP_WALK_TO_OBJ = 0x94,                  // walk to object `obj`
  FOP_WALK_TO_PARTY = 0x95,                // walk to party `slot`
  FOP_WALK_TO_TILE = 0x96,                 // walk to tile x y
  FOP_WALK_TO_TILE_LOCAL = 0x97,           // walk to the tile held in two script variables
  FOP_WALK_TO_OBJ_TIMED = 0x98,            // walk one aimed leg toward `obj` for `frames`
  FOP_WALK_TO_PARTY_TIMED = 0x99,          // walk one aimed leg toward party `slot` for `frames`
  FOP_WALK_TO_TILE_TIMED = 0x9A,           // walk one aimed leg toward tile x y for `frames`
  FOP_MOVE_HEADING = 0x9C,                 // move along `heading` for `frames`, facing and animation untouched
  FOP_MOVE_HEADING_LOCAL = 0x9D,           // as FOP_MOVE_HEADING, heading and frames from two script variables
  FOP_MOVE_TO_OBJ = 0x9E,                  // move to object `obj`, facing and animation untouched
  FOP_MOVE_TO_PARTY = 0x9F,                // move to party `slot`, facing and animation untouched
  FOP_MOVE_TO_TILE = 0xA0,                 // move to tile x y, facing and animation untouched
  FOP_MOVE_TO_TILE_LOCAL = 0xA1,           // move to the tile held in two script variables, facing and animation untouched
  FOP_SET_FACING = 0xA6,                   // facing = operand
  FOP_SET_FACING_LOCAL = 0xA7,             // facing from script variable `var`
  FOP_FACE_OBJ = 0xA8,                     // turn toward object `obj`
  FOP_FACE_PARTY = 0xA9,                   // turn toward party `slot`
  FOP_ANIM_LOOP = 0xAA,                    // loop animation `n`
  FOP_ANIM_ONCE = 0xAB,                    // play animation `n` once, waiting until it is done
  FOP_ANIM_FRAME = 0xAC,                   // hold static frame `n`
  FOP_WAIT = 0xAD,                         // wait `n` visits
  FOP_ANIM_AUTO = 0xAE,                    // back to the automatic idle/walk animation
  FOP_PC_CONTROLLER_ONCE = 0xAF,           // as FOP_PLAYER_CONTROL for one visit, then step on
  FOP_PC_CONTROLLER = 0xB0,                // the object is driven by the pad or follows the lead; stays on this op
  FOP_YIELD = 0xB1,                        // end this visit, step on
  FOP_HALT = 0xB2,                         // end this visit and stay on this op forever
  FOP_ANIM_LOOP_0 = 0xB3,                  // loop animation 0
  FOP_ANIM_LOOP_1 = 0xB4,                  // loop animation 1
  FOP_FOLLOW_OBJ = 0xB5,                   // FOP_WALK_TO_OBJ `obj` repeated forever
  FOP_FOLLOW_PARTY = 0xB6,                 // FOP_WALK_TO_PARTY `slot` repeated
  FOP_ANIM_REPEAT = 0xB7,                  // play animation `n` `count` times, waiting until done
  FOP_SET_STRING_TABLE = 0xB8,             // 24-bit address of the scene's dialogue strings
  FOP_WAIT_4 = 0xB9,                       // wait 4 visits
  FOP_WAIT_8 = 0xBA,                       // wait 8 visits
  FOP_TEXTBOX_AUTO = 0xBB,                 // show string `n`, box placed away from the speaker, wait for the close
  FOP_WAIT_16 = 0xBC,                      // wait 16 visits
  FOP_WAIT_32 = 0xBD,                      // wait 32 visits
  FOP_CHOICE_AUTO = 0xC0,                  // show string `n` with a choice over `lines`, box placed automatically; answer in $7F0A80,X
  FOP_TEXTBOX_TOP = 0xC1,                  // show string `n` in a box at the top
  FOP_TEXTBOX_BOTTOM = 0xC2,               // show string `n` in a box at the bottom
  FOP_CHOICE_TOP = 0xC3,                   // show string `n` with a choice over `lines`, box at the top
  FOP_CHOICE_BOTTOM = 0xC4,                // show string `n` with a choice over `lines`, box at the bottom
  FOP_ADD_ITEM_LOCAL = 0xC7,               // add to the bag the item whose id is in script variable `var`
  FOP_OPEN_MENU = 0xC8,                    // open a menu screen: 00 exchange, odd loader, even save, 80-BF shop, C0+ naming
  FOP_IF_HAS_ITEM = 0xC9,                  // `item`, `skip`: jump when the item is not in the bag
  FOP_ADD_ITEM = 0xCA,                     // add `item` to the bag
  FOP_REMOVE_ITEM = 0xCB,                  // remove `item` from the bag
  FOP_IF_HAS_GOLD = 0xCC,                  // word `amount`, `skip`: jump when the gold is short
  FOP_ADD_GOLD = 0xCD,                     // add word `amount` to the gold
  FOP_REMOVE_GOLD = 0xCE,                  // take word `amount` from the gold
  FOP_IF_PC_IN_ROSTER = 0xCF,              // `pc`, `skip`: jump when the character is not in the roster
  FOP_ADD_PC_TO_RESERVE = 0xD0,            // add `pc` to the reserve
  FOP_REMOVE_PC_FROM_ROSTER = 0xD1,        // remove `pc` from the roster
  FOP_IF_PC_IN_PARTY = 0xD2,               // `pc`, `skip`: jump when the character is not in the active party
  FOP_ADD_PC_TO_PARTY = 0xD3,              // put `pc` in the active party
  FOP_MOVE_PC_TO_RESERVE = 0xD4,           // move `pc` from the active party to the reserve, slots compacted
  FOP_EQUIP_ITEM = 0xD5,                   // `pc`, `item`: equip (item 0 = all four slots back to empty)
  FOP_DROP_PC_FROM_PARTY = 0xD6,           // take `pc` out of the active party leaving the slot empty, no compaction
  FOP_COUNT_ITEM = 0xD7,                   // `item`, `var`: number held into a script variable
  FOP_START_BATTLE = 0xD8,                 // two flag bytes: start a battle and wait until it ends
  FOP_WALK_PARTY_TO_TILES = 0xD9,          // three x y pairs: the party members walk to their tiles
  FOP_REGROUP_PARTY = 0xDA,                // the followers gather on the lead
  FOP_SET_RELOAD_LOCATION = 0xDC,          // location word, x, y into the reload record $010A-$010E
  FOP_SET_LOCATION = 0xDD,                 // location word, x, y into the live $0100-$0104, no reload by itself
  FOP_SET_LOCATION_NO_RAMP = 0xDE,         // as FOP_SET_LOCATION with $011E = 1 (the load's brightness ramp skipped)
  FOP_CHANGE_LOCATION_NOW_NO_RAMP = 0xDF,  // as FOP_CHANGE_LOCATION_NOW with $011E = 1 (the brightness ramp skipped)
  FOP_CHANGE_LOCATION = 0xE0,              // location word, x, y: change location with a fade
  FOP_CHANGE_LOCATION_NOW = 0xE1,          // location word, x, y: change location at once, no fade
  FOP_CHANGE_LOCATION_LOCAL = 0xE2,        // as FOP_CHANGE_LOCATION, operands from four script variables
  FOP_SET_PLAYER_CONTROL = 0xE3,           // $011F = operand, 0 locks the player
  FOP_COPY_TILES = 0xE4,                   // x0 y0 x1 y1 dx dy layers: copy a block of map tiles at once
  FOP_COPY_TILES_REDRAW = 0xE5,            // operands of FOP_COPY_TILES, queued: the main loop copies and redraws
  FOP_SET_SCROLL_DRIFT = 0xE6,             // word speed, layer mask, frames: drift of the layers' scroll
  FOP_SCROLL_TO = 0xE7,                    // pan the camera to tile x y, control off, waiting until there
  FOP_PLAY_SOUND = 0xE8,                   // play sound effect `n`
  FOP_INVALID_E9 = 0xE9,                   // the ROM's invalid-op stub; ct_vm.c excludes it from a range
  FOP_PLAY_SONG = 0xEA,                    // play song `n`
  FOP_FADE_MUSIC = 0xEB,                   // two operands: sends sound commands 81, 82 and 83
  FOP_SOUND_COMMAND = 0xEC,                // raw sound driver command with two arguments
  FOP_WAIT_MUSIC_FADE = 0xED,              // wait while sound port $2141 is not 0
  FOP_WAIT_SONG_END = 0xEE,                // wait while the low nibble of sound port $2143 is not 0
  FOP_FADE_BRIGHTNESS = 0xF0,              // fade the screen: high nibble target, low nibble rate (0 = at once)
  FOP_FADE_COLOR_MATH = 0xF1,              // colour and planes, rate (bit 7 subtracts); colour 00 resets and takes 2 bytes
  FOP_WAIT_BRIGHTNESS_FADE = 0xF2,         // wait until FOP_FADE_BRIGHTNESS is done
  FOP_WAIT_COLOR_MATH_FADE = 0xF3,         // wait until FOP_FADE_COLOR_MATH is done
  FOP_SET_AUTO_SCROLL = 0xF4,              // $01BC = operand, the camera's own scroll deltas; 0 stops and clears them
  FOP_HEAL_ALL_PCS = 0xF8,                 // restore HP and MP
  FOP_HEAL_ALL_PCS_HP = 0xF9,              // restore HP
  FOP_HEAL_ALL_PCS_MP = 0xFA,              // restore MP
  FOP_QUAD_WINDOW = 0xFE,                  // frames and 8 start/target pairs for the four-edge colour window
  FOP_SCREEN_MODE = 0xFF,                  // sub-code: C3 sequence, gate warp, iris, wipe, colour circle, reboot
};

// FOP_SCREEN_MODE's operand, 80 up; below 80 it is a sequence stage's number.
enum {
  FOP_SCREEN_MODE_WARP_0 = 0x80,          // gate warp, routine FD/DA00
  FOP_SCREEN_MODE_WARP_1 = 0x81,          // gate warp, routine FD/DA5F
  FOP_SCREEN_MODE_WARP_2 = 0x82,          // gate warp, routine FD/DABE (83-8F all go to FD/DB1D)
  FOP_SCREEN_MODE_IRIS_OPEN = 0x90,       // iris opens: x y radius
  FOP_SCREEN_MODE_IRIS_CLOSE = 0x91,      // iris closes
  FOP_SCREEN_MODE_WIPE_OPEN_1 = 0x92,     // curtain wipe, mode 1, picture comes in
  FOP_SCREEN_MODE_WIPE_OPEN_2 = 0x93,     // curtain wipe, mode 2, picture comes in
  FOP_SCREEN_MODE_WIPE_CLOSE_1 = 0x94,    // curtain wipe, mode 1, ends black
  FOP_SCREEN_MODE_WIPE_CLOSE_2 = 0x95,    // curtain wipe, mode 2, ends black
  FOP_SCREEN_MODE_REBOOT = 0x96,          // cold reboot of the game (JML FD/C000)
  FOP_SCREEN_MODE_CIRCLE_OPEN = 0x97,     // colour circle opens: x y radius
  FOP_SCREEN_MODE_CIRCLE_CLOSE = 0x98,    // colour circle closes
  FOP_SCREEN_MODE_CIRCLE_FIXED_1 = 0x99,  // fixed colour circle, window entry 7/8, stays until 9C
  FOP_SCREEN_MODE_CIRCLE_FIXED_2 = 0x9A,  // fixed colour circle, window entry 9/0A, stays until 9C
  FOP_SCREEN_MODE_VORTEX = 0x9B,          // the Magus vortex, window entry 0B
  FOP_SCREEN_MODE_WINDOW_OFF = 0x9C,      // takes down the window of FOP_QUAD_WINDOW or of a fixed circle
  FOP_SCREEN_MODE_PUSH_DONE = 0x9D,       // clears bit 1 of $0154; purpose not settled
  FOP_SCREEN_MODE_WARP_CIRCLE = 0x9E,     // runs the warp circle (window entry 0C) and waits for it
  FOP_SCREEN_MODE_TITLE_FLAG = 0x9F,      // SRAM $30:7FE2 = FF, the flag of the title's fourth option
};

#endif
