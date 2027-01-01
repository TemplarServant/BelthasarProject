// rom_tables.h -- where the ROM keeps its tables: the offset in the file, by name. The offset is (bank - C0) << 16 | address,
// and the comment gives the cartridge's address. A table only a fight reads may be in battle_rom.h or battle_internal.h instead.
#ifndef CT_ROM_TABLES_H
#define CT_ROM_TABLES_H

// ---- bank C0: the rooms ----
#define ROM_ANGLE_TBL               0x00F300   // C0:F300[dy row * 32 + dx]: octant angle table, 1 KB
#define ROM_SINE_256                0x00F800u  // C0:F800[angle]: sine byte, 256 steps a turn
#define ROM_SINE_1024               0x00F900   // C0:F900[angle & 3FF]: the size of the sine without its sign, 1024 steps a turn
#define ROM_BIT_REVERSE             0x00FD00   // C0:FD00[byte]: the byte with its bits reversed, for horizontal tile flips
#define ROM_FIELD_RNG_TBL           0x00FE00   // C0:FE00[cursor]: the 256 random bytes of the rooms, the world map and the effects; a fight has its own, ROM_RNG_TBL

// ---- bank C1: the fight ----
#define ROM_BANK_C1                 0x010000L  // bank C1 base: battle code, added to a handler's 16-bit address

// ---- bank C2: the menus and the world map ----
#define ROM_BANK_C2                 0x020000u  // bank C2 base: menu and world code and data, added to a 16-bit address
#define ROM_ROW_FADE_STEPS          0x022062   // C2:2062[d & 3F]: world palette-row fade step table, 64 bytes
#define ROM_LEAD_WALK_POSES         0x02397F   // C2:397F[facing*2 + step]: world-map leader walk animation ids
#define ROM_LEAD_STAND_POSES        0x0239AA   // C2:39AA[facing]: world-map leader standing animation ids
#define ROM_BANNER_ANIM_SCRIPT      0x0257C2   // C2:57C2: place-name banner animation script, 4 bytes
#define ROM_BANNER_FRAME_PIECES     0x0257C6   // C2:57C6: place-name banner frame record, 0x19 bytes
#define ROM_VWF_ADVANCES            0x0260E6L  // C2:60E6[code - A0]: pixel advance of each dialogue font glyph
#define ROM_OMEN_LIGHT_TILES        0x027C28   // C2:7C28: the Black Omen's light tiles, 32 bytes
#define ROM_ITEM_CLASS_STARTS       0x0288A7   // C2:88A7[class]: first item id of a class 00 5A 7B 94 BC; +1 (88A8) is the class's upper limit
#define ROM_EMPTY_GEAR_IDS          0x028DDF   // C2:8DDF[slot]: the item an empty gear slot holds
#define ROM_POPUP_DIGIT_COLUMNS     0x0290F8   // C2:90F8[position]: signed x offset of each menu pop-up digit
#define ROM_EQUIP_PLAQUE_INDEX      0x02A2C6   // C2:A2C6[character]: offset into the plaque word and palette tables of the equip screen
#define ROM_EQUIP_SLOT_LABELS       0x02A3BA   // C2:A3BA[slot*10]: gear slot label records, 4 x 10 bytes
#define ROM_GEAR_COMPARE_ORDER      0x02A644L  // C2:A644[i]: sheet bytes compared by the shop's gear preview, 7 entries
#define ROM_ITEM_PARTY_POS          0x02B045   // C2:B045[seat*2]: item screen party sprite positions, 3 words
#define ROM_TAB_BATTLE_STAT_OFS     0x02B315L  // C2:B315[tab]: battle-stat byte a Tab item raises, offset from sheet + 2F
#define ROM_TECH_PARTNER_Y          0x02BB1A   // C2:BB1A[i]: Tech screen participant sprite y, 38 68 98
#define ROM_TECH_RANGE_TBL          0x02BD40u  // C2/BD40[charId] = cumulative tech-id boundary; char X = ids [tbl[X],tbl[X+1]) = 01 09 11 19 21 29 31 39 3C (sec. 1)
#define ROM_TECH_TARGET_POS         0x02BF2F   // C2:BF2F[k*2]: party sprite positions of the tech target picker, 3 words
#define ROM_CFG_CHECKBOX_CELLS      0x02C41Bu  // C2:C41B[i*2]: tilemap addresses of the ten Config checkboxes
#define ROM_CFG_CHECKBOX_POLARITY   0x02C42Fu  // C2:C42F[i]: value XORed into each Config checkbox (Stereo inverted)
#define ROM_CFG_BUTTON_ROW_CELLS    0x02C5A7u  // C2:C5A7[row*2]: tilemap offsets of the six button-map rows
#define ROM_SAVE_HEADER_SHIFTS      0x02D329L  // C2:D329[slot]: one-pixel shift count of a save slot's header text
#define ROM_WINDOW_CELL_PATTERN     0x02EEF5L  // C2:EEF5: 4 x 4 tile pattern that fills a menu window
#define ROM_CFG_DEFAULT             0x02FCA6u  // C2:FCA6: 12 new-game config bytes; +3 (FCA9) the 9 default buttons

// ---- bank C6: the worlds' data ----
#define ROM_BANK_C6                 0x060000L  // bank C6 base: world map data
#define ROM_MAP_TILT_STEPS          0x06EB23   // C6:EB23[B+1A]: turning world map's line-pair tilt steps, 0x18 bytes
#define ROM_MAP_MARKER_TILES        0x06F500   // C6:F500: world map marker tiles, two 0x20-byte rows (second at +0x20)
#define ROM_MAP_MARKER_COLOURS      0x06F540   // C6:F540: world map marker palette, 0x21 bytes copied
#define ROM_WORLD_LAUNCH_VELOCITIES 0x06F640   // C6:F640[i*8]: 16.16 x and y launch velocities of world objects
#define ROM_TIME_GAUGE_NYBBLES      0x06F700   // C6:F700: time gauge picture, 0x400 bytes of nybbles
#define ROM_WORLD_HEADER_PTRS       0x06FD00   // C6:FD00[world*2]: bank-C6 pointer to a world's data header
#define ROM_WORLD_TRIGGER_PTRS      0x06FFC0   // C6:FFC0[header+15 * 3]: world trigger table packets
#define ROM_WORLD_SCRIPT_PTRS       0x06FFE0   // C6:FFE0[header+16 * 3]: world event script packets

// ---- bank C7 ----
#define ROM_SND_COMMAND_MACROS      0x070A98L  // C7:0A98[(cmd & 0F)*4]: mailbox bytes sound commands 30-3F expand to
#define ROM_SND_SONG_EXCEPTIONS     0x070AD8   // C7:0AD8: song ids on the exception list, ended by bit 7
#define ROM_SND_INSTR_SETS_M2       0x070E0F   // C7:0E0F: C7_INSTSET (70E11) minus 2; word read downward from ((song+1)*32)

// ---- bank CC: items, techs, enemies ----
#define ROM_PLACE_NAME_PTRS         0x06F400L  // C6:F400[id*2]: text pointers, the places' names
#define ROM_BANK_CC                 0x0C0000   // bank CC base: items, techs, enemies, AI
#define ROM_ITEM_BATTLE_TBL         0x0C0ABCu  // CC/0ABC: 3-byte item records (sub*3); byte0 = [bit 7 battle-usable][bits 0-6 selector, 0x02 = HP]. Bit 7 clear = field-only, left out of the battle list (sec. 2.0/2.1).
#define ROM_ITEM_NAMES              0x0C0B5Eu  // CC:0B5E[id*11]: icon tile then ten name codes; +1 = the name
#define ROM_TECH_NAMES              0x0C15C4u  // CC:15C4[id*11]: tech names
#define ROM_TECH_TARGET_TBL         0x0C1ACBu  // CC:1ACB[id*2]: tech target group; +1 (1ACC) the area and flags
#define ROM_ITEM_TGTGRP_TBL         0x0C1BB5u  // CC/1BB5[sub] = target group -> $1581 -> $960D at confirm. Tonic 0x80 (single PC), Heal 0x00, Revive 0x03, Lapis 0x81 (all-party). (sec. 1)
#define ROM_TECH_META               0x0C1BEBu  // CC/1BEB: per-tech 11-byte record; byte0 bit 7 = elemental/magic gate (C1/F482): such a tech needs $7F01E0 bit charId set (magic unlocked) to be learnt
#define ROM_TECH_PARTICIPANTS       0x0C249F   // CC:249F[group*3 + k]: the characters taking part in a tech, FF = none
#define ROM_TECH_TP                 0x0C26FAu  // CC/26FA: per-char TP-per-tech, u16 LE at [charId*16 + learnCount*2] (8/char); block+0x2D reloads to this after each learn (C1/F3F3).
#define ROM_TECH_LEARN_RANGE        0x0C276Au  // CC/276A: per-char [baseIdx,maxCount] (C1/F465/F520). baseIdx = the char's first tech id (== C2/BD40[cid]); maxCount = 8. tech id = baseIdx+learnCount
#define ROM_TRIPLE_TECH_PREREQS     0x0C2953L  // CC:2953[rock*3 + k]: one-based tech ids a rock's triple tech needs learned
#define ROM_TRIPLE_TECH_MEMBERS     0x0C2983L  // CC:2983[rock]: character mask a rock's triple tech needs
#define ROM_EXTRA_EFFECT_TBL        0x0C2A05   // CC:2A05[effect*3]: extra effect's routine and its two operands
#define ROM_AREA_REC_PTRS           0x0C2AB0   // CC:2AB0[area*2]: bank-CC pointer to a tech's area record (count, then 3-byte entries)
#define ROM_TECH_RELOAD_TENTHS_2ND  0x0C2BDC   // CC:2BDC[tech] & 0F: tenths added to the second participant's ATB reload
#define ROM_TECH_RELOAD_TENTHS_3RD  0x0C2BEB   // CC:2BEB[tech] & 0F: tenths added to the third participant's ATB reload
#define ROM_SHOP_LIST_PTRS          0x0C2C6DL  // CC:2C6D[shop*2]: bank-CC pointer to a shop's 32-byte item list
#define ROM_TECH_DESC_PTRS          0x0C3A09L  // CC:3A09[id*2]: text pointers, tech descriptions and system battle messages
#define ROM_ENEMY_TECH_TEXT_PTRS    0x0CCBC9L  // CC:CBC9[id*2]: text pointers, what the message window says of an enemy's tech
#define ROM_ENEMY_STATS             0x0C4700u  // CC/4700: 23-byte records, +0/+1 HP (FD/B441: id*23)
#define ROM_REWARD_TBL              0x0C5E00u  // CC/5E00: enemy reward records id*7 (FD/ABD2): +0..1 XP(u16) +2..3 Gold(u16) +4 drop-item +5 charm-item +6 TP(u8) (battle_results_window.md P2)
#define ROM_ENEMY_ACT_TARGETS       0x0C86C9   // CC:86C9[action*2]: enemy action's target group; +1 its area
#define ROM_AI_PTR_TABLE            0x0C8B08u  // CC/8B08: per-enemy-id AI script pointer table, id*2 (C1/AFD6)
#define ROM_TECH_LISTBASE           0x0CF38Cu  // CC:F38C[seat]: tech list base 00 14 28
#define ROM_TECH_RECOFS             0x0CF395u  // CC/F395[seat] words = 0000 008C 0118
#define ROM_TECH_ROW_TEXT_POS       0x0CF39BL  // CC:F39B[row*2]: tilemap offset of a Tech list row, 06 86 106
#define ROM_TECH_SLOT_RECOFS        0x0CF3A1L  // CC:F3A1[slot]: slot * 7, a tech record's offset in its seat's list
#define ROM_POSE_ROWS_TBL           0x0CF3B6u  // CC:F3B6[layout*14]: pose row layouts; +0C words a row, +0D rows
#define ROM_POSE_RECORD_STRIDE      0x0CF40A   // CC:F40A[type*2]: byte stride of one pose's assembly record, 28 50 78 F0
#define ROM_ENEMY_PASS_PERIOD       0x0CF544L  // CC:F544[(period>>1)*4 + (step>>1)]: reload of an enemy's movement pass counter
#define ROM_POPUP_DIGIT_X           0x0CF5C4L  // CC:F5C4[blanks*4 + digit]: x offset of a damage digit by its leading blanks
#define ROM_ENEMY_SLOT_X8           0x0CF82F   // CC:F82F[slot]: enemy slot * 8
#define ROM_SEAT_X10                0x0CF837L  // CC:F837[seat]: seat * 10, a seat's offset in the name rows
#define ROM_SEAT_X5                 0x0CF83FL  // CC:F83F[seat]: seat * 5, a seat's offset in its name and equipment records
#define ROM_CHAR_X6                 0x0CF846L  // CC:F846[character]: character * 6, offset of its name record
#define ROM_COMBATANT_X128          0x0CF8ED   // CC:F8ED[combatant*2]: offset of a combatant's 0x80-byte battle block
#define ROM_HUD_DIGIT_TILES         0x0CF903L  // CC:F903[digit]: HUD tile code of a decimal digit
#define ROM_POPUP_DIGIT_TILES       0x0CF90DL  // CC:F90D[digit]: OBJ tile of a damage digit, 90-99
#define ROM_ENEMY_SLOT_X12          0x0CF939   // CC:F939[slot]: slot * 12, offset of an enemy's stage record
#define ROM_POSE_DEST_TBL           0x0CF941u  // CC:F941: a combatant's first byte in the $7E OBJ mirror (C1/1CEB)
#define ROM_OBJ_UPLOAD_SRC          0x0CF957u  // CC:F957[i*2]: NMI OBJ upload sources; second run at +8
#define ROM_OBJ_UPLOAD_VRAM         0x0CF967u  // CC:F967[i*2]: NMI OBJ upload VRAM words; second run at +8
#define ROM_OBJ_UPLOAD_BYTES        0x0CF977L  // CC:F977[i*2]: NMI OBJ upload byte counts, 0 = no run; second run at +8
#define ROM_CMB_UPLOAD_SRC          0x0CF987L  // CC:F987[run*16h + combatant*2]: source of a combatant's OBJ upload
#define ROM_CMB_UPLOAD_VRAM         0x0CF9B3L  // CC:F9B3[run*16h + combatant*2]: VRAM word of a combatant's OBJ upload
#define ROM_CMB_UPLOAD_BYTES        0x0CF9DFL  // CC:F9DF[run*0Ah + type*2]: byte count of a combatant's OBJ upload by cell layout
#define ROM_SEAT_BIT                0x0CF9FBL  // CC:F9FB[seat]: 80 40 20, the seat's bit in an item's usable-by mask
#define ROM_HUD_NAME_POS_LAYOUT1    0x0CFA23L  // CC:FA23[seat*2]: strip position of a lit name in HUD layout 1
#define ROM_HUD_NAME_POS            0x0CFA29L  // CC:FA29[seat*2]: strip position of a lit name in HUD layouts 0 and 2
#define ROM_HUD_HP_POS_LAYOUT0      0x0CFA2FL  // CC:FA2F[seat*2]: strip position of the HP digits in HUD layout 0
#define ROM_HUD_HP_POS_LAYOUT1      0x0CFA35L  // CC:FA35[seat*2]: strip position of the HP digits in layout 1; the ATB gauge is at +1A
#define ROM_HUD_HP_POS_LAYOUT2      0x0CFA3BL  // CC:FA3B[seat*2]: strip position of the HP digits in HUD layout 2
#define ROM_COMMAND_WINDOW          0x0CFA41L  // CC:FA41: command window tiles, 7 x 6 cells, with Tech
#define ROM_COMMAND_WINDOW_COMBO    0x0CFA6BL  // CC:FA6B: command window tiles, 7 x 6 cells, with Comb in place of Tech
#define ROM_TECH_MP_WINDOW          0x0CFA95L  // CC:FA95: cells of the MP window column beside the Tech list, 9 a row
#define ROM_COMMAND_HAND_POS        0x0CFADDL  // CC:FADD[row*2]: strip offset of the command window's hand
#define ROM_TECH_HAND_POS           0x0CFAE3L  // CC:FAE3[row*2]: strip offset of the Tech list's hand
#define ROM_ITEM_HAND_POS           0x0CFAE9L  // CC:FAE9[row*2]: strip offset of the Item list's hand
#define ROM_COMBO_TECH_HEADERS      0x0CFB4BL  // CC:FB4B: Tech list headers for dual (+0) and triple (+12h) techs, 18 codes each
#define ROM_SQUARES                 0x0CFB6F   // CC:FB6F[n]: n squared, for target distances
#define ROM_LERP_WEIGHTS            0x0CFB7F   // CC:FB7F[k*2]: weights in eighths of a point between two combatants
#define ROM_HUD_LAYOUT_TBL          0x0CFBC5L  // CC:FBC5[Battle Gauge option]: HUD layout number
#define ROM_CHAR_SHEET_X80          0x0CFC1E   // CC:FC1E[character*2]: character * 50h, its sheet's offset

// ---- bank CD: a fight's animations and effects ----
#define ROM_BANK_CD                 0x0D0000L  // bank CD base: enemy animation scripts and animation tables
#define ROM_DISSOLVE_WAIT_IMM       0x0D00C0   // CD:00C0: operand of CD/00BF LDA #0A, the wait before a death's dissolve (code byte)
#define ROM_FX_WOBBLE_ROWS          0x0D1C5B   // CD:1C5B[row*4]: four parameters of an effect's wobble (program ops C4, C5)
#define ROM_FX_OBJ_BLOCK_OFS        0x0D26B0   // CD:26B0[k*2]: effect object block offsets from $CB0E, k * 2Ah
#define ROM_NORMAL_ANIM_TBL         0x0D4007u  // CD:4007[character]: melee animation id
#define ROM_WEAPON_ANIM_CFG_FAR     0x0D4015L  // CD:4015[weapon*15]: far attack animation record, 5 bytes
#define ROM_WEAPON_ANIM_CFG_CLOSE   0x0D401AL  // CD:401A[weapon*15]: close attack animation record, 5 bytes
#define ROM_WEAPON_ANIM_CFG_CRIT    0x0D401FL  // CD:401F[weapon*15]: critical attack animation record, 5 bytes
#define ROM_PC_ATK_ANIM_SET_PTRS    0x0D64B0L  // CD:64B0[set*2]: animation set pointer of a character's physical attack -> $9885
#define ROM_PC_ATK_PALETTE_PTRS     0x0D686EL  // CD:686E[palette*2]: palette table pointer of a character's physical attack -> $9882
#define ROM_WEAPON_COLOUR_INDEX     0x0D6CEC   // CD:6CEC[weapon]: index of the weapon's three colours at D1:4B00
#define ROM_SFX_TBL_7C              0x0D6D4Cu  // CD/6D4C: op-0x7C weapon -> sound id (C1/61EB LDA $CD6D4C,X)
#define ROM_SFX_TBL_7D              0x0D6DACu  // CD/6DAC: op-0x7D's table (C1/61F5) -- disasm-only, unexercised

// ---- bank CE: a fight's effects ----
#define ROM_BATTLE_MSG_PTRS         0x0EEF11L  // CE:EF11[id*2]: text pointers, the fight's own messages (the results, the flight)
#define ROM_BANK_CE                 0x0E0000L  // bank CE base
#define ROM_LASTFORM_TABLE_0EE08E   0x0EE08E   // CE:E08E: words 0 0 0 0 1 1 1 1 2 2 ..; CE/E18E copies a sliding window of 80 bytes to $CD47
#define ROM_DEATH_FADE_REC_M1       0x0EEFE0   // CE:EFE0: one before the 9-byte death fade record, read at +9 down to +1
#define ROM_DISSOLVE_STEPS          0x0EEFEAL  // CE:EFEA[sel & 7]: step added to the dissolve's pixel counter
#define ROM_DISSOLVE_BYTES          0x0EF156   // CE:F156[type*2]: bytes one dissolve level ships for a corpse of that layout
#define ROM_DISSOLVE_MIRROR_OFS     0x0EF166L  // CE:F166[combatant*2]: corpse's first byte in the OBJ mirror; the source uses it as a length guard
#define ROM_DISSOLVE_VRAM           0x0EF17C   // CE:F17C[combatant*2]: VRAM word a corpse's dissolve is shipped to
#define ROM_DISSOLVE_RUNS           0x0EF192L  // CE:F192[type*8 + run*4]: mirror offset and tile count of a corpse's two runs
#define ROM_DISSOLVE_MASKS          0x0EF1C2L  // CE:F1C2[v & 7 * 2]: word masks that clear one pixel column of a tile
#define ROM_HDMA_PRESET_OFS         0x0EF24E   // CE:F24E[preset*2]: offset of a preset's nine band pointers
#define ROM_FX_TRIG_TBL             0x0EF48Eu  // CE:F48E[a]: the magnitude table of CD/3BFD
#define ROM_HDMA_PRESET_BANDS       0x0EF58E   // CE:F58E[band*2]: pointers to the 1Eh-byte HDMA band tables, bands 0-8 (F590, F592, F594..)
#define ROM_HDMA_PRESET_BAND2_ALT   0x0EF5A0   // CE:F5A0: band 2's pointer in the last form's fight ($2A21 bit 0)

// ---- bank CF: a fight's sheets ----
#define ROM_BANK_CF                 0x0F0000L  // bank CF base: effect sheets' tile words and the shared tile pool

// ---- bank D0 ----
#define ROM_ERA_BG_MAP_PTRS         0x10E000L  // D0:E000[era*3]: packets of the last boss's era background maps
#define ROM_ERA_BG_COLOURS          0x10FA00   // D0:FA00 + offset: era background colours, 60h bytes each
#define ROM_LASTFORM_COLOURS        0x10FBE2   // D0:FBE2 + offset: the last form's 14 body colours per damage stage
#define ROM_BG_COLOURS_10FD00       0x10FD00   // D0:FD00: 60 bytes of background colours (D1/E984, effect program 80 17)

// ---- bank D1: a fight's backgrounds and palettes ----
#define ROM_BANK_D1                 0x110000u  // bank D1 base (existing name); as a table, D1:0000[i*2] = a character attack's frame packet
#define ROM_OBJPAL2_TAIL            0x1138F2   // D1:38F2: battle OBJ palette 2 colours 13-15
#define ROM_OBJPAL3_TAIL            0x1138FA   // D1:38FA: battle OBJ palette 3 colours 13-15
#define ROM_STATUS_ICON_SHEET       0x113900u  // the icon tile sheet; index = vramTile - 0x1A0
#define ROM_FXPAL3_TBL              0x114100u  // D1:4100[p*6]: three colours; battle.c:3902 uses it only as a length guard
#define ROM_WEAPON_COLOURS          0x114B00   // D1:4B00[index*6]: three colours of a weapon, OBJ colours 13-15
#define ROM_POPUP_GLYPHS            0x114C80   // D1:4C80[glyph*16]: 2bpp tiles of the battle digits and MISS
#define ROM_POPUP_DIGIT_COLOURS     0x114D80   // D1:4D80: two 4-colour palettes of the battle pop-up digits
#define ROM_FLASH_COLOURS           0x114D90L  // D1:4D90: the colours of a flash a script asks for (battleAscFlashOn)
#define ROM_HUD_FRAME_MAP           0x115800L  // D1:5800: default HUD strip frame tilemap, 180h bytes
#define ROM_BRACKET_PULSE_TBL       0x115980u  // D1:5980[step*2]: bracket pulse colours
#define ROM_COMMAND_WINDOW_FRAME    0x1159FCL  // D1:59FC[row*14]: frame cells of a seat's command window, 6 rows
#define ROM_TECH_FRAME_MAP          0x115A50L  // D1:5A50: HUD strip frame tilemap of the Tech list, 180h bytes
#define ROM_ITEM_FRAME_MAP          0x115BD0L  // D1:5BD0: HUD strip frame tilemap of the Item list, 180h bytes
#define ROM_POPUP_RISE              0x115E10   // D1:5E10[step]: signed y steps of a damage number, ended by 80h
#define ROM_POPUP_RISE_ALT          0x115E49L  // D1:5E49[step]: the second y curve, used while the combatant's $A0DC is set
#define ROM_BATTLE_SHADOW_TILE      0x115E82u  // D1:5E82: ground shadow tiles 02 03
#define ROM_BRACKET_TILES           0x115EC2L  // D1:5EC2: selection bracket corner tiles 06 07
#define ROM_BLANK_UI_TILES          0x115F02L  // D1:5F02: blank lower halves, tiles 12 13 and 16 17
#define ROM_LASTFORM_COLOUR_OFS     0x11E9EF   // D1:E9EF[stage*2]: offset of a damage stage's colours in D0:FBE2
#define ROM_LASTFORM_COLOUR_ROTATE  0x11EA21   // D1:EA21[row*14 + phase]: colour rotation of the last form's three palette rows
#define ROM_ERA_BG_COLOUR_OFS       0x11ECCF   // D1:ECCF[era*2]: offset of an era background's colours in D0:FA00
#define ROM_ERA_BG_TILE_PACKETS     0x11ECDB   // D1:ECDB[era*4 + k]: graphics packet ids of an era background

// ---- bank D2 ----
#define ROM_BLANK_TILE              0x120000   // D2:0000: 32 zero bytes copied as a blank tile or clear pattern (start of bank D2)

// ---- bank DE ----
#define ROM_BANK_DE                 0x1E0000L  // bank DE base: text and its dictionary
#define ROM_TEXT_DICT_PTRS          0x1EFA00L  // DE:FA00[(code-21h)*2]: pointers to the text dictionary's strings (CT_TREAS_DICT)
#define ROM_TREASURE_MSG_PTRS       0x1EFF00L  // DE:FF00[id*2]: treasure message pointers (now CT_TREAS_MSGTAB)

// ---- bank E1 ----
#define ROM_ENEMY_FIGHT_KINDS       0x21DE00L  // E1:DE00: pairs (enemy id word, kind word): an arena, or the veto of a command
#define ROM_ENEMY_NO_NAME_BOX       0x21DE80L  // E1:DE80[enemy id]: nonzero = no name box at the top of the screen for it

// ---- bank E4: the figures ----
#define ROM_BANK_E4                 0x240000   // bank E4 base: sprite palettes, pose scripts, sprite records
#define ROM_GFX_SRC_TBL             0x242000u  // E4/2000: 24-bit graphics-source pointers (PC/field/battle sheets)
#define ROM_GFX_ASM_TBL             0x242300u  // E4/2300: 24-bit E3-assembly base pointers (parallel to E4/2000, packet idx)
#define ROM_POSE_A_TBL              0x242600u  // E4/2600: 16-bit ptrA (pose-script A = assembly-frame windows), animId idx
#define ROM_POSE_B_TBL              0x242800u  // E4/2800: 16-bit ptrB (pose-script B = per-frame durations), animId idx
#define ROM_PC_SPRITE_RECS          0x24F000   // E4:F000[id*5]: sprite records of the seven characters
#define ROM_NPC_SPRITE_RECS         0x24F023L  // E4:F023[id*5]: sprite records of the NPCs, record 7 on of E4:F000
#define ROM_FIELD_RECS              0x24F600u  // E4/F600: 10-byte field enemy records (op-0x83 loader)
#define ROM_SPRITE_ASSEMBLY_TBL_PTR 0x24FFE2L  // E4:FFE2: word pointing at the sprite assembly pointer table, 2300

// ---- bank E5 ----
#define ROM_EXIT_PTRS               0x250000L  // E5:0000[location*2]: pointers to the 7-byte exit records; also used as the end-of-bank-E4 guard

// ---- bank F5 ----
#define ROM_TREASURE_PTRS           0x35F000L  // F5:F000[location*2]: treasure record pointers, then the records (now CT_TREAS_TAB)

// ---- bank F6 ----
#define ROM_LOCATION_RECS           0x360000u  // F6:0000[location*14]: location records, +1 tileset, +2 BG3, +3 palette, +4 map, +8 script
#define ROM_TILESET_PACKETS         0x361C00L  // F6:1C00[tileset*8 + i]: graphics packet ids of a tileset, FF = empty
#define ROM_MAP_PTRS                0x361E00u  // F6:1E00[map*3]: location map packets
#define ROM_TILE_ASSEMBLY_PTRS      0x362100u  // F6:2100[tileset*3]: metatile assembly packets of BG1 and BG2
#define ROM_BG3_ASSEMBLY_PTRS       0x3621C0u  // F6:21C0[BG3 set*3]: metatile assembly packets of BG3
#define ROM_TILE_PACKET_PTRS        0x362220L  // F6:2220[packet*3]: background graphics packets
#define ROM_LOCATION_PALETTES       0x3624C0   // F6:24C0[palette*D2h]: location background palettes, 7 rows of 1Eh bytes

// ---- bank FC ----
#define ROM_SCRIPT_PTRS             0x3CF9F0L  // FC:F9F0[script*3]: location event script packets

// ---- bank FD: shared code and tables ----
#define ROM_BANK_FD                 0x3D0000L  // bank FD base; its first packet is the caption font (FD:0000, C0/6E27)
#define ROM_CAPTION_TEXT            0x3DA000   // FD:A000: ASCII caption and credits records of op 29
#define ROM_DEMO_COMMAND_PTRS       0x3DB957   // FD:B957[demo battle*2]: bank-FD pointer to the demo's scripted command records
#define ROM_DEMO_HPMP_PTRS          0x3DB99C   // FD:B99C[demo battle*2]: bank-FD pointer to the demo sheets' HP and MP
#define ROM_AI_ACTION_LEN           0x3DBA4Au  // FD:BA4A[op]: AI action lengths; battle.c:837 uses it only as a length guard
#define ROM_TILE_ANIM_OFS           0x3DF290L  // FD:F290[tileset*2]: offset of a location's tile-animation program in FD:F310
#define ROM_TILE_ANIM_PROGRAMS      0x3DF310L  // FD:F310: tile-animation programs, 12 entries each
#define ROM_PALETTE_CYCLE_OFS       0x3DF9C7L  // FD:F9C7[palette*2]: offset of a location's colour-cycle set in FD:FA77
#define ROM_PALETTE_CYCLES          0x3DFA77L  // FD:FA77: colour-cycle descriptors, six a set

// ---- bank FE: the sequence stages ----
#define ROM_SEQ_PACKET_PTRS         0x3E0000   // FE:0000[i*3]: packets of the sequence stages; +3 the overlay's own; also the bank FE base

// ---- bank FF: screens and text ----
#define ROM_BANK_FF                 0x3F0000L  // bank FF base: menu programs, strings, graphics
#define ROM_MENU_POPUP_DIGITS       0x3F9390L  // FF:9390[digit*16]: 2bpp tiles of the menus' pop-up digits
#define ROM_UI_COLOURS              0x3F9C68   // FF:9C68: UI colours, 8 bytes a row: +0 row 0, +8 (9C70) the next, +10h (9C78) BG3 palette 4
#define ROM_HAND_TILES_TOP          0x3F9CF0L  // FF:9CF0: target and menu hand, upper tiles 00 01
#define ROM_HAND_TILES_BOTTOM       0x3F9D30L  // FF:9D30: target and menu hand, lower tiles 10 11
#define ROM_WINDOW_TILES            0x3F9E10L  // FF:9E10[window colour*280h]: window frame and background tiles
#define ROM_WINDOW_COLOURS          0x3FB210L  // FF:B210[window colour*16]: window and text palettes; text starts at +2
#define ROM_SHOP_NAV                0x3FB63DL  // FF:B63D: length byte and cursor graph of the shop list
#define ROM_SHOP_EQUIP_NAV          0x3FB6B0L  // FF:B6B0: length byte and cursor graph of the shop's gear mode
#define ROM_EQUIP_NAV               0x3FB732L  // FF:B732[cell*6]: cursor graph of the equip screen, after its length byte at B731
#define ROM_EXCHANGE_NAV            0x3FB77B   // FF:B77B[cell*6]: cursor graph of the party exchange; length byte at -1 (B77A)
#define ROM_TECH_NAV                0x3FB7A6L  // FF:B7A6[cell*6]: cursor graph of the Tech screen, 14 cells
#define ROM_ATBSEL_NAV              0x3FB7FBL  // FF:B7FB[row*6]: cursor graph of the battle mode selector, after its length byte
#define ROM_RIBBON_WINDOW_HDMA      0x3FBAAAL  // FF:BAAA: window HDMA table of the menus' ribbon, 5-byte groups
#define ROM_SAVE_PROMPT_HDMA        0x3FBAE3L  // FF:BAE3: window right-edge HDMA table of the save prompt, 2-byte groups
#define ROM_SAVE_PROMPT_LEFT        0x3FBCEBL  // FF:BCEB: window 2 left edge of the save prompt, B0h (byte 5 of the record at BCE6)
#define ROM_MENU_PROGRAM_LENS       0x3FBD18L  // FF:BD18[op]: operand bytes of a menu window program op, minus one
#define ROM_SAVE_PROMPT_PROGRAM     0x3FC16FL  // FF:C16F: window program of the overwrite prompt; +0A its op 04, +0B the operands
#define ROM_ERASE_PROMPT_PROGRAM    0x3FC391L  // FF:C391: window program of the erase prompt; +13h its op 04, +14h the operands
#define ROM_ATBSEL_TITLE_ARGS       0x3FC42DL  // FF:C42D: op 06 operands of the battle mode title: string word, +2 x, +3 y, +4 attribute byte
#define ROM_ATBSEL_WINDOW_ARGS      0x3FC436L  // FF:C436: op 04 operands of the battle mode selector's window, 6 bytes
#define ROM_MENU_STRING_PTRS        0x3FC457L  // FF:C457[id*2]: bank-FF pointers to op 06's menu strings
#define ROM_MENU_PROMPT_PTRS        0x3FCF3BL  // FF:CF3B[id*2]: bank-FF pointers to the menus' proportional strings: 1 and 2 the battle modes', 4 and 5 the exchange's
#define ROM_NAME_KEYS               0x3FC9AC   // FF:C9AC[row*10 + column]: naming screen keyboard, 80 codes (now NAME_KEYS, NAME_GRID)
#define ROM_RESTORE_POPUP_COLOURS   0x3FCB9CL  // FF:CB9C: four colours of a restore's pop-up digits
#define ROM_TAB_POPUP_COLOURS       0x3FCBACL  // FF:CBAC: four colours of a Tab's pop-up digits
#define ROM_YELLOW_TEXT_COLOURS     0x3FCBB4L  // FF:CBB4: four colours of the menus' yellow text
#define ROM_ATBSEL_TITLE_COLOURS    0x3FCE9AL  // FF:CE9A: palette row of the battle mode selector's title
#define ROM_POPUP_BOUNCE            0x3FCEBA   // FF:CEBA[step]: y curve of the menus' pop-up digits, bit 7 = nothing drawn
#define ROM_ITEM_CLASS_RECS         0x3FCF0E   // FF:CF0E[class*2]: bank-CC base of an item class's records
#define ROM_ITEM_CLASS_STRIDES      0x3FCF18   // FF:CF18[class]: record size of an item class
#define ROM_TAB_STAT_OFS            0x3FCF2BL  // FF:CF2B[tab]: base stat a Tab raises, offset from sheet + 0B
#define ROM_TAB_STAT_CAPS           0x3FCF32L  // FF:CF32[tab]: ceiling of the stat a Tab raises, tabs 1-6
#define ROM_STAT_CAPS               0x3FCF33L  // FF:CF33[cap index]: value at which a stat is shown as starred (CF32 + 1)
#define ROM_BUTTON_GLYPHS           0x3FD554u  // FF:D554[bit*2]: text code of each pad button
#define ROM_CFG_BAR_ICONS           0x3FD562L  // FF:D562[cell*2]: tile word of the Config bar's 2 x 2 icon
#define ROM_EXCHANGE_HDMA_SEED      0x3FD57A   // FF:D57A: 12 HDMA bytes the exchange screen copies to $0F12
#define ROM_EQUIP_PLAQUE_TILES      0x3FD5E4L  // FF:D5E4[tile*32]: 4bpp plaque tiles of the equip screen
#define ROM_EXCHANGE_WAVE_PACKET    0x3FE8DC   // FF:E8DC: compressed BG3 characters of the exchange screen's wave
#define ROM_ATBSEL_TITLE_TILES      0x3FF008L  // FF:F008[tile*32]: 4bpp title tiles of the battle mode selector, 24h tiles
#define ROM_ATBSEL_LABEL_TILES      0x3FF488L  // FF:F488[tile*16]: 2bpp subtitle tiles of the battle mode selector, 12 tiles
#define ROM_EXCHANGE_MAP_ROWS       0x3FF6F2   // FF:F6F2[row*2]: first tile word of each wave map row, 6 words
#define ROM_EXCHANGE_TM_HDMA        0x3FF6FE   // FF:F6FE: main-screen layer HDMA table of the exchange screen, 8 bytes
#define ROM_EXCHANGE_WAVE_COLOURS   0x3FF706   // FF:F706: colours 24-31 of the exchange screen's wave, 16 bytes
#define ROM_EXCHANGE_WAVE_TBL       0x3FF759   // FF:F759[x]: horizontal scroll words of the exchange screen's wave
#define ROM_BIT_MASKS_MSB           0x3FF9BB   // FF:F9BB[n]: 80h >> n, the bit of a character or learned tech

#endif
