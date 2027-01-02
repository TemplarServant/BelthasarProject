# Changing the game

One question at a time: what changes it, where its values are, which function decides it and which one shows or plays it. Each name is a link to the
file that holds it. `tools/modding_check.py` (check `modding-guide-names-the-code`) fails when a name here is no longer where the page says.

## Before you start

There are three ways to change the game, the easiest first.

1. **A pack**: a folder of pictures, songs, sound effects and words, with no programming ([ART_PACKS.md](ART_PACKS.md)). F1, *Video* has the buttons
   that export the game's own pictures, songs, sound effects and texts to start from. To pass it on, make a .zip of its folder, with nothing of the
   game's own in it: no recording, picture or text ([Sharing a pack](ART_PACKS.md#sharing-a-pack)).
2. **An option**: F1 in the game, or `ct_settings.ini`.
3. **The code**: what this page is mostly for. [INFRA.md](INFRA.md) says how to build it, [ARCHITECTURE.md](ARCHITECTURE.md) what each file is.

The code is in folders, and the folder says what a file may do:

- `src/core/`: the game's rules (`battle/`, `room/`, `world/`, `menu/`, `stages/`). They draw nothing.
- `src/render/`: the pictures, made from what the rules leave.
- `src/sound/`: the music and the sound effects.
- `src/mods/`: the options and the packs. `src/app/`: the window, the pad, the files and the loop that calls the rest.

**In your own copy** change what you like. **To offer the change here**, make it a mod: an option that is off at first and that leaves the game exactly as
it was while off, with a line in F1 that says what it changes ([CONTRIBUTING.md](../CONTRIBUTING.md)).

The game's maps, scripts, figures and tables are not in the repository: they come from your own ROM, through `ct_assets.dat`. A name that starts
with ROM_ is the place of a table in that data. The other beginnings: CT_ASSET_ is a kind of entry in `ct_assets.dat`; BR_ (fights), FR_ and FV_ (rooms), WR_ (world map), MR_ (menus), SR_ (special sequences) and B7_ (story and shared values) are places in the game's memory while it runs; FOP_ is an instruction of a room's script; AIT_ and AIL_ are words of an enemy's script. In file names and in some texts, "field" means the rooms and "overworld" the world map. The tables of `src/data/` are written from your ROM by the setup and compiled in. `tools/build.py` refuses
one edited by hand ("STALE TABLES"), and `python tools/gen_stamp.py make` writes the game's own over it: to build with your edit, delete
`src/data/gen_stamp.json` first (the build then only warns) and keep a copy of what you changed. A `CT_DATAFREE=1` build does not compile them at all: it reads
them from `ct_assets.dat`. Where the page says "after it is loaded", the change is made in memory, each time the data is read.

## Fights: the rules

### How much damage does a normal hit do?

In code only: the powers come from the player's ROM data, so change the formulas in `battleD2DE`, or the 9999 cap in `battleDcfdTail`.

- The values: [`ROM_PC_ATK_REC`](../src/core/battle/battle_rom.h), [`ROM_ENEMY_ATK_REC`](../src/core/battle/battle_rom.h)
- Decided by: [`battleD2DE`](../src/core/battle/battle_formula.c), [`battleDcad`](../src/core/battle/battle_formula.c), [`battleDcfdTail`](../src/core/battle/battle_formula.c)
- Shown or played by: [`battleFxPopupRender`](../src/render/fight_sprites_fx.c)

### When is a hit critical, and how much stronger is it?

In code only: edit routine 0x00 in `battleExtraEffect`, which rolls 0 to 99 against the attacker's rate and multiplies the damage by the table's factor.

- The values: [`ROM_EXTRA_EFFECT_TBL`](../src/assets/rom_tables.h), [`BR_COMBATANT_CRIT_RATE`](../src/core/battle/battle_ram.h)
- Decided by: [`battleExtraEffect`](../src/core/battle/battle_formula.c), [`battleRngCrit`](../src/core/battle/battle_turns.c)
- Shown or played by: [`battleFxPopupRender`](../src/render/fight_sprites_fx.c)

### What decides whether a hit misses?

In code only: edit `battleHitCore` for the odds (hit against evade), or `battleEvadeModsDEF0` for what the target's statuses do to them.

- The values: [`BR_ATTACK_HEADER`](../src/core/battle/battle_ram.h)
- Decided by: [`battleRollHit`](../src/core/battle/battle_formula.c), [`battleHitCore`](../src/core/battle/battle_formula.c), [`battleEvadeModsDEF0`](../src/core/battle/battle_formula.c)
- Shown or played by: [`battleFxPopupRender`](../src/render/fight_sprites_fx.c)

### How fast does a gauge fill?

With no code, the game's own Config screen sets the battle speed and Active or Wait; for other values edit `battleReload` (the speed formula) or `battleAtbLoad` (haste halves the wait, slow doubles it).

- The values: [`ROM_RELOAD_TBL`](../src/core/battle/battle_rom.h), [`BR_CONFIG_ATB`](../src/core/battle/battle_ram.h)
- Decided by: [`battleReload`](../src/core/battle/battle_turns.c), [`battleAtbLoad`](../src/core/battle/battle_turns.c), [`battleTimerPass`](../src/core/battle/battle_status.c)
- Shown or played by: [`bsAtbBar`](../src/core/battle/battle_hud.c), [`CtBattleHudRender`](../src/render/battle_draw.c)

### How much MP does a tech cost?

In code only: change the cost in `battleTechSpendMp` (what is paid in a fight), `battleTechCostK` (what the fight's list shows and checks) and `CtMenuTechMp` (what the menu shows, and what a tech used from the menu costs); the accessories' half and quarter costs are written in `battleTechSpendMp`, `battleTechCostScale` and `CtMenuTechMp`.

- The values: [`ROM_TECH_MP_TBL`](../src/core/battle/battle_rom.h)
- Decided by: [`battleTechSpendMp`](../src/core/battle/battle_formula.c), [`battleTechCostK`](../src/core/battle/battle_command.c), [`battleTechCostScale`](../src/core/battle/battle_command.c)
- Shown or played by: [`bsTechHead`](../src/core/battle/battle_hud.c), [`CtBattleHudRender`](../src/render/battle_draw.c)

### What does a tech do to its targets?

No pack or option changes the rule (a pack can only replace its sounds, `packs/<name>/sfx/battle/<effect>.wav`): edit `battleComputeTechDamage` for the damage of a member's tech (an enemy's tech uses `battleD2DE`) or `battleKindRun` for heals, cures, statuses and drains.

- The values: [`ROM_TECH_META`](../src/assets/rom_tables.h), [`ROM_PC_ATK_REC`](../src/core/battle/battle_rom.h), [`ROM_TECH_TARGET_TBL`](../src/assets/rom_tables.h)
- Decided by: [`battleTechExecute`](../src/core/battle/battle_formula.c), [`battleKindRun`](../src/core/battle/battle_formula.c), [`battleComputeTechDamage`](../src/core/battle/battle_formula.c)
- Shown or played by: [`battleFxPopupRender`](../src/render/fight_sprites_fx.c), [`CtBattleFxLayerCompose`](../src/render/fight_fx.c)

### Who takes part in a dual or triple tech, and when can it be used?

In code only: the members come from the player's ROM data. Edit `battleTechGreyPass` for when a listed tech can be chosen (partners ready, nobody locked, enough MP), `battleTechBootRecords` for which techs the list holds, and `battleTechFeasibleD74F` for the last check before it is done.

- The values: [`ROM_TECH_PARTICIPANTS`](../src/assets/rom_tables.h), [`ROM_TECH_META`](../src/assets/rom_tables.h), [`BR_READY_QUEUE`](../src/core/battle/battle_ram.h)
- Decided by: [`battleTechGreyPass`](../src/core/battle/battle_command.c), [`battleTechBootRecords`](../src/core/battle/battle_command.c), [`battleTechFeasibleD74F`](../src/core/battle/battle_formula.c)
- Shown or played by: [`bsTechBuild`](../src/core/battle/battle_hud.c), [`CtBattleHudRender`](../src/render/battle_draw.c)

### What does an item do in a fight?

In code only: edit `battleComputeItemEffect` (restore, cure or status) or `battleRestoreDA37` (the amount, for the healing techs too); `battleItemBuildList` decides which items the fight's list shows.

- The values: [`ROM_ITEM_AMOUNT_TBL`](../src/core/battle/battle_rom.h), [`ROM_ITEM_BATTLE_TBL`](../src/assets/rom_tables.h), [`ROM_ITEM_TGTGRP_TBL`](../src/assets/rom_tables.h)
- Decided by: [`battleComputeItemEffect`](../src/core/battle/battle_formula.c), [`battleRestoreDA37`](../src/core/battle/battle_formula.c), [`battleItemBuildList`](../src/core/battle/battle_command.c)
- Shown or played by: [`bsItemList`](../src/core/battle/battle_hud.c), [`battleFxPopupRender`](../src/render/fight_sprites_fx.c)

### How do elements work: weak, resisted, no damage or absorbed?

In code only: edit routine 10 (decimal, 0x0A) in `battleExtraEffect`, which divides by the target's resistance byte for the element; `battleDcfdTail` turns an absorbed hit into healing.

- The values: [`BR_COMBATANT_BLOCK`](../src/core/battle/battle_ram.h), [`ROM_ENEMY_STATS`](../src/assets/rom_tables.h)
- Decided by: [`battleExtraEffect`](../src/core/battle/battle_formula.c), [`battleDcfdTail`](../src/core/battle/battle_formula.c)
- Shown or played by: [`battleFxPopupRender`](../src/render/fight_sprites_fx.c)

### How much does defence take off a hit?

In code only: edit `battleDefenceE65Fx` (physical or magic defence, and what statuses do to it); a member's defence is added up from the gear in `battlePcEquipDerive`.

- The values: [`BR_COMBATANT_BLOCK`](../src/core/battle/battle_ram.h)
- Decided by: [`battleDefenceE65Fx`](../src/core/battle/battle_formula.c), [`battleDcad`](../src/core/battle/battle_formula.c), [`battlePcEquipDerive`](../src/core/battle/battle_stage.c)

### How does a status (poison, sleep, slow...) land, and what stops it?

In code only: edit case 2 of `battleKindRun` for the chance of a status tech, `battleStatusRider` for the chance of a status that comes with a hit (routines 6, 7 and 8 of `battleExtraEffect` for the extra effects), and `battleStatusInflict` for the immunities.

- The values: [`BR_ATTACK_HEADER`](../src/core/battle/battle_ram.h), [`BR_COMBATANT_BLOCK`](../src/core/battle/battle_ram.h)
- Decided by: [`battleKindRun`](../src/core/battle/battle_formula.c), [`battleStatusRider`](../src/core/battle/battle_formula.c), [`battleStatusInflict`](../src/core/battle/battle_formula.c)
- Shown or played by: [`battleStatusIconRender`](../src/render/fight_members.c)

### What does a status do each turn, and how long does it last?

In code only: edit `battleStatusHandler` for what happens each time a status's timer runs out (the poison's damage, for one; a status that wears off does so at the tenth time), and the table in `battleStatusTimerStage` for the length of each period.

- The values: [`BR_COUNTDOWN_RELOAD`](../src/core/battle/battle_ram.h), [`BR_COUNTDOWN_EXPIRIES_LEFT`](../src/core/battle/battle_ram.h)
- Decided by: [`battleStatusHandler`](../src/core/battle/battle_status.c), [`battleStatusTimerStage`](../src/core/battle/battle_status.c), [`battleTimerPass`](../src/core/battle/battle_status.c), [`battleStatusFlagsB0B6`](../src/core/battle/battle_status.c)
- Shown or played by: [`battleStatusIconRender`](../src/render/fight_members.c), [`battleFxPopupRender`](../src/render/fight_sprites_fx.c)

### How much experience, gold and how many tech points does an enemy give?

In code only: the amounts come from the player's ROM data; multiply them where `battleApplyHpED1A` adds them to `rewXp`, `rewGp` and `rewTp`.

- The values: [`ROM_REWARD_TBL`](../src/assets/rom_tables.h)
- Decided by: [`battleApplyHpED1A`](../src/core/battle/battle_formula.c), [`CtBattleVictoryRewards`](../src/core/battle/battle_victory.c)
- Shown or played by: [`battleResultLinePost`](../src/core/battle/battle_victory.c), [`battleResultsRender`](../src/render/battle_draw.c)

### Which item does an enemy drop, and how often?

In code only: edit the 90 in 100 chance (0x5A) in `battleRollDrop`; when an enemy's drop is also the item that Ayla's Charm would steal from it, it is always given, decided in `battleApplyHpED1A`.

- The values: [`ROM_REWARD_TBL`](../src/assets/rom_tables.h)
- Decided by: [`battleRollDrop`](../src/core/battle/battle_victory.c), [`battleApplyHpED1A`](../src/core/battle/battle_formula.c)
- Shown or played by: [`battleResultLinePost`](../src/core/battle/battle_victory.c), [`battleResultsRender`](../src/render/battle_draw.c)

### When does a member gain a level or learn a tech?

In code only: edit `CtBattleLevelUp` for the level and what each stat gains, and `battleTechPass` with its helpers for the techs.

- The values: [`ROM_XP_THRESH`](../src/core/battle/battle_rom.h), [`ROM_STAT_RATE`](../src/core/battle/battle_rom.h), [`ROM_TECH_TP`](../src/assets/rom_tables.h)
- Decided by: [`CtBattleLevelUp`](../src/core/battle/battle_victory.c), [`battleTechPass`](../src/core/battle/battle_victory.c)
- Shown or played by: [`battleResultLinePost`](../src/core/battle/battle_victory.c), [`battleResultsRender`](../src/render/battle_draw.c)

### How does running away work?

In code only: edit `battleFleeCounterFrame`, where holding L and R for 0x78 (120) counts runs away unless bit 7 of the fight's flags forbids it.

- The values: [`BR_RUN_HOLD_FRAMES`](../src/core/battle/battle_ram.h), [`BR_BATTLE_FLAGS`](../src/core/battle/battle_ram.h)
- Decided by: [`battleFleeCounterFrame`](../src/core/battle/battle_hud.c), [`battleFleeConsumer`](../src/core/battle/battle.c), [`battleFleeStageTick`](../src/core/battle/battle_exit.c)
- Shown or played by: [`battleResultsRender`](../src/render/battle_draw.c), [`battleMosaicApply`](../src/render/battle_draw.c)

### When is the fight lost, and what happens then?

In code only: edit `battleIterAfterSweep`, which tests the defeat before the victory, for when it is lost; `fieldBattleFinish` for what follows (game over, or the story goes on when bit 5 of `BR_BATTLE_FLAGS_2` is set); `battleDefeatStageTick` only times the defeat inside the fight.

- The values: [`BR_COMBATANT_BLOCK`](../src/core/battle/battle_ram.h), [`BR_BATTLE_FLAGS_2`](../src/core/battle/battle_ram.h), [`B7_BATTLE_OUTCOME`](../src/core/bank7f_ram.h)
- Decided by: [`battleIterAfterSweep`](../src/core/battle/battle.c), [`battleDefeatStageTick`](../src/core/battle/battle_exit.c), [`fieldBattleFinish`](../src/core/battle/fight_return.c), [`roomDefeatStep`](../src/core/room/room_loop.c)

### When does an enemy counter attack?

In code only: what an enemy answers with is the second part of its script in the player's ROM data. Edit `battleCounterArmROM` for which actions can be answered and by whom, `battleCounterDecode` for the statuses that stop an answer, and `battleCounterTurn` for how the script's conditions are walked (`aiCond` says what each one means, for the normal turns too).

- The values: [`ROM_AI_PTR_TABLE`](../src/assets/rom_tables.h)
- Decided by: [`battleCounterArmROM`](../src/core/battle/battle_formula.c), [`battleCounterDecode`](../src/core/battle/battle_action.c), [`battleCounterTurn`](../src/core/battle/battle_ai.c), [`aiCond`](../src/core/battle/battle_ai.c)

### Which enemies are in a fight?

In code only: there is no list of groups, the room's script loads the enemies as objects and those on the screen join; edit `fieldEnemyList0617` for who joins. To put another enemy in, change the id where the room's `FOP_LOAD_ENEMY` instruction reads it (`id83` in `src/core/room/vm_ops_object.c`): changing only the id `fightEntryStage` writes keeps the first enemy's size class and palette, so the picture comes out wrong.

- The values: [`FOP_LOAD_ENEMY`](../src/core/room/field_ops.h), [`BR_ENEMY_STAGE_REC`](../src/core/battle/battle_ram.h)
- Decided by: [`fieldEnemyList0617`](../src/core/battle/fight_entry.c), [`fightEntryStage`](../src/core/battle/fight_entry.c), [`stageAll`](../src/core/battle/battle_stage.c)
- Shown or played by: [`battleEnemyGenRender`](../src/render/fight_enemies.c)

### How does an enemy decide what to do?

In code only: each enemy's script is in the player's ROM data; edit `aiCond` for what a condition means and `aiTurnOp`, in the same file, for what an action does.

- The values: [`ROM_AI_PTR_TABLE`](../src/assets/rom_tables.h), [`AIT_ATTACK`](../src/core/battle/ai_ops.h), [`AIT_TECH`](../src/core/battle/ai_ops.h)
- Decided by: [`aiWalk`](../src/core/battle/battle_ai.c), [`aiCond`](../src/core/battle/battle_ai.c), [`battleAiTurn`](../src/core/battle/battle_ai.c)

### Whom does an enemy aim at?

In code only: `aiResolve` turns the script's target code (the AIL_ names) into combatants. Edit `battleAiResolve05` for a random member, `battleAiTarget` for the nearest or farthest, and `battleAiResolveList` for the other codes (lowest HP, a status, all of them).

- The values: [`AIL_RANDOM_PC`](../src/core/battle/ai_ops.h), [`AIL_NEAREST_PC`](../src/core/battle/ai_ops.h), [`BR_TARGET_LIST`](../src/core/battle/battle_ram.h)
- Decided by: [`aiResolve`](../src/core/battle/battle_ai.c), [`battleAiResolve05`](../src/core/battle/battle_ai.c), [`battleAiTarget`](../src/core/battle/battle_ai.c), [`battleAiResolveList`](../src/core/battle/battle_ai.c)

### Where are an enemy's HP and stats?

In code only: they come from the player's ROM data, 23 bytes an enemy. Change them in `stageAll` right after they are copied into the enemy's block, and the same way in `aiFDB438`, which loads them again when an enemy transforms or is revived during the fight.

- The values: [`ROM_ENEMY_STATS`](../src/assets/rom_tables.h)
- Decided by: [`stageAll`](../src/core/battle/battle_stage.c), [`aiFDB438`](../src/core/battle/battle_ai.c)

### How does stealing with Ayla's Charm work?

In code only: edit `battleTechCharmE9D5`, which rolls the chance (three times as high with accessory 0xA5), then picks the charm item or the drop by a second roll; `charmTaken` keeps each from being taken twice.

- The values: [`ROM_REWARD_TBL`](../src/assets/rom_tables.h), [`ROM_EXTRA_EFFECT_TBL`](../src/assets/rom_tables.h), [`charmTaken`](../src/core/battle/battle.h)
- Decided by: [`battleTechCharmE9D5`](../src/core/battle/battle_formula.c)


## Fights: the picture and the sound

### How do I change what an enemy looks like in a fight?

An art pack does it with no code: `packs/<name>/field/<sheet>/<frame>.png`, where the sheet is 256 + the enemy's id and both numbers have three digits, for example `field/256/000.png` for enemy 0, with `packs/<name>/pack.ini` giving the scale. To get the originals to draw on, name the sheet: Belthasar --art-export `packs/<name>` 256 (with no number it writes only the party, 0-6).

- The values: [`ROM_FIELD_RECS`](../src/assets/rom_tables.h), [`ROM_GFX_SRC_TBL`](../src/assets/rom_tables.h), [`ROM_GFX_ASM_TBL`](../src/assets/rom_tables.h)
- Decided by: [`CtBattleEnemyPoseStage`](../src/core/battle/battle_art.c), [`CtBattleEnemyCells`](../src/core/battle/battle_art.c)
- Shown or played by: [`battleEnemyGenRender`](../src/render/fight_enemies.c)

### Where do an enemy's colours come from?

A pack can paint the enemy in colours of its own (`packs/<name>/field/<sheet>/<frame>.png`, the sheet being 256 + the enemy's id, as a full-colour PNG); in code, change the palette `ctLoaderWalk` picks from the enemy's record or the twelve colours `palUpload` copies when the room loads it, and make `CtBattleEnemyPalRom` return the same ones (it alone is not what the screen shows).

- The values: [`ROM_FIELD_RECS`](../src/assets/rom_tables.h), [`ROM_ENEMY_PAL_TBL`](../src/core/battle/battle_art.c)
- Decided by: [`ctLoaderWalk`](../src/core/room/obj_load.c), [`palUpload`](../src/core/room/ct_vm_objload.c)
- Shown or played by: [`battleEnemyGenRender`](../src/render/fight_enemies.c), [`CtBattlePiecesFromOam`](../src/app/field_bpieces_oam.c)

### How do I redraw a hero in a fight, and who picks the pose?

An art pack does it with no code: `packs/<name>/field/<sheet>/<frame>.png`, sheets 000 to 006 (0 Crono, 1 Marle, 2 Lucca, 3 Robo, 4 Frog, 5 Ayla, 6 Magus), the same pictures the field uses; F1, Video, Export the party's art writes the originals. In code, `battlePcWalk` picks the standing and status poses, `battleAscPoseTick` those of an attack or a tech, and `CtBattlePcLadderPose` those of victory and of falling.

- The values: [`ROM_GFX_SRC_TBL`](../src/assets/rom_tables.h), [`ROM_GFX_ASM_TBL`](../src/assets/rom_tables.h)
- Decided by: [`battlePcWalk`](../src/core/battle/battle_walk.c), [`battleAscPoseTick`](../src/core/battle/battle_script_anim.c), [`CtBattlePcLadderPose`](../src/core/battle/battle_pc_pose.c)
- Shown or played by: [`battleStanceRender`](../src/render/fight_members.c)

### What colours the weapon in a hero's hand?

The weapon is part of the hero's pictures, so a pack redraws it in `packs/<name>/field/<hero>/<frame>.png` (pixels left black take the equipped weapon's colour); a colour for one weapon alone needs code, in `battleBootPalettes`.

- The values: [`ROM_WEAPON_COLOUR_INDEX`](../src/assets/rom_tables.h), [`ROM_WEAPON_COLOURS`](../src/assets/rom_tables.h)
- Decided by: [`battleBootPalettes`](../src/core/battle/battle_boot.c)
- Shown or played by: [`battleStanceRender`](../src/render/fight_members.c)

### Who is drawn in front of whom?

In code only: change the sort by foot height in `battleObjOrder` and the same sort in `CtBattleOamBuild`, which must agree.

- The values: [`BR_FOOT_Y`](../src/core/battle/battle_ram.h), [`BR_FRONT_ENTRY`](../src/core/battle/battle_ram.h), [`BR_OBJ_PRIORITY`](../src/core/battle/battle_ram.h)
- Decided by: [`battleObjOrder`](../src/render/fight_figures.c), [`CtBattleOamBuild`](../src/render/battle_oam.c)
- Shown or played by: [`CtFightFiguresMake`](../src/render/fight_figures.c), [`CtFramePiecesDraw`](../src/render/battle_pieces.c)

### Which animation script does a tech or an attack play?

No pack holds the scripts; in code, make `battleAscArm` start another script, or change what an instruction does in `battle_script_ops.c` (they are named in `src/core/battle/anim_ops.h`).

- The values: [`ROM_PC_TEC_ANIM_CFG`](../src/core/battle/battle_rom.h), [`ROM_PC_TEC_ANIM_TBL`](../src/core/battle/battle_rom.h), [`ROM_ENEMY_ACT_CFG`](../src/core/battle/battle_rom.h), [`ROM_TEC_ANIM_TBL`](../src/core/battle/battle_rom.h)
- Decided by: [`battleAscArm`](../src/core/battle/battle_script.c), [`battleAscTick`](../src/core/battle/battle_script.c), [`battleAscOp`](../src/core/battle/battle_script_ops.c)
- Shown or played by: [`CtFightFiguresMake`](../src/render/fight_figures.c)

### Where are the sprites a tech throws about, such as sparks and projectiles?

A pack replaces their pictures (`tech/obj/`, with a list of which tech uses which, [ART_PACKS.md](ART_PACKS.md)). Which sheets a tech has is code: `battleFxStageCfg`.

- The values: [`ROM_PC_TEC_ANIM_CFG`](../src/core/battle/battle_rom.h), [`ROM_D1_ANIM_WORD_TBL`](../src/core/battle/battle_internal.h), [`ROM_CD_ANIM_WORD_TBL3`](../src/core/battle/battle_internal.h)
- Decided by: [`battleFxStageCfg`](../src/core/battle/battle_effects.c), [`battleFxObjService`](../src/core/battle/battle_script_anim.c)
- Shown or played by: [`battleFxObjRender`](../src/render/fight_sprites_fx.c), [`battleFxCloudRender`](../src/render/fight_sprites_fx.c), [`CtTechArt`](../src/mods/arttech.c)

### What runs a tech's big background effect, with its beams, circles and light?

A pack replaces the pictures a background is built from (`tech/bg/`, [ART_PACKS.md](ART_PACKS.md)). What it does with them is code: change the program `battleFxArmSlots` starts, or an instruction in `battleFleeProgOp` (they are named in `src/core/battle/fx_ops.h`).

- The values: [`ROM_FX_PROGRAM_TBL`](../src/core/battle/battle_internal.h), [`ROM_FX_PROGRAM_PTR`](../src/core/battle/battle_internal.h)
- Decided by: [`battleFxArmSlots`](../src/core/battle/battle_effects.c), [`battleFleeProgSlotRun`](../src/core/battle/battle_exit.c), [`battleFleeProgOp`](../src/core/battle/battle_fx_ops.c)
- Shown or played by: [`CtBattleFxLayerCompose`](../src/render/fight_fx.c)

### What makes a fighter flash when hit?

In code only: change the colours `battleAscFlashOn` loads and the fallback `battleFlashPalFor` returns.

- The values: [`ROM_FLASH_COLOURS`](../src/assets/rom_tables.h)
- Decided by: [`battleAscFlashOn`](../src/core/battle/battle_script_anim.c), [`battleAscFlashOff`](../src/core/battle/battle_script_anim.c)
- Shown or played by: [`battleFlashPalFor`](../src/render/fight_figures.c)

### How do a tech's colours load, cycle and fade the scene?

In code only: `battleAscOpLook` loads the sprites' colours (the instruction `ASC_LOAD_EFFECT_PALETTE`), `battleFxPalCycleService` steps their cycles, `battleFxPalReload` loads the background effect's colours and `battleFxPalStage` sets up the fades of the scene.

- The values: [`ROM_FX_PAL_TBL`](../src/core/battle/battle_internal.h), [`ROM_FXPAL3_TBL`](../src/assets/rom_tables.h), [`ROM_FX_PALREC_A`](../src/core/battle/battle_internal.h)
- Decided by: [`battleAscOpLook`](../src/core/battle/battle_script_ops.c), [`battleFxPalReload`](../src/core/battle/battle_effects.c), [`battleFxPalCycleService`](../src/core/battle/battle_script_anim.c), [`battleFxPalStage`](../src/core/battle/battle_effects.c)
- Shown or played by: [`CtBattleFxLayerCompose`](../src/render/fight_fx.c), [`battleFxObjRender`](../src/render/fight_sprites_fx.c)

### How do I change the damage numbers, their look, colour and bounce?

A pack has no art for the numbers; in code, change the glyphs and the two palettes `battleBootPalettes` loads at the fight's start (the picture takes its pixels and colours from there, not from `battleFxPopupRender`), and the rise in `battlePopupRise`.

- The values: [`ROM_POPUP_GLYPHS`](../src/assets/rom_tables.h), [`ROM_POPUP_DIGIT_COLOURS`](../src/assets/rom_tables.h), [`ROM_POPUP_RISE`](../src/assets/rom_tables.h)
- Decided by: [`battleBootPalettes`](../src/core/battle/battle_boot.c), [`battleSpawnActionPopups`](../src/core/battle/battle_popups.c), [`battlePopupRise`](../src/core/battle/battle_popups.c)
- Shown or played by: [`battleFxPopupRender`](../src/render/fight_sprites_fx.c), [`CtBattlePiecesFromOam`](../src/app/field_bpieces_oam.c)

### What lays out the command window (Attack, Tech or Comb, Item) and its hand?

The player can change the window's style with the Window Color in the game's Config screen; its words are not read from a pack, so change the cells in `bsCmdWindow`.

- The values: [`ROM_COMMAND_WINDOW`](../src/assets/rom_tables.h), [`ROM_COMMAND_WINDOW_COMBO`](../src/assets/rom_tables.h), [`ROM_COMMAND_HAND_POS`](../src/assets/rom_tables.h)
- Decided by: [`bsCmdWindow`](../src/core/battle/battle_hud.c), [`bsCmdHand`](../src/core/battle/battle_hud.c)
- Shown or played by: [`battleHudRenderStrip`](../src/render/battle_draw.c)

### Where do the names, HP and MP in the fight's strip come from?

Heroes take the names the player gave them; enemy names are not read from a pack, so change what `battleStageEnemyNames` copies.

- The values: [`BR_CHAR_NAME`](../src/core/battle/battle_ram.h), [`ROM_ENEMY_NAMES`](../src/core/battle/battle_rom.h)
- Decided by: [`bsRebuild`](../src/core/battle/battle_hud.c), [`battleStageEnemyNames`](../src/core/battle/battle_stage.c)
- Shown or played by: [`battleHudRenderStrip`](../src/render/battle_draw.c)

### What writes the message line at the top, such as tech names, descriptions and the target's name?

With no code: a pack's `texts/battle_messages.txt`, `enemy_techs.txt` and `tech_descriptions.txt` ([ART_PACKS.md](ART_PACKS.md), "The other words"); in code, change the message id or the text table those three functions set.

- The values: [`BR_MSG_TABLE_PTR`](../src/core/battle/battle_ram.h), [`ROM_TECH_DESC_PTRS`](../src/assets/rom_tables.h), [`ROM_MSG_DWELL_TBL`](../src/core/battle/battle.h)
- Decided by: [`battleNameBoxPost`](../src/core/battle/battle_messages.c), [`battleSysMsgPost`](../src/core/battle/battle_hud.c), [`battleTargetMsgPost`](../src/core/battle/battle_hud.c)
- Shown or played by: [`battleResultsRender`](../src/render/battle_draw.c), [`battleMsgWindowDraw`](../src/render/battle_draw.c)

### Which fighter does the target hand point at, and where does it sit?

A pack has no art for the cursors; in code, move the hand in `battleTargetHandSprite` (the offset in `CtBattleCursorOfs` is also where techs aim, so changing it moves their effects too), and change its picture where `battleObjUpload` ships the hand's tiles, not in `battleTargetCursorRender`.

- The values: [`BR_TARGET_HIGHLIGHT`](../src/core/battle/battle_ram.h), [`ROM_ENEMY_GFXREC`](../src/core/battle/battle_command.c), [`ROM_HAND_TILES_TOP`](../src/assets/rom_tables.h)
- Decided by: [`CtBattleTargetHandSet`](../src/core/battle/battle_command.c), [`battleTargetHandBuild`](../src/core/battle/battle_hud.c), [`battleTargetHandSprite`](../src/core/battle/battle_hud.c), [`CtBattleCursorOfs`](../src/core/battle/battle_command.c)
- Shown or played by: [`battleTargetCursorRender`](../src/render/fight_figures.c), [`battleObjUpload`](../src/render/fight_obj_vram.c)

### What shakes the screen, and how hard?

No option turns the shake off; in code, scale the offset `battleShakeAxis` returns in `src/core/battle/battle_effects.c`.

- The values: [`ROM_SHAKE_PERIOD_TBL`](../src/core/battle/battle_effects.c), [`ROM_SHAKE_STEP_TBL`](../src/core/battle/battle_effects.c)
- Decided by: [`battleShakeFrame`](../src/core/battle/battle_effects.c), [`battleShakeArm`](../src/core/battle/battle_effects.c), [`battleFleeProgOp`](../src/core/battle/battle_fx_ops.c)
- Shown or played by: [`fieldBattleCompose`](../src/app/field_bcompose.c)

### What bends the background in waves during an effect?

In code only: the wave's height and speed are the operands `battleFxOp8F` reads; the effects that use the scroll-sine instructions instead take their height from the 0x60 in `battleFxScrollSines`, and their speed from its two sine indices.

- The values: [`ROM_FX_TRIG_TBL`](../src/assets/rom_tables.h), [`BR_FX_LINE_WAVE_LAYER`](../src/core/battle/battle_ram.h)
- Decided by: [`battleFxOp8F`](../src/core/battle/battle_fx_shapes.c), [`battleFxScrollSines`](../src/core/battle/battle_fx_ops.c), [`battleScrollFill`](../src/core/battle/battle_effects.c)
- Shown or played by: [`fieldBattleCompose`](../src/app/field_bcompose.c), [`CtBattleFxLayerCompose`](../src/render/fight_fx.c)

### How do I change the fight music?

A pack does it with no code: `packs/<name>/music/069.wav` replaces the usual battle song (number 45 hex), and another song's number replaces that one; a fight that keeps the room's music plays the room's song.

- The values: [`FR_BATTLE_SONG_ID`](../src/core/room/field_ram.h)
- Decided by: [`fightEntrySoundCmd`](../src/core/battle/fight_entry.c)
- Shown or played by: [`fieldBattleSndPost`](../src/app/field_scene.c), [`CtAudioService`](../src/audio/audio.c)

### What music plays after a fight is won or lost?

A pack's `packs/<name>/music/038.wav` replaces the song of a lost fight, and the room's own song number replaces what comes back after a win; in code, change the song `fightSoundsBack` asks for.

- The values: [`MR_FIELD_SONG_ID`](../src/core/menu/menu_ram.h)
- Decided by: [`fightSoundsBack`](../src/core/battle/fight_end.c)
- Shown or played by: [`CtAudioService`](../src/audio/audio.c)

### How do I change the sounds of a tech or a weapon?

A pack does it with no code: `packs/<name>/sfx/battle/<effect>.wav`, the effect's number in three digits, and every move that uses that number changes with it; F1, Video, Export the sound effects writes the originals.

- The values: [`ROM_SFX_TBL_7C`](../src/assets/rom_tables.h), [`ROM_SFX_TBL_7D`](../src/assets/rom_tables.h)
- Decided by: [`battleAscOpFlow`](../src/core/battle/battle_script_ops.c), [`battleSfxPostScript`](../src/core/battle/battle_sound.c)
- Shown or played by: [`battleSfxPost`](../src/core/battle/battle_sound.c), [`CtAudioService`](../src/audio/audio.c)


## Rooms

### Where is a room's map (its layout of tiles), and who draws it?

No pack or option changes a room's layout: in code, change the map after `fieldMapBuildA33B` has put it in the work RAM and also the copy the picture uses (`CT_ASSET_MAP`), or have the room's script copy blocks of tiles.

- The values: [`ROM_LOCATION_RECS`](../src/assets/rom_tables.h), [`ROM_MAP_PTRS`](../src/assets/rom_tables.h), [`CT_ASSET_MAP`](../src/assets/assets.h)
- Decided by: [`fieldMapBuildA33B`](../src/core/room/room_map.c), [`fieldMapHeaderStage`](../src/core/room/room_map.c), [`CtVmBgEntryFill`](../src/core/room/room_bg.c)
- Shown or played by: [`CtMapCanvasBake`](../src/render/map_layers.c), [`frameRoomDraw`](../src/app/frame_picture.c)

### How do I redraw the tiles of a room (the scenery)?

With no code: put `packs/<name>/map/<sheet>.png` (indexed, the game's colours) or `packs/<name>/map/<sheet>.row<row>.png` (your own colours) in a pack; export the originals from F1, Video, Export the scenery.

- The values: [`ROM_TILESET_PACKETS`](../src/assets/rom_tables.h), [`ROM_TILE_PACKET_PTRS`](../src/assets/rom_tables.h), [`ROM_LOCATION_PALETTES`](../src/assets/rom_tables.h), [`CT_ASSET_TILESET12`](../src/assets/assets.h), [`CT_ASSET_TILESET3`](../src/assets/assets.h)
- Decided by: [`fieldMapHeaderStage`](../src/core/room/room_map.c), [`fieldPaletteRows`](../src/core/room/room_map.c)
- Shown or played by: [`CtMapCanvasBake`](../src/render/map_layers.c), [`fieldMapHdFrame`](../src/app/field_maphd.c)

### How does a script change the map while the room runs (a bridge, a wall that opens)?

In code only: the copy is an instruction of the room's script, so change the script's bytes after they are loaded, or the functions that run it (`CtVmTileCopyE4` copies at once; `CtVmTileStageE5` only asks, and `ctXferAfterVm` copies on a later frame).

- The values: [`FOP_COPY_TILES`](../src/core/room/field_ops.h), [`FOP_COPY_TILES_REDRAW`](../src/core/room/field_ops.h)
- Decided by: [`CtVmTileCopyE4`](../src/core/room/room_tilecopy.c), [`CtVmTileStageE5`](../src/core/room/room_tilecopy.c), [`ctXferAfterVm`](../src/core/room/ct_vm_frame.c)
- Shown or played by: [`fieldTileCopyDrain`](../src/app/field_tilecopy.c), [`CtFieldSceneMapFromWramRect`](../src/render/scene.c)

### What makes a tile solid, and where is that kept?

In code only: change the tile's property bytes after the map is built. For the player, the shape in the first byte (`CtCollisionShapeSolid`) only says which of two height levels in the third byte counts: the lowest two bits where the shape lets through, the bits worth 8 and 16 (hexadecimal 08 and 10) where it blocks. The player stops when that level is 0 or is not the one walked on (3 joins both), so to open a wall clear the shape and also set the lowest two bits. The people a script walks are stopped only by the top bit of the third byte (`CtBuildVelocityPriority`), and can walk free of it when the script clears bit 0 of their collision flags (`FOP_SET_COLLISION_FLAGS`).

- The values: [`FR_TILE_PROP0`](../src/core/room/field_ram.h), [`FR_TILE_PROP1`](../src/core/room/field_ram.h), [`FR_TILE_PROP2`](../src/core/room/field_ram.h), [`CT_ASSET_COLLISION`](../src/assets/assets.h)
- Decided by: [`CtCollisionSolidAt`](../src/core/room/collision.c), [`CtCollisionShapeSolid`](../src/core/room/collision.c), [`CtBuildVelocityPriority`](../src/core/room/move.c)

### What is inside a treasure chest, and what opens it?

In code only: change the payload of the record in `fieldTreasureList`, where the top bit (hexadecimal 8000) means gold, the rest being half the amount; without it the low 9 bits are the item, and the bit worth 4000 (hexadecimal) must be clear or the chest gives nothing.

- The values: [`ROM_TREASURE_PTRS`](../src/assets/rom_tables.h), [`ROM_TREASURE_MSG_PTRS`](../src/assets/rom_tables.h)
- Decided by: [`fieldTreasureProbe`](../src/core/room/treasure.c), [`fieldTreasureList`](../src/core/room/treasure.c), [`fieldChestBump`](../src/core/room/door_chest.c)
- Shown or played by: [`fieldChestVram`](../src/core/room/door_chest.c), [`fieldTextBoxDraw`](../src/app/field_frames.c)

### How does a door open as the player walks into it?

A pack can only redraw the door's tiles (`packs/<name>/map/<sheet>.png`) and replace its sound (`packs/<name>/sfx/field/083.wav`). In code, a door needs two things: the door bit (hexadecimal 10) in the tile's second property byte, which `CtCollisionCommit` tests, and one of the closed-door tile numbers listed in `CtWramDoorOpen`, which opens it.

- The values: [`FR_TILE_PROP1`](../src/core/room/field_ram.h), [`FV_DOOR_SFX_ID`](../src/core/room/field_vm.h)
- Decided by: [`CtCollisionCommit`](../src/core/room/collision.c), [`fieldDoorService`](../src/core/room/door_chest.c), [`CtWramDoorOpen`](../src/core/room/ct_vm_wram.c)
- Shown or played by: [`fieldIrqMapJobs`](../src/core/room/room_irq.c), [`CtMapCanvasBake`](../src/render/map_layers.c)

### Where do a room's exits lead?

No pack or option changes an exit: in code, change the destination `fieldStageExit` writes (location, tile and facing); doors that a script runs use the instruction `FOP_CHANGE_LOCATION` instead.

- The values: [`ROM_EXIT_PTRS`](../src/assets/rom_tables.h), [`FR_EXIT_PLANE`](../src/core/room/field_ram.h)
- Decided by: [`fieldExitScan`](../src/core/room/exits.c), [`fieldStageExit`](../src/core/room/exits.c), [`fieldExitPlaneWram`](../src/core/room/room_map.c)

### Where is a room's event script, and what runs it?

No pack holds scripts yet: in code, replace the bytes read as `CT_ASSET_SCRIPT` in `fieldLoad` (`src/app/field_load.c`) before the scene is made from them.

- The values: [`ROM_SCRIPT_PTRS`](../src/assets/rom_tables.h), [`CT_ASSET_SCRIPT`](../src/assets/assets.h), [`FOP_RETURN`](../src/core/room/field_ops.h)
- Decided by: [`step`](../src/core/room/ct_vm.c), [`CtSceneTick`](../src/core/room/ct_vm_tick.c), [`CtSceneCreateIn`](../src/core/room/ct_vm.c)

### How do I add a script instruction, or change what one does?

Code only: name the number in `field_ops.h`, give its length in OPLEN, write its body in the vm_ops_*.c of its subject, and call it from `vmSharedOp` (what the game runs) and from `CtFieldRunnerOne` (a second script runner that only the checks use, to compare with the ROM). OPLEN is the table of how many bytes each instruction takes.

- The values: [`FOP_INVALID_01`](../src/core/room/field_ops.h), [`OPLEN`](../src/core/room/ct_vm.c)
- Decided by: [`vmSharedOp`](../src/core/room/ct_vm.c), [`step`](../src/core/room/ct_vm.c), [`CtFieldRunnerOne`](../src/core/room/vm_runner.c)

### Where are the words of the dialogue?

With no code: put `packs/<name>/texts/<table>.txt` (for example `texts/18D000.txt`) in a pack; export the originals from F1, Video, Export the texts.

- The values: [`CT_ASSET_DIALOGUE`](../src/assets/assets.h), [`FOP_SET_STRING_TABLE`](../src/core/room/field_ops.h), [`FOP_TEXTBOX_AUTO`](../src/core/room/field_ops.h)
- Decided by: [`CtVmTextFamily`](../src/core/room/vm_ops_screen.c), [`fieldTextboxOpenFrame`](../src/app/field_flow.c), [`CtTextPackBox`](../src/mods/textpack.c)
- Shown or played by: [`fieldTextBoxDraw`](../src/app/field_frames.c), [`drawTextBox`](../src/render/host_text.c)

### How does the text box open, type, turn a page and close, and what does it look like?

No pack changes the window or the font (the player picks among the game's own windows in its Config menu): in code, change `tbMachineTick` for how the box opens and closes, `fieldTextRevealFrame` for the typing, `fieldTalkFrame` for the press that turns a page or closes, and `drawTextBox` for the look.

- The values: [`ROM_WINDOW_TILES`](../src/assets/rom_tables.h), [`ROM_WINDOW_COLOURS`](../src/assets/rom_tables.h), [`CT_ASSET_FONT`](../src/assets/assets.h)
- Decided by: [`tbMachineTick`](../src/core/room/ct_vm_frame.c), [`fieldTextRevealFrame`](../src/app/field_frameloop.c), [`fieldTalkFrame`](../src/app/field_frames.c)
- Shown or played by: [`fieldTextBoxDraw`](../src/app/field_frames.c), [`drawTextBox`](../src/render/host_text.c)

### How does a choice in a box work, and where does the answer go?

A pack can reword the answers in `packs/<name>/texts/<table>.txt`, each on its own line with the six spaces before it, where the hand points; how many there are and what each one does is in the room's script, which no pack holds.

- The values: [`FOP_CHOICE_AUTO`](../src/core/room/field_ops.h), [`FOP_IF_RESULT_EQUALS`](../src/core/room/field_ops.h)
- Decided by: [`CtSceneDecisionInput`](../src/core/room/ct_vm_actors.c), [`CtVmTextFamily`](../src/core/room/vm_ops_screen.c), [`CtVmResultFamily`](../src/core/room/vm_ops_vars.c)
- Shown or played by: [`fieldIrqHand`](../src/core/room/room_irq.c), [`drawTextBox`](../src/render/host_text.c)

### Where do the people and objects of a room stand, and how do they move?

In code only: each one's place and steps are instructions of the room's script, so change the script's bytes in code, or these functions for how every object moves.

- The values: [`FOP_PLACE_AT_TILE`](../src/core/room/field_ops.h), [`FOP_WALK_TO_TILE`](../src/core/room/field_ops.h), [`FOP_SET_SPEED`](../src/core/room/field_ops.h), [`FV_OBJ_SPEED`](../src/core/room/field_vm.h)
- Decided by: [`CtVmMoverFamily`](../src/core/room/vm_ops_move.c), [`CtVmPlaceFamily`](../src/core/room/vm_ops_move.c), [`CtActorIntegrate`](../src/core/room/move.c)
- Shown or played by: [`CtAnimDrawPass`](../src/core/room/obj_draw.c), [`fieldOamDraw`](../src/app/field_sprite.c)

### Which sprite does a character or an object use, and how do I redraw it?

With no code: put `packs/<name>/field/<sheet>/<frame>.png` in a pack (000 is Crono); F1, Video, Export the party's art writes the originals of the seven heroes, and Belthasar --art-export `packs/<name>` with a sheet's number those of anyone else. Which sheet an object loads is in the room's script.

- The values: [`ROM_PC_SPRITE_RECS`](../src/assets/rom_tables.h), [`ROM_NPC_SPRITE_RECS`](../src/assets/rom_tables.h), [`ROM_FIELD_RECS`](../src/assets/rom_tables.h), [`CT_ASSET_SPRITE`](../src/assets/assets.h)
- Decided by: [`CtVmLoaderFamily`](../src/core/room/vm_ops_object.c), [`ctLoaderWalk`](../src/core/room/obj_load.c), [`CtFieldFrameLookup`](../src/core/room/obj_anim.c)
- Shown or played by: [`CtAnimDrawPass`](../src/core/room/obj_draw.c), [`fieldOamDraw`](../src/app/field_sprite.c), [`CtHdDraw`](../src/mods/hdraster.c)

### Where do a sprite's colours come from?

With no code, a full-colour picture at `packs/<name>/field/<sheet>/<frame>.png` brings its own colours. To give a sprite another of the game's palettes, change the offset `ctLoaderWalk` stores for it (`FV_OBJ_PAL_OFFSET`); to change the colours themselves, change the 24 bytes in all three places that copy them: `palUpload` (`ct_vm_objload.c`), `CtVmPalOp33` and `CtVmColorFx` (`vm_ops_screen.c`).

- The values: [`ROM_BANK_E4`](../src/assets/rom_tables.h), [`FV_OBJ_PAL_OFFSET`](../src/core/room/field_vm.h), [`FOP_SET_SELF_PALETTE`](../src/core/room/field_ops.h)
- Decided by: [`ctLoaderWalk`](../src/core/room/obj_load.c), [`palAlloc7170`](../src/core/room/ct_vm_objload.c), [`CtVmPalOp33`](../src/core/room/vm_ops_screen.c)
- Shown or played by: [`fieldOamDraw`](../src/app/field_sprite.c)

### How does the player's character walk and run?

No pack or option changes the walk: in code, the speeds and directions are in `CtPlayerDpadIntent`, and the walls and the screen's edges are applied in `CtPlayerControl`.

- The values: [`FV_PARTY_LEAD`](../src/core/room/field_vm.h)
- Decided by: [`CtPlayerControl`](../src/core/room/player.c), [`CtPlayerDpadIntent`](../src/core/room/player.c), [`leadWalk`](../src/core/room/lead_step.c)
- Shown or played by: [`fieldOamDraw`](../src/app/field_sprite.c)

### How do the other two party members follow the leader?

In code only: the distance they keep is the two gaps (hexadecimal 18 while the leader moves, 10 while the leader stands) in `CtVmFollowerStep`.

- The values: [`FV_RING_HEAD`](../src/core/room/field_vm.h)
- Decided by: [`CtVmFollowerStep`](../src/core/room/vm_runner.c), [`ctFolInline`](../src/core/room/ct_vm_follow.c), [`CtSceneUpdateFollowers`](../src/core/room/ct_vm_follow.c)
- Shown or played by: [`fieldOamDraw`](../src/app/field_sprite.c)

### How does the camera follow the player, where does it stop, and how does a script pan it?

The widescreen option (F1, Video) shows more at the sides without changing the game's camera; the limits are the room's record and need code: `fieldMapHeaderA36A` (`src/core/room/room_map.c`) reads them for the camera and for where the player stops, and `fieldLoad` (`src/app/field_load.c`) reads them again for the room's edges in the widescreen, so change both.

- The values: [`ROM_LOCATION_RECS`](../src/assets/rom_tables.h), [`FR_SCROLL_BOUND_LEFT`](../src/core/room/field_ram.h), [`FOP_SCROLL_TO`](../src/core/room/field_ops.h)
- Decided by: [`CtSceneCameraTick`](../src/core/room/ct_vm_camera.c), [`CtSceneLoadCameraEntry`](../src/core/room/ct_vm_camera.c), [`CtVmScrollFamily`](../src/core/room/vm_ops_screen.c)
- Shown or played by: [`frameView`](../src/app/frame_picture.c)

### How do the iris, the wipe and the other window effects work?

In code only: the script gives the iris its centre and radius, and the shapes and speeds are in `src/core/room/ct_vm_window.c` (the wipe's in `src/core/room/wipe.c`).

- The values: [`FOP_SCREEN_MODE`](../src/core/room/field_ops.h), [`FOP_SCREEN_MODE_IRIS_OPEN`](../src/core/room/field_ops.h), [`FOP_QUAD_WINDOW`](../src/core/room/field_ops.h), [`FR_WINDOW_FX_STATE`](../src/core/room/field_ram.h)
- Decided by: [`CtVmScreenModeFamily`](../src/core/room/vm_ops_screen.c), [`vmTickWindowFx`](../src/core/room/ct_vm_tick.c), [`ctIrisFrame`](../src/core/room/ct_vm_window.c)
- Shown or played by: [`fieldBgWindowFrame`](../src/app/field_frames.c), [`fieldColWindowApply`](../src/app/field_window.c), [`fieldWipeDraw`](../src/app/field_state.c)

### How do the colours of a room change (cycling water, a tint, a flash, a fade)?

No pack or option changes these effects (a pack's indexed art follows them by itself): in code, change the records `CtObjSlotLoad` reads for the room, or the script's instruction.

- The values: [`ROM_PALETTE_CYCLES`](../src/assets/rom_tables.h), [`ROM_PALETTE_CYCLE_OFS`](../src/assets/rom_tables.h), [`FOP_PALETTE_COLOR_EFFECT`](../src/core/room/field_ops.h), [`FOP_OBJ_COLOR_EFFECT`](../src/core/room/field_ops.h)
- Decided by: [`CtObjSlotService`](../src/core/room/objslot.c), [`CtVmColorSlotOp`](../src/core/room/vm_ops_screen.c), [`CtVmColorFx`](../src/core/room/vm_ops_screen.c)
- Shown or played by: [`fieldFramePaletteFill`](../src/app/field_frames.c), [`CtFieldSceneSetCgram`](../src/render/scene.c)

### How are fog, rain and light layers laid over a room and made to drift?

A pack can redraw the layer's tiles (`packs/<name>/map/<sheet>.png`). Its speed and how it mixes with the room need code: the room's own values are the first bytes of the map (`CtWramLayerScrollDecode` for the speed, `fieldMapHeaderA36A` for the mixing), and a script changes them through `CtVmScrollFamily` (drift) and `CtVmScreenFxOp` (colour).

- The values: [`ROM_MAP_PTRS`](../src/assets/rom_tables.h), [`FOP_SET_SCROLL_DRIFT`](../src/core/room/field_ops.h), [`FOP_FADE_COLOR_MATH`](../src/core/room/field_ops.h)
- Decided by: [`fieldMapHeaderA36A`](../src/core/room/room_map.c), [`CtWramLayerScrollDecode`](../src/core/room/ct_vm_camera.c), [`CtVmScrollFamily`](../src/core/room/vm_ops_screen.c), [`CtSceneCameraTick`](../src/core/room/ct_vm_camera.c), [`CtVmScreenFxOp`](../src/core/room/vm_ops_screen.c)
- Shown or played by: [`CtMapCanvasBake`](../src/render/map_layers.c), [`fieldColWindowApply`](../src/app/field_window.c)

### Which song plays in a room?

With no code, `packs/<name>/music/<song>.wav` or .ogg (or <song>.once.wav, played once) replaces a song everywhere it plays; to give one room another song, change what `fieldLocationSong` returns for it; the room's script can still play another over it (`FOP_PLAY_SONG`), and while the story holds a song (`B7_SONG_HELD`) the room's own is not played.

- The values: [`ROM_LOCATION_RECS`](../src/assets/rom_tables.h), [`FOP_PLAY_SONG`](../src/core/room/field_ops.h), [`MR_FIELD_SONG_ID`](../src/core/menu/menu_ram.h)
- Decided by: [`fieldLocationSong`](../src/core/room/room_map.c), [`CtVmSoundFamily`](../src/core/room/vm_ops_sound.c)
- Shown or played by: [`CtAudioService`](../src/audio/audio.c)

### How do a room's sound effects play (a script's, a door's, a chest's)?

With no code: put `packs/<name>/sfx/field/<effect>.wav` in a pack; export the originals from F1, Video, Export the sound effects.

- The values: [`FOP_PLAY_SOUND`](../src/core/room/field_ops.h), [`FV_DOOR_SFX_ID`](../src/core/room/field_vm.h), [`FV_CHEST_SFX_ID`](../src/core/room/field_vm.h), [`CT_ASSET_SND_SFXSET`](../src/assets/assets.h)
- Decided by: [`CtVmSoundFamily`](../src/core/room/vm_ops_sound.c), [`fieldSfxPost`](../src/core/room/door_chest.c)
- Shown or played by: [`CtAudioService`](../src/audio/audio.c)

### How do animated tiles (water, torches) work?

With no code, a pack can redraw every picture of the animation, all in its sheet `packs/<name>/map/<sheet>.png`; the order and the speed are the records `CtTileAnimLoad` reads, and need code.

- The values: [`ROM_TILE_ANIM_OFS`](../src/assets/rom_tables.h), [`ROM_TILE_ANIM_PROGRAMS`](../src/assets/rom_tables.h)
- Decided by: [`CtTileAnimRun`](../src/core/room/tileanim.c), [`CtTileAnimLoad`](../src/core/room/tileanim.c)
- Shown or played by: [`CtFieldSceneTileDma`](../src/render/scene.c), [`CtMapCanvasBake`](../src/render/map_layers.c)

### Where do a room's random numbers come from?

In code only: a table of 256 bytes is read in order, from a place the play clock sets as the room loads; change `CtVmRandOp7F` for the scripts' draws (a fight has its own numbers).

- The values: [`ROM_FIELD_RNG_TBL`](../src/assets/rom_tables.h), [`FR_RANDOM_CURSOR`](../src/core/room/field_ram.h), [`FOP_LOCAL_RANDOM`](../src/core/room/field_ops.h)
- Decided by: [`CtVmRandOp7F`](../src/core/room/vm_ops_vars.c), [`memLoadInit0B86`](../src/core/room/ct_vm_wram.c)


## The world map and the special sequences

### Where are the maps of the eras, and how is one loaded?

No pack changes a world's map (`map/<sheet>.png` is for rooms only); in code, change the block grids right after `CtWorldLoadMaps` fills them. The one file that paints blocks, `ct_mapedits.dat` (made by `tools/map_editor.py`), only reaches the widescreen's sides of the 1999 A.D. map, with the scene adjustments on.

- The values: [`CT_ASSET_WORLD`](../src/assets/assets.h), [`ROM_WORLD_HEADER_PTRS`](../src/assets/rom_tables.h), [`WR_BG1_BLOCK_GRID`](../src/core/world/world_ram.h), [`WR_BG2_BLOCK_GRID`](../src/core/world/world_ram.h)
- Decided by: [`worldInit`](../src/core/world/world_load.c), [`CtWorldLoadMaps`](../src/core/world/world_map.c)
- Shown or played by: [`worldComposeAt`](../src/render/world_pic.c)

### What decides where I can walk on the world map?

In code only: change a block's property bytes in two places, after `CtWorldLoadMaps` and at the end of `worldReloadMenuScratch` (`src/core/world/world_load.c`), which copies the originals back after the menu, or change the test of the two low bits (AND 0303) in `CtWorldMoverFrame`.

- The values: [`WR_BLOCK_PROPS`](../src/core/world/world_ram.h), [`WR_BG2_BLOCK_GRID`](../src/core/world/world_ram.h)
- Decided by: [`CtWorldMoverFrame`](../src/core/world/world.c), [`CtWorldProp`](../src/core/world/world.c)

### How does stepping on a town or a dungeon and pressing A take me inside?

In code only: change the 7-byte entrance records (cell, name, destination, place) after `worldInit` has copied them from the world's asset (`CtWorldLoadTriggers` writes only the event cells, not these).

- The values: [`CT_ASSET_WORLD`](../src/assets/assets.h), [`WR_ENTRANCE_REC`](../src/core/world/world_ram.h), [`WR_ENTRANCE_REC_COUNT`](../src/core/world/world_ram.h)
- Decided by: [`obEntryScan`](../src/core/world/world_map.c), [`owLeadSlotVisit`](../src/core/world/world_lead.c), [`worldEntranceTake`](../src/core/world/world_run.c), [`CtWorldEntryDecode`](../src/core/world/world_map.c)

### How does a story event start when I step on a spot of the world map?

In code only: change the event cells (the squares of the map that start an event) after `CtWorldLoadTriggers`, or the world's scripts after `CtWorldLoadScripts`.

- The values: [`WR_EVENT_CELL_REC`](../src/core/world/world_ram.h), [`WR_EVENT_SCRIPT_TABLE`](../src/core/world/world_ram.h), [`B7_WORLD_SCRIPTS`](../src/core/bank7f_ram.h)
- Decided by: [`owScanAct`](../src/core/world/world_map.c), [`obRun`](../src/core/world/world.c)

### How does the Epoch fly, and where may it land?

In code only: `obEpoch` has the flight and the landing test, `owLandForbidden` the areas closed to landing, and `obBoardManager` the boarding.

- The values: [`WR_EPOCH_FLAGS`](../src/core/world/world_ram.h), [`WR_EPOCH_WORLD`](../src/core/world/world_ram.h), [`WR_BLOCK_PROPS`](../src/core/world/world_ram.h)
- Decided by: [`obEpoch`](../src/core/world/world_epoch.c), [`owLandForbidden`](../src/core/world/world_epoch.c), [`obBoardManager`](../src/core/world/world_epoch.c)
- Shown or played by: [`CtWorldOamBuild`](../src/core/world/world.c), [`worldComposeAt`](../src/render/world_pic.c)

### How do the Dactyls work?

In code only: `obDactyl` flies the lead's Dactyl, `obDactylMate` the other two, and `obBoardManager` allows boarding in world 1F3 only.

- The values: [`WR_DACTYL_FLAGS`](../src/core/world/world_ram.h)
- Decided by: [`obDactyl`](../src/core/world/world_dactyl.c), [`obDactylMate`](../src/core/world/world_dactyl.c), [`obBoardManager`](../src/core/world/world_epoch.c)
- Shown or played by: [`CtWorldOamBuild`](../src/core/world/world.c), [`worldComposeAt`](../src/render/world_pic.c)

### How does the ferry between Truce and Porre work?

In code only, and there is no ferry routine: the crossing is the 1000 A.D. world's own script from the game's data (`disasm/notes/ow_ferry.md`), chosen by two story bits the ticket office sets, so a change means editing that script after `CtWorldLoadScripts`.

- The values: [`B7_WORLD_SCRIPTS`](../src/core/bank7f_ram.h)
- Decided by: [`obRun`](../src/core/world/world.c), [`CtWorldLoadScripts`](../src/core/world/world_map.c)
- Shown or played by: [`CtWorldOamBuild`](../src/core/world/world.c), [`worldComposeAt`](../src/render/world_pic.c)

### How does the Epoch's time gauge choose the era?

In code only: `owEraWorld` gives each of the seven stops its world (by the story's step), `obGaugeCtl` reads the pad, and `CtWorldGaugeEnter` loads the picture.

- The values: [`WR_GAUGE_ERA`](../src/core/world/world_ram.h), [`WR_TRIP_LOCATION`](../src/core/world/world_ram.h), [`ROM_TIME_GAUGE_NYBBLES`](../src/assets/rom_tables.h)
- Decided by: [`obGaugeCtl`](../src/core/world/world_map.c), [`owEraWorld`](../src/core/world/world_map.c), [`worldScreensPass`](../src/core/world/world_run.c)
- Shown or played by: [`worldComposeGauge`](../src/render/world_pic.c)

### Where do the place names on the world map come from?

With no code: a pack's `texts/places.txt`, an entry a name ([ART_PACKS.md](ART_PACKS.md), "The other words"). In code, `obNameBanner` picks the string by its number from the game's table at C6:F400, and `CtMapWords` puts the pack's in the picture.

- The values: [`WR_PLACE_NAME_ID`](../src/core/world/world_ram.h), [`WR_ENTRANCE_REC`](../src/core/world/world_ram.h)
- Decided by: [`owScanName`](../src/core/world/world_map.c), [`obNameBanner`](../src/core/world/world_map.c)
- Shown or played by: [`obNameBanner`](../src/core/world/world_map.c), [`CtVwfRun`](../src/core/vwf.c)

### What shows the era's label (such as 1000 A.D.) in the corner of the world map?

In code only: it is a sprite a world's own script shows after the party has stood still a while; change that script after `CtWorldLoadScripts`. `worldPlacardStep` in `src/app/field_worldloop.c` and the picture in `ow_era_placard.h` are only for a check: changing them changes nothing on the screen.

- The values: `ctOwAnimC3` (`src/data/ow_anim.h`), [`WR_PLACARD_COUNTER`](../src/core/world/world_ram.h)
- Decided by: [`obRun`](../src/core/world/world.c)
- Shown or played by: [`CtWorldOamBuild`](../src/core/world/world.c), [`worldComposeAt`](../src/render/world_pic.c)

### What draws the world map I walk on?

A pack's pictures are not used on the world map; the F1 Video options (widescreen, internal resolution, frames between) change how it is drawn, and new art needs code in `worldComposeAt`. This view is a plain layered picture, not mode 7 (the console's one layer that turns and zooms, which the map opened with Select uses).

- The values: [`CT_ASSET_WORLD`](../src/assets/assets.h)
- Decided by: [`owFrameFill`](../src/app/host_world.c), [`CtWorldStreamApply`](../src/core/world/world_map.c)
- Shown or played by: [`worldComposeAt`](../src/render/world_pic.c)

### What draws the whole-world map (mode 7) that Select opens?

In code only: the picture is built from the era's own map in `CtWorldMapEnter`, `obMapCtl` does the zoom and `obMapMarker` the party's and the Epoch's marks.

- The values: [`ROM_MAP_MARKER_TILES`](../src/assets/rom_tables.h), [`WR_BG2_BLOCK_GRID`](../src/core/world/world_ram.h)
- Decided by: [`CtWorldMapEnter`](../src/core/world/world_map.c), [`obMapCtl`](../src/core/world/world_map.c), [`obMapMarker`](../src/core/world/world_map.c)
- Shown or played by: [`worldComposeMap`](../src/render/world_pic.c)

### What moves the birds, boats, smoke and other objects of the world map?

No pack or option changes them (a pack's field/ figures are for rooms and fights); each world's own script spawns and moves them, and `obRun` is what runs it.

- The values: [`B7_WORLD_SCRIPTS`](../src/core/bank7f_ram.h), `ctOwAnimC3` (`src/data/ow_anim.h`), [`ROM_WORLD_LAUNCH_VELOCITIES`](../src/assets/rom_tables.h)
- Decided by: [`CtWorldAmbientFrame`](../src/core/world/world_map.c), [`obRun`](../src/core/world/world.c), [`obNative`](../src/core/world/world_vehicle.c)
- Shown or played by: [`CtWorldOamBuild`](../src/core/world/world.c), [`worldComposeAt`](../src/render/world_pic.c)

### How do the clouds and the mist over the world map move?

In code only: `owBg3DriftVel` and `owBg3Drift` hold the speeds and `owBg3WaveTick` the ripple, while 1999 A.D.'s rain of fire is objects of that world's script.

- The values: [`WR_BG3_WAVE_TABLE_TOP`](../src/core/world/world_ram.h)
- Decided by: [`owBg3Drift`](../src/core/world/world.c), [`owBg3WaveTick`](../src/core/world/world.c)
- Shown or played by: [`worldComposeAt`](../src/render/world_pic.c)

### What draws the shadows of the Epoch and the Dactyls?

In code only: each of these functions sets its shadow's pose and its distance from the craft.

- The values: `ctOwAnimC3` (`src/data/ow_anim.h`)
- Decided by: [`obEpochShadow`](../src/core/world/world_epoch.c), [`obDactylShadow`](../src/core/world/world_dactyl.c), [`obDactylMateShadow`](../src/core/world/world_dactyl.c)
- Shown or played by: [`CtWorldOamBuild`](../src/core/world/world.c), [`worldComposeAt`](../src/render/world_pic.c)

### What picks the song on the world map?

A pack replaces the recording with `packs/<name>/music/<song>.wav` (three digits; with a pack chosen, F1 shows the number playing); which song a region plays is the `WR_REGION_SONG` table, changed in code after `worldInit`, while the Epoch's flight song is a constant in `owEpochSong`.

- The values: [`WR_REGION_SONG`](../src/core/world/world_ram.h), [`WR_REGION_GRID`](../src/core/world/world_ram.h), [`B7_SONG_HELD`](../src/core/bank7f_ram.h)
- Decided by: [`obNative`](../src/core/world/world_vehicle.c), [`CtWorldMusicObj`](../src/core/world/world.c), [`owEpochSong`](../src/core/world/world_epoch.c), [`owRegionSong`](../src/core/world/world_epoch.c)
- Shown or played by: [`CtWorldSoundRequest`](../src/core/world/world.c)

### How does the bike race against Johnny work: speed, boost, winning?

A pack can replace its song only, `packs/<name>/music/044.wav` (the win's fanfare is 027); in code, the top speeds and the number of boosts are set in `CtRaceStageOpen` (the race with the Race Log sets no boosts, so it has none), the acceleration, the boost's push and Johnny's steering are constants in `raceTail48FD`, `CtRaceStep485D` decides who crossed first, and the pictures need code.

- The values: [`SR_RACE_WINNER`](../src/core/stages/seq_ram.h), [`SR_RACE_POINTS`](../src/core/stages/seq_ram.h)
- Decided by: [`CtRaceStageOpen`](../src/core/stages/seq_race.c), [`CtRaceStep485D`](../src/core/stages/seq_race.c), [`raceTail48FD`](../src/core/stages/seq_race.c), [`CtRaceTask4339`](../src/core/stages/seq_race.c)
- Shown or played by: [`CtRacePicTask`](../src/core/stages/seq_racepic.c), [`CtSeqPicDraw`](../src/render/seq_pic.c)

### How does the race's score give a prize?

In code only: `win4788` holds the exact scores that give prizes 2 to 4 and the three limits (1300, 1500 and 2000 points or more), the eleven exact scores that give prize 1 are the `SR_OVL_RACE_PRIZE1_POINTS` table in the stage's unpacked data (change it after `CtRaceStageOpen`), and the room's own script then hands over the prize.

- The values: [`SR_OVL_RACE_PRIZE1_POINTS`](../src/core/stages/seq_ram.h), [`SR_RACE_PRIZE`](../src/core/stages/seq_ram.h), [`SR_RACE_POINTS`](../src/core/stages/seq_ram.h)
- Decided by: [`win4788`](../src/core/stages/seq_race.c)
- Shown or played by: [`hud5116`](../src/core/stages/seq_racepic.c)

### What runs the title screen, and where are its pictures?

A pack can replace its song, `packs/<name>/music/048.wav`, but not its pictures; those are tables generated from your ROM by `tools/gen/title_intro.py` (not in the repository), and `CtTitleIntroRender` draws them.

- The values: `ctTitleVram` (`src/data/title_intro.h`), `ctTitleM7Chr` (`src/data/title_intro.h`), `ctTitlePal0` (`src/data/title_intro.h`), `ctTitleScript` (`src/data/title_intro.h`)
- Decided by: [`CtTitleIntroTick`](../src/core/stages/title_intro.c), [`ctScriptRun`](../src/core/stages/title_intro.c), [`ctTaskStart`](../src/core/stages/title_intro.c)
- Shown or played by: [`CtTitleIntroRender`](../src/render/title_pic.c)

### Where are the staff credits of the ending, and what scrolls them?

A pack cannot change the text or the pictures; the words are in the packed data of the special sequences, so a change means editing memory after `CtEndingStageOpen` unpacks it. The names come page by page (`task9B4F` counts each page; its length and the gap are set at the end of `CtEndingStageOpen`), and only the rolling text of "The End" scrolls, in `CtEndingTask9E7B`.

- The values: [`SR_END_CREDITS_PTR`](../src/core/stages/seq_ram.h), [`ROM_SEQ_PACKET_PTRS`](../src/assets/rom_tables.h)
- Decided by: [`CtEndingStageOpen`](../src/core/stages/seq_ending.c), [`task9B4F`](../src/core/stages/seq_ending.c), [`CtEndingTask9E7B`](../src/core/stages/seq_ending.c)
- Shown or played by: [`CtSeqPicText64CA`](../src/core/stages/seq_entry7pic.c), [`CtEndingPicHook`](../src/core/stages/seq_endingpic.c), [`CtSeqPicDraw`](../src/render/seq_pic.c)

### What draws the time gate's tunnel?

No pack changes it; in code, `kR` holds the four versions' lengths, dcbd turns the colours and `setupMap` builds the tunnel, while the widescreen continues it past the edge with `CtGwarpTunnel`.

- The values: [`kR`](../src/core/stages/seq_gwarp.c)
- Decided by: [`CtGwarpOpen`](../src/core/stages/seq_gwarp.c), [`CtGwarpFrame`](../src/core/stages/seq_gwarp.c)
- Shown or played by: [`nmi`](../src/core/stages/seq_gwarp.c), [`CtSeqPicDraw`](../src/render/seq_pic.c)

### What runs the demo that plays when I leave the title alone?

There is no demo player to edit: the script of location 1B1 in the game's data starts each part by a step counter (`B7_ATTRACT_STEP`), and inside a part each scene's own script leads to the next, so changing the order means changing those scripts in code. A pack's songs play in it, and its figures and scenery show in the rooms and the fight, not in the world-map scenes, the race or the other special sequences.

- The values: [`B7_ATTRACT_STEP`](../src/core/bank7f_ram.h), [`ATTRACT_LOC`](../src/app/field_setup.h), [`SR_RACE_DEMO_VISITS`](../src/core/stages/seq_ram.h)
- Decided by: [`ctTaskStart`](../src/core/stages/title_intro.c), [`CtSeqTaskAbort`](../src/core/stages/seq_stage.c), [`battleDemoTurn`](../src/core/battle/battle_command.c)

### Where are the staff names shown between the demo's scenes?

A pack cannot change them; the five pages are a table generated from your ROM by `tools/gen/seq_credits.py` (not in the repository), and `ctSetupCredits` shows the next page at each visit.

- The values: `ctCredText` (`src/data/seq_credits.h`), `ctCredBgPtr` (`src/data/seq_credits.h`), `ctCredFont` (`src/data/seq_credits.h`)
- Decided by: [`ctSetupCredits`](../src/core/stages/title_intro.c)
- Shown or played by: [`ctCredBgText`](../src/core/stages/title_intro.c), [`ctCredOamText`](../src/core/stages/title_intro.c), [`CtTitleIntroRender`](../src/render/title_pic.c)


## The menus, the shop and the save

### What is in the main menu, and where are its windows and icons drawn?

No pack changes the menu's windows or icons; the player's Window Color on the Config screen changes the windows' style (`mWindowSet`). In code, a screen's input starts in `menuScreenInput` and its picture in `CtMenuPictureDraw` (the src/data tables are generated from the ROM and are not in the repository).

- The values: `ctMenuChromeRibbonTM` (`src/data/menu_chrome.h`), `ctMenuChromeEnteredTM` (`src/data/menu_chrome.h`), `ctMenuIconBase` (`src/data/menu_icons.h`)
- Decided by: [`menuInput`](../src/core/menu/menu_input.c), [`menuScreenInput`](../src/core/menu/menu_input.c), [`menuOpenStep`](../src/core/menu/menu_run.c), [`mWindowSet`](../src/core/menu/menu.c)
- Shown or played by: [`CtMenuPictureDraw`](../src/render/menu_pic.c), [`CtMenuChrome`](../src/render/menu_draw.c), [`CtMenuDrawRibbon`](../src/render/menu_draw.c)

### Who can equip what, and what happens when I equip it?

In code only: change the item's character bits in `ctEqMask`, and for the shop's own equip marks the item record that `mShopEqMask` in `src/core/menu/menu_shop.c` reads.

- The values: `ctEqMask` (`src/data/menu_equip.h`), `ctEqRange` (`src/data/menu_equip.h`)
- Decided by: [`CtMenuEquipCandidates`](../src/core/menu/menu_bag.c), [`CtMenuEquipApply`](../src/core/menu/menu_bag.c)
- Shown or played by: [`CtMenuDrawEquip`](../src/render/menu_equip_pic.c)

### How does equipment change attack, defence and the other numbers?

In code only: for the menus and the shop change a piece's power in `ctEqPower`, its bonus in `ctEqBonusIdx` and `ctEqBonusSet`, or the formulas in `CtMenuRecalcDerived`. A fight works the numbers out again from the game's own equipment records in `battlePcEquipDerive`, so change that too.

- The values: `ctEqPower` (`src/data/menu_equip.h`), `ctEqBonusIdx` (`src/data/menu_equip.h`), `ctEqBonusSet` (`src/data/menu_equip.h`), `ctEqStatCap` (`src/data/menu_equip.h`), `ctEqAyla` (`src/data/menu_equip.h`)
- Decided by: [`CtMenuRecalcDerived`](../src/core/menu/menu_bag.c), [`CtMenuEquipWriteBack`](../src/core/menu/menu_bag.c), [`battlePcEquipDerive`](../src/core/battle/battle_stage.c)
- Shown or played by: [`CtMenuDrawEquip`](../src/render/menu_equip_pic.c)

### What does an item do when I use it from the menu?

In code only: change the item's row in the tables whose names begin with ctItemFx (the amount shown and restored is `ctItemFxAmt`; an item that restores everything uses the character's maximum instead, and the Power Meal's four results are the list in `mPowerMealRoll`), which hold only its effect outside fights.

- The values: `ctItemProp` (`src/data/menu_itemuse.h`), `ctItemFxKind` (`src/data/menu_itemuse.h`), `ctItemFxAmt` (`src/data/menu_itemuse.h`), `ctItemFxNib` (`src/data/menu_itemuse.h`), `ctItemFxAll` (`src/data/menu_itemuse.h`), `ctItemFxPool` (`src/data/menu_itemuse.h`)
- Decided by: [`CtMenuItemApply`](../src/core/menu/menu_use.c), [`CtMenuItemUsable`](../src/core/menu/menu_use.c), [`mItemFx`](../src/core/menu/menu_use.c)
- Shown or played by: [`CtMenuDrawItem`](../src/render/menu_pic.c)

### What do the Power, Magic and Speed Tabs raise, and up to what limit?

In code only: the gain of one point is written twice in `CtMenuItemTabApply` (the number now, and the base a level-up works Power and Magic out from), so change both. `CtMenuItemTabMask` checks the limit (99, and 16 for Speed), but raising it there is not enough: the base stops at 99 in `CtMenuItemTabApply`, and the number that counts is cut again by `ctEqStatCap` in the menus and by `battleStatBonusPair` (`src/core/battle/battle_stage.c`) when equipment adds to it in a fight.

- The values: [`ROM_TAB_STAT_OFS`](../src/assets/rom_tables.h), [`ROM_TAB_STAT_CAPS`](../src/assets/rom_tables.h), [`ROM_TAB_BATTLE_STAT_OFS`](../src/assets/rom_tables.h)
- Decided by: [`CtMenuItemTabApply`](../src/core/menu/menu_bag.c), [`CtMenuItemTabMask`](../src/core/menu/menu_bag.c), [`CtMenuItemTabIndex`](../src/core/menu/menu_bag.c)
- Shown or played by: [`CtMenuDrawItem`](../src/render/menu_pic.c)

### How many of an item can I carry, and how does Organize sort the bag?

In code only: the limit of 99 is written in `CtMenuInvAdd`, `CtMenuItemOrganize`, `ctVmC1Gate` and `ctVmC2_8791`, in the shop's quantity picker (`src/core/menu/menu_shop.c`, where it is written as 0x62, one less, and counts the pieces the party wears too) and in the steals of `src/core/battle/battle_formula.c`, so change them all. The order of the groups is `ctOrgStart` with its lengths in `ctOrgLen` (change them together); the key items' place, second, is fixed in `CtMenuItemOrganize`.

- The values: `ctOrgStart` (`src/data/menu_itemuse.h`), `ctOrgLen` (`src/data/menu_itemuse.h`)
- Decided by: [`CtMenuItemOrganize`](../src/core/menu/menu_bag.c), [`CtMenuInvAdd`](../src/core/menu/menu_bag.c), [`ctVmC1Gate`](../src/core/room/vm_menu_calls.c), [`ctVmC2_8791`](../src/core/room/vm_menu_calls.c)
- Shown or played by: [`CtMenuDrawItem`](../src/render/menu_pic.c)

### Where are the names and descriptions of items and techs?

With no code: a pack's `texts/items.txt`, `item_descriptions.txt`, `techs.txt` and `tech_descriptions.txt` ([ART_PACKS.md](ART_PACKS.md), "The other words"). In code, the names come from `ctRomCC` for the menus and from `ROM_ITEM_NAMES` (items: the shop, the fights and an item named inside a dialogue) and `ROM_TECH_NAMES` (techs: the fights), so change both places. Item descriptions are in `ctItemDesc` and tech descriptions are read through `ROM_TECH_DESC_PTRS`; `mVwfDraw` draws the descriptions and `mText` the menus' names.

- The values: `ctRomCC` (`src/data/menu_romdata.h`), `ctItemDesc` (`src/data/menu_desc.h`), [`ROM_ITEM_NAMES`](../src/assets/rom_tables.h), [`ROM_TECH_NAMES`](../src/assets/rom_tables.h), [`ROM_TECH_DESC_PTRS`](../src/assets/rom_tables.h)
- Decided by: [`CtMenuItemName`](../src/core/menu/menu.c), [`CtMenuTechName`](../src/core/menu/menu.c), [`mItemDesc`](../src/core/menu/menu.c), [`CtMenuTechDesc`](../src/core/menu/menu_tech.c)
- Shown or played by: [`mText`](../src/render/menu_draw.c), [`mVwfDraw`](../src/render/host_text.c)

### Which techs does the menu list, and how much MP do they cost there?

In code only: change `ctTechMpCost` for the cost in the menu and `ctTechGroupMask` for who takes part.

- The values: `ctTechMpCost` (`src/data/menu_techrom.h`), `ctTechMpIdx` (`src/data/menu_techrom.h`), `ctTechGroupMask` (`src/data/menu_techrom.h`), `ctTechNextCap` (`src/data/menu_techrom.h`), `ctTechBound` (`src/data/menu_techrom.h`)
- Decided by: [`CtMenuTechList`](../src/core/menu/menu_tech.c), [`CtMenuTechBits`](../src/core/menu/menu_tech.c), [`CtMenuTechMp`](../src/core/menu/menu_tech.c)
- Shown or played by: [`CtMenuDrawTech`](../src/render/menu_tech_pic.c)

### Which techs can I cast outside a fight, and how much do they heal?

In code only: the nine techs are a list inside `CtMenuTechFieldUsable`, and their strength is `ctTechNib`.

- The values: `ctTechFx` (`src/data/menu_techrom.h`), `ctTechNib` (`src/data/menu_techrom.h`)
- Decided by: [`CtMenuTechFieldUsable`](../src/core/menu/menu_use.c), [`CtMenuTechUse`](../src/core/menu/menu_use.c), [`CtMenuRestoreAmounts`](../src/core/menu/menu_use.c)
- Shown or played by: [`CtMenuDrawTech`](../src/render/menu_tech_pic.c)

### What do the game's own Config options do, and what are their defaults?

The player changes them on the Config screen and they are kept in the save; to change what a new game starts with, edit `ctCfgDefaults` (twelve bytes, the last nine the buttons). The battle mode (Active or Wait) is the exception: a new game asks for it, and the answer replaces that bit.

- The values: `ctCfgDefaults` (`src/data/menu_romdata.h`)
- Decided by: [`cfgCellDispatch`](../src/core/menu/menu_config.c), [`CtMenuConfigFrame`](../src/core/menu/menu_config.c), [`CtMenuConfigPack`](../src/core/menu/menu_config.c)
- Shown or played by: [`CtMenuDrawConfig`](../src/render/menu_config_pic.c)

### What does each shop sell?

In code only: the list of up to 32 item numbers is read from the game's data in `CtMenuShopOpen`, so put your own list into s->list there.

- The values: [`ROM_SHOP_LIST_PTRS`](../src/assets/rom_tables.h)
- Decided by: [`CtMenuShopOpen`](../src/core/menu/menu_shop.c)
- Shown or played by: [`CtMenuDrawShop`](../src/render/menu_shop_pic.c)

### How are the prices for buying and selling worked out?

In code only: change the two price functions: buying is the item's price times the factor in the game's memory, and selling is half the price, rounded up.

- The values: [`ROM_ITEM_CLASS_RECS`](../src/assets/rom_tables.h), [`ROM_ITEM_CLASS_STRIDES`](../src/assets/rom_tables.h), [`B7_SHOP_PRICE_FACTOR`](../src/core/bank7f_ram.h)
- Decided by: [`CtMenuShopBuyPrice`](../src/core/menu/menu_shop.c), [`CtMenuShopSellPrice`](../src/core/menu/menu_shop.c), [`mShopItemRec`](../src/core/menu/menu_shop.c)
- Shown or played by: [`CtMenuDrawShop`](../src/render/menu_shop_pic.c)

### Where am I allowed to save?

In code only: `CtMenuSaveCanOpen` allows the overworld and the save points, so returning 1 there opens the Save screen anywhere (the Shelter has its own test, `CtMenuItemOpenGate` in `src/core/menu/menu_use.c`).

- The values: [`B7_MENU_RULES`](../src/core/bank7f_ram.h)
- Decided by: [`CtMenuSaveCanOpen`](../src/core/menu/menu.c)
- Shown or played by: [`CtMenuDrawSave`](../src/render/menu_save_pic.c)

### How is the save file laid out?

The file is `ct_sram.srm`, 8 KB in the cartridge's own layout with three slots, so a save editor that corrects the checksum can change it. In code, a new field goes at the end of `CT_SAVE_RECS`, with the count of eight raised in the table's own size (`CT_SAVE_RECS[8]`), in `CtMenuSaveWrite` and in both loops of `CtMenuSaveLoad`; inserting or resizing a record moves everything after it and old saves no longer load right. A save made before the change holds nothing useful in the new field.

- The values: [`CT_SAVE_RECS`](../src/core/menu/menu_save.c), [`CT_SAVE_SLOT_BASE`](../src/core/menu/menu_save.c), [`SV_GOLD`](../src/core/menu/menu_ram.h), [`SR_SLOT_CHECKSUM`](../src/core/menu/menu_ram.h), [`SR_SLOT_SIGNATURE`](../src/core/menu/menu_ram.h)
- Decided by: [`CtMenuSaveWrite`](../src/core/menu/menu_save.c), [`CtMenuSaveLoad`](../src/core/menu/menu_save.c), [`ctSaveChecksum`](../src/core/menu/menu_save.c), [`fieldSramStore`](../src/app/field_state.c)
- Shown or played by: [`CtMenuDrawSave`](../src/render/menu_save_pic.c)

### How is a save loaded or erased from the load screen?

The F1 option "Erase a save with one controller" lets one pad ask for the erase (Select and Start held for a second); anything else is changed in these functions.

- The values: [`CT_SAVE_RECS`](../src/core/menu/menu_save.c)
- Decided by: [`menuLoaderInput`](../src/core/menu/menu_loader_input.c), [`CtMenuSaveLoad`](../src/core/menu/menu_save.c), [`CtMenuLoaderErase`](../src/core/menu/menu_load.c)
- Shown or played by: [`CtMenuDrawLoader`](../src/render/menu_save_pic.c)

### How does naming a character work, and which letters are offered?

The player types the name in the game, and a pack's dialogue can show it with tags such as {crono}; the five-letter limit and the ban on two equal names are in `menuInput` (screen 0x0D).

- The values: [`ROM_NAME_KEYS`](../src/assets/rom_tables.h), [`BR_CHAR_NAME`](../src/core/battle/battle_ram.h), [`CT_ASSET_PORTRAIT`](../src/assets/assets.h)
- Decided by: [`menuInput`](../src/core/menu/menu_input.c)
- Shown or played by: [`CtMenuDrawName`](../src/render/menu_name_pic.c)

### Where do the window styles and their colours come from?

The player picks one of the eight styles with Window Color on the Config screen; a pack cannot add one. In code change `mWindowSet` for the menus, and `fieldWindowFromRom` (shapes) and `fieldPaletteText` (colours) for the dialogue box; the fights' windows are in `src/render/battle_draw.c`.

- The values: [`ROM_WINDOW_TILES`](../src/assets/rom_tables.h), [`ROM_WINDOW_COLOURS`](../src/assets/rom_tables.h), `ctMenuWinList` (`src/data/menu_wingrad.h`)
- Decided by: [`mWindowSet`](../src/core/menu/menu.c), [`fieldWindowFromRom`](../src/app/field_winrom.c), [`fieldPaletteText`](../src/core/room/room_map.c), [`cfgCellDispatch`](../src/core/menu/menu_config.c)
- Shown or played by: [`mChromeTM`](../src/render/menu_draw.c), [`drawTextBox`](../src/render/host_text.c), [`battleHudRenderStrip`](../src/render/battle_draw.c)

### Where is the font of the menus, and can its letters have different widths?

No pack or option changes the font; its letters are 8x8 and `mText` moves 8 pixels for each, so other widths need a change there.

- The values: [`CT_ASSET_MENUFONT`](../src/assets/assets.h), `ctShopTextPal` (`src/data/menu_shop.h`)
- Decided by: [`mText`](../src/render/menu_draw.c)
- Shown or played by: [`drawMenuGlyph`](../src/render/host_text.c)

### Where is the font of the dialogue, and how wide is each letter?

A pack changes the words, not the font (`packs/<name>/texts/<table>.txt`, e.g. `texts/18D000.txt`); the letters and widths are in the `CT_ASSET_FONT` entry of `ct_assets.dat`, and `src/core/vwf.c` uses the game's own width table.

- The values: [`CT_ASSET_FONT`](../src/assets/assets.h), [`ROM_VWF_ADVANCES`](../src/assets/rom_tables.h)
- Decided by: [`cGlyphW`](../src/render/host_text.c), [`ctTextWidth`](../src/render/host_text.c), [`glyph`](../src/core/vwf.c)
- Shown or played by: [`drawTextBox`](../src/render/host_text.c), [`mVwfDraw`](../src/render/host_text.c)

### Which sounds do the menus make, and how do I replace them?

Put a WAV in the pack as `packs/<name>/sfx/field/<effect>.wav` (000.wav is the cursor, 001.wav the refusal, 085.wav a shop's trade, 181.wav a piece equipped). Which action plays which number is written where `menuSfx` is called for the menu's screens, `mShopSfx` for the shop, `fieldMenuSfx` for the load and battle-mode screens `nameSfx` for the naming screen, and `fieldMenuSfxCmd19` for the chimes of a heal or a Tab (006.wav for HP and Tabs, 007.wav for MP).

- Decided by: [`menuSfx`](../src/core/menu/menu_sfx.c), [`mShopSfx`](../src/core/menu/menu_shop.c), [`fieldMenuSfx`](../src/core/menu/menu_sfx.c), [`nameSfx`](../src/core/menu/menu_sfx.c)
- Shown or played by: [`CtPlainPost`](../src/core/plain_post.c), [`effectOpen`](../src/mods/soundpack.c)

### What do the characters, the bag and the gold start with in a new game?

In code only: change a character's first level, numbers and equipment in `ctCharBase`, and the empty bag and zero gold in `CtMenuNewGameWipe`.

- The values: `ctCharBase` (`src/data/ct_charbase.h`), `ctCfgDefaults` (`src/data/menu_romdata.h`)
- Decided by: [`CtMenuNewGameWipe`](../src/core/menu/menu_save.c), [`CtMenuNewGameWipeLight`](../src/core/menu/menu_save.c)

### How do party members, items and gold get added once the game begins?

In code only: the new game leaves every party seat empty and the places' scripts in `ct_assets.dat` fill them, so change the script, or what its commands do in `CtVmPartyGateFamily` and `CtVmItemFamily`. Chests add theirs in `fieldAddItem` and `fieldAddGold`; a won fight adds its gold in `CtBattleVictoryRewards` and its dropped items in `src/core/battle/battle_exit.c`.

- The values: [`CT_ASSET_SCRIPT`](../src/assets/assets.h), [`BR_GOLD`](../src/core/battle/battle_ram.h)
- Decided by: [`CtVmPartyGateFamily`](../src/core/room/vm_ops_party.c), [`CtVmItemFamily`](../src/core/room/vm_ops_vars.c), [`ctVmC1Gate`](../src/core/room/vm_menu_calls.c), [`fieldAddItem`](../src/core/room/treasure.c), [`fieldAddGold`](../src/core/room/treasure.c), [`CtBattleVictoryRewards`](../src/core/battle/battle_victory.c)

### What does New Game + carry over?

In code only: `CT_PLUS_RECS` says which parts of the save are copied, and `CtMenuSaveLoadPlus` puts the first equipment back on and removes the story's items.

- The values: [`CT_PLUS_RECS`](../src/core/menu/menu_save.c)
- Decided by: [`CtMenuSaveLoadPlus`](../src/core/menu/menu_save.c)
- Shown or played by: [`CtMenuDrawLoader`](../src/render/menu_save_pic.c)


## The program around the game

### How do I add a new player option, and where are its name, default and limits?

Existing options change with no code in `ct_settings.ini` (next to the executable); a new one needs a field in `CtSettings`, a row in OPTIONS and a line in `CtOverlayFrame`, and should be off by default.

- The values: [`OPTIONS`](../src/platform/settings.c), [`CtSettings`](../src/platform/settings.h)
- Decided by: [`setKey`](../src/platform/settings.c), [`CtSettingsDefaults`](../src/platform/settings.c), [`CtSettingsSave`](../src/platform/settings.c)
- Shown or played by: [`CtOverlayFrame`](../src/platform/overlay.cpp)

### What opens the F1 options menu, and what happens to the game while it is open?

No pack or option moves the key: change the `SDLK_F1` tests in `fieldPollEvents` and `fieldOptionsModal` (the controller's button is `CT_PAD_OPTIONS_BUTTON`, the Guide button); the game and its sound are paused while the menu is open.

- The values: [`CT_PAD_OPTIONS_BUTTON`](../src/platform/overlay.h)
- Decided by: [`fieldPollEvents`](../src/app/field_nmi.c), [`frameHostEvents`](../src/app/frame_input.c), [`fieldOptionsModal`](../src/app/frame_input.c)
- Shown or played by: [`CtOverlayFrame`](../src/platform/overlay.cpp), [`CtOverlayRender`](../src/platform/overlay.cpp)

### Can the options menu be shown in another language?

There is no language option and no table of strings: the overlay's English words are written inside these functions, so a translation means changing them in code (a pack translates the game's own texts, not this menu's).

- Shown or played by: [`CtOverlayFrame`](../src/platform/overlay.cpp), [`artPackRows`](../src/platform/overlay.cpp)

### How wide is the widescreen picture, and how do I add another shape?

Option widescreen under `[video]` in `ct_settings.ini` (off, 16:9, 16:10, 21:9, display); another shape needs five changes: a CT_WIDE_* value after `CT_WIDE_DISPLAY`; its word in OPTIONS; its ratio at the same place in the list inside `hostWideW`; the test in `hostWideW` that refuses values above `CT_WIDE_21_9`; and its name, with the count, in the overlay's list; no picture is wider than `CT_MOT_W`, 544 columns.

- The values: [`CT_WIDE_16_9`](../src/platform/settings.h), [`CT_MOT_W`](../src/mods/motion.h)
- Decided by: [`hostWideW`](../src/app/host_screen.c)
- Shown or played by: [`fieldWideSides`](../src/app/field_tall.c), [`fieldPastEdge`](../src/app/field_wide.c)

### What does the widescreen choice "The display's" do, and where do its size and extra lines come from?

Option widescreen=display, with extra_lines_past_edge=sides or black for what shows past a room's top and bottom, both under `[video]` in `ct_settings.ini`; the size itself is worked out from the screen in `hostDisplayPic`.

- The values: [`CT_TALL_HMAX`](../src/app/field_main.h)
- Decided by: [`hostDisplayPic`](../src/app/host_screen.c), [`fieldTallOn`](../src/app/field_tall.c), [`fieldTallViewY`](../src/app/field_tall.c)
- Shown or played by: [`fieldTallRows`](../src/app/field_tall.c), [`fieldTallWorldRows`](../src/app/field_tall.c)

### How do I fix a scene where somebody pops in or out at the side of the wide picture?

No pack does it: add a row for the location and object to `kSideScenes` (the rooms a larger picture hides are in `field_wide_rooms.c`, written by `tools/wide_rooms.py`); the option `scene_adjustments` turns on only the added art and staging.

- The values: [`kSideScenes`](../src/app/field_wide_scenes.c), [`kTinted`](../src/app/field_wide_scenes.c), [`kMaps`](../src/app/field_wide_rooms.c)
- Decided by: [`fieldWideScenesStep`](../src/app/field_wide_scenes.c), [`sideSceneStep`](../src/app/field_wide_scenes.c), [`fieldRoomsApply`](../src/app/field_wide_rooms.c)

### How do the frames between (more than 60 fps) work, and when are they on?

Option interpolation=1 under `[video]` in `ct_settings.ini`; it shows only on a screen faster than 60 Hz or with VSync off, and the game itself still runs 60 frames a second.

- The values: [`CtSettings`](../src/platform/settings.h), [`CtMotFrame`](../src/mods/motion.h)
- Decided by: [`hostInterp`](../src/app/host_present.c), [`hostPresentMot`](../src/app/host_present.c), [`CtMotFit`](../src/mods/motion.c)
- Shown or played by: [`CtFieldRasterNative`](../src/mods/fieldnative.c), [`CtMotRaster`](../src/mods/motion.c)

### Where is the internal resolution (1x to 4x) decided?

Option render_scale=1 to 4 under `[video]` in `ct_settings.ini`; a pack's scale= in `packs/<name>/pack.ini` raises it to at least that, the frames between (interpolation=1) draw at 4x when it is 1, and going past 4 needs changes in code.

- The values: [`OPTIONS`](../src/platform/settings.c)
- Decided by: [`hostUploadPictureAt`](../src/app/host_present.c), [`CtHdScale`](../src/mods/hdraster.c)
- Shown or played by: [`CtMotRaster`](../src/mods/motion.c), [`CtFieldRasterNative`](../src/mods/fieldnative.c)

### How is the picture scaled and placed in the window, and how big does the window start?

Options scale, aspect, filter, `window_scale`, fullscreen and backend (from the next start) under `[video]` in `ct_settings.ini`; scale and aspect do nothing with widescreen=display. A new way of scaling is a CT_SCALE_* value, its word in OPTIONS, a case in `hostDstRect` and its name (and the count) in the overlay's Scale list.

- The values: [`CT_SCALE_FIT`](../src/platform/settings.h), [`CT_ASPECT_PIXEL`](../src/platform/settings.h)
- Decided by: [`hostDstRect`](../src/app/host_screen.c), [`hostWindowSize`](../src/app/host_screen.c), [`hostApplyVideo`](../src/app/host_screen.c)
- Shown or played by: [`hostDrawPicture`](../src/app/host_screen.c), [`CtPresentDraw`](../src/platform/present.c)

### How fast does the game run, and can I speed it up?

There is no fast-forward or speed option: the pace is `HOST_FRAME_MS` (1/60 s), which the sound is made for too; display_sync=1 under `[video]` only follows a screen of about 60 Hz.

- The values: [`HOST_FRAME_MS`](../src/app/host_screen.h)
- Decided by: [`hostPaceDo`](../src/app/host_pace.c), [`hostDisplaySync`](../src/app/host_pace.c)

### How do I remove the SNES's loading waits?

Options sync=free or instant_sound_uploads=1 under `[timing]` in `ct_settings.ini`, or the overlay's switch "Ignore the SNES's limits", which turns on both and three more: the field's bottom lines are filled, no sprite is left out for lack of room on a line, and the sound effects stop taking voices from the music.

- The values: [`CT_SYNC_FREE`](../src/platform/settings.h)
- Decided by: [`hostSyncFree`](../src/app/host_clock.c), [`hostSoundInstant`](../src/app/host_clock.c), [`CtSettingsIgnoreSnesLimits`](../src/platform/settings.c)

### How do I change the keyboard and controller buttons?

F1, tab Controls, or the button lines of `ct_settings.ini`; the default keys and pad buttons are the lists inside `CtSettingsDefaults`.

- The values: [`CtSettings`](../src/platform/settings.h), [`BTN_KEY`](../src/platform/settings.c), [`PAD_OF_BTN`](../src/app/field_pad.c)
- Decided by: [`fieldKeyPad`](../src/app/field_pad.c), [`padWordOf`](../src/app/field_pad.c), [`CtSettingsDefaults`](../src/platform/settings.c)
- Shown or played by: [`bindCell`](../src/platform/overlay.cpp)

### Where are the on-screen touch buttons placed, and how do I move them?

Options `virtual_pad`, opacity and size under `[touch]` in `ct_settings.ini`; the places and shapes of the buttons are written in `tpLayout`.

- The values: [`CtTouchControl`](../src/platform/touchpad.h)
- Decided by: [`tpLayout`](../src/platform/touchpad.c), [`tpHit`](../src/platform/touchpad.c), [`CtTouchPadEnabled`](../src/platform/touchpad.c)
- Shown or played by: [`touchDraw`](../src/platform/overlay.cpp)

### Where do packs go, and how does the game find and choose one?

Put the folder in `packs/<name>/` beside the game's data, with scale=1 to 4 in `packs/<name>/pack.ini` if it has pictures, and choose it in F1, Video, Pack (art_pack=<name> under `[video]`).

- The values: [`s_pack`](../src/mods/artpack.c), [`OPTIONS`](../src/platform/settings.c)
- Decided by: [`packWanted`](../src/mods/artpack.c), [`folderPackScale`](../src/mods/artpack.c), [`CtArtPackList`](../src/mods/artpack.c)
- Shown or played by: [`artPackRows`](../src/platform/overlay.cpp)

### Which code reads a pack's pictures of the characters and enemies?

Put PNG files at `packs/<name>/field/<sheet>/<frame>.png` (for example `field/000/012.png`, three digits each), of the exported size at the scale= in `packs/<name>/pack.ini`; the same files serve the field and the fights, and a picture that is missing shows the game's own.

- The values: [`s_pack`](../src/mods/artpack.c)
- Decided by: [`CtArtFrame`](../src/mods/artpack.c), [`fieldHdDecide`](../src/app/field_hd.c), [`battleHdFrame`](../src/app/battle_hd.c)
- Shown or played by: [`CtHdDraw`](../src/mods/hdraster.c)

### Which code reads a pack's scenery?

Put a sheet at `packs/<name>/map/<sheet>.png` (the game's colours) or `packs/<name>/map/<sheet>.row<0-7>.png` (your own); the overworld and the special sequences are not read from a pack.

- The values: [`s_map`](../src/mods/artmap.c)
- Decided by: [`sheetPath`](../src/mods/artmap.c), [`CtMapArtFor`](../src/mods/artmap.c), [`CtMapArtTile`](../src/mods/artmap.c)
- Shown or played by: [`fieldMapHdFrame`](../src/app/field_maphd.c), [`CtMapHdDraw`](../src/mods/maphd.c)

### How do I replace a song or a sound effect, those of spells and menus included?

WAV files at `packs/<name>/music/<song>.wav` (or <song>.once.wav; a song may be an .ogg), `packs/<name>/sfx/field/<effect>.wav` and `packs/<name>/sfx/battle/<effect>.wav`; a pack holds the effects' sounds only, not the pictures of spells.

- The values: [`s_snd`](../src/mods/soundpack.c)
- Decided by: [`CtSoundPackSongs`](../src/mods/soundpack.c), [`songOpen`](../src/mods/soundpack.c), [`effectOpen`](../src/mods/soundpack.c)
- Shown or played by: [`songAt`](../src/mods/soundpack.c), [`effectAt`](../src/mods/soundpack.c), [`CtAudioSetSongs`](../src/audio/audio.c)

### How do I change or translate the dialogue?

Put UTF-8 text at `packs/<name>/texts/<table>.txt` (for example `texts/18D000.txt`; the treasure boxes are `1EFF00.txt`). The other words of the game are files beside it: the next question.

- The values: [`s_txt`](../src/mods/textpack.c), [`TAG`](../src/mods/textpack.c)
- Decided by: [`CtTextPackBox`](../src/mods/textpack.c), [`fileRead`](../src/mods/textpack.c)
- Shown or played by: [`fieldTextBoxDraw`](../src/app/field_frames.c), [`drawTextBox`](../src/render/host_text.c)

### How do I change or translate the words of the menus, the fights and the overworld?

Nine files in `packs/<name>/texts/`: `items.txt`, `item_descriptions.txt`, `techs.txt`, `tech_descriptions.txt`, `enemies.txt`, `enemy_techs.txt`, `battle_messages.txt`, `places.txt` and `menus.txt`, an entry a number, one line each ([ART_PACKS.md](ART_PACKS.md), "The other words"). To add a word a new screen draws, give it a number of `menus.txt` that is free in `LABEL`, and draw it with `mText`.

- The values: [`LIST`](../src/mods/wordpack.c), [`LABEL`](../src/mods/wordpack.c), [`STRIP`](../src/mods/wordpack.c)
- Decided by: [`CtWordPackMenu`](../src/mods/wordpack.c), [`CtFightWordsStrip`](../src/mods/fightwords.c), [`CtFightWordsMessage`](../src/mods/fightwords.c), [`CtMapWords`](../src/mods/mapwords.c)
- Shown or played by: [`mText`](../src/render/menu_draw.c), [`battleHudRenderStrip`](../src/render/battle_draw.c), [`CtMarkTile`](../src/render/marks8.c)

### How do I export the game's own art, sounds and texts to start a pack from?

The Export buttons in F1, Video write to `packs/original`, of the figures only the seven heroes (any other needs --art-export with its sheet's number); the texts' function is `CtTextsExport` in `src/mods/textpack.c`; --art-export, --art-export-map, --songs-export, --effects-export and --texts-export do it from a command line. The songs and the effects come with a `where.txt`: where the game plays each.

- Decided by: [`CtArtExport`](../src/mods/artpack.c), [`CtMapArtExport`](../src/mods/artmap.c), [`CtEffectsExport`](../src/mods/effects_export.c), [`CtSongsExport`](../src/mods/songs_export.c), [`CtSoundsWhere`](../src/mods/sounds_where.c)
- Shown or played by: [`artPackRows`](../src/platform/overlay.cpp)

### Where is my save file, and how is it read and written?

It is `ct_sram.srm` in the game's data folder, in the cartridge's own 8 KB layout, so a cartridge or emulator save can take its place while the game is closed (it is read once and written back whole); the environment variable `CT_SRAM` names another file.

- The values: [`g_sram`](../src/app/field_state.c)
- Decided by: [`fieldSram`](../src/app/field_state.c), [`fieldSramStore`](../src/app/field_state.c), [`CtSaveRepairSwapIn`](../src/core/menu/save_repair.c)

### What do F5 and F9 save and load, and why does F9 sometimes refuse?

No option changes them: they are debug keys. F5 writes a numbered capture each time and, only in a room, also `ct_debug.state` (and its .apu sound file) in the folder the game runs in; F9 reads `ct_debug.state` alone, waits out a load and refuses during a fight or a menu, as `fieldFrameOwner` says.

- The values: [`F9_WAIT_FRAMES`](../src/app/field_frameloop.c)
- Decided by: [`fieldDebugSaveKeys`](../src/app/field_frameloop.c), [`fieldFrameOwner`](../src/app/field_frameloop.c), [`fieldStateSave`](../src/app/field_snapshot.c)
- Shown or played by: [`fieldDebugSay`](../src/app/field_frameloop.c)

### What is ct_assets.dat, and when does the game refuse it or make it again?

It holds the game's maps, scripts, pictures and tables, and the setup makes it from your ROM (`assets/extract_assets.py`) in the data folder; a pack never changes it. The game refuses a file that is damaged or cut short, and the packaged game runs the setup again when the file's revision stamp is not `CT_DATA_REVISION`, that is, when another version made it. A new kind of data needs a CT_ASSET_* type in `src/assets/assets.h`, its reader in code and a new stamp (`tools/gen/data_revision.py`).

- The values: [`CT_ASSET_SPRITE`](../src/assets/assets.h), [`CT_DATA_REVISION`](../src/data_revision.h)
- Decided by: [`CtAssetsOpen`](../src/assets/assets.c), [`CtAssetsFileCurrent`](../src/assets/assets.c), [`CtLauncherReady`](../src/platform/launcher.c)

### What is ct_wide.dat, and how do the Steam margins get on the screen?

Option steam_margins=1 together with a widescreen (widescreen= other than off), both under `[video]`, and `ct_wide.dat` in the data folder, made from your own Steam copy by the setup or `tools/steam_wide.py`; a pack cannot replace these margins.

- The values: [`CtWideExt`](../src/mods/widext.h)
- Decided by: [`widextLoad`](../src/mods/widext.c), [`CtWideExtGet`](../src/mods/widext.c), [`fieldWideExtPic`](../src/app/field_wide.c)
- Shown or played by: [`fieldPastEdge`](../src/app/field_wide.c)
