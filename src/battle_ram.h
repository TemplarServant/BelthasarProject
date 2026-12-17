// The battle's work-RAM bytes by name: offsets into the $7E plane (CtBattleHost.mem), as the ROM addresses them.
// Each name states what the notes in disasm/notes/battle_*.md derive for the byte; an address without one there
// keeps its number in the code.
#ifndef CT_BATTLE_RAM_H
#define CT_BATTLE_RAM_H

enum {
  BR_SCHED_GROUP              = 0x00A4,   // the group counter 0..3: the NMI's upload steps it, wrapping at 4 (CF/E477); the walk dispatch reads it (C1/2DA2)
  BR_GROUP_UPLOAD_REQ         = 0x00E5,   // non-zero: this frame's NMI uploads one group and steps SCHED_GROUP (CF/E3F8 LDA $E5 / BNE; C1/369A INC, C1/367D STZ)
  BR_BAND_SIDE_REQ            = 0x00EC,   // the HUD strip's side wanted, 0 top / 1 bottom: ($2989 & 02) >> 1 at the boot (CF/FB65), C1/1A60 out of the hand's way; $CA21 follows it (CD/093A)
  BR_MENU_PAD                 = 0x00EE,   // the menu pass's pad word, ORed from $CC97 (CD/0384), cleared by C1/179C: A 80, X 40, L 20, R 10, B 08|02, Y 01; +1 the directions
  BR_MSG_ARGS                 = 0x0200,   // [0..] the message's arguments, read by the text builder's argument cursor: the results lines' numbers (FD/AD26..), a name's id (C1/B379, C1/1A1C)
  BR_MSG_ID                   = 0x020C,   // the message's index in the pointer table at MSG_TABLE_PTR (CD/025E)
  BR_MSG_TABLE_PTR            = 0x020D,   // the long pointer to the strings' pointer table: CE:EF11 (CD/01B6), CC:CBC9 (CD/0298), CC:3A09 (CD/0322)
  BR_OBJSLOT_REC              = 0x0520,   // [12 * k] the twelve palette-effect (objslot) records $0520-$05AF; byte 0: mode << 4 | count, 0 off (FD/E3BD, D1/F43C)
  BR_ITEM_STAGE               = 0x1580,   // [5 * rec] the battle's item list, 256 records: +0 the id, +2 bit 7 not usable, +3 the count (C1/CDFF build, C1/14AC, C1/1688 DEC)
  BR_FOOT_X                   = 0x1D0C,   // [combatant] the live foot X (CC/EA82 boot, CF/EC9D the mover)
  BR_FOOT_Y                   = 0x1D23,   // [combatant] the live foot Y (CC/EA82 boot, CF/ECA8 the mover)
  BR_CGRAM_LIVE               = 0x2200,   // [2 * colour] the live CGRAM page (word); the base page is $2000 (FD/E82C writes it, C1/4A25 MVN)
  BR_INVENTORY_ID             = 0x2400,   // [i] the inventory's item ids, 0 free (C1/B50E, FD/B01C)
  BR_INVENTORY_COUNT          = 0x2500,   // [i] the inventory's counts, parallel to INVENTORY_ID (C1/B52E)
  BR_TECH_LEARN_COUNT         = 0x2830,   // [char id] the single techs learned (C1/F46F reads, C1/F517 INC)
  BR_PARTY_CHAR_ID            = 0x2980,   // [seat] the party's character id; bit 7 = empty seat
  BR_BATTLE_FLAGS             = 0x2989,   // the battle's flags (bit 1 band layout, bit 5 demo, bit 7 no running away)
  BR_CONFIG_ATB               = 0x2990,   // Config: bit 6 ATB Active/Wait, & 7 the battle speed
  BR_CONFIG_CURSOR_MEMORY     = 0x2991,   // Config: bit 6 command cursor memory, bit 7 list cursor memory
  BR_ENEMY_STAGE_REC          = 0x29BF,   // [12 * slot] the enemies' staging records
  BR_ASC_STORE                = 0x5D80,   // [i] the animation script's store file $5D80-$5DBF.., wiped per action by CC/F06B: ops 34 / 37 INC / DEC (C1/5931, C1/5956), op 41 copies (C1/59E4)
  BR_FX_PROGRAM_RUNNING       = 0x5D9B,   // the action's effect programs run (= ASC_STORE + 1B): CD/0E11 INC, CD/1648 STZ when both slots idle; CD/0DFA and C1/40D3 wait on it
  BR_ASC_SYNC_22              = 0x5D9C,   // the cross-track sync counter op 22 waits on (C1/5743): op 35 INC (C1/5940), op 38 DEC (C1/5965)
  BR_ASC_SYNC_24              = 0x5D9D,   // the cross-track sync counter op 24 waits on (C1/5756): op 36 INC (C1/594B), op 39 DEC (C1/5970), op 32 sets (C1/590C)
  BR_ASC_STORED_POINT         = 0x5D9E,   // the script's stored point, X then Y (op 33 / op 44 C1/5A3E store, C1/541B and C1/6F40 read); a line step leaves 0 at its end (C1/746F), which op 21 polls on +1
  BR_ASC_BOUND_POINT          = 0x5DA0,   // [2 * k] the script's bound points, X then Y: ops 3D-40 / 45-46 store a resolved position; the effect programs read them (CD/18DF, CD/24FE)
  BR_ENEMY_MOVE_REQ           = 0x5E0D,   // [slot] the move mode the AI requested ($AEE5, C1/982D); goes live into $974A at C1/336A
  BR_ENEMY_TARGET_REQ         = 0x5E15,   // [slot] the target the AI's evaluation stored (TARGET_LIST[0], C1/9836); C1/3742 refreshes the mover's $9752 from it
  BR_CUR_HP                   = 0x5E30,   // [0x80 * combatant] the current HP (word), the battle block $5E2D's +3 (C1/ED12 applies the damage)
  BR_CMD_RECORD               = 0x93EE,   // [7 * seat] a seat's command record; byte 0: 80 pending, 40 confirmed (C1/8562, C1/16EB)
  BR_TECH_LIST                = 0x94D0,   // [CC/F38C[seat] + n] the seats' Tech menu lists, 20 entries each: a tech id, FC / FD the Double / Triple headers, FF end (CC/E342 fill, CE/E786 build)
  BR_TECH_LIST_SLOT           = 0x9551,   // [CC/F38C[seat] + n] parallel to TECH_LIST: the entry's record index in the seat's tech records (C1/0D62)
  BR_CURRENT_CHOOSER          = 0x95D5,   // the seat choosing a command (the ready queue's head), FF none (C1/35A3)
  BR_PENDING_LIST             = 0x95D6,   // [0..3] the seats that became ready and wait for their box, FF empty; $95DA counts them (C1/1B2E adds, C1/1B67 takes the head)
  BR_MENU_SUBMODE             = 0x95DB,   // 0 command row / 1 Tech / 2 Item (C1/1C05)
  BR_CMD_CURSOR               = 0x95DC,   // [seat] the command row's cursor, 0 = Att (C1/1B37 from its memory $9916, C1/127B)
  BR_TECH_CURSOR              = 0x95DF,   // [seat] the Tech list's cursor row (C1/1B67 from $A863, C1/0D4D, C1/0E5A)
  BR_ITEM_CURSOR              = 0x95E5,   // the item list's cursor row 0..2; the record is ITEM_SCROLL + this (C1/1498, C1/17A1 / C1/17BF)
  BR_ITEM_SCROLL              = 0x95E6,   // the item list's scroll
  BR_TECH_SCROLL              = 0x95EB,   // [seat] the Tech list's top row (C1/1B67 from $A866, C1/0A88)
  BR_AREA_SIDE                = 0x9604,   // the area test's side: 0 the enemies (3..10), else the PCs (0..2) (C1/265A, C1/271A)
  BR_AREA_ORIGIN              = 0x9605,   // the area test's combatant: the band's attacker end (C1/25A3), the radius's and the row's centre (C1/2701, C1/2332)
  BR_AREA_SIZE                = 0x9607,   // the area test's size: the band's half-width / 8 (C1/25A3), the radius squared in 16 px units (C1/2797)
  BR_TARGET_SELECT_OPEN       = 0x9609,   // the target select is open (C1/12B6 INC, C1/157D DEC)
  BR_TARGET_HANDLER_OWNS      = 0x960C,   // bit 7: the group's handler lit its own targets (C1/27E8), so the pass's cursor walk is skipped (C1/15F4); C1/1F83 clears
  BR_TARGET_GROUP             = 0x960D,   // the target group: bit 7 the PC-window stash, low bits the handler (07 = enemies)
  BR_TARGET_NONE_LIT          = 0x9613,   // FF: no entry of TARGET_HIGHLIGHT is lit, nothing to select (C1/1FCC-1FD9); 0 from C1/1F80. Vetoes a tech's open (C1/137C), cancels a select (C1/1564)
  BR_TARGET_CURSOR            = 0x9614,   // the target cursor, an index into TARGET_CANDIDATES
  BR_CELL_LAYOUT              = 0x967C,   // [combatant] the cell-layout type (CC/EA70)
  BR_PRESENT                  = 0x96F5,   // [combatant] present flag (CC/E63D)
  BR_BOX_MIN_X                = 0x975A,   // [combatant] the body box's left: the mirror X - $971E, clamped at 0 (C1/285A); C1/28B0 tests the boxes' overlap
  BR_BOX_MIN_Y                = 0x9765,   // [combatant] the body box's top: the mirror Y - $9729, clamped at 0 (C1/2883)
  BR_BOX_MAX_X                = 0x9770,   // [combatant] the body box's right: the mirror X + $971E, clamped at FF (C1/286E)
  BR_BOX_MAX_Y                = 0x977B,   // [combatant] the body box's bottom: the mirror Y + 8, or Y with $2989 bit 2 (C1/2897)
  BR_POS_SUBMODE              = 0x986E,   // the position machine's sub-mode: C1/2986 dispatches JSR ($2D81 + 2 * it) (0-3 the nearest / farthest scans, 0E the range test C1/2B2B)
  BR_POS_SELF                 = 0x986F,   // the position machine's first combatant (X), the actor (C1/2986, C1/A4B9, C1/4A04)
  BR_POS_OTHER                = 0x9870,   // the position machine's second combatant (Y): the target, or the scans' cursor (C1/2986, C1/4A04)
  BR_RANGE_VERDICT            = 0x9872,   // the range test's verdict: 0 within, FF beyond (C1/2B2B)
  BR_GRID_CLASS_RELAX         = 0x9875,   // set: the body-box probe C1/2926 passes the bit-7 tile class (C1/2963; modes 03 / 0C / 0F set it, C1/386D, C1/3EFA, C1/3DFD)
  BR_ANIM_SELECTOR            = 0x9877,   // the dispatched animation script's selector (C1/469A)
  BR_ANIM_PACKET_IDX          = 0x987E,   // the action config's byte +3: the frame packet's index (D1:0060[2 * it] -> $987F, C1/486A)
  BR_ANIM_PALETTE_IDX         = 0x9881,   // the action config's byte +4: the effect palette table's index (-> ANIM_PALETTE_TBL, C1/4518)
  BR_ANIM_PALETTE_TBL         = 0x9882,   // the action's effect palette records in bank CD (word; anim op 60 C1/5D1D, the cycle CC/F214)
  BR_ANIM_SET_IDX             = 0x9884,   // the action config's byte +5: the animation set's index (-> ANIM_SET_PTR, C1/4524)
  BR_ANIM_SET_PTR             = 0x9885,   // the action's animation set in bank CE (word; C1/48EC `$A280 = $9885`)
  BR_PUBLISHED_POSE           = 0x9907,   // [combatant] the pose published for the combatant's cells, FF none (C1/1C66)
  BR_POSE_PUBLISH_COUNT       = 0x9912,   // the poses published this pass, the walk's upload budget (C1/1F75 INC, C1/2D9F STZ)
  BR_CMD_CURSOR_SAVED         = 0x9916,   // [seat] the seat's remembered command row (C1/1B37 into $95DC at the enqueue, C1/16A8 back at the confirm)
  BR_ITEM_ROW_DRAWN           = 0x991F,   // the item list's row as last drawn, FF = redraw the hand (C1/1905-193B)
  BR_ITEM_SCROLL_DRAWN        = 0x9920,   // the item list's scroll as last drawn, FF = redraw the arrows (C1/18B2, C1/1915)
  BR_MENU_PASS_PHASE          = 0x9931,   // the phase counter behind MENU_PASS_REQ (CC/F0E6)
  BR_MENU_PASS_REQ            = 0x993A,   // the menu pass's request, raised by the frame service (CF/E745, C1/10E3)
  BR_OBJ_PRIORITY             = 0x99B5,   // [combatant] the cells' OAM priority (CF/EB1E; default $A5E3 CC/E3F9, script ops D9 / DA C1/753A, 0 = the corpse CD/2B5C)
  BR_TARGET_CANDIDATES        = 0x99C0,   // [0..10] the eligible targets, FF-padded (C1/27C5)
  BR_RUN_HOLD_FRAMES          = 0x99CF,   // the frames L+R have been held, a word (CF/E715 INC, CF/E732 and C1/1083 STZ)
  BR_ARENA_KIND               = 0x99D2,   // the boss arena's kind from E1:DE00, 0 none (CC/EC90; CD/0052); bit 7 set by the death program's 80 11 (CD/2B27)
  BR_ARENA_CGRAM_FIRST        = 0x99D3,   // the arena's first colour: the E1:DE00 kind word's high byte (CC/EC90), the CGRAM range's start (CD/2B27, C1/5EB0)
  BR_CONFIRM_FIFO             = 0x99D4,   // [0..3] the confirmed commands' actors, FF empty (C1/16D5, C1/8592)
  BR_CONFIRM_FIFO_DEPTH       = 0x99D8,   // the entries in CONFIRM_FIFO
  BR_STATUS_SCAN_CURSOR       = 0x99D9,   // the combatant the status scan C1/305C is on (wraps 11 -> 3 with INC $A102; C1/411D saves it)
  BR_ATB_GAUGE_TIMER          = 0x99DD,   // [seat] the HUD's copy of ATB_TIMER (C1/8290), what the gauge builder reads (C1/0703, C1/0754)
  BR_ATB_WAIT_FREEZE          = 0x99E0,   // the Wait mode's live gate on the ATB (C1/1C08)
  BR_ATB_MODE                 = 0x99E1,   // ($2990 & 40) ^ 40: 0 Active, 40 Wait (CC/E387)
  BR_STRIP_UPLOAD_REQ         = 0x99E2,   // the NMI's request to upload the strip frame $0B40 to VRAM $7A00 (CF/E37F, STZ CF/E3C0); a flag, not a count
  BR_TECH_CURSOR_REC          = 0x9EE3,   // [0..6] the Tech list's 7-byte record under the cursor, FF a header / empty entry; byte 0 the tech id (C1/0D4D, C1/0DB0)
  BR_ATB_BAR_MAX              = 0x9F22,   // [seat] the gauge's maximum (the timer's last load)
  BR_OAM_PALETTE_BITS         = 0x9F46,   // the palette field ORed into the shadows' (CF/EA8A) and OAM entries 0-3's (CF/E6AA) attributes; 02 at the boot (CC/E37D), op C9 flips bit 3 (CD/1B8B)
  BR_HIDDEN                   = 0x9FF7,   // [combatant] hidden: bit 7 no body / untargetable (op 5E), else no cells (op 29)
  BR_ACTION_ACTIVE            = 0xA013,   // an action's window is open: the tick holds (C1/40A6 INC, C1/41B4 STZ)
  BR_ACTION_ROLES             = 0xA014,   // [role 0..10] the action's roles as combatants: 0 the actor, 1-2 the co-actors, 3 the primary target, 4.. the other targets, FF-terminated (CC/F156-F1C9)
  BR_POS_MIRROR_X             = 0xA039,   // [combatant] the position machine's copy of a foot X ($1D0C), what its metric reads (C1/2986, C1/2B49); entry 0B a scratch point (C1/3B24)
  BR_POS_MIRROR_Y             = 0xA050,   // [combatant] the position machine's copy of a foot Y ($1D23) (C1/2986, C1/2B49); entry 0B a scratch point (C1/3B24)
  BR_EQUIP_STOLEN             = 0xA09B,   // [seat] the character's equipment is stolen: $7F00B4[character] when $7F00BA bit 0 (CF/FBB8); no weapon pose, not a target (C1/205F)
  BR_TARGET_DELISTED          = 0xA0A8,   // [combatant] out of the target lists: fallen or doomed (the status scan C1/2FC9), dying (CF/FE2D); cleared by C1/30A4
  BR_CMD_CURSOR_MEMORY        = 0xA0D4,   // $2991 & 40 (CC/E39C)
  BR_LIST_CURSOR_MEMORY       = 0xA0D5,   // $2991 & 80 (CC/E39C)
  BR_WALKERS_HELD             = 0xA0FD,   // raised at an action's open (C1/4058 INC), cleared by the main loop's head (C1/1073): the walkers' stepper CF/EFB4 holds while set
  BR_OUTCOME_STAGED           = 0xA0FE,   // the battle's end is staged (victory C1/3571, defeat C1/3551 INC): with ACTION_ACTIVE it gates the OAM pass CF/EDC5
  BR_PC_DOOMED                = 0xA119,   // [seat] the action's damage takes the seat's HP to 0 (C1/41BE, stores C1/4204); read by the status scan (C1/2FBF, C1/2FF1)
  BR_MOVER_DONE               = 0xA19D,   // [combatant] the combatant mover's finished flag (set by the service CF/F045.., cleared at the arm C1/6D92; the op's revisit reads it)
  BR_FX_OBJ_ANIM_MODE         = 0xA1A8,   // [object] an effect object's animation mode: 0 off, 1 once, 2 loop (C1/4E03; CC/F33E ends it)
  BR_FX_OBJ_DWELL             = 0xA1B0,   // [object] an effect object's frame dwell countdown (CC/F306 load, CC/F278 DEC; drawn while non-zero, CF/EF13)
  BR_FX_OBJ_SHOWN             = 0xA1D8,   // [object] an effect object is shown (ops 6E / 6F all, 70 / 71 the track's, C1/5FC3 INC; CF/EDDF)
  BR_FX_MOVER_DONE            = 0xA1E0,   // [object] an effect object's mover finished flag (CF/F68D, CF/F6D8; the op's revisit C1/6F1A)
  BR_FX_OBJ_FACING            = 0xA230,   // [object] an effect object's facing, C0:F700[heading] (op 72 C1/604B, C1/6AA7; the animation's group CC/F2AB)
  BR_FX_OBJ_X                 = 0xA240,   // [2 * slot] an effect object's screen X (word)
  BR_FX_OBJ_Y                 = 0xA250,   // [2 * slot] an effect object's screen Y (word)
  BR_RESOLVED_POINT_X         = 0xA2B0,   // the point resolver's X (C1/762E, JSR ($79D3 + 2 * mode)): a mover's goal (word, read 8-bit)
  BR_RESOLVED_POINT_Y         = 0xA2B2,   // the point resolver's Y (C1/762E)
  BR_MOVER_RATE_COUNT         = 0xA2EB,   // [combatant] the combatant mover's rate countdown (CF/EFC9 DEC, reload $A2FE)
  BR_FX_MOVER_RATE_COUNT      = 0xA2F6,   // [object] an effect object's mover rate countdown (CF/EFF9 DEC, reload $A309)
  BR_FX_MOVER_SPEED           = 0xA32F,   // [object] an effect object's mover speed (C1/4FAC by ops 08-0F; CF/F640 `$A31C += $A32F`)
  BR_MOVER_LIVE               = 0xA337,   // [combatant] the combatant's mover is running: the service CF/EFC4 steps it (C1/6DAD set, C1/7235 STZ)
  BR_FX_MOVER_LIVE            = 0xA342,   // [object] an effect object's mover is running (C1/6F13 set, C1/6F22 STZ; CF/EFED's gate)
  BR_FX_OBJ_HEADING           = 0xA355,   // [object] an effect object's heading, the bearing $DB (C1/6AA7 `$A355 = $A5B5`, C1/71AA)
  BR_FX_MOVER_GOAL_X          = 0xA38E,   // [object] an effect object's mover goal X (C1/71B7, C1/5386; the arrival test CF/F708)
  BR_FX_MOVER_GOAL_Y          = 0xA3A1,   // [object] an effect object's mover goal Y (C1/71B7, C1/5386)
  BR_SHOWDAMAGE_STATE         = 0xA3D1,   // op 50's state: 0 idle, 1 digits cleared (C1/5AE0), 2 popups up (C1/5B2D), back to 0 at C1/5CE9; EndAction waits for 0 (C1/4D00)
  BR_FX_OBJ_ORDER             = 0xA3DF,   // [11 * object + combatant] the effect objects' draw-order matrix: 80 before / 40 after the combatant (ops 73 / 74 C1/6059, CF/F7FC; wiped CC/F0C4)
  BR_CMD_HAND_REDRAW_REQ      = 0xA43F,   // the command hand's redraw request: counted by the keys (C1/125E, C1/1275, C1/12A2), drawn and cleared by the next head (C1/0872, STZ C1/08E4)
  BR_STATUS_ICON_STATE        = 0xA441,   // [combatant] the status icon state: FF none, 80 low HP, else the matched record's state (C1/2F97, C1/3017, C1/303C)
  BR_STATUS_ICON_LATCH        = 0xA44C,   // [combatant] the icon state the dispatch last acted on; != STATUS_ICON_STATE runs the handler (C1/3093-309B); CF/F102 fills 55 to force it
  BR_STATUS_ICON_ARMED        = 0xA48E,   // [combatant] the status-icon OBJ is armed / visible (C1/31B5 INC, C1/30B6 and C1/309E STZ; the builder CF/EE38 skips on 0)
  BR_STATUS_PALCYC_STEP       = 0xA499,   // [combatant] the MARK states' colour-cycle index: +2 a frame, wraps at 7C (CF/E7F1-E82E); cleared by the arm and the dispatch (C1/309E, C1/31B8)
  BR_DRAW_OFFSET_X            = 0xA4A4,   // [combatant] the script's signed X draw offset, added to $1D0C (CF/ED57); the orbit service's r*cos (CF/F21D), cleared C1/588D, CC/F091
  BR_DRAW_OFFSET_Y            = 0xA4AF,   // [combatant] the script's signed Y draw offset, added to $1D23 (CF/EAF8, CF/ED95): the slide's hop (CF/F158-F18B), ops C4/C5 (C1/6F9A), the orbit's r*sin (CF/F211)
  BR_STATUS_ICON_FRAME        = 0xA4DB,   // [combatant] the status icon's frame cursor: FF at the arm (C1/31BB), +1 per period and wraps at 4 (CF/EE52-EE5D); the record = ICON group + 4 * it (CF/EE60)
  BR_BOOT_POSE                = 0xA4DC,   // [combatant] the staging record's pose, published at the boot (C1/34A7)
  BR_TARGET_HAND_MOVED        = 0xA4EE,   // the target hand was placed or moved: counted at the opens and the navigation (C1/12B3, C1/1386, C1/14D2, C1/15FF, C1/160E), consumed by C1/1A53 (STZ C1/1A58)
  BR_HEADING                  = 0xA5AA,   // [combatant] a combatant's move heading (angle): op 76's bearing (C1/6144), op 85 (C1/6258); ops A8/A9 read it (C1/69F1, C1/6B1E)
  BR_FX_OBJ_MOVE_HEADING      = 0xA5B5,   // [slot] an effect object's move heading (angle): op 76 (C1/6144 role >= 8), op 85 (C1/628C); op A8 copies it to $A355 (C1/6A99)
  BR_OBJ_PRIORITY_BASE        = 0xA5E3,   // the fight's OBJ attribute base: (BATTLE_FLAGS & 10) | 20, the OAM priority bits (CF/FBAE-FBB5); ORed into the shadow (CF/EA8A), icon (CF/EE88) and effect cells
  BR_MOVE_ORBIT_CAPTURED      = 0xA5FD,   // [slot] move class 6's init-once latch: 0 -> the orbit's centre/angle are captured and it is INCed (C1/3E41-3E46); the other classes clear it (C1/3779, C1/379C, C1/38C1, C1/395B, C1/3A3F, C1/3BC4)
  BR_MOVE_ORBIT_ANGLE         = 0xA615,   // [slot] move class 6's orbit angle: C0 at the capture (C1/3E58), +-10 a pass (C1/3E6B), +-the kick at a reversal (C1/3F30, C1/3F38)
  BR_TARGET_HIGHLIGHT         = 0xA62D,   // [0..10] the highlighted / chosen targets (C1/2085)
  BR_READY_QUEUE              = 0xA6D9,   // [0..2] the PCs' ready queue: a seat or FF
  BR_READY_QUEUE_HEAD         = 0xA6DD,   // the ready queue's head cursor
  BR_READY_QUEUE_COUNT        = 0xA6DE,   // the PCs in the ready queue: INC at the enqueue (C1/1BA0), DEC at the confirm / dequeue (C1/1721, C1/1BD6); C1/056A's $95F1 = it - 1
  BR_READY_HEAD_DRAWN         = 0xA6DF,   // the head cursor the command strip was last rebuilt for: != READY_QUEUE_HEAD rebuilds and copies it (C1/0C4E-0C56); FE / FF are the forced-rebuild marks (C1/1C0B, C1/1719, C1/1397)
  BR_TECH_CURSOR_MEMORY       = 0xA863,   // [seat] the tech list's remembered cursor row ($95DF,X): saved at the confirm (C1/164A, gated LIST_CURSOR_MEMORY), restored at the enqueue (C1/1B70) and the cancel (C1/138F)
  BR_TECH_SCROLL_MEMORY       = 0xA866,   // [seat] the tech list's remembered scroll base ($95EB,X): saved at the confirm (C1/1644), restored at the enqueue (C1/1B76) and the cancel (C1/138F)
  BR_MENU_SUBMODE_STASH       = 0xA86B,   // MENU_SUBMODE + 1 stashed while a PC-side target select covers the submenu, 0 none: the cancel / confirm give it back (C1/1580-158C, C1/161A-1623), STZ C1/1BF6
  BR_MOVER_MODE               = 0xA86D,   // [combatant] a combatant's script mover mode, the index of CF/F01E's dispatch: 0 ops 11/12 (C1/51C7), 2 the walk, 3/5 the orbit (C1/6D8x, $8F), 4 (C1/70EC), 7 (C1/5271)
  BR_FX_OBJ_MOVER_MODE        = 0xA878,   // [slot] an effect object's mover mode, the index of CF/F02E's dispatch (CF/EFF2): 3/5 the orbit (C1/6EE4, $8F), 4 (C1/71C3), 0 (C1/72D3), 7 (C1/5372), 2 (C1/6AB5)
  BR_ORBIT_ANGLE              = 0xAA9A,   // [combatant] a combatant's orbit angle (ops C1/C2): armed one step before the start (C1/6D5C-6D7F), += $AAD3 a visit; DRAW_OFFSET_Y/X = r*sin / r*cos of it (CF/F211, CF/F21D)
  BR_FX_OBJ_ORBIT_ANGLE       = 0xAAA5,   // [slot] an effect object's orbit angle (ops C0/C2): armed one step before the start (C1/6EB5-6ED5), += $AADE a visit (CF/F699); < 80 picks the depth in mode 5 (CF/F7FC)
  BR_POPUP_ANIM_RUNNING       = 0xAC5A,   // the popup animator is running: set by ShowDamage's second visit (C1/5CD7), cleared at D1/5E10's terminator (CF/E7D3); CF/E781 walks while set, ShowDamage waits on it (C1/5CE0)
  BR_STAGE_AMOUNT             = 0xAD89,   // the amount (word) the formulas hand to the stager C1/EBF8: damage / heal / MP (C1/DCB1, C1/DAAC, C1/D478; negated for a heal with $B202 = 80)
  BR_RESOLVED_TARGET_COUNT    = 0xAD8D,   // the entries in RESOLVED_TARGETS
  BR_RESOLVED_TARGETS         = 0xAD8E,   // [0..10] the target resolver's list (C1/C1DD)
  BR_POPUP_SET                = 0xAD9B,   // the ShowDamage record set being written (0..3, 0x2C bytes each): C1/E89F's index = combatant * 4 + it * 2C; INC per effect (C1/D707, C1/D46B), 0 at FD/ACEE and the formula heads
  BR_POPUP_REC_KIND           = 0xAD9E,   // [4 * combatant + 0x2C * set] a ShowDamage record's kind byte (the record's value word is at -2, $AD9C): 1 HP restore (C1/DAC9), 2 MP restore (C1/DB54), 3 damage (C1/DE6A), 5 miss (C1/E904); read by C1/5B70
  BR_ATTACKER_HDR_FLAGS       = 0xAE4D,   // the attacker's staged header byte +7
  BR_ATTACKER_HDR_BYTE8       = 0xAE4E,   // the attacker's staged header byte +8: bit 7 the weapon's extra effect (C1/EA7D), bits 0-1 defence x n/4 (C1/E741); mirrored with ATTACKER_HDR_FLAGS by C1/EB0E
  BR_SEAT_FORWARD             = 0xAE6D,   // [combatant] the forwarding table: who took this combatant's place; the identity at the boot (FD/B223), swapped by the enemy swap (C1/9C06-9C17), read by the target redirect C1/C8F7 (C1/C903)
  BR_MULTI_HIT_SUM            = 0xAE7B,   // the action's running damage sum (word): += each hit's damage (C1/DE79-DE7D), 0 at the formula's prelude (C1/D527, C1/D7C8); kind 8 stages it (C1/D478)
  BR_ACTION_ACTOR             = 0xAE91,   // the action header's actor, a combatant (C1/ACF2 from CURRENT_ACTOR; C1/BBA1, C1/C671; 0 on the status actions C1/895B); CC/F156 makes it role 0 ($A014)
  BR_ACTION_KIND              = 0xAE92,   // the action's kind: 1 physical, 2 tech, 3 item
  BR_ACTION_ID                = 0xAE93,   // the action's tech / item id
  BR_ACTION_HDR_FLAGS         = 0xAE94,   // the action header's flag byte: bit 6 makes the script loader take the header's word 2 ($A0B3 = it & 40, C1/4093) -- set by a miss (C1/E91D) and an emptied mask (C1/F1B8); nonzero skips the third staging upload (C1/4844)
  BR_PRIMARY_TARGET_MASK      = 0xAE95,   // the first victim's bit (word, bit 15 = combatant 0): 0x8000 >> TARGET_LIST[0] (C1/AD09); the animation's role 3 $A017 is its first set bit (CC/F186)
  BR_COACTOR_SEAT             = 0xAE97,   // [0..1] the action's co-actors (a double / triple tech's participants 1 and 2), FF none: C1/8D1F, C1/BFC8 FF, C1/C762-C77F from $B1BE; CC/F156 makes them roles 1/2 ($A015/$A016)
  BR_OTHER_TARGETS_MASK       = 0xAE99,   // the other victims' bits (word, bit 15 = combatant 0): OR of 0x8000 >> TARGET_LIST[k], k >= 1 (C1/AD35); the animation's list $A018.. is its set bits (CC/F1AD); track 4 runs only with it (C1/4BBE)
  BR_DYING_MARK               = 0xAEB0,   // [combatant] the death byte ($AEB3 + slot for an enemy): 1 = marked dying, the post-action scan takes it (C1/DDF7, C1/B3AF, C1/B7AF; CF/FE20 STZ CF/FE30)
  BR_DEATH_SCAN_REQ           = 0xAEB2,   // a death is marked: the post-action death scan C1/AC5E runs only while set (LDA $AEB2 / BEQ); set with DYING_MARK (C1/DDF7, C1/B3B4), STZ C1/B7DC; C1/D6F0 clears it and the 8 slots' bytes after it
  BR_ENEMY_SLOT_COUNT         = 0xAEC6,   // the enemy slots staged (FD/B2C9)
  BR_ENEMY_TURN_SLOT          = 0xAEC8,   // the enemy slot whose turn / reaction the executor runs (C1/84CE-84D3, C1/86CB-86D2); C1/9A02 takes the attacker's block from it + 3
  BR_TARGET_COUNT             = 0xAECB,   // the entries in TARGET_LIST
  BR_TARGET_LIST              = 0xAECC,   // [0..10] the action's victims, FF-terminated
  BR_ENEMY_TURN_OP            = 0xAEE3,   // the enemy turn's decoded op (C1/8D7E)
  BR_ENEMY_TURN_P1            = 0xAEE4,   // the enemy turn's decoded operand 1 (op 01: the attack selector, op 02: the tech; C1/99EE, C1/9A4C); C1/ACF2-AD05 copies it into ACTION_ID
  BR_ATTACK_HEADER            = 0xAEE6,   // [0..11] the action's staged 12-byte attack / effect header (CC/213F[id * 12] by C1/D5EF, the enemy's by C1/D945); +0 the effect kind (C1/D6FA), +1/+2 by kind (power, accuracy / mask, C1/D14F), +11 the miss byte (C1/D1B5)
  BR_ROSTER_ID                = 0xAEFF,   // [combatant] the roster: a seat's character id or FF; the enemies from +3
  BR_ENEMY_ALIVE_ID           = 0xAF02,   // [slot] the enemy's id while alive, FF gone (= ROSTER_ID + 3)
  BR_STAGED_ID                = 0xAF0A,   // [combatant] the staged id, kept when ROSTER_ID goes FF: a seat's character id or FF; the enemies from +3 (= ENEMY_ID) (FD/B251, C1/86A5, C1/EA02)
  BR_ENEMY_ID                 = 0xAF0D,   // [slot] the staged enemy id
  BR_ENEMY_HIDDEN_FLAGS       = 0xAF15,   // [slot] bit 7 hidden at staging (FD/B2B1), bit 6 not offered as a target (FD/B8AF)
  BR_AI_CANDIDATE             = 0xAF1E,   // the combatant the AI's candidate filter is testing; appended to TARGET_LIST when it passes (C1/AE70-AEA4; the callers' loops C1/AD7D, INC to 0B)
  BR_ACTION_NO_TARGET         = 0xAF23,   // the action was dropped for lack of a valid target (C1/AB72)
  BR_AI_COMMIT_STATE          = 0xAF24,   // the AI walk's state: 0 ends it, 1 after a commit (C1/975C)
  BR_COUNTDOWN_TIMER          = 0xAF27,   // [11 * array + combatant] the thirteen countdown arrays (C1/8231-828E); array 0 the stop-class status timer (C1/E006 from $B0D4), array 12 = ATB_TIMER
  BR_ATB_TIMER                = 0xAFAB,   // [combatant] the ATB timer
  BR_COUNTDOWN_FLAG           = 0xAFB6,   // [11 * array + combatant] the countdowns' flags: 0 off, 1 running, bit 7 ran out (C1/823C-8274; FD/B0D5 clears all 0x8F); array 12 = ATB_FLAG
  BR_ATB_FLAG                 = 0xB03A,   // [combatant] 0 stopped, 1 running, bit 7 ran out (C1/B947)
  BR_ATB_RELOAD               = 0xB158,   // [combatant] the ATB reload (FD/B807)
  BR_TURN_ORDER               = 0xB163,   // [0..10] the boot's combatant order (C1/808B)
  BR_COUNTDOWN_CURSOR         = 0xB179,   // [array] each countdown array's cursor into TURN_ORDER (C1/82A2-8311); [12] = $B185, the ready scanner's (C1/847E)
  BR_CMD_PENDING              = 0xB188,   // [seat] the pending latch: CMD_RECORD's byte 0 while bit 7 (C1/8570-8585)
  BR_CURRENT_ACTOR            = 0xB18B,   // the acting combatant (C1/8597, C1/8D07)
  BR_ACTION_REC_INDEX         = 0xB18C,   // the action's record index: the tech id (command record +6, C1/BB82) or the enemy's action; x 11 -> ACTION_REC_OFS (C1/D52F, C1/D7CD)
  BR_HIT_BY_STAGE             = 0xB18E,   // [0..3] the 'last hit by' record being staged: +0 the action record's byte | the actor, +1 the action, +2 its element (C1/EF39 reads), +3 0 (C1/D691-D6AB); C1/D508 copies it to $B192 + 4 * target
  BR_ENEMY_HIT_BY             = 0xB19E,   // [4 * slot] the enemy's 'last hit by' record (= $B192 + 4 * (slot + 3), C1/D508): +0 high nibble flags / low nibble the attacker, +1 the action; AI conditions 11-14 (C1/942A-9514) and target op 04 (C1/A43D) read it
  BR_CHAR_SEAT                = 0xB1BE,   // [character id] the character's seat, FF not in the party (FD/B29A; C1/D601, C1/C762)
  BR_AI_COND_PAIR             = 0xB1CF,   // the AI section's two-condition state: 1 a second condition follows (C1/AFE9), 80 after the first's target handshake (C1/AF0D-AF18), 0 otherwise (C1/8C0C)
  BR_TARGET_BLOCK_OFS         = 0xB1F6,   // the target's staged block offset, index * $80 (word; C1/E9C5-E9D1): `$5E2D + it` is the target's block (C1/E63B, C1/E77B, C1/DBAA)
  BR_FORMULA_FLAGS            = 0xB1FC,   // the formula pass's flags: bit 0 no defence scaling in the tail (C1/EF30, DD0E), bit 1 the victim loop stops after one (C1/D357), bit 6 absorbed: staged as a heal (C1/EF77, DD83)
  BR_FORMULA_TARGET           = 0xB1FD,   // the victim the formula is on (C1/E9C1; C1/E006, C1/EA02, C1/E822 read it)
  BR_HIT_RESULT               = 0xB200,   // 0 hit, 80 miss
  BR_DELTA_STAGE_FLAGS        = 0xB202,   // the flags of the delta C1/EBF8 stages: bit 7 a restore ($AD89 negated), bit 6 MP instead of HP; copied to $B203 and the slot's DELTA_SLOT_FLAGS
  BR_AI_COND_OP               = 0xB239,   // the condition op the AI walk dispatches (C1/AFFD, C1/871E: JSR ($B80D,X)); C1/8C43 copies it to AI_REEVAL_MARK
  BR_AI_REEVAL_MARK           = 0xB242,   // [slot] FF: the slot's AI is evaluated again (C1/80D8)
  BR_AI_EVAL_SLOT             = 0xB252,   // the enemy slot the AI walk is on (C1/8C09)
  BR_AI_SECTION_WALK          = 0xB263,   // [slot] the section the AI walk is on: INC per section (C1/B082, C1/87E7), 0 at the block's end (C1/B08B); AI_SECTION takes it when it differs (C1/8C6D-8CBB)
  BR_AI_SECTION               = 0xB26B,   // [slot] the section the last evaluation chose, FF none (FD/B7DB)
  BR_ACTION_TARGET            = 0xB2AE,   // the action's chosen target, before the resolver C1/C1DD (C1/BB85 from the command record +3, C1/AC3F from TARGET_LIST; C1/C78D stages it as $9606)
  BR_AI_EVALUATED             = 0xB2B6,   // [slot] 1: the slot's AI has been evaluated and waits for its turn (C1/8CEA); 0 lets the walk evaluate it again (C1/8C17 loop): cleared by the turn (C1/8E7D) and by a walk that ended with AI_COMMIT_STATE 2 (C1/B02F)
  BR_COUNTER_ARMED            = 0xB2C0,   // the reactive walk (the counter) is armed after an action (C1/8EA3; C1/8640 tests it, C1/8C64 / C1/8D28 take the reactive entry, C1/881F STZ)
  BR_ACTION_REC_OFS           = 0xB2C3,   // ACTION_REC_INDEX * 11 (word): the offset of the action's 11-byte record (C1/D52F, C1/D7CD, C1/AAD6)
  BR_EFFECT_INDEX             = 0xB2C7,   // the action's effect being run, k = 0..2 (C1/D5B9 loop; C1/D71E INC); its deltas go to the plane $B328 + $2C * k (C1/EBF8)
  BR_EFFECT_REC_ID            = 0xB2C8,   // effect k's record id = the action record +5+k (C1/D5CD): the CC/213F header's index; bit 7 skips the effect, FF none (C1/D81D)
  BR_ACTION_HDR_OR            = 0xB2CA,   // bits the action record ORs into ATTACKER_HDR_FLAGS for every effect (C1/D629): 20 no hit roll (record +1 bit 6), 10 no C1/DE87 gate (bit 5) (C1/D593-D5B0; the enemies' C1/D85D-D871)
  BR_EXTRA_EFFECT_SEL         = 0xB2CC,   // effect k's extra-effect selector = the action record +8+k (C1/D61F): CC/2A05[3 * it] (C1/EA6F); the weapon's own, attacker +$46, replaces it for its pass (C1/EA75-EA98)
  BR_TECH_PARTICIPANTS        = 0xB2EA,   // [0..2] the tech's participants: character ids from CC/249F[3 * group], FF none (C1/D55B; C1/D5FD maps each through CHAR_SEAT); an enemy tech's co-targets' ids at +1 / +2 (C1/9A3D..)
  BR_DELTA_SLOT_FLAGS         = 0xB32B,   // [0x2C * effect + 4 * target] the staged delta slot's flag byte (the slot's word is at -3, $B328): bit 6 MP not HP (C1/EC85), bit 5 the slot is dropped by the pre-pass (C1/EC39); written from $B203 (C1/EC32)
  BR_ENEMY_TURN_VERDICT       = 0xB3B8,   // the enemy turn handler's verdict (JSR ($B88D,X), C1/8D88): 0 the action (C1/8DA4), 1 straight to the play C1/AC57 (C1/8E47), 2 no action (C1/8E4A)
  BR_STEAL_MARKER             = 0xB3BF,   // the Charm roll's marker: 0 at the start (C1/E9D5, C1/D52C), +1 an item taken (C1/EA35 / EA4B), FE the roll missed (C1/E9F9), FF nothing to take (C1/EA67)
  BR_ENEMY_TURN_MSG           = 0xB3C7,   // the enemy turn op's message operand (ops 0A C1/9CB3, 0B C1/9D1B, ...), posted with the action (C1/9D07, C1/A136)
  BR_CRIT_RNG_INDEX           = 0xB3E6,   // the critical hits' RNG stream index (C1/800F)
  BR_CMD_PARTICIPANT_MARK     = 0xB3E7,   // [seat] 1: the seat takes part in the command being checked: its owner and each nibble != F of the record's byte 5 (C1/B9B8-B9F7; FD's B58E-B594 pass the same way)
  BR_PPU_STAGE_TM             = 0xBE89,   // the staged TM (main screen), then +1 TS, +2 TMW, +3 TSW; D1/E7AF commits the four to the HDMA table $BE8D (CD/0CFC from $2C66; ops 9D CD/3032, A0 CD/3017)
  BR_MOSAIC                   = 0xBE9A,   // the MOSAIC value, fed to $2106 by HDMA (CD/0A91-0A9B); program op 90 steps its nibbles (CD/2EF7); the boot copies $2C6F (CD/0D02)
  BR_FX_BLOCK_UPLOAD_REQ      = 0xCA17,   // an effect program's BG3 tile-block request is pending: the NMI uploads the block at $CA18 (CD/0607) and clears it (CD/060C); INC by ops 00-7E (CD/168C)
  BR_HUD_BAND_MODE            = 0xCA1E,   // the HUD band animator's mode: 0 still (CD/05B5)
  BR_HUD_BAND_STEPS           = 0xCA1F,   // the HUD band animator's steps left: seeded 17 (CD/0507, CD/0529), DEC a step (CD/05BE open, CD/05E5 close)
  BR_HUD_SIDE_WANTED          = 0xCA21,   // the band layout's side wanted, 0 / 1: the boot's $EC & 1 (D1/F1DF), toggled with $EC by the Y press (CD/093A-0967); D1/FE4C installs it
  BR_HUD_SIDE_INSTALLED       = 0xCA22,   // the band layout's side the HDMA preset was installed for (D1/FE4C-FE54 from HUD_SIDE_WANTED); an addend of the preset index (D1/FE5E, CD/05D7)
  BR_TILEMAP_UPLOAD_REQ       = 0xCA24,   // the V-IRQ service's tilemap upload request (D1/FE5E)
  BR_HDMA_PRESET_BASE         = 0xCA25,   // the HDMA band preset's base: D1/FE5E installs CE/EE6E[$CA25 + HUD_SIDE_INSTALLED + MSG_WINDOW_PRESET] on a TILEMAP_UPLOAD_REQ (08 at rest, 0C / 0E the close CD/051E, CD/03E3)
  BR_FX_PROG_ACTIVE           = 0xCA32,   // [16 * slot] the effect program slot runs (INC at the arm CD/15D5-1603; STZ by op FF, CD/1691); the runner CD/1609 skips an idle slot (CD/1620)
  BR_FX_PROG_ANCHOR_X         = 0xCA5A,   // [16 * slot] the program slot's anchor X (word): its point is anchor + offset (CD/2C16); set by ops AA (CD/1C32), C4 / C5 (CD/1D26); slot 0's feeds BG3's scroll
  BR_FX_PROG_ANCHOR_Y         = 0xCA5C,   // [16 * slot] the program slot's anchor Y (word) (CD/1C32, CD/1D44)
  BR_FX_PROG_OFFSET_X         = 0xCA5E,   // [16 * slot] the program slot's offset X (word), added to its anchor; op 82 steps it (CD/2DD6)
  BR_FX_PROG_OFFSET_Y         = 0xCA60,   // [16 * slot] the program slot's offset Y (word), added to its anchor (ops 82 CD/2DD6, CD CD/1AEB)
  BR_FX_PROG_LOOP_COUNT       = 0xCA74,   // [16 * slot] the program slot's loop counter: op 83 / 85 load operand + 1 (CD/2EA2, CD/2EC8), op 84 / 86 DEC and go back to $CA72 while not 0 (CD/2EB5, CD/2EDE)
  BR_SCROLL_REFILL_MODE       = 0xCA92,   // which routine refills the per-line scroll records each frame, 0-3 (CD/06B4 `JMP ($06BC,X)`): the runner's 0 / 1 (CD/161A from FX_PROGRAM_ID) or a program op's 2 / 3 (CD/1880, CD/25BA, CD/262B)
  BR_FX_LINE_SEGMENT          = 0xCA9B,   // [0..3] the half-plane op's segment x0 y0 x1 y1: CE:F28E[angle] and the screen centre (80, 70), the top point first (CD/30EB-3105); CD/3134 keeps its signs and deltas at +4..+7
  BR_FX_SHAPE_RADIUS          = 0xCAA4,   // [shape] the window shape's radius (ops 8A set CD/2FED, 89 step CD/2FBC, 8B draw CD/2FB7 / CD/31AA; D3-D5 and F0 grow, shrink and test it)
  BR_FX_SHEET_CURSOR          = 0xCACE,   // the sheet the effect loader is on: CD/1323 / CD/1314 start it at $987A / $987B and INC per sheet until $CACF = $CAD0 (CD/1359); CD/0F9F's loop counts with it too
  BR_FX3D_X                   = 0xCAD4,   // [object] the 3-D object's centre X; the block $CAD4..$CAFD holds two objects interleaved, object 1 at the odd address (ops A2 CD/278E, A3 CD/2717)
  BR_FX3D_Y                   = 0xCAD6,   // [object] the 3-D object's centre Y (ops A2 CD/278E, A3 CD/2717)
  BR_FX3D_Z                   = 0xCAD8,   // [object] the 3-D object's depth term: STZ by op A7 (CD/2677), += dz by ops A8 / BC (CD/27D1, CD/1E45), `$CB0A := it` in the projection (CD/28B3)
  BR_FX3D_RADIUS              = 0xCADA,   // [2 * vertex + object] the 3-D object's three vertex radii (ops A2 CD/27A0, A4 CD/26E0, C2 CD/1D56; CD/2843 projects radius and angle per vertex)
  BR_FX3D_VERTEX_ANGLE        = 0xCAE4,   // [2 * vertex + object] the 3-D object's three vertex angles, C0 / 15 / 6A at the init (CD/27AB; ops A3, A4, C6 step or set them)
  BR_FX3D_TRI_X               = 0xCAEA,   // [4 * vertex + object] the object's projected triangle, X of vertex i (CD/284E; op AF takes the PCs' positions CD/20F6; ops A1 / AE fill a window from it CD/2952, CD/2173)
  BR_FX3D_TRI_Y               = 0xCAEC,   // [4 * vertex + object] the object's projected triangle, Y of vertex i (CD/2858, CD/2108)
  BR_FX3D_ROTATION            = 0xCAF6,   // [2 * axis + object] the 3-D object's three rotation angles a / b / c (ops A7 CD/2660 set, BC CD/1E45 and A8 CD/280B step, BA CD/1E9E spins; CD/28B9 hands them to the rotation CD/3C8F)
  BR_FX3D_ROTATED_X           = 0xCAFE,   // the rotation CD/3C8F's result X for the vertex in hand (CD/3CA2-3D8C); the projection adds FX3D_X (CD/284E)
  BR_FX3D_ROTATED_Y           = 0xCB00,   // the rotation CD/3C8F's result Y for the vertex in hand (CD/3CB9-3D65); the projection adds FX3D_Y (CD/2858)
  BR_FX_WINDOW_PAIR           = 0xCC64,   // the window pair (& 1) the triangle / quad fill draws into (CD/2173, CD/3925, D1/F9B0 set it; CD/3685, CD/38BD read it); CD/19A2 clears
  BR_FX_PROGRAM_ID            = 0xCCA2,   // the loaded effect program's id, 0 none (CD/0EDE, CD/0F43; CD/0E9D tests 86 / 7B..7F; the teardown's 16-bit STX clears it with +1, CD/0497)
  BR_SHAKE_X_ON               = 0xCCB0,   // the shake's X axis is on (& 3), byte 0 of its record $CCB0..$CCB7 (D1/F73E, op C0 CD/1D98; CD/0B64 runs it; D1/F692 STZ)
  BR_SHAKE_Y_ON               = 0xCCB8,   // the shake's Y axis is on (& 3), byte 0 of its record $CCB8..$CCBF (D1/F749; CD/0BC7 runs it; D1/F692 STZ)
  BR_SHAKE_LAYER_MASK         = 0xCCC0,   // which layers take the shake's offsets: bits 7..2 = BG1 X, BG1 Y, BG2 X, BG2 Y, BG3 X, BG3 Y (D1:F6AC[x] | D1:F6B0[y], D1/F725; CD/0C19 applies)
  BR_PAL_RECORD_COMMIT        = 0xCCE5,   // the staged palette-effect records the NMI commits (CD/0C48): bit 0 $CCC1 x18 -> $0580 (records 8 / 9; INC D1/F839), bit 7 $CCD9 x12 -> $0598 (records 10 / 11; CD/00B7, CD/0E94)
  BR_FX_PROGRAM_ENDED         = 0xCCEA,   // the effect program ran out: the runner's `STZ $5D9B / INC $CCEA` (CD/1650); CD/04B5 then takes it down (CD/0453, STZ CD/0497) and CD/0046 waits on it
  BR_MSG_WINDOW_PRESET        = 0xCCEC,   // 10 while the message window is up, else 0: an addend of the HDMA preset index (CD/028C, D0332 set + INC TILEMAP_UPLOAD_REQ; CD/01FD, D1/E7EC STZ; D1/FE5E, CD/064B read)
  BR_MSG_DWELL_ON             = 0xCCED,   // the message window's dwell runs: the NMI counts $CCEB down and closes the window (D1/E7EC); INC once the box is drawn (CD/04FC), STZ at a post (CD/025E) and at the close (CD/0200)
  BR_MSG_DRAW_STATE           = 0xCD05,   // the message window's draw runs while != 0: 01 at the post (D033A), then C2/0009's answer $0215 each frame, 10 drawing and 0 done (CD/04DF-04FC)
  BR_MSG_LAST_ID              = 0xCD06,   // the description box's dedup latch: the id last posted, FF none (D0316 `CMP $CD06 / BEQ`, D031B; D02E4)
  BR_NAME_BOX_UP              = 0xCD1D,   // an action-name box is up (INC CD/0295; 16-bit with +1): its close forgets $CE17 (D1/E7F6) and a description post is refused meanwhile (D0310)
  BR_SFX_STAGED               = 0xCD23,   // a staged sound waits ($CD24 the id, $CD25 the pan word): ops DC / E7 INC it (CD/1923, CD/18CF) and CD/3B5F posts it, cmd 18 (CD/04AF)
  BR_FX_PPU_MASK              = 0xCD46,   // the AND mask program ops 93 / 9B / 9D / A0 apply to their CGADSUB / TM / TSW operand: FF (D1/F2A9), FD with $2A21 bit 0; op F5 sets it (CD/17FF)
  BR_LASTFORM_STAGE_TARGET    = 0xCE0B,   // the last form's palette stage being faded to: 1-8 from its HP ($5FB0 against $5FB2 / 8) or STAGE_FORCE & 7F (D1/EB4C); D0:FBE2[D1:E9EF[2 * it]] (D1/EA65)
  BR_LASTFORM_STAGE           = 0xCE0C,   // the last form's palette stage on show, 08 at the boot (D1/F27A): steps one toward the HP's stage per fade, or jumps when forced (D1/EB4C)
  BR_LASTFORM_STAGE_FORCE     = 0xCE0E,   // bit 7 forces the last form's palette stage to & 7F (D1/EB4C); 80 at the exit (CD/0DC4), program op F7 (CD/17DF)
  BR_SHEET_UPLOAD_BUSY        = 0xCE11,   // 1 inside the chunked upload CD/3ED2 (a packet a frame; STZ CD/3F9A): CD/04B5 holds the program's teardown and the background swap while it is set
  BR_EFFECT_LOCK_LATCH        = 0xCE12,   // the effect lock has saved the eight modes (D1/F431 once, INC D1/F436); D1/F457 puts them back and clears it when EFFECT_LOCK drops; program ops 80 17 / 18 INC it too
  BR_EFFECT_LOCK              = 0xCFFF,   // the effect lock D1/F426 reads: set / cleared by script ops 2D / 2E (C1/58DE, C1/58E4) and program op E6 (CD/18C2); STZ at the boot (D1/F295)
};

#endif
