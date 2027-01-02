// The $7F plane's bytes by name: offsets into bank $7F (CtBattleHost.glb, the field's glb: $7F:0000 on). The first
// $0200 bytes are the story-flag page the saves keep. Each name states what the ROM routine or the notes in
// disasm/notes/ derive for the byte; an address without one keeps its number in the code.
#ifndef CT_BANK7F_RAM_H
#define CT_BANK7F_RAM_H

// A bank $7F byte's place in the flat 128 KB WRAM image ($7E:0000 at 0).
#define B7_IMAGE(o) (0x10000 + (o))
// A byte of the room ($0920-$1DFF, by its own name) in the copy a fight keeps of it while it uses that memory itself.
#define FIELD_COPY(name) (B7_IMAGE(B7_BATTLE_STASH_FIELD) + (name) - MR_FIELD_BLOCK)   // (MR_FIELD_BLOCK: menu_ram.h)

enum {
  B7_STORYLINE                = 0x0000,   // the story's step, a byte: op 0x5A stores it (C0/6A12), op 0x18 branches while it is below its operand (C0/6448), op 0x55 reads it into a variable (C0/699A)
  B7_CHESTS_TAKEN             = 0x0001,   // [chest number >> 3] a bit a chest, set once it is opened (the bits' masks C0:FF20): the location's load draws those lids open (C0/A7BC-A7E1)
  B7_SAVE_SCAN                = 0x0061,   // what the start found in the battery memory: 0 no save in it, 1 a new game was begun since, 2 a save that holds (C2/8D8A; boot_loader.md)
  B7_ATTRACT_STEP             = 0x0062,   // the attract's step counter in the story page: 0 = back to the title for loc 1B1; cleared by C6/E2AF (a button in an overworld scene) and by the battery scan's wipe (C2/95D2)
  B7_LAVOS_DAY                = 0x00AA,   // bit 0 the party has seen the Day of Lavos: world 1F7's script sets it (C2/7B44), and without it 1F7 plays again; its other bits are scenes 1B0, 1D2 and 1D3's
  B7_EQUIP_STOLEN             = 0x00B4,   // [char id] 1: the character's equipment is taken (the Blackbird's script, scene 173 @044A); a weapon put on clears it (C2/9D11), the fight's boot stages it a seat (CF/FBCC, BR_EQUIP_STOLEN)
  B7_STOLEN_FLAGS             = 0x00BA,   // the Blackbird: bit 0 the party's things were taken (scene 173's script sets it, scene 179's clears it: it is still set after the equipment is back; C2/9881, CF/FBB8, FF/F820), bit 1 the bag is back (scenes 176 and 179; C2/988D, CF/FBD6)
  B7_EPOCH_STORY              = 0x00CC,   // the Epoch's own story: bit 0 set as its trip ends at the dome of 2300 A.D. (C2/476B's arm, scenes 1B0 and 1D8), bits 1 and 2 by its cabin, scene 1DD
  B7_EPOCH_ARRIVAL            = 0x00CD,   // how the party comes to the Epoch's cabin: 0 or 1 from the trip (C2/476B's arms, C6/EE31), and scenes 1B0, 1D0, 1D8, 1D9 and 1DD choose what to play by it
  B7_LAVOS_APPROACH           = 0x00CE,   // how the party comes to Lavos: a world's script stores it (C2/7C48), scenes 06B, 1D3 and 1DC test it
  B7_OMEN_STORY_STEP          = 0x00DA,   // the step of the Black Omen's story after Queen Zeal: stored by world 1F6's script (C2/7C4F), tested by scenes 06B and 1D3
  B7_FIONA_FOREST             = 0x00F7,   // Fiona's forest: bit 1 the sapling is hers to plant (scene 1A8 sets it; scenes 09E and 191 and the world test it, C2/7BC4); its other bits are other scenes'
  B7_STORY_019A               = 0x019A,   // bit 3 set by a world's script (C2/7B4F) and tested by scene 031, bits 0-2 and 7 scenes 086, 087 and 028; what it tells is not derived
  B7_SHOP_PRICE_FACTOR        = 0x01CD,   // (word) what the shops multiply a price by, in 256ths (C2/DBA2 `LDA $7F01CD`)
  B7_NEW_GAME_PLUS            = 0x01CF,   // bit 4: this game began as a New Game + (FF/FBBB `STA $7F01CF`, the whole byte); the scripts' `16 CF 10 86` reads it. Bits 6 and 7 are the menu's
  B7_MENU_RULES               = 0x01CF,   // the menus' bits of the byte: bit 7 the lead stands on a save point (C2/98AC `LDA $7F01CE / BMI`), bit 6 the party exchange leaves the song alone (C2/CB8E)
  B7_PARTY_LOCKED             = 0x01DF,   // bit 7 - character: the story keeps the character in the party (C2/CD55 `LDA $7F01DF / AND $FFF9BB,X`)
  B7_MAGIC_LEARNED_CHARS      = 0x01E0,   // bit k: character k may learn magic; a tech whose record has bit 7 is learned only with it set (C1/F48A-F49E `AND $7F01E0`)
  B7_BATTLE_OUTCOME           = 0x01EC,   // the fight's outcome for the field: 0 a victory (C1/817A) or an escape (C1/81F8), 1 a defeat (C1/813F); the field's return reads it (C0/072E, C0/0289), the music's too (C0/1BF2), and the exit's last-form branch (CD/03F9)
  B7_SONG_HELD                = 0x01ED,   // non-zero: the song in $7E:29AE goes on across a location or a world -- the field's load (C0/1B53) and the overworld's loader, zoning object and play-song op keep it (C2/2F0F, C2/2FAE, C2/18F3); set by C6/E63F, cleared by C6/E645
  B7_BATTLE_KILLED_SLOTS      = 0x01EE,   // bit k: enemy slot k's death was on record at the fight's end (FD/AAB0-AACE from DEATH_LATCHED), the list the field keeps
  B7_WORLD_FLAGS              = 0x01F0,   // the story's sixteen bytes the worlds work on: a world's load copies them to $7E:1BA7 (WR_STORY_FLAGS) and its way out copies them back
  B7_WORLD_FLAGS_4            = 0x01F4,   // ...its fifth byte: bit 1 or 3 set (scenes 1D9, 1B0 and 1D8), the world is not rebuilt as the time gauge closes, for the Epoch is going elsewhere (C2/265E)
  B7_WORLD_FLAGS_5            = 0x01F5,   // ...its sixth: bit 1 the same, set by the dome of 2300 A.D. (scene 0F3) and by the time gauge's trip; bit 0 cleared by a world's script (C6/EE38)
  B7_TEXT_ARGS                = 0x0200,   // [0..] the text engine's arguments in bank $7F: the item id a treasure's message names (C0/1E69), a battle message's (C1/BC28)
  B7_SEQ_PACKET               = 0x0200,   // a sequence's packet as it unpacks, on its way to VRAM (the setups' `$0303 = 0200` with bank $7F: 53F7, 624D)
  B7_HDMA_WINDOW_PARITY       = 0x0351,   // bit 0 picks the table HDMA channel 7's records point at (`LDA $0351` with DB = $7F, FD/C439 and FD/C477); not the wipe's step $7E:0351
  B7_WORLD_SCRIPTS            = 0x0400,   // the world's packets as they are unpacked: the triggers C6:FFC0[+15] (C2/2A44, their tables copied out from C2/2A7E on), then over them the scripts C6:FFE0[+16] (C2/2A16) the objects run from
  B7_TILEANIM_STEPS           = 0x0400,   // [$20 * record + 2 * slot] the animated tiles' eight steps a record, + $10 their eight sources (FD/DE98 lays them, FD/E022 adds `$7F0400,X`)
  B7_LOAD_CLEARED             = 0x0580,   // a location's load clears bank $7F from here to B7_LOAD_CLEARED_END (C0/58CA): the objects' pages of the event programs, the party's velocity ring and the field's HDMA tables
  B7_FIELD_HDMA_TABLES        = 0x0F80,   // [$57 * channel] the field's eight HDMA tables, set A; set B's lie $2B8 further (FD/C2C1's two mode tables FD:C2DF / C2E5, programmed by FD/C1EE)
  B7_FIELD_HDMA_BGSC          = 0x14F0,   // the field HDMA channel 0's record: BG1SC .. BG4SC ($2107-$210A), FD/C129-C14C
  B7_FIELD_HDMA_BG2SC         = 0x14F1,   // ...its second byte: where BG2's map lies
  B7_FIELD_HDMA_BG3SC         = 0x14F2,   // ...its third: where BG3's map lies
  B7_FIELD_HDMA_BOX_BGSC      = 0x14F4,   // channel 0's record on the text box's lines (FD/C151-C164): 1C, BG2's map | 1, 1C, 00
  B7_FIELD_HDMA_BOX_BG1_TOP   = 0x14F8,   // channel 1's record on the lines of a text box at the top: BG1's scroll X, Y (0, 0037; FD/C16A-C173)
  B7_FIELD_HDMA_BOX_BG3_TOP   = 0x14FC,   // channel 3's record on those lines: BG3's scroll X, Y (0, FFF1; FD/C176-C17F)
  B7_FIELD_HDMA_BOX_BG1_BOTTOM = 0x1500,   // channel 1's record on the lines of a text box at the bottom (0, FFBC; FD/C182-C18B)
  B7_FIELD_HDMA_BOX_BG3_BOTTOM = 0x1504,   // channel 3's record on those lines (0, FF76; FD/C18E-C197)
  B7_FIELD_HDMA_BG1_SCROLL    = 0x1508,   // [4 * set] channel 1's record: BG1's scroll X, Y (words), written every pass: from $1D87 (FD/C5A7, FD/C6F7), or from the fight's copy with bit 7 of $53 (FD/C403)
  B7_FIELD_HDMA_BG1_SCROLL_Y  = 0x150A,   // [4 * set] ...the Y word of it
  B7_FIELD_HDMA_BG2_SCROLL    = 0x1510,   // [4 * set] channel 2's record: BG2's scroll X, Y
  B7_FIELD_HDMA_BG3_SCROLL    = 0x1518,   // [4 * set] channel 3's record: BG3's scroll X, Y; the field's tail does not write it while a layer has the wave, the fight's does (FD/C41B)
  B7_FIELD_HDMA_TM            = 0x1520,   // the field HDMA table's TM byte, +1 its TS (channel 4, $212C: `64 $1520 70 $1520`; C0/25B6, C0/266B); the last death's CD/0079 writes PPU_STAGE_TM without BG1 there
  B7_FIELD_HDMA_TS            = 0x1521,   // ...the layers on the sub screen
  B7_FIELD_HDMA_TMW           = 0x1522,   // ...the layers the windows cut on the main screen
  B7_FIELD_HDMA_TSW           = 0x1523,   // ...and on the sub screen
  B7_FIELD_HDMA_BOX_TM        = 0x1524,   // channel 4's record on the box's text lines: TM, TS, TMW, TSW (05 00 00 00, FD/C1C5-C1D2)
  B7_FIELD_HDMA_BOX_EDGE_TM   = 0x1528,   // channel 4's record on the box's top and bottom lines (01 00 00 00, FD/C1D7-C1E4)
  B7_FIELD_HDMA_MATH          = 0x152C,   // [2 * set] channel 6's record: CGADSUB, COLDATA, written every pass: $0BE0 (FD/C6E7), or the fight's copy of it with bit 7 of $53 (FD/C42E), and $0121
  B7_FIELD_HDMA_COLDATA       = 0x152D,   // [2 * set] ...the fixed colour of it
  B7_FIELD_HDMA_BOX_END_MATH  = 0x1530,   // [2 * set] channel 6's one line under the box: CGADSUB, then COLDATA (E0, FD/C1A7-C1AA; the CGADSUB from $0BE0 every pass)
  B7_FIELD_HDMA_BOX_WINDOW    = 0x1534,   // [2 * set] channel 5's record on the box's lines: window 1's left 00, right FF (FD/C19A-C1A0)
  B7_FIELD_HDMA_BOX_WINDOW_B  = 0x1536,   // ...the one of set B
  B7_FIELD_HDMA_GRADIENT      = 0x1538,   // [2 * line] the box's colour-math gradient, set A: CGADSUB, COLDATA a line (FD/D52D)
  B7_FIELD_HDMA_GRADIENT_B    = 0x1600,   // the gradient's copy for set B (FD/D5C3 MVN of $1538-$1637)
  B7_FIELD_HDMA_WINDOW        = 0x17C8,   // [2 * line] set A's lines for channel 5: window 1's left and right ($2126 / $2127); channel 7's list takes a byte a line from the same place, or from E0 bytes further (FD/C439, FD/C477)
  B7_FIELD_HDMA_WINDOW_B      = 0x1AC8,   // [2 * line] set B's lines for channel 5
  B7_LOAD_CLEARED_END         = 0x1B40,   // the first byte past them
  B7_OPENED_DOORS             = 0x1CC8,   // [2 * k] the location's opened doors, sixteen words, a map cell each (row << 8 | column), 8080 = empty: C0/28AA empties the list at a load, C0/28C5-28DB appends the door the lead stepped on ($015B) unless it is there
  B7_MENU_STASH_OBJ_X         = 0x1D09,   // [2 * party slot] what C0/013D-01A4 keeps of the field while the menu (or a shop, a naming screen) has the WRAM under it: the X word of the slot's object ($1800,Y, C0/0149-014C), put into the object the slot names after it (C0/1A7B-1A7F); the three are only put back when the party changed (C0/1A1B returns otherwise)
  B7_MENU_STASH_OBJ_Y         = 0x1D0F,   // [2 * party slot] ...its Y word ($1880,Y, C0/0150-0153; back at C0/1A82-1A86)
  B7_MENU_STASH_OBJ_PRIO      = 0x1D15,   // [2 * party slot] ...its priority pair ($0C00,Y, C0/0157-015A; back at C0/1A89-1A8D)
  B7_MENU_STASH_RING_HEAD     = 0x1D1B,   // ...the follower ring's head $01AB (C0/0167-0169), put back when the party changed (C0/1A99-1A9D)
  B7_MENU_STASH_RING_CURSOR   = 0x1D1C,   // [follower] ...the two followers' ring cursors $01AC / $01AD (C0/016D-0175; back at C0/1A9F-1AA9)
  B7_MENU_STASH_WALK_TILE     = 0x1D1E,   // [2 * member] ...the walk programs' destination tiles, $7F:3728 / 3748 / 3768 (C0/017B-018F)
  B7_MENU_STASH_SHOVE_TILE    = 0x1D24,   // ...the shove program's destination tile, $7F:3781 (C0/0193-0197)
  B7_MENU_STASH_WINDOW_WAVE   = 0x1D26,   // ...the window wave's switch $1DF9 (C0/019D-01A0; back at C0/01FF)
  B7_FIELD_HDMA_WAVE          = 0x1D27,   // [4 * line] the wave's sixteen lines, set A: BG3's scroll X, Y a line -- for BG2 too, when it has the wave --, then the same again (FD/C5E2)
  B7_FIELD_HDMA_WAVE_B        = 0x1DA7,   // [4 * line] the wave's lines, set B (FD/C732)
  B7_BATTLE_STASH_FIELD       = 0x2000,   // the copy itself, $14E0 bytes of the field's $0920-$1DFF: C0/0918 `LDX #0920 / LDY #2000 / MVN`, back by C0/0905
  B7_BATTLE_STASH_CGADSUB     = 0x22C0,   // the field's $0BE0 in the copy of $0920-$1DFF a fight's start keeps at $7F:2000 (C0/0918), which channel 6 takes in the builds made with bit 7 of $53, a fight's entry (C0/1899) and its end (C0/0B0D; FD/C42E)
  B7_BATTLE_STASH_SCROLL      = 0x3467,   // [2 * k] the field's six scroll words $1D87..$1D91 in the same copy (FD/C403-C424)
  B7_GW_SPRITE_TILES          = 0x4000,   // the gate warp's sprite picture, 0x2000 bytes: 128 x 128 pixels as 4bpp tiles, 16 a row (cleared by FD/ECC0, drawn by FD/ECD5, sent by FD/EC91)
  B7_OBJ_PIECES_STAGED        = 0x4802,   // [$1700,X + 8 * piece] the pieces of an object's pose, 8 bytes each: X and Y offsets (words), tile, attribute; the anim drain writes them (C0/CCB6-CDBE)
  B7_OBJ_HIGH_PAIR_C          = 0x4B40,   // [2 * obj] B7_OBJ_HIGH_PAIR_A's third and fourth bytes
  B7_OBJ_PIECES_LIVE          = 0x4BC0,   // [$1700,X + 8 * piece] the object's OAM records: X and Y on the screen, tile, attribute at +0, +1, +6, +7 (C0/B798 builds them, C0/B36E copies them to the OAM mirror)
  B7_OBJ_HIGH_PAIR_A          = 0x4F00,   // [2 * obj] the high OAM bytes of the object's first two groups of four pieces (C0/B7D4, read by C0/B341 / B3FB); the third and fourth at B7_OBJ_HIGH_PAIR_C (C0/B4D4), the last two at B7_OBJ_HIGH_PAIR_E (C0/B5CB)
  B7_OBJ_HIGH_PAIR_E          = 0x4F80,   // [2 * obj] B7_OBJ_HIGH_PAIR_A's fifth and sixth bytes
  B7_BG3_TILESET              = 0x5080,   // the location's BG3 tileset as its packet unpacks, on its way to VRAM (C0/6DCF); the start clears the bank from here on (C0/2DF1)
  B7_GW_HDMA_M7AB             = 0x6000,   // the gate warp's HDMA table of channel 1 (M7A / M7B, indirect): `F0 p F0 p 00` (FD/EE01-EE87)
  B7_GW_HDMA_M7CD             = 0x6007,   // the gate warp's HDMA table of channel 2 (M7C / M7D): `F0 p F0 p 00`
  B7_GW_HDMA_CENTER           = 0x600E,   // the gate warp's HDMA table of channel 3 (M7X / M7Y): `70 p 70 p 00`
  B7_GW_HDMA_SCROLL           = 0x6015,   // the gate warp's HDMA table of channel 4 (BG1's scroll): `70 p 70 p 00`
  B7_GW_M7AB_LINES            = 0x601C,   // [4 * line] the gate warp's M7A and M7B a line, 256 lines (FD/EE90-EEDF)
  B7_GW_M7CD_LINES            = 0x681C,   // [4 * line] the gate warp's M7C and M7D a line (FD/EEDF-EF22)
  B7_GW_CENTER                = 0x701C,   // [4 * band] the gate warp's mode-7 centre, X then Y a word each, two bands (FD/DCBD: X = 0080)
  B7_GW_SCROLL                = 0x7024,   // [4 * band] the gate warp's BG1 scroll, H then V a word each, two bands (FD/DCC7-DCE3)
  B7_GW_DISC_HALF_WIDTHS      = 0x702C,   // [lines from the centre] the gate warp's disc, half its width a line (FD/EBEF `STA $7F702C,X`; read back at EC1C, EC53)
  B7_GW_WINDOW_LINES          = 0x70AC,   // [0x200 * table + 2 * line] the gate warp's window, WH0 / WH1 a line, two tables taken in turn (FD/EB98 `LDX #70AC`, EBA0 `LDX #72AC`)
  B7_GW_HDMA_WINDOW           = 0x74AC,   // the gate warp's HDMA table of channel 5 (WH0 / WH1): `F0 p F0 p 00`
  B7_GW_STORY_SAVE            = 0x74B3,   // the story page $7F:0000-01FF while the gate warp uses it as scratch (FD/EAA6), put back at the end
  B7_WORLD_COLOURS            = 0x8C00,   // [2 * colour] the overworld's 256 colours as unpacked, copied to the CGRAM shadow $7E:0920 (C2/2D2E; the time gauge's C2/73F5)
  B7_WORLD_OBJ_COLOURS        = 0x8D00,   // [2 * colour] ...the second half of them, the sprites' 128
  B7_WORLD_MEMBER_COLOURS     = 0x8D80,   // [32 * seat] ...the three members' rows in it, each his first eight colours from B7_WORLD_CHAR_COLOURS (C2/28ED)
  B7_WORLD_CHAR_COLOURS       = 0x8E00,   // [32 * char id] every character's colours as unpacked (C2/2882)
  B7_WORLD_UNPACK             = 0x9000,   // where the overworld's tile and map packets are unpacked before they go to VRAM (C2/2768-27DE and C2/2CC4-2D0D; the time gauge's C2/7389, C2/7361)
  B7_WORLD_CHAR_STRIPS_A      = 0xAC00,   // [64 * char id] in the walk sheets unpacked there, each character's two strips of two tiles apart from his sheet
  B7_WORLD_CHAR_STRIPS_B      = 0xAE00,   // [64 * char id] ...the second
  B7_WORLD_MEMBER_TILES       = 0xB000,   // [0x400 * seat] the three members' walk tiles picked out of the sheets (C2/2BBC), sent to VRAM together
  B7_WORLD_MEMBER_STRIPS_A    = 0xBC00,   // [64 * seat] ...their strips (C2/2BCF)
  B7_WORLD_MEMBER_STRIPS_B    = 0xBE00,   // [64 * seat]
  B7_WORLD_STAGED_RANDOM      = 0xE000,   // the port's own, when it runs with no game data but the world's packet: the random bytes of C0:FE00 ...
  B7_WORLD_STAGED_LAUNCH      = 0xE100,   // ...and the birds' launch speeds of C6:F640
  B7_SEQ_TILES_LEFT           = 0xFFFE,   // the tiles left of the list entry 4's setup sends (word; 54FC `STX $FFFE`, 551E `DEC $FFFE`)
};

#endif
