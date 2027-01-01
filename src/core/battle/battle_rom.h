// battle_rom.h - where the battle module reads the ROM: the offsets of its tables, each with the routine that reads it.
// Private to the battle module (battle.c and its parts).
#ifndef CT_BATTLE_ROM_H
#define CT_BATTLE_ROM_H

// HiROM file offset = (bank - 0xC0) << 16 | addr16.
#define ROM_ENEMY_STATS 0x0C4700u   /* CC/4700: 23-byte records, +0/+1 HP (FD/B441: id*23) */
#define ROM_ENEMY_NAMES 0x0C6500u   /* CC/6500: 11-byte records, pad 0xEF */
#define ROM_FIELD_RECS  0x24F600u   /* E4/F600: 10-byte field enemy records (op-0x83 loader) */
// ---- Battle-loop ROM data (battle_loop.md) ----
#define ROM_RELOAD_TBL    0x0C2E31u /* CC/2E31: ATB reload speed table (FD/B82F LDA $CC2E31,X) */
#define ROM_PC_ATK_REC    0x0C213Fu /* CC/213F: PC 12-byte attack records; +5 = formula type ($16),
                                       +9 = attack power ($AEEF). Record index resolved per charId. */
#define ROM_PC_ACTION_SEL 0x0C2583u /* CC/2583[charId] -> $B18C, the PC's action id (C1/BFF7-C003). 75..7B. */
#define ROM_PC_ACT_REC    0x0C1BEBu /* CC/1BEB: 11-byte PC action records. $B2C3 = $B18C*11; the attack-id
                                       list starts at +5 (C1/D53A-D5CD); bit 7 terminates it. */
/* FD/B033 -- item id -> its stat record's offset inside bank $CC: five id ranges, five strides (the
   multiply is C1/FDBF -> C1/C90B). C1/CF15 indexes it to derive a PC's battle block. */
#define ROM_EQ_WEAPON     0x0262u   /* id < 0x5A  -> $0262 + id*5                (FD/B037-B04F) */
#define ROM_EQ_ARMOR      0x047Eu   /* id < 0x7B  -> $047E + (id-0x5A)*3         (FD/B056-B071) */
#define ROM_EQ_HELMET     0x04E1u   /* id < 0x94  -> $04E1 + (id-0x7B)*3         (FD/B077-B092) */
#define ROM_EQ_ACCESS     0x052Cu   /* id < 0xBC  -> $052C + (id-0x94)*4         (FD/B098-B0B3) */
/* id < 0xF2 -> $05CC + (id-0xBC)*4 is ROM_ITEM_AMOUNT_TBL, defined below; id >= 0xF2 has no record
   (FD/B0B5 CMP #F2 / BCS ->B0D4 leaves X untouched). */
#define ROM_ENEMY_ATK_REC 0x0C89C6u /* CC/89C6: enemy 12-byte attack records; +9 = attack power */
#define ROM_ENEMY_ACT_REC 0x0C88CAu /* CC/88CA: enemy 11-byte action records (indexed by $B18C); the
                                       attack-id list starts at byte +4, i.e. CC/88CE. C0/1D8D1 */
#define ROM_CLS2_ACT_REC  0x0C6FCAu /* CC/6FCA: the $AEE3==2 class's 11-byte action records, ids at +4
                                       (= CC/6FCE). C0/1D7C4 -- selected by C0/18E09's CMP #02 */
#define ROM_CLS2_ATK_REC  0x0C7AC9u /* CC/7AC9: that class's 12-byte attack records; +9 = power */
#define ROM_RNG_TBL       0x3DBA61u /* FD/BA61: battle RNG byte table (C1/AF56/AF60 LDA $FDBA61,X) */
// ---- Enemy AI interpreter ROM data (battle_interp_verify.md T1). The pointer table, the two
// $FF-delimited blocks and the $FE-delimited cond/action sections are read from the ROM at interpret time. ----
#define ROM_AI_PTR_TABLE  0x0C8B08u /* CC/8B08: per-enemy-id AI script pointer table, id*2 (C1/AFD6) */
// AI action-opcode byte lengths, the cursor-advance rule: the executor reads the opcode at cursor $B1D2
// (C1/8CAC) and dispatches JSR ($B85F,X); the entry's length is FD/BA4A[opcode] (C1/9908, the skip
// handler's advance). Length 0 (op 03) or >= 0x80 (ops 04/05 = 0xFF, variable-length control flow, C1/98C5)
// is not a fixed linear entry: the caller traces and stops. battle_enemy_move_target.md D.3/E.1.
// ---- Battle SFX (battle_sfx_ops.md, battle_sfx_ops_inputs.md). Anim op 0x7C (C1/61EB) posts
// id = CD/6D4C[$A4E7]; C1/4349 writes $A4E7 = $1C48[5 * actingSlot], the slot's equipped weapon id, and
// FD/AF04 fills $1C48 at boot from each battle-PC block's +0x29. Op 0x7D's table CD/6DAC comes from the
// disassembly only; no capture exercises it.
#define ROM_SFX_TBL_7C    0x0D6D4Cu /* CD/6D4C: op-0x7C weapon -> sound id (C1/61EB LDA $CD6D4C,X) */
#define ROM_SFX_TBL_7D    0x0D6DACu /* CD/6DAC: op-0x7D's table (C1/61F5) -- disasm-only, unexercised */
// The op-0x7C post's frame offset is measured (battle_sfx_ops_inputs.md sec. 5), not derived from a ROM
// counter; same family as CT_CRONO_STRIKE / CT_PC_ATK_SPANEND.
#define CT_PC_SFX_AFTER_ARRIVAL  2  /* walk route: post = arrival + 2 (oracle 381->383, 919->921) */
#define CT_PC_SFX_NO_WALK       24  /* no-walk route: post = dispatch + 24 (oracle 601->625) */
#define CT_PC_SFX_CRIT_2ND      41  /* the crit's 0x7D = the 0x7C + 41 (oracle 271->312 and 859->900) */
#define ROM_AI_ACTION_LEN 0x3DBA4Au /* FD/BA4A: action-opcode byte-length table (C1/9908 cursor advance) */
#define ROM_AI_TARGET_TBL 0x01B8BBu /* C1/B8BB: the targeting-byte RESOLVER table, 24 words (value*2) */
#define ROM_CMB_BLOCK_TBL 0x3DA80Bu /* FD/A80B: combatant block bases, one word per seat*2 (C1/AE70
                                       `LDA $FDA80B,X`): 5E2D 5EAD 5F2D 5FAD 602D 60AD, i.e. battleBlock()'s
                                       0x5E2D + idx*0x80 for the three PC seats. */
// ---- Anim-script interpreter ROM data (battle_interp_verify.md T2, part 2 P2.B). The anim selector
// $9877 indexes these pointer tables -> a multi-track bytecode in bank CD; the per-opcode dispatch and
// lengths are read from the ROM at parse time (battleAnimParse). ----
#define ROM_ATK_ANIM_TBL  0x0D5FF0u /* CD/5FF0[$9877*2] -> attack anim-script ptr (C1/4535 LDA $CD5FF0,X) */
#define ROM_TEC_ANIM_TBL  0x0D61F0u /* CD/61F0[$9877*2] -> tech   anim-script ptr (C1/46EF LDA $CD61F0,X) */
#define ROM_ENEMY_ACT_CFG 0x0D5526u /* CD/5526: 7-byte per-action config for an enemy (C1/4693, reached when
                                        $AE91 >= 3), indexed $AE93*7. Same layout as the PC's CD/45A6 and the
                                        item CD/5C26: +0 -> $9877, +1 -> $987A, +2 -> $987B, +6 -> $987C.
                                        Byte +6 decides the action prologue's third staging upload and with
                                        it the pre-roll (battleActStage3). */
/* The PC side has its own two tables, and its scripts live in bank CE, not CD (C1/4623 `LDA $CE0000,X`
   after the tech read names the bank). */
#define ROM_PC_ATK_ANIM_TBL 0x0D5EC6u /* CD/5EC6[$9877*2] -> PC physical script (C1/442C LDA $CD5EC6,X) */
#define ROM_PC_TEC_ANIM_TBL 0x0D5EF0u /* CD/5EF0[$9877*2] -> PC tech     script (C1/4617 LDA $CD5EF0,X) */
#define ROM_ROLE_COACTOR_TBL   0x0CFBC8u   /* CC/FBC8[actor*2]: the two co-actor roles of a party actor (CC/F173) */
#define ROM_PC_ANIM_BANK    0x0E0000L /* bank CE (C1/4623 LDA $CE0000,X) -- the CD tables point into it */
#define ROM_PC_ITM_ANIM_TBL 0x0D63F0u /* CD/63F0[$9877*2] -> PC item script (C1/47C6 LDA $CD63F0,X, then
                                       * C1/47D7 LDA $CE0000,X -- the same bank-CE shape as a tech) */
// ---- PC tech data tables (battle_tech_slice.md). The PC-tech anim path is CD/45A6 (config) + CD/5EF0
// (script base) -> bank CE, distinct from the enemy CD/5FF0/CD/61F0 tables (sec. 0.6): $AE93 = tech id ->
// $9877 = CD/45A6[$AE93*7][0] -> CD/5EF0[$9877*2] -> CE/xxxx. The MP and tech-id-range tables are the ones
// the field tech menu bakes (menu.c ROM_TECH_MP/ROM_TECH_RANGE), read here from the loaded ROM.
#define ROM_FXPAL3_TBL      0x114100u /* D1:4100[p*6]: three colours (anim op 60, C1/5D50) */
#define ROM_FXPAL7_TBL      0x114400u /* D1:4400[p*14]: seven colours (anim op 60 with bit 7, C1/5D7E) */
#define ROM_PC_TEC_ANIM_CFG 0x0D45A6u /* CD/45A6: 7-byte per-tech PC-anim config; +0 = the $9877 selector (sec. 3.2) */
#define ROM_TECH_MP_TBL     0x0C253Bu /* CC/253B[techId] = MP cost (1 byte) (sec. 1) */
#define ROM_TECH_RANGE_TBL  0x02BD40u /* C2/BD40[charId] = cumulative tech-id boundary; char X = ids [tbl[X],tbl[X+1])
                                         = 01 09 11 19 21 29 31 39 3C (sec. 1) */
// The enemy attack anim-selector tables (C1/44AF's two arms), stride-6 records indexed by enemy id.
// Byte +0 is $9877; +1..+5 go to $987A/$987B/$987E/$9881/$9884 (not modelled here).
#define ROM_MOVE_MODE_CLASS  0x0CFBABu /* CC/FBAB: enemy move mode -> handler class, indexed by the raw mode (C1/3756) */
#define ROM_ENEMY_ATK_ANIM_A 0x0D4926u /* CD/4926: the $AE93 == 0 arm (C1/44B4) */
#define ROM_ENEMY_ATK_ANIM_B 0x0D4F26u /* CD/4F26: the $AE93 != 0 arm (C1/44E0) */
#define ROM_ANIM_OP_JT    0x017A6Bu /* C1/7A6B: anim-opcode dispatch jump table, opcode*2 (C1/4CD4 JSR ($7A6B,X)) */
#define ROM_NORMAL_ANIM_TBL 0x0D4007u /* CD/4007: per-charid melee/close anim id (C1/4340, the $9930 != 0
                                        in-range branch): 00 03 05 06 08 0A 0C (battle_3pc_lucca_frog.md sec. 1.3,
                                        battle_polish3.md sec. 3). Its far sibling is CD/4000, its crit CD/400E. */
#define ROM_FAR_ANIM_TBL  0x0D4000u /* CD/4000: per-charid far/ranged anim id (C1/4340, the $9930 == 0
                                        out-of-range branch): 0E 02 04 11 0E 0E 12 (Crono 0x0E when C1/4A71 finds
                                        no walk to the target, e.g. the Dragon Tank's head). */
#define ROM_CRIT_ANIM_TBL 0x0D400Eu /* CD/400E: per-charid crit anim id (C1/438B): 01 0F 10 07 09 0B 0D
                                        (no whole-screen flash, battle_crit.md sec. C.3). */
#define ROM_WEAPON_RANGED_TBL 0x0CF63Cu /* CC/F63C: per-charid weapon-ranged flag (C1/4A40): 01 00 00 01 01 01
                                        01 -- melee (1) always takes C1/4A71's walk test (battleTargetWalkable);
                                        ranged (0) takes it only where the distance test said close. */
#define ROM_REWARD_TBL    0x0C5E00u /* CC/5E00: enemy reward records id*7 (FD/ABD2): +0..1 XP(u16) +2..3
                                        Gold(u16) +4 drop-item +5 charm-item +6 TP(u8) (battle_results_window.md P2) */
// ---- Level-up tables (battle_victory_rewards.md; ROM offset = (bank&0x3F)<<16|addr) ----
#define ROM_XP_THRESH  0x0C2632u /* CC/2632: XP-to-next per level, u16 LE at [level*2]; reload into block+0x2B
                                    (C1/F83D) */
#define ROM_HP_GROW    0x0C258Au /* CC/258A: per-char id*8, up to 4 {levelBreakpoint,HPgain} pairs -- first pair
                                    whose breakpoint >= new level gives the maxHP(+0x5) gain (C1/F871, clamp 999) */
#define ROM_MP_GROW    0x0C25C2u /* CC/25C2: per-char id*8, {levelBreakpoint,MPgain} pairs -> maxMP(+0x9) gain
                                    (C1/F8C0, clamp 99) */
#define ROM_STAT_RATE  0x0C25FAu /* CC/25FA: per-char id*7 growth rates -> stat = base + rate*(level-1)/100
                                    (C1/F633; rate[2]=0 for all -> Speed +0x0D never grows) */
// ---- TP -> tech-learn tables (battle_tech_learn.md; C1/F205 -> F39A -> F45F -> F4DF) ----
#define ROM_TECH_TP    0x0C26FAu /* CC/26FA: per-char TP-per-tech, u16 LE at [charId*16 + learnCount*2] (8/char);
                                    block+0x2D reloads to this after each learn (C1/F3F3). */
#define ROM_TECH_LEARN_RANGE 0x0C276Au /* CC/276A: per-char [baseIdx,maxCount] (C1/F465/F520). baseIdx = the
                                    char's first tech id (== C2/BD40[cid]); maxCount = 8. tech id = baseIdx+learnCount */
#define ROM_TECH_META  0x0C1BEBu /* CC/1BEB: per-tech 11-byte record; byte0 bit 7 = elemental/magic gate (C1/F482):
                                    such a tech needs $7F01E0 bit charId set (magic unlocked) to be learnt */
// ---- Item command tables (battle_item_slice.md; sub = itemId - 0xBC, consumables are id >= 0xBC) ----
#define ROM_ITEM_BATTLE_TBL 0x0C0ABCu /* CC/0ABC: 3-byte item records (sub*3); byte0 = [bit 7 battle-usable][bits 0-6
                                        selector, 0x02 = HP]. Bit 7 clear = field-only, left out of the battle
                                        list (sec. 2.0/2.1). */
#define ROM_ITEM_TGTGRP_TBL 0x0C1BB5u /* CC/1BB5[sub] = target group -> $1581 -> $960D at confirm. Tonic 0x80 (single
                                        PC), Heal 0x00, Revive 0x03, Lapis 0x81 (all-party). (sec. 1) */
#define ROM_ITEM_AMOUNT_TBL 0x0C05CCu /* CC/05CC: 4-byte item effect records (sub*4); +3 = base, +2 = mult -> amount
                                        = base*mult (shared with the field, menu_itemuse.h ctItemFxAmt) (sec. 4). */
#define ROM_ITEM_ANIM_CFG 0x0D5C26u /* CD/5C26: 7-byte per-consumable PC-anim config (sub*7); +0 = the $9877 anim
                                        selector (sec. 5). Distinct from the PC-tech config CD/45A6 and the
                                        enemy tables CD/5FF0/CD/61F0. */

#endif
