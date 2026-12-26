// field.c main()'s frame-loop blocks for the test drives (field_tests.h). Moved out of field.c unchanged
// (docs/ROADMAP.md D8).
#include "rom_verify.h"
#include "romview.h"     // the ROM's small tables in ct_assets.dat (CT_ASSET_TABLE)
#include "SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <math.h>
#ifdef __APPLE__
#include "macos.h"
#endif
#include "scene.h"
#include "assets.h"
#include "lz.h"          // ct_lz_load_cost: the ROM's cost of a location load
#include "ct_vm.h"
#include "field_vm.h"     // ct_vm.c / scene.c calls kept out of the oracle's headers
#include "ct_cpu_infra.h"    // the oracle, linked in for CT_FIELDLOCK
#include "ct_lake_state.h"
#include "battle.h"      // the battle module (the op 0xD8 handoff)
#include "objslot.h"     // FD/E292, FD/E39C: the location's colour animation records
#include "settings.h"    // player options (ct_settings.ini)
#include "overlay.h"     // the F1 options overlay (a stub without third_party/imgui)
#include "touchpad.h"    // on-screen gamepad (on by default on Android only)
#ifdef __ANDROID__
#include "android.h"     // the device's data paths
#endif
#include "launcher.h"    // data folder and ROM screen (Windows, Linux)
#include "present.h"     // window and render backend
#include "motion.h"      // internal scale and frames between (mods)
#include "fieldnative.h" // frames between, drawn from the map layers and sprites
#include "widext.h"      // widescreen margins from ct_wide.dat (a mod)
#include "tileanim.h"    // FD/DE98, FD/E022: animated BG tiles
#ifdef CT_DATAFREE
#include "datapack.h"    // data-free build: the tables below come from the pack
#endif
#include "tables/ow_gullmap.h" // ROM tile -> captured gull atlas slot
#include "oam.h"            // CtActorScreenCoords
#include "menu.h"
#include "menu_cost.h"         // the menu open's NMI-off stretch, priced
#include "field_cost.h"        // the reload after a menu close, priced (C0/01A5, C0/286C)
#include "title_intro.h"        // the X-button menu entry (C0/192F -> C2/8000 mode 1)
#include "audio.h"       // sound: driver upload, $2140-43 ports
#include "seq_xlat.h"    // $C3 stages translated from the ROM
#include "wipe.h"        // window wipe C3/01E4, C3/02DD; overworld window object C6/E241
#include "seq_gwarp.h"   // the gate warp (op 0xFF $80-$8F, bank $FD)
#include "seq_race.h"    // the race (entry 0, `FF 00` / `FF 09`): logic
#include "seq_pic.h"     // the race's picture (src/seq_racepic.c)
#include "seq_ending.h"   // the ending's $C3 stage (FF 2A/2B/2E/2F)
#include "seq_endingpic.h"   // its picture (entries 11, 14, 15)
#include "seq_entry3.h"   // entry 3 (FF 23, after the Blackbird)
#include "seq_entry4.h"   // entry 4 (FF 24, the Tyranno Lair: Lavos falls)
#include "debug_sections.h"
#include "seq_entry5pic.h"
#include "seq_entry5.h"   // entry 5 (C0/260E's A = 85: the vortex after Magus)
#include "seq_entry6.h"   // entry 6 (FF 26, the Epoch into Lavos's shell)
#include "seq_entry7.h"   // entry 7 (FF 07, the Day of Lavos after the lost final battle)
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "field_canvas.h"  // the compositor's surface the other drawers plot through
#include "battle_draw.h"   // the battle's picture (src/battle_draw.c)
#include "battle_pieces.h"
#include "scene_art.h"     // scene adjustments' art past a stage's edge (a mod)
#include "tables/ct_charbase.h" // $CC:0000 character base stats (new game)
#include "collision.h"   // CtCollisionShapeSolid (C0/9AD3)
#include "player.h"      // CtPlayerControl, input -> velocity (C0/881E)
#include "move.h"        // CtPlayerAnimSelect, the lead's facing/anim (C0/9E84)
#include "tables/ct_ng_pan.h"      // new-game pan: start camera and length
#include "world.h"       // the overworld engine
#include "ct_owobj.h"    // overworld object block layout (shared with world.c)
#include "tables/ow_era_placard.h"   // the era placard, captured per era from the oracle
#include "ct_owobj.h"        // (the placard is an overworld object)
#include "field_modes.h"
#include "field_treasure.h"
#include "field_window.h"
#include "field_sfx.h"
#include "field_caption.h"
#include "field_winrom.h"
#include "field_collide.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "field_load.h"
#include "field_battle.h"
#include "battle_ram.h"
#include "field_pad.h"
#include "field_menubuf.h"
#include "field_lock.h"
#include "field_main.h"
#include "field_menu.h"
#include "tables/ct_charbase.h"
#include "field_setup.h"
#include "field_tests.h"
#include "field_scene.h"
#include "field_ram.h"
#include "menu_ram.h"

// main()'s frame loop, the block under `if (btDone || fm->frameNo >= fm->selftestFrames - 1)`: moved out unchanged (D8).
void fieldBattleTestEnd(FieldMain* fm, uint8_t* s, uint8_t* g, int locW, int ackedBack) {
  int ok = 0, tot = 0;
#define BTCHK(cond, ...) do { tot++; if (cond) ok++; else { printf("battletest: MISMATCH "); printf(__VA_ARGS__); printf("\n"); } } while (0)
  if (locW == 19) {
    // ---- FOREST scenario (battle_scenario2.md T4.1/T4.4): 3x Hetake ----
    // Staged enemy recs $29BF+12*slot (T4.1, against the oracle's forest_pre.raw.wram capture).
    static const uint8_t kFRec[3][12] = {
      { 0x07,0x03,0x08,0x0F,0x05,0x5E,0x00,0x00,0x01,0x40,0xC0,0x7F },
      { 0x05,0x05,0x08,0x0F,0x05,0x5E,0x00,0x00,0x01,0x40,0xC0,0x7F },
      { 0x0A,0x07,0x08,0x0F,0x04,0x5E,0x00,0x00,0x01,0x40,0xC0,0x7F },
    };
    // Byte +4 ($0F01,X, the animation frame) is excluded: a FIFO pop in C0/CA76's drain commits it, which the port
    // runs to completion where the ROM's raster deadline stops it (frame_wiring.md); its values are printed below.
    // +0..+4 come from the staging snapshot: the exit's CF/FC08 has rewritten them by now (g_stagedRecs).
    for (int slot = 0; slot < 3; slot++) {
      uint8_t got[12];
      memcpy(got, s + 0x29BF + slot * 12, 12);
      memcpy(got, g_stagedRecs + (0x29BF - 0x29B0) + slot * 12, 5);
      int bad = 0;
      for (int k = 0; k < 12; k++) if (k != 4 && got[k] != kFRec[slot][k]) bad = 1;
      BTCHK(!bad,
            "$%04X slot%d rec mismatch (excl +4): got %02X %02X %02X %02X .. %02X... want %02X %02X %02X %02X .. %02X...",
            0x29BF + slot * 12, slot,
            got[0], got[1], got[2], got[3], got[5],
            kFRec[slot][0], kFRec[slot][1], kFRec[slot][2], kFRec[slot][3], kFRec[slot][5]);
    }
    printf("battletest: anim-frame bytes (+4 = $0F01, EXCLUDED -- the accepted 1-frame drain lead):"
           " got %02X %02X %02X, oracle %02X %02X %02X\n",
           g_stagedRecs[0x0F + 4], g_stagedRecs[0x0F + 12 + 4], g_stagedRecs[0x0F + 24 + 4],
           kFRec[0][4], kFRec[1][4], kFRec[2][4]);
    // $AF0D (the id mirror, written by stageAll only; unlike $AF02, the live alive-list, it is never
    // rewritten by battleApplyDamage on death) stays 5E 5E 5E FF.. through a whole fight, so this check
    // holds under CT_BATTLE_DEBUGEND (pre-combat) and CT_BATTLE_MASHA (post-victory) alike.
    static const uint8_t kIdMirror[8] = { 0x5E,0x5E,0x5E,0xFF,0xFF,0xFF,0xFF,0xFF };
    BTCHK(memcmp(s + 0xAF0D, kIdMirror, 8) == 0, "$AF0D=%02X%02X%02X%02X.. want 5E5E5EFF.. (id mirror)",
          s[0xAF0D], s[0xAF0E], s[0xAF0F], s[0xAF10]);
    BTCHK(s[0x2989] == 0x02, "$2989=%02X want 02 (D8 imm1)", s[0x2989]);
    BTCHK(s[0x2A1F] == 0x00, "$2A1F=%02X want 00 (D8 imm2)", s[0x2A1F]);
    BTCHK(s[0x2980] == 0x00 && s[0x2981] == 0x01 && s[0x2982] == 0x80,
          "$2980..2=%02X%02X%02X want 000180 (party: Crono+Marle)", s[0x2980], s[0x2981], s[0x2982]);
    int hpMax = s[0x5FB2] | (s[0x5FB3] << 8);       // Hetake slot0 block $5FAD: +5 maxHP
    char nm[16]; CtBattleEnemyName(0x5E, nm, sizeof nm);
    int statsOk = (s[0x5FAD] == 0x5E && hpMax == 14 && strcmp(nm, "Hetake") == 0);
    printf("battletest: battle f%d, id $5FAD=%02X maxHP=%d name='%s' ack=%s\n",
           fm->btBattleFrame, s[0x5FAD], hpMax, nm, ackedBack ? "clean" : "PENDING");
    if (fm->liveHost.endReason == 1)
      printf("battleloop: victory f%d pcAttacks=%d cronoHP=%d marleHP=%d\n",
             fm->liveHost.frames, fm->liveHost.pcAttacks,
             s[0x5E30] | (s[0x5E31] << 8),
             (s[0x2981] & 0x80) ? -1 : (s[0x5EB0] | (s[0x5EB1] << 8)));
    if (fm->liveHost.endReason == 3)                     // the run-off end (battle_flee.md 5.2)
      printf("battleloop: flee f%d cronoHP=%d marleHP=%d 1EC=%d\n", fm->liveHost.frames,
             s[0x5E30] | (s[0x5E31] << 8), (s[0x2981] & 0x80) ? -1 : (s[0x5EB0] | (s[0x5EB1] << 8)), fm->liveHost.glb[0x1EC]);
    if (getenv("CT_SOLIDLIVE")) { int g = 0, d = 0, n = CtSceneSolidLive(&g, &d); printf("solidlive: battletest entered=%d gated=%d reached=%d deflected=%d\n", n, g, n - g, d); }
    printf("battletest: %s (staging %d/%d, stats %s (Hetake HP 14), ack %s)\n",
           (ok == tot && statsOk && ackedBack) ? "PASS" : "FAIL",
           ok, tot, statsOk ? "OK" : "BAD", ackedBack ? "clean" : "PENDING");
  } else {
    // ---- GATO scenario ----
    // GATO slot-3 record pinned from the oracle staging capture (gato_t2.raw.wram @ $29E3)
    static const uint8_t kSlot3[12] = { 0x08,0x06,0x08,0x0F,0x04,0x92,0x00,0x42,0x01,0x00,0x80,0x7F };
    for (int bi = 0; bi < 12; bi++) {
      // +7 has two correct values: the staging holds 0x42 (bit 6 = the field object's move-mode 6, bit 1 = $1201 & 3)
      // and C1/B3BB masks it to 0x40 at every battle exit (writer C1:B3C6) -- 0x42 after a pre-combat end
      // (CT_BATTLE_DEBUGEND), 0x40 after a fought-out victory. +0..+4 come from the staging snapshot (the exit's
      // CF/FC08 rewrites them).
      int want = kSlot3[bi], got = (bi < 5) ? g_stagedRecs[0x29E3 - 0x29B0 + bi] : s[0x29E3 + bi];
      BTCHK(got == want || (bi == 7 && got == (want & 0x40)),
            "$%04X=%02X want %02X (GATO slot-3 rec +%d)", 0x29E3 + bi, got, want, bi);
    }
    BTCHK(s[0x19D] == 0x10, "$019D=%02X want 10 (eligible list = obj8*2)", s[0x19D]);
    BTCHK(s[0x19E] == 0x80, "$019E=%02X want 80 (list terminator)", s[0x19E]);
    BTCHK(s[0x2989] == 0x92, "$2989=%02X want 92 (D8 imm1)", s[0x2989]);
    BTCHK(s[0x2A1F] == 0x20, "$2A1F=%02X want 20 (D8 imm2)", s[0x2A1F]);
    BTCHK(s[0x102] == 8 && s[0x103] == 11, "$0102/03=(%d,%d) want (8,11) (lead respawn cell)", s[0x102], s[0x103]);
    BTCHK(s[0x1A3 + 3] == 0x10, "$01A6=%02X want 10 (slot-3 back-map)", s[0x1A3 + 3]);
    int hpMax = s[0x6132] | (s[0x6133] << 8);        // GATO block $612D (slot 3): +5 maxHP
    char nm[16]; CtBattleEnemyName(0x92, nm, sizeof nm);
    int statsOk = (s[0x612D] == 0x92 && hpMax == 76 && strcmp(nm, "Gato") == 0);
    int ptsOk = (g[0x52] == 0x0F);
    printf("battletest: battle f%d, id $612D=%02X maxHP=%d name='%s' points=$%02X\n",
           fm->btBattleFrame, s[0x612D], hpMax, nm, g[0x52]);
    // --- battleloop: pin a real (non-debug) HP-kill resolution (CT_BATTLE_MASHA fight). endReason==1
    //     = the ATB loop's victory ($7F01EC=0). Module victory frame + PC attacks + final party HPs.
    if (fm->liveHost.endReason == 1)
      printf("battleloop: victory f%d pcAttacks=%d cronoHP=%d marleHP=%d\n",
             fm->liveHost.frames, fm->liveHost.pcAttacks,
             s[0x5E30] | (s[0x5E31] << 8),
             (s[0x2981] & 0x80) ? -1 : (s[0x5EB0] | (s[0x5EB1] << 8)));
    if (fm->liveHost.endReason == 3)                     // the run-off end (battle_flee.md 5.2)
      printf("battleloop: flee f%d cronoHP=%d marleHP=%d 1EC=%d\n", fm->liveHost.frames,
             s[0x5E30] | (s[0x5E31] << 8), (s[0x2981] & 0x80) ? -1 : (s[0x5EB0] | (s[0x5EB1] << 8)), fm->liveHost.glb[0x1EC]);
    if (getenv("CT_SOLIDLIVE")) { int g = 0, d = 0, n = CtSceneSolidLive(&g, &d); printf("solidlive: battletest entered=%d gated=%d reached=%d deflected=%d\n", n, g, n - g, d); }
    printf("battletest: %s (staging %d/%d, stats %s (Gato HP 76), points %s)\n",
           (ok == tot && statsOk && ptsOk) ? "PASS" : "FAIL",
           ok, tot, statsOk ? "OK" : "BAD", ptsOk ? "0F" : "MISSING");
  }
#undef BTCHK
  fm->running = 0;
}

// main()'s frame loop, the block under `if (fm->menuTest)`: moved out unchanged (D8).
void fieldMenuTestFrame(FieldMain* fm, CtMenuHost* mhp, int* closeReqp) {
  // Scripted sub-screen drive (no SDL): the ribbon canary is pinned at menuT==20 (screen 0, opt 0).
  // Then Right (opt 1 = Item), A (screen 2), assert the item name decoded from ROM $CC, dump the Item
  // frame, B (back to the ribbon, screen 0), close the menu.
  if (fm->menuT == 21) fm->menuOpt = CtMenuRibbonStep(fm->menuOpt, +1);   // Right: opt 0 -> 1 (Item)
  if (fm->menuT == 22) fm->menuScreen = fm->menuOpt + 1;                  // A (C2/9A77-9A81): $0067 := 2 (Item)
  if (fm->menuT == 30) {                                          // Item screen settled (rendered above)
    long rl = 0; const uint8_t* rb = CtBattleRom(&rl);
    int ids[8], cnts[8], nn = 0;
    for (int i = 0; i < 0xF2 && nn < 8; i++) { int id = fm->s7[0x2400 + i]; if (!id) break;
      ids[nn] = id; cnts[nn] = fm->s7[0x2500 + i]; nn++; }
    char nm0[16] = ""; if (nn > 0) CtMenuItemName(rb, rl, ids[0], nm0, sizeof nm0);
    int nameOk = (nn >= 1 && !strcmp(nm0, "Pendant"));        // 0xD6 -> "Pendant" (ROM $CC/0B5E)
    printf("menuitem: screen=%d items=[%s%s] %s\n", fm->menuScreen, nm0, (nn > 1 ? ",..." : ""),
           (fm->menuScreen == 2 && nameOk) ? "PASS" : "FAIL");
    if (fm->shot) {                                               // dump the Item frame (visual compare)
      char ishot[600]; snprintf(ishot, sizeof ishot, "%s.item.raw", fm->shot);
      FILE* fp = fopen(ishot, "wb");
      if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
                fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
    }
    fm->mtItemOk = (fm->menuScreen == 2 && nameOk);
  }
  if (fm->menuT == 31) fm->mtItemOk = (fm->mtItemOk && fm->menuScreen == 2); // (still on Item before B)
  if (fm->menuT == 32) { fm->menuScreen = 0;                          // B (C2/9A98): sub-screen -> ribbon (screen 0)
                     fm->mtItemOk = (fm->mtItemOk && fm->menuScreen == 0); }
  // Scripted Status drive: from the ribbon (opt 1 after the Item flow) Left -> opt 0 (Equip/Status),
  // A -> screen 1 char select on the first PC (Crono, slot 0), A -> Crono's detail, assert the
  // char-sheet decode (name/LV/HP + weapon + a few stats), dump the frame, B -> char select, B -> ribbon,
  // then close.
  if (fm->menuT == 34) fm->menuOpt = CtMenuRibbonStep(fm->menuOpt, -1);   // Left: opt 1 -> 0 (Equip/Status)
  if (fm->menuT == 35) { fm->menuScreen = 1; fm->menuStatSub = 0; fm->menuStatSlot = 0;   // A -> screen 1 char-select
    for (int k = 0; k < 3; k++) if (!(fm->s7[0x2980 + k] & 0x80)) { fm->menuStatSlot = k; break; } }
  if (fm->menuT == 36 && fm->shot) {                                  // dump the char-select frame (hand on PC)
    char cshot[600]; snprintf(cshot, sizeof cshot, "%s.select.raw", fm->shot);
    FILE* fp = fopen(cshot, "wb");
    if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
              fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
  }
  if (fm->menuT == 37) { fm->menuStatSub = 1; fm->menuStatChar = fm->s7[0x2980 + fm->menuStatSlot] & 7; }  // A -> detail
  if (fm->menuT == 42) {                                          // Status detail settled (rendered above)
    long rl = 0; const uint8_t* rb = CtBattleRom(&rl);
    const uint8_t* sh = fm->s7 + 0x2600 + (size_t)(fm->menuStatChar & 7) * 0x50;
    const char* cnm = CtNewGameName(fm->menuStatChar & 7);
    int lv = sh[0x12], hp = sh[3] | (sh[4] << 8);
    char wpn[16] = ""; CtMenuItemName(rb, rl, sh[0x29], wpn, sizeof wpn);   // +0x29 Weapon id -> name
    int pwr = sh[0x0B], mdef = sh[0x11], next = sh[0x2B] | (sh[0x2C] << 8);
    int spd = sh[0x0D] + 1;                                  // Speed displays raw+1 (oracle: raw 12 -> 13)
    int ok = (fm->menuScreen == 1 && fm->menuStatSub == 1 && !strcmp(cnm, "Crono")
              && lv == 1 && hp == 70 && !strcmp(wpn, "Wood Sword")
              && pwr == 5 && spd == 13 && mdef == 2 && next == 20);  // sheet $2600: +29 wpn, +0B pwr, +0D spd, +11 mdef, +2B next
    printf("menustatus: screen=%d char=%s lv%d hp%d wpn=%s pwr%d spd%d mdef%d next%d %s\n",
           fm->menuScreen, cnm, lv, hp, wpn, pwr, spd, mdef, next, ok ? "PASS" : "FAIL");
    if (fm->shot) {                                               // dump the Status frame (visual compare)
      char sshot[600]; snprintf(sshot, sizeof sshot, "%s.status.raw", fm->shot);
      FILE* fp = fopen(sshot, "wb");
      if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
                fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
    }
    fm->mtStatusOk = ok;
  }
  if (fm->menuT == 44) { fm->menuStatSub = 0;                         // B: detail -> char-select (two-level back)
                     fm->mtStatusOk = (fm->mtStatusOk && fm->menuScreen == 1 && fm->menuStatSub == 0); }
  if (fm->menuT == 46) { fm->menuScreen = 0;                          // B: char-select -> ribbon (screen 0)
                     fm->mtStatusOk = (fm->mtStatusOk && fm->menuScreen == 0); }
  // Scripted Tech drive: from the ribbon (opt 0) Right,Right -> opt 2 (Tech), A -> screen 3 char select
  // on Crono (slot 0), A -> Crono's Single-tech detail; assert the learned-tech decode (name + MP from
  // the ROM $CC tables, gated on the FF/F850 learned bitfield), dump the frame, B -> char select,
  // B -> ribbon.
  if (fm->menuT == 48) fm->menuOpt = CtMenuRibbonStep(fm->menuOpt, +1);   // Right: opt 0 -> 1
  if (fm->menuT == 49) fm->menuOpt = CtMenuRibbonStep(fm->menuOpt, +1);   // Right: opt 1 -> 2 (Tech)
  if (fm->menuT == 50) { fm->menuScreen = 3; fm->menuStatSub = 0; fm->menuStatSlot = 0;   // A -> screen 3 char-select
    for (int k = 0; k < 3; k++) if (!(fm->s7[0x2980 + k] & 0x80)) { fm->menuStatSlot = k; break; } }
  if (fm->menuT == 51) { fm->menuStatSub = 1; fm->menuStatChar = fm->s7[0x2980 + fm->menuStatSlot] & 7; }  // A -> detail
  if (fm->menuT == 56) {                                          // Tech detail settled (rendered above)
    long rl = 0; const uint8_t* rb = CtBattleRom(&rl);
    int cid = fm->menuStatChar & 7; const char* cnm = CtNewGameName(cid);
    int tids[8], mps[8]; int tn = CtMenuTechList(mhp, cid, 0, tids, mps, NULL, NULL, 8);   // tab 0 = Single
    char t0[16] = ""; if (tn > 0) CtMenuTechName(rb, rl, tids[0], t0, sizeof t0);   // 1 -> "Cyclone"
    int ok = (fm->menuScreen == 3 && fm->menuStatSub == 1 && !strcmp(cnm, "Crono")
              && tn == 1 && !strcmp(t0, "Cyclone") && tn > 0 && mps[0] == 2);
    printf("menutech: screen=%d char=%s techs=%d tech0=%s mp%d %s\n",
           fm->menuScreen, cnm, tn, t0, tn > 0 ? mps[0] : 0, ok ? "PASS" : "FAIL");
    if (fm->shot) {                                               // dump the Tech frame (visual compare)
      char tshot[600]; snprintf(tshot, sizeof tshot, "%s.tech.raw", fm->shot);
      FILE* fp = fopen(tshot, "wb");
      if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
                fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
    }
    fm->mtTechOk = ok;
  }
  if (fm->menuT == 58) { fm->menuStatSub = 0;                         // B: detail -> char-select (two-level back)
                     fm->mtTechOk = (fm->mtTechOk && fm->menuScreen == 3 && fm->menuStatSub == 0); }
  if (fm->menuT == 60) { fm->menuScreen = 0;                          // B: char-select -> ribbon (screen 0)
                     fm->mtTechOk = (fm->mtTechOk && fm->menuScreen == 0); }
  // Scripted Config drive: from the ribbon (opt 2 after Tech) Right -> opt 3 (Config), A -> screen 4;
  // assert the settings list decode (name + value from the ROM FF/D3FE table and the live $7E0D86
  // config bytes, C2/C4BC's arithmetic, matched to the oracle's $0DCF), dump the frame, B -> ribbon.
  if (fm->menuT == 62) fm->menuOpt = CtMenuRibbonStep(fm->menuOpt, +1);   // Right: opt 2 -> 3 (Config)
  if (fm->menuT == 63) { fm->menuScreen = fm->menuOpt + 1; fm->menuCfgCur = 0; }   // A (C2/9A77-9A81): $0067 := 4 (Config)
  if (fm->menuT == 70) {                                          // Config screen settled (rendered above)
    char line[512]; int ln = 0, c = 0;
    for (int i = 0; i < CT_MENU_CONFIG_COUNT; i++) {          // build the full list
      char nn[24], vv[12];
      if (!CtMenuConfigItem(mhp, i, nn, sizeof nn, vv, sizeof vv)) break;
      ln += snprintf(line + ln, sizeof line - ln, "%s%s=%s", i ? "|" : "", nn, vv);
      c++;
    }
    int ok = (fm->menuScreen == 4 && c == 12                      // the pinned oracle values (menu_open_gato2):
              && strstr(line, "Stereo=On")                    //   cursor0 $0DCF=0x28 -> "On" (recon)
              && strstr(line, "Battle Mode=Active")           //   $0D89=1 base 0x18 -> 0x19 "Active"
              && strstr(line, "Battle Speed=|")               //   $0D91=0 base 0x1E -> 0x1E "" (blank)
              && strstr(line, "Control Pad=Standard")         //   $0D87=0 base 0x16 -> 0x16 "Standard"
              && strstr(line, "Skill/Item Info.=On")          //   $0D8F=1 base 0x1A -> 0x1B "On"
              && strstr(line, "Battle Mes. Speed=5"));        //   $0D90=4 base 0x2A -> 0x2E "5"
    printf("menuconfig: screen=%d sets=%d %s %s\n", fm->menuScreen, c, line, ok ? "PASS" : "FAIL");
    if (fm->shot) {                                               // dump the Config frame (visual compare)
      char cshot[600]; snprintf(cshot, sizeof cshot, "%s.config.raw", fm->shot);
      FILE* fp = fopen(cshot, "wb");
      if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
                fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
    }
    fm->mtConfigOk = ok;
  }
  if (fm->menuT == 72) { fm->menuScreen = 0;                          // B: Config -> ribbon (screen 0)
                     fm->mtConfigOk = (fm->mtConfigOk && fm->menuScreen == 0); }
  // Scripted Form drive (menu_open_items.md 3.1). At storyline 08 the ROM refuses screen 5: its
  // substate-0 handler C2/C627 computes ($0F0B + $0F0C) and bounces back to the ribbon when it is < 2,
  // and Crono is locked by $7F01DF, leaving one exchangeable member. The drive goes through the
  // player's A-handler and asserts the refusal, and tests CtMenuFormSwap (C2/C70C) as a direct call.
  if (fm->menuT == 74) fm->menuOpt = CtMenuRibbonStep(fm->menuOpt, +1);   // Right: opt 3 -> 4 (Form)
  if (fm->menuT == 75) {                                          // A on opt 4 -> the gate decides
    int gFree = 0, gRes = 0;
    CtMenuFormRoster(fm->s7, fm->glb, &gFree, &gRes);
    int wouldOpen = (gFree + gRes) >= 2;
    fm->menuScreen = wouldOpen ? 5 : 0;                           // C2/C634 BCS open / C2/C636 STZ $67
    fm->menuFormPick = -1;                                        // C2/C649 scans the panel array
    fm->menuFormSlot = CtMenuFormEntryCell(fm->s7, fm->glb);              //   from cell 0, not $2980
    printf("menugate: opt4 A -> $0F0B=%d $0F0C=%d $7F01DF=%02X sum=%d -> screen=%d (%s)\n",
           gFree, gRes, fm->glb[0x01DF], gFree + gRes, fm->menuScreen,
           wouldOpen ? "OPEN" : "REFUSE -- the ROM bounces to the ribbon");
  }
  if (fm->menuT == 76) fm->menuFormPick = fm->menuFormSlot;               // A: pick slot 0 (C2/C674 -> $0F00)
  if (fm->menuT == 77) fm->menuFormSlot = 1;                          // Down: cursor -> slot 1 (Marle)
  if (fm->menuT == 78) {                                          // A: pick slot 1 -> swap (C2/C70C)
    int b0 = fm->s7[0x2980], b1 = fm->s7[0x2981];
    // Roster slots, not cursor cells: the gate above refused, so there is no picker state (with
    // Crono locked the cursor has one selectable cell). The routine C2/C70C is called directly; the
    // player path's entry-vs-cell indexing is graded by field-menu-form-panels-compacted.
    CtMenuFormSwap(fm->s7, 0, 1);
    fm->menuFormPick = -1;
    int a0 = fm->s7[0x2980], a1 = fm->s7[0x2981], a2 = fm->s7[0x2982];
    // The verdict is about the swap routine (C2/C70C); the gate above is asserted separately.
    int ok = (b0 == 0x00 && b1 == 0x01 && a0 == 0x01 && a1 == 0x00 && a2 == 0x80);
    // The entry gate (C2/C627 + C2/CD2B) is printed with the swap: $0F0B/$0F0C and the lock
    // bitfield decide whether screen 5 may open at all.
    int fFree = 0, fRes = 0;
    CtMenuFormRoster(fm->s7, fm->glb, &fFree, &fRes);
    printf("menuform: screen=%d party %02X,%02X -> %02X,%02X swap %s (gate $0F0B=%d $0F0C=%d $7F01DF=%02X -> %s)\n",
           fm->menuScreen, b0, b1, a0, a1, ok ? "PASS" : "FAIL",
           fFree, fRes, fm->glb[0x01DF],
           (fFree + fRes) >= 2 ? "OPEN" : "REFUSE");
    fm->mtFormOk = ok;
  }
  if (fm->menuT == 79 && fm->shot) {                                  // dump the Form frame (post-swap, visual)
    char fshot[600]; snprintf(fshot, sizeof fshot, "%s.form.raw", fm->shot);
    FILE* fp = fopen(fshot, "wb");
    if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
              fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
  }
  if (fm->menuT == 80) { CtMenuFormSwap(fm->s7, 0, 1);                // swap back: restore 00 01 80 (the resume
    fm->mtFormOk = (fm->mtFormOk && fm->s7[0x2980] == 0x00 && fm->s7[0x2981] == 0x01 && fm->s7[0x2982] == 0x80); }  // must match)
  if (fm->menuT == 82) { fm->menuScreen = 0;                          // B: Form -> ribbon (screen 0)
                     fm->mtFormOk = (fm->mtFormOk && fm->menuScreen == 0); }
  // Scripted Save drive (menu_open_items.md 4.1). With no save point the ROM refuses screen 6: C2/CEDC tests bit
  // 6 of ($0D34|$0294|$0299|$029E), and C2/9875 set $0D34 = 0xFFFF at the open ($0100 < 0x1F0, $7F01CE bit 15
  // clear). The drive asserts the refusal and tests CtMenuSaveSlot (FF/F9C4 signature + C2/D19F summary) as a
  // direct call.
  if (fm->menuT == 84) fm->menuOpt = CtMenuRibbonStep(fm->menuOpt, +1);   // Right: opt 4 -> 5 (Save)
  if (fm->menuT == 85) {                                          // A on opt 5 -> the gate decides
    int wouldOpen = CtMenuSaveCanOpen(fm->s7, fm->glb);
    fm->menuScreen = wouldOpen ? 6 : 0; fm->menuSaveCur = 0;          // C2/CEEA BEQ open / C2/CEEC STZ $67
    int loc = fm->s7[0x0100] | (fm->s7[0x0101] << 8);
    printf("menusavegate: opt5 A -> $0100=%04X $7F01CE=%02X%02X $0294|99|9E=%02X -> screen=%d (%s)\n",
           loc, fm->glb[0x01CF], fm->glb[0x01CE],
           fm->s7[0x0294] | fm->s7[0x0299] | fm->s7[0x029E], fm->menuScreen,
           wouldOpen ? "OPEN" : "REFUSE -- the ROM bounces to the ribbon");
  }
  if (fm->menuT == 90) {                                          // slot reader under test (direct call)
    char sl[64]; int sn = 0, used = 0;
    for (int i = 0; i < CT_MENU_SAVE_SLOTS; i++) {            // read each slot (all empty: no SRAM)
      CtMenuSaveSummary s; int u = CtMenuSaveSlot(mhp, i, &s);
      sn += snprintf(sl + sn, sizeof sl - sn, "%s%s", i ? "," : "", u ? "used" : "empty");
      used += u;
    }
    // The verdict is about the slot reader (the gate above decides screen 6): it must agree with
    // the ROM's validity gate slot by slot, with no SRAM (every slot empty) and with a written one.
    int ok = 1;
    for (int i = 0; i < CT_MENU_SAVE_SLOTS; i++) {
      CtMenuSaveSummary s2;
      const uint8_t* sg = mhp->sram ? mhp->sram + SR_SLOT_SIGNATURE + i * 2 : NULL;
      if (!!CtMenuSaveSlot(mhp, i, &s2) != (sg && sg[0] == 0x1B && sg[1] == 0xE4 && CtMenuSaveSlotSums(mhp->sram, mhp->sramLen, i))) ok = 0;
    }
    (void)used;
    printf("menusave: screen=%d slots=%d [%s] %s\n", fm->menuScreen, CT_MENU_SAVE_SLOTS, sl, ok ? "PASS" : "FAIL");
    if (fm->shot) {                                               // dump the Save frame (visual compare)
      char sshot[600]; snprintf(sshot, sizeof sshot, "%s.save.raw", fm->shot);
      FILE* fp = fopen(sshot, "wb");
      if (fp) { uint32_t w2 = CAMW, h2 = CAMH; fwrite(&w2, 4, 1, fp); fwrite(&h2, 4, 1, fp);
                fwrite(fm->fb, (size_t)CAMW * CAMH * 3, 1, fp); fclose(fp); }
    }
    fm->mtSaveOk = ok;
  }
  if (fm->menuT == 92) { fm->menuScreen = 0;                          // B: Save -> ribbon (screen 0)
                     fm->mtSaveOk = (fm->mtSaveOk && fm->menuScreen == 0); }
  if (fm->menuT == 94) (*closeReqp) = 1;                              // then close the whole menu (C2/82B4)
}

// main()'s frame loop, the block under `if (fm->sprTest)`: moved out unchanged (D8).
int fieldModeSprTest(FieldMain* fm) {
  // --sprtest: for every charId, the menu standing sprite the host composes and where it lands: sprite asset,
  // assembly frame, opaque crop and the placed box under both anchors. The regression check's expected boxes
  // come from oracle --peek captures (see the block above mBlitSprAnchored in menu.c); Robo, Ayla and Magus
  // come from spliced states, as no fixture has them in the active party.
  CtMenuHost sh; memset(&sh, 0, sizeof sh);
  for (int c = 0; c < 7; c++) sh.partySpr[c] = mnPartySpr[c];
  for (int c = 0; c < 7; c++) {
    uint32_t al3 = 0; const uint8_t* an3 = CtAssetGet(&fm->assets, CT_ASSET_SPRITEANIM, (uint32_t)c, &al3);
    const uint8_t* bl = mnPartySpr[c];
    printf("sprtest: char=%d %-5s spr=%d frame=%d", c, CtNewGameName(c), c, (an3 && al3 >= 5) ? an3[3] : -1);
    if (!bl) { printf(" NO ART\n"); continue; }
    printf(" blob=%dx%d", bl[0], bl[1]);
    for (int panel = 0; panel < 3; panel++) {
      int fy, fx, x0, x1, y0, y1;
      CtMenuFormGeom(panel, NULL, &fy, &fx);
      if (CtMenuSprBox(&sh, c, fx, fy, &x0, &x1, &y0, &y1))
        printf(" form%d=%d..%d,%d..%d", panel, x0, x1, y0, y1);
    }
    { int x0, x1, y0, y1;
      if (CtMenuSprBox(&sh, c, 28, 56, &x0, &x1, &y0, &y1))
        printf(" tech0=%d..%d,%d..%d", x0, x1, y0, y1); }
    printf("\n");
  }
  return 0;
}

// main()'s frame loop, the block under `if (rw)`: moved out unchanged (D8).
int fieldModeRenderWram(FieldMain* fm, const char* rw) {
  FILE* wf = fopen(rw, "rb");
  uint8_t* w = wf ? (uint8_t*)calloc(1, 0x20000) : NULL;
  if (w && fread(w, 1, 0x20000, wf) != 0x20000) { free(w); w = NULL; }
  if (wf) fclose(wf);
  if (!w) { printf("renderwram: FAIL (cannot read 128KB wram '%s')\n", rw); return 2; }
  { const char* sa = getenv("CT_BATTLE_RENDER_SETACT");        // force a seat active (driven-state fixture)
    if (sa) { int seat = atoi(sa) & 3; w[0x95D5] = (uint8_t)seat; w[0x95DC + seat] = 0;   // $95DC,seat = the menu LINE
              if (w[0xA6D9 + seat] == 0xFF) w[0xA6DE]++;                            //   cursor (0=Att default)
              w[0xA6D9 + seat] = (uint8_t)seat; w[0x9609] = 0;
              // ...and what the ROM does in answer: the queue head is that seat (C1/058A `$95D5 = $A6D9[$A6DD]`,
              // reached by C1/1224's L/R cycle) and the rebuild lays its command window into the frame rows
              // (C1/081E). The cartridge's own state (bat9_lake + Right x3, f189): $A6D9 = 00 FF 02, $95D5 = 02.
              w[0xA6DD] = (uint8_t)seat; CtBattleHudChromeRebuild(w); } }
  CtBattleHost hh; memset(&hh, 0, sizeof hh);
  // The ladder's per-seat pose is an index, and 0 is a valid one -- a memset-0 host would publish
  // pose 0 for every seat and paint it over the idle stance. Same reason fxKnockTarget/mvPendAtk/
  // fxAtkPose are re-armed to -1 below.
  for (int seat = 0; seat < 3; seat++) { hh.pcLadderPose[seat] = -1; hh.pcLadderWin[seat] = -1; }
  hh.mem = w; hh.glb = w + 0x10000; hh.frames = 400;          // past CT_BATTLE_COMBAT_LIVE_F (82) + every gate
  hh.renderFramesAbs = 1;                                      // (no boot ran: CtBattleRenderClock reads hh.frames as is)
  // CT_BATTLE_RENDERFRAME=<n>: render the seed at module frame n instead of 400, to reach the frame-count
  // gates (CT_BATTLE_COMBAT_LIVE_F = 82, the idle cycles, the bracket pulse). Below 82 the pre-combat baked
  // stance layer draws.
  { const char* rf = getenv("CT_BATTLE_RENDERFRAME"); if (rf) hh.frames = atoi(rf); }
  // CT_BATTLE_RENDER_VICTORYHOLD=<n>: put the seed in the victory state at hold frame n: arm the pose-window
  // ladder as C1/8186 -> C1/356D does (window +0x28) and tick its stepper n times, through the same
  // CtBattlePcLadderArm/Tick the battle loop calls. A mid-battle seed cannot reach the victory arm otherwise.
  { const char* vh = getenv("CT_BATTLE_RENDER_VICTORYHOLD");
    if (vh) { int n = atoi(vh); hh.victoryHold = n > 0 ? n : 1;
              CtBattlePcLadderArm(&hh, 0x28, 0);
              for (int t = 0; t < hh.victoryHold; t++) CtBattlePcLadderTick(&hh); } }
  for (int k = 0; k < 16; k++) { hh.palK[k] = -1; hh.palKind[k] = 0; }   // the live CGRAM page = the base page (0 would be black)
  // The rest of what the battle NMI and the boot leave in the host comes from the seed, not from zeros: the
  // per-combatant OBJ palette bytes are the ROM's $9888 (default) / $993C (live), and the CGRAM is the live
  // page CF/E3C0 uploads ($7E:2200).
  for (int i = 0; i < 11; i++) { BT_OBJPALDEF(&hh, i) = w[0x9888 + i]; BT_OBJPAL(&hh, i) = w[0x993C + i]; }
  // The three PC bytes are not seed state at all: CC/E6F8 stores 0A/0C/0E unconditionally, by seat, and a seed
  // captured before the boot (gato_t0: $9888 = 80 ..) would otherwise hand every seat slot 0.
  for (int i = 0; i < 3; i++) { BT_OBJPALDEF(&hh, i) = (uint8_t)(0x0A + 2 * i); if (w[0x993C + i] != 0x08) BT_OBJPAL(&hh, i) = BT_OBJPALDEF(&hh, i); }
  memcpy(hh.fxCgram, w + 0x2200, sizeof hh.fxCgram);
  // ...as the NMI shipped it: CF/E5AA writes the bracket's grey after the upload, so the picture of the seed's frame
  // carries the previous step (oracle gato_cyclone f392: $A4EF = 1F, WRAM $233C = D1:5980[1F], PPU = D1:5980[1E]).
  // A seed whose counter is not a running one (a pre-battle image) is left as it is.
  { long rl = 0; const uint8_t* rr0 = CtBattleRom(&rl);
    int a = w[0xA4EF];
    if (rr0 && a < 0x3E && rl > 0x115980 + 2 * 0x3E) {
      int m = w[0xA101] ? (w[0x9F46] ^ 0x08) : w[0x9F46];
      int c = ((m & 0x08) ? 0x1BC : 0x13C);                   // $23BC / $233C in the page
      int pa = (a == 0) ? 0x3D : a - 1;
      hh.fxCgram[c] = CtRomByte(rr0, 0x400000L, (long)(0x115980 + pa * 2)); hh.fxCgram[c + 1] = CtRomByte(rr0, 0x400000L, (long)(0x115980 + pa * 2 + 1));
    } }
  hh.fxKnockTarget = -1; hh.mvPendAtk = -1; hh.fxAtkPose = -1;   // inert action state (mvInited=0 -> the
                                                                 //   general enemy render reads the seed's
                                                                 //   own $974A/$96DE, facing_engine sec. 5)
  uint8_t* rfb = (uint8_t*)calloc((size_t)CAMW * CAMH, 3);    // black bg (combatant + HUD surface only)
  const uint8_t* rrom = CtBattleRom(NULL);
  // CT_BATTLE_IDLETRACE: before the render, run the idle-tick cursor walk (battle.c battleIdleWalk) from the seed's own
  // walk state for CT_BATTLE_IDLESWEEP frames (default 682); CT_BATTLE_WALKTRACE prints every commit/tick/defer. The
  // phase is the seed's $E5 (1 = the CPU in the idle tick's first wait, 0 = its second). battle_3pc_lucca_frog.md.
  if (getenv("CT_BATTLE_IDLETRACE")) {
    const char* sv = getenv("CT_BATTLE_IDLESWEEP"); int sw = sv ? atoi(sv) : 682;
    CtBattleIdleSeed(&hh, w);
    for (int sf = 1; sf <= sw; sf++) { hh.frames = sf; CtBattleIdleStep(&hh); }
    hh.frames = 400;
  }
  // CT_BATTLE_MVSWEEP=<n>: the same plus the mover: seed every per-slot mover byte from the WRAM
  // (CtBattleMoverSeed) and step the mode machine and the mover n frames with the idle walk; CT_BATTLE_MVTRACE
  // prints every phase step. The live feet compare with --monitor "7E1D0C:11,7E1D23:11,7E9737:8,7E98A7:8" on
  // the same state until the oracle's AI arms a new mode (this host runs no AI).
  { const char* mv = getenv("CT_BATTLE_MVSWEEP");
    if (mv) {
      int sw = atoi(mv);
      CtBattleIdleSeed(&hh, w); CtBattleMoverSeed(&hh, w);
      for (int sf = 1; sf <= sw; sf++) { hh.frames = sf; CtBattleIdleStep(&hh); CtBattleMoveStep(&hh); }
      hh.frames = 400;
    } }
  { static CtFramePieces pcs; CtFramePiecesClear(&pcs);         // (the painter records, battle_pieces.c draws)
    battleCombatantsRender(&pcs, w, &hh);                       // every combatant layer, in the ROM's
                                                              //   OAM order (the seed's own $1D23 Y sort)
    battleBracketRender(&pcs, w, &hh);                          // active-PC selection bracket (foot-anchored)
    CtFramePiecesDraw(&pcs, NULL, 0, pcs.n, rfb); }
  // CT_BATTLE_RENDER_RESULTLINE=<kind>:<val>: stage one victory reward line with its box in the held phase and
  // draw it where the interactive compose does, before the HUD strip, so the strip's overlap in a strip-top
  // battle shows. Host fields only; the line's cadence stays battle.c's.
  { const char* rlv = getenv("CT_BATTLE_RENDER_RESULTLINE");
    if (rlv) { int kind = 0, val = 9; sscanf(rlv, "%d:%d", &kind, &val);
               hh.resultKind[0] = (uint8_t)kind; hh.resultVal[0] = val; hh.resultN = 1;
               hh.resultLine = 0; hh.resultPhase = 1; hh.resultPhaseT = 0;
               hh.victoryHold = CT_BATTLE_VICTORY_CELEBRATE;
               CtBattleResultLineText(&hh, 0);                 // (the line's text into the strip, as the machine's post)
               long rrl = 0; (void)CtBattleRom(&rrl);
               battleResultsRender(rfb, &hh, fm->font, rrom, rrl); } }
  int rphase = (w[0x95D5] < 3) ? 1 : 0;
  { const char* bp = getenv("CT_BATTLEHUD_PHASE"); if (bp) rphase = atoi(bp); }
  // The iris band, read back from the pixels: snapshot the frame, draw the strip, and report which renderY
  // rows changed. That is the band $CA1E/$CA1F describe, measured rather than restated.
  uint8_t* pre = (uint8_t*)malloc((size_t)CAMW * CAMH * 3);
  if (pre) memcpy(pre, rfb, (size_t)CAMW * CAMH * 3);
  CtBattleHudRender(rfb, w, NULL);                           // a WRAM fixture: the image its NMI would upload
  if (pre) {
    int btop = -1, bbot = -1;
    for (int y = 0; y < CAMH; y++)
      if (memcmp(pre + (size_t)y * CAMW * 3, rfb + (size_t)y * CAMW * 3, (size_t)CAMW * 3)) {
        if (btop < 0) btop = y;
        bbot = y;
      }
    char bb[24];
    if (btop < 0) snprintf(bb, sizeof bb, "none");
    else          snprintf(bb, sizeof bb, "%d..%d(%d)", btop, bbot, bbot - btop + 1);
    printf("renderwram: hudband $CA1E=$%02X $CA1F=%d rows=%s\n", w[0xCA1E], w[0xCA1F], bb);
    free(pre);
  }
  printf("renderwram: phase=%d act=$%02X box2=%d\n", rphase, w[0x95D5],
         (rphase && w[0xA6DB] != 0xFF) ? 1 : 0);
  // Window origins, read back from the pixels. Every window here draws an unbroken white line on its second
  // row only, so each row with a >= 100 px white run marks a window top (row - 1), and the run length says
  // which: 147 = the HUD strip (boxes x2..253 with bevels), 249 = the results/message box. The list covers the
  // strip's per-battle side ($7E:2989 bit 1 -> g_bhudStripDy) and the message box's opposite side.
  { char runs[128]; int n = 0; runs[0] = 0;
    for (int y = 0; y < CAMH; y++) {
      int run = 0, best = 0;
      for (int x = 0; x < CAMW; x++) {
        const uint8_t* p = rfb + ((size_t)y * CAMW + x) * 3;
        if (p[0] == 255 && p[1] == 255 && p[2] == 255) { if (++run > best) best = run; }
        else run = 0;
      }
      if (best >= 100 && n < (int)sizeof runs - 16)
        n += snprintf(runs + n, sizeof runs - n, "%s%d:%d", n ? "," : "", y - 1, best);
    }
    printf("renderwram: hud $2989=$%02X bit1=%d windows=[%s]\n",
           w[0x2989], (w[0x2989] >> 1) & 1, runs); }
  // The message band, read back from the pixels: its height (the preset entry's cnt = $18) and two interior
  // rows of its colour ramp at a text-free column.
  { int top = -1, bot = -1;
    for (int y = 1; y < CAMH && top < 0; y++) {            // the message box's own white border row
      int run = 0, best = 0;
      for (int x = 0; x < CAMW; x++) { const uint8_t* p = rfb + ((size_t)y * CAMW + x) * 3;
        if (p[0] == 255 && p[1] == 255 && p[2] == 255) { if (++run > best) best = run; } else run = 0; }
      if (best >= 240) top = y - 1;
    }
    if (top >= 0) {
      bot = top;
      for (int y = top; y < CAMH && g_bBoxRow[y]; y++) bot = y;   // ...down the rows the window drew (its last
                                                           //  lines are the subtract's black: no pixel tells them)
      // Rows 3, 13 and 16 are the oracle's samples (battle_results_band.md); rows 19 and 20 are the two the lifted
      // window could not reach (the field band had clipped them), now the frame's own colours through the math.
      const uint8_t* q3 = rfb + ((size_t)(top + 3) * CAMW + 210) * 3;
      const uint8_t* q13 = rfb + ((size_t)(top + 13) * CAMW + 210) * 3;
      const uint8_t* q16 = rfb + ((size_t)(top + 16) * CAMW + 210) * 3;
      const uint8_t* q19 = rfb + ((size_t)(top + 19) * CAMW + 210) * 3;
      const uint8_t* q20 = rfb + ((size_t)(top + 20) * CAMW + 210) * 3;
      printf("renderwram: msgbox=%d..%d(%d) row3=%d,%d,%d row13=%d,%d,%d row16=%d,%d,%d row19=%d,%d,%d row20=%d,%d,%d\n", top, bot,
             bot - top + 1, q3[0] >> 3, q3[1] >> 3, q3[2] >> 3, q13[0] >> 3, q13[1] >> 3, q13[2] >> 3,
             q16[0] >> 3, q16[1] >> 3, q16[2] >> 3, q19[0] >> 3, q19[1] >> 3, q19[2] >> 3, q20[0] >> 3, q20[1] >> 3, q20[2] >> 3);
      // Where the text sits inside the band, from the pixels, relative to the band top so one signature holds
      // at both band positions: the pen starts at $0234 = 8 (C2/57DF; C2/5DE7 / C2/5E02 use $0234 as pixel X)
      // and the glyph cell tops out at band row 6 (oracle forest_battle_3hetake line 1: ink x 8..154 over
      // renderY 14..23 with the band at 8; bat4_lake: the same x over 190..199 with the band at 184).
      { int tx0 = 1 << 30, tx1 = -1, td0 = -1, td1 = -1;
        for (int y = top; y <= bot; y++) {
          int run = 0, best = 0, lo = 1 << 30, hi = -1, n2 = 0;
          for (int x = 0; x < CAMW; x++) {
            const uint8_t* p2 = rfb + ((size_t)y * CAMW + x) * 3;
            if (p2[0] > 240 && p2[1] > 240 && p2[2] > 240) {
              if (x < lo) lo = x;
              if (x > hi) hi = x;
              n2++;
              if (++run > best) best = run;
            } else run = 0;
          }
          // A >= 100 px run is the window's white border row; n2 < 4 is the single-pixel corner highlight at
          // x=4 that the oracle has too (chrome, not text; the oracle's text rows all carry >= 4 lit pixels).
          if (hi < 0 || best >= 100 || n2 < 4) continue;
          if (lo < tx0) tx0 = lo;
          if (hi > tx1) tx1 = hi;
          if (td0 < 0) td0 = y - top;
          td1 = y - top;
        }
        if (tx1 < 0) printf("renderwram: msgtext=none\n");
        else printf("renderwram: msgtext=x%d..%d dy=%d..%d\n", tx0, tx1, td0, td1); }
    } else printf("renderwram: msgbox=none\n");
  }
  for (int k = 0; k < 3; k++) {                               // sec. 2.1/2.2: the 3 party rows (name/HP/palette)
    if (w[0x2980 + k] & 0x80) { printf("renderwram: seat%d ABSENT\n", k); continue; }
    int cid = w[0x2980 + k] & 7, rbase = 0x5E2D + k * 0x80;
    int hp = w[rbase + 3] | (w[rbase + 4] << 8), mp = w[rbase + 7] | (w[rbase + 8] << 8);
    int npal = (w[0x95D5] == k) ? 2 : 3;
    // pose = the seed's live $9907[cmb] (the captured idle assembly, battle_3pc_lucca_frog.md sec. 1.4); stance
    // = what pcStanceIdx() renders for the charId (equal to the seed's for the captured PCs: Crono, Lucca 0x31
    // in bat8, Frog 0x3B in bat9). sel = the per-charId normal selector $9877 = CD/4007[cid] (sec. 1.3: Crono
    // 0x00 / Lucca 0x05 / Frog 0x08; Marle's 0x0F is her separate ranged path).
    int fac = CtBattlePcFacing(w, NULL, k);   // entry law from the staged feet (no host)
    int stance = pcStanceIdx(cid, fac);
    int sel = (cid == 1) ? 0x0F : (rrom ? CtRomByte(rrom, 0x400000L, (long)(0x0D4007 + cid)) : -1);
    printf("renderwram: seat%d cid=%d hp=%d mp=%d namePal=%d pose=$%02X facing=%d stanceIdx=$%02X sel=$%02X\n",
           k, cid, hp, mp, npal, w[0x9907 + k], fac, stance & 0xFF, sel & 0xFF);
  }
  { CtBattleOamEntry be[4];                                  // the bracket as C1/1115 builds it for this seed
    if (CtBattleBracketBuild(&hh, w, be))
      printf("renderwram: bracket seat%d origin=(%d,%d) corners=(%d,%d)/(%d,%d)/(%d,%d)/(%d,%d)\n",
             w[0x95D5], be[0].x, be[0].y, be[0].x, be[0].y, be[1].x, be[1].y, be[2].x, be[2].y, be[3].x, be[3].y);
    else printf("renderwram: bracket none ($95D5=%02X $9609=%02X)\n", w[0x95D5], w[0x9609]); }
  // Enemy staging (battle_3pc_lucca_frog.md sec. 3): each staged slot's record ($29BF + 12*slot: rel, prio, id) and its
  // id-indexed ROM facts (CC/4700 stats and HP, CC/5E00 reward, CC/8B08 AI, CC/6500 name, E4/F600 anim set, whose byte
  // +4 is the stand/dissolve class). The enemy pose is not drawn into this frame: battle_pose_staging.md.
  for (int slot = 0; slot < 8; slot++) {
    const uint8_t* e = w + 0x29BF + slot * 12;
    int eid = e[5]; if (eid == 0xFF || e[6] != 0) continue;    // FF = empty high-slot; +6!=0 = not staged
    int ehp = rrom ? (CtRomByte(rrom, 0x400000L, (long)(0x0C4700 + eid * 23)) | (CtRomByte(rrom, 0x400000L, (long)(0x0C4700 + eid * 23 + 1)) << 8)) : -1;
    const uint8_t* rw2 = rrom ? CtRomPtr(rrom, 0x400000L, 0x0C5E00 + (long)eid * 7, 7) : 0;
    const uint8_t* as2 = rrom ? CtRomPtr(rrom, 0x400000L, 0x24F600 + (long)eid * 10, 10) : 0;
    int aip = rrom ? (CtRomByte(rrom, 0x400000L, (long)(0x0C8B08 + eid * 2)) | (CtRomByte(rrom, 0x400000L, (long)(0x0C8B08 + eid * 2 + 1)) << 8)) : -1;
    char enm[16] = ""; CtBattleEnemyName(eid, enm, sizeof enm);
    // the general-render resolution for this slot (battle_facing_engine.md sec. 5): seed mode/facing ->
    // idle window rest pose (the $97D9 cursor-0 law). ded= the id has a dedicated renderer instead.
    char gen[32] = " gen=ded";
    if (eid != 0x92 && eid != 0x5E) {
      uint8_t ps[8]; int md = w[0x974A + slot], fc = w[0x96DE + slot] & 3;
      if (md == 0xFF) md = 0;
      if (CtBattleEnemyIdleWin(eid, md, fc, ps, NULL))
        snprintf(gen, sizeof gen, " gen=$%02X/m%d/f%d", ps[0], md, fc);
      else snprintf(gen, sizeof gen, " gen=none");
    }
    printf("renderwram: enemy slot%d id=$%02X rel=(%d,%d) prio=%d HP=%d dissolve=%d XP=%d G=%d TP=%d ai=$CC%04X ai0=%02X%02X%02X%02X name='%s'%s\n",
           slot, eid, e[0], e[1], e[4], ehp, as2 ? as2[4] : -1,
           rw2 ? (rw2[0] | (rw2[1] << 8)) : -1, rw2 ? (rw2[2] | (rw2[3] << 8)) : -1, rw2 ? rw2[6] : -1,
           aip & 0xFFFF, rrom ? CtRomByte(rrom, 0x400000L, (long)(0x0C0000 + (aip & 0xFFFF))) : 0, rrom ? CtRomByte(rrom, 0x400000L, (long)(0x0C0000 + (aip & 0xFFFF) + 1)) : 0,
           rrom ? CtRomByte(rrom, 0x400000L, (long)(0x0C0000 + (aip & 0xFFFF) + 2)) : 0, rrom ? CtRomByte(rrom, 0x400000L, (long)(0x0C0000 + (aip & 0xFFFF) + 3)) : 0, enm, gen);
  }
  uint32_t rfnv = 2166136261u;
  for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) rfnv = (rfnv ^ rfb[i]) * 16777619u;
  printf("renderwram: fnv=%08X\n", rfnv);
  { const char* op = getenv("CT_BATTLE_RENDEROUT");
    if (op) { FILE* of = fopen(op, "wb");
              if (of) { uint32_t wh[2] = { (uint32_t)CAMW, (uint32_t)CAMH }; fwrite(wh, 4, 2, of);
                        fwrite(rfb, (size_t)CAMW * CAMH * 3, 1, of); fclose(of); } } }
  free(rfb); free(w);
  return 0;
}

// main()'s frame loop, the block under `if (getenv("CT_OWBOOTSTRAP") && fm->haveWorld)`: moved out unchanged (D8).
int fieldModeOwBootstrap(FieldMain* fm) {
  int wid = atoi(getenv("CT_OWBOOTSTRAP"));
  if (!worldInit(&fm->assets, &fm->wd, wid)) { printf("owboot: world %d did not load\n", wid); return 1; }
  memset(fm->wd.wram + OWOBJ_BASE, 0, OWOBJ_END - OWOBJ_BASE);
  uint8_t* B0 = fm->wd.wram + 0x0C30;                     // C2/048A's scan starts at $0C30, not $0B30
  B0[0] = (uint8_t)(OWOBJ_CLASS_VM & 0xFF); B0[1] = (uint8_t)(OWOBJ_CLASS_VM >> 8);
  B0[OWOBJ_PC] = 0x00; B0[OWOBJ_PC + 1] = 0x04; B0[OWOBJ_PC + 2] = 0x7F;
  // Note: the bootstrap scripts branch on WRAM: world 0's third op is `27 04 01 80` ("if ($0104 & $80) == 0
  // jump"), and $0104 is the arrival-flags cell, so the set built depends on the entry state.
  // CT_OWBOOTSTRAP_ARRIVAL varies it.
  if (getenv("CT_OWBOOTSTRAP_ARRIVAL"))
    fm->wd.wram[0x0104] = (uint8_t)strtol(getenv("CT_OWBOOTSTRAP_ARRIVAL"), NULL, 16);
  printf("owboot: $0104 = %02X\n", fm->wd.wram[0x0104]);
  // worldInit copies sixteen bytes to $1B9B..$1BAA. The bootstrap scripts test $1BAB, one past the end, so
  // print the span and its neighbour.
  printf("owboot: $1B9B =");
  for (int k = 0; k < 18; k++) printf(" %02X", fm->wd.wram[0x1B9B + k]);
  printf("   ($1BAB = %02X)\n", fm->wd.wram[0x1BAB]);
  printf("owboot: $7F:0400 =");
  for (int k = 0; k < 12; k++) printf(" %02X", fm->wd.wram[0x10400 + k]);
  printf("\n");
  int nfr = getenv("CT_OWBOOTSTRAP_FRAMES") ? atoi(getenv("CT_OWBOOTSTRAP_FRAMES")) : 16;
  for (int f = 0; f < nfr; f++) {
    CtWorldDrawListReset(fm->wd.wram);
    CtWorldAmbientFrame(fm->wd.wram, &fm->wd.cam, &fm->wd.stm);
  }
  // Compared with the oracle: objSnap is the capture the world asset was packed from, so its class per slot is what the
  // cartridge built for the same entry. The bootstrap slot $0C30 is skipped; the palette-row classes $1DD4 and $1E38
  // depend on where in their cycle the capture was taken, print as `cycle` and stay out of the counts (CT_OWPALTRACE
  // checks them). ow_objvm.md.
#define OWBOOT_CYCLE(c) ((c) == 0x1DD4 || (c) == 0x1E38)
  int live = 0, same = 0, diff = 0;
  for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE) {
    const uint8_t* B = fm->wd.wram + b;
    const uint8_t* S = fm->wd.objSnap + (b - OWOBJ_BASE);
    unsigned cls = B[0] | (B[1] << 8), scls = S[0] | (S[1] << 8);
    if (OWBOOT_CYCLE(cls)) cls = 0;
    if (OWBOOT_CYCLE(scls)) scls = 0;
    if (!cls && !scls) {
      if (B[0] | B[1] | S[0] | S[1])
        printf("owboot: +%04X built=%04X oracle=%04X cycle\n", b, B[0] | (B[1] << 8), S[0] | (S[1] << 8));
      continue;
    }
    live += cls ? 1 : 0;
    const char* tag = (b == 0x0C30) ? "boot" : (cls == scls ? "ok" : "DIFF");
    if (b != 0x0C30) { if (cls == scls) same++; else diff++; }
    printf("owboot: +%04X built=%04X oracle=%04X pc=%04X %s\n", b, cls, scls,
           B[OWOBJ_PC] | (B[OWOBJ_PC + 1] << 8), tag);
  }
  // ...and the same comparison slot-blind: placement depends on the order C2/048A's first-fit hands out blocks
  // (how the spawns interleave across frames), so the set of objects built is the stronger check.
  { uint16_t bc[64], oc[64]; int bn = 0, on = 0;
    for (int b = OWOBJ_BASE; b < OWOBJ_END; b += OWOBJ_STRIDE) {
      if (b == 0x0C30) continue;                     // the bootstrap slot, excluded on both sides as above
      const uint8_t* B = fm->wd.wram + b;                //   (here it may also have died through op $52)
      const uint8_t* S = fm->wd.objSnap + (b - OWOBJ_BASE);
      unsigned c1 = B[0] | (B[1] << 8), c2 = S[0] | (S[1] << 8);
      if (c1 && !OWBOOT_CYCLE(c1)) bc[bn++] = (uint16_t)c1;
      if (c2 && !OWBOOT_CYCLE(c2)) oc[on++] = (uint16_t)c2;
    }
    for (int i = 1; i < bn; i++) { uint16_t v = bc[i]; int j = i - 1;
      while (j >= 0 && bc[j] > v) { bc[j + 1] = bc[j]; j--; } bc[j + 1] = v; }
    for (int i = 1; i < on; i++) { uint16_t v = oc[i]; int j = i - 1;
      while (j >= 0 && oc[j] > v) { oc[j + 1] = oc[j]; j--; } oc[j + 1] = v; }
    int setSame = (bn == on);
    for (int i = 0; setSame && i < bn; i++) if (bc[i] != oc[i]) setSame = 0;
    printf("owboot: world %d SET %s -- %d built, %d in the capture\n",
           wid, setSame ? "MATCHES the oracle" : "DIFFERS from the oracle", bn, on);
  }
  printf("owboot: world %d after %d frames -- %d live, %d slot(s) match the oracle, %d differ\n",
         wid, nfr, live, same, diff);
#undef OWBOOT_CYCLE
  return diff ? 1 : 0;
}

// --returntest: a fight's return, C0/0304-038C, all at once (fieldBattleResume(-1): the headless fight, and the clock
// without the rule) against its legs one wait at a time (stages 0-4, graded against the cartridge). For each location, on
// the load's WRAM with the header's cells changed (A5, as a script before the fight could leave them), both run and the
// cells of the map header are compared: $0BC9-$0BE0, $1D1A-$1D23, $1D35-$1D3A. C0/0316 (the header) comes before C0/0330
// (obj0's slot 1), and 28 locations' slot 1 writes one of those cells itself (loc 1A0's `4A E0 0B 7E 00`).
int fieldModeReturnTest(CtAssets* a) {
  long rl = 0;
  if (!CtBattleRom(&rl) && !CtBattleLoadRom(getenv("CT_ROM") ? getenv("CT_ROM") : CT_ROM_FILE)) { printf("returntest: no ROM\n"); return 2; }
  static uint8_t end[2][CT_WRAM_SIZE], page[CT_WRAM_SIZE];
  static CtBattleHost h; int same = 0, differ = 0, own = 0, none = 0;
  uint8_t* s = CtWramSys(fieldWram());
  for (int loc = 0; loc < 512; loc++) {
    uint32_t ln = 0, rawLen = 0;
    const uint8_t* hdr = CtAssetGet(a, CT_ASSET_SCENE_HEADER, (uint32_t)loc, &ln);
    const uint8_t* raw = CtAssetGet(a, CT_ASSET_SCRIPT, (uint32_t)(hdr ? (hdr[8] | (hdr[9] << 8)) : 0), &rawLen);
    int ok = raw != NULL;
    for (int way = 0; ok && way < 2; way++) {
      memset(s, 0, CT_WRAM_SIZE); s[BR_PARTY_CHAR_ID + 1] = s[BR_PARTY_CHAR_ID + 2] = 0x80;
      s[MR_FIELD_LOCATION] = (uint8_t)loc; s[MR_FIELD_LOCATION + 1] = (uint8_t)(loc >> 8);
      CtScene* vm = CtSceneCreateIn(fieldWram(), raw, (int)rawLen, NULL, loc);
      if (!vm) { ok = 0; break; }
      memset(s + FR_BG2_HALF_CAMERA, 0xA5, 0x0BE1 - FR_BG2_HALF_CAMERA);
      memset(s + FR_SCROLL_BOUND_LEFT, 0xA5, 10); memset(s + 0x1D35, 0xA5, 6);
      memset(&h, 0, sizeof h); h.mem = s; h.glb = s + 0x10000;
      if (way) { fieldBattleResume(vm, &h, -1); fieldResumeRebuildRun(vm); }
      else for (int stage = 0; stage < 5; stage++) fieldBattleResume(vm, &h, stage);
      memcpy(end[way], s, CT_WRAM_SIZE);
      CtSceneFree(vm);
    }
    if (!ok) { none++; continue; }
    memcpy(page, end[0], CT_WRAM_SIZE); fieldMapBuildA33B(page, loc);    // what the header alone leaves
    int bad = 0, w = 0;
    for (int k = FR_BG2_HALF_CAMERA; k < 0x1D3B; k++) {
      if (k == 0x0BE1) k = FR_SCROLL_BOUND_LEFT;
      if (k == 0x1D24) k = 0x1D35;
      w |= end[0][k] != page[k];
      if (end[0][k] != end[1][k] && bad++ < 4) printf("  loc %03X $%04X by its legs %02X, at once %02X\n", loc, k, end[0][k], end[1][k]);
    }
    own += w; if (bad) differ++; else same++;
  }
  printf("returntest: a fight's return at once vs leg by leg -> %d/512 locations the same (%d differ, %d without a script; in %d "
         "obj0's slot 1 writes a cell of the header itself)\n", same, differ, none, own);
  return differ != 0;
}

// --mapbuildtest: C0/A33B, the location's map into WRAM and its header's decode, run on the oracle's CPU for each of the 512
// locations and compared with fieldMapBuildA33B over the same start: all of the 128 KB from $0700 on (below it are the
// direct page, C3/0002's arguments and scratch, and the stack), but the routine's own scratch in the $1D page: $1D04 (A6A1)
// and $1D50-$1D5D (C0/A521's and A66B's pointers and counts). The object page $0920-$1DFF and $7E:3000-$FFFF start as A5, so
// a cell one side writes and the other does not is a difference, and so is a byte read past the image as if WRAM were clear
// there (nine locations' property streams are). $01BB is what C0/6DCF leaves for the location (1: no BG3 tileset).
int fieldModeMapBuildTest(void) {
  long rl = 0; const uint8_t* dump = CtBattleDumpRom(&rl);
  if (!dump || !CtBattleLoadRom(getenv("CT_ROM") ? getenv("CT_ROM") : CT_ROM_FILE)) { printf("mapbuildtest: no ROM\n"); return 2; }
  uint8_t* rom = (uint8_t*)malloc((size_t)rl);            // the oracle keeps its ROM
  if (!rom) return 2;
  memcpy(rom, dump, (size_t)rl);
  Snes* o = CtOracleCreate(rom, (int)rl, NULL);
  if (!o) { free(rom); printf("mapbuildtest: oracle init failed\n"); return 2; }
  for (int f = 0; f < 2; f++) CtOracleRunFrame(o);
  static uint8_t base[CT_WRAM_SIZE];
  memcpy(base, o->ram, sizeof base);
  memset(base + 0x0920, 0xA5, 0x1E00 - 0x0920);
  memset(base + 0x3000, 0xA5, 0x10000 - 0x3000);          // (what a stream that runs past its image reads: C0/A5F0's `LDA $2180`)
  int same = 0, differ = 0, lost = 0, noBg3 = 0, whole = 0, scrolls = 0, math = 0;
  for (int loc = 0; loc < 512; loc++) {
    const long rec = 0x360000L + (long)loc * 14;
    base[MR_FIELD_LOCATION] = (uint8_t)loc; base[MR_FIELD_LOCATION + 1] = (uint8_t)(loc >> 8);
    base[FR_LOCATION_RECORD] = (uint8_t)(loc * 14); base[FR_LOCATION_RECORD + 1] = (uint8_t)((loc * 14) >> 8);
    base[FR_NO_BG3_TILESET] = CtRomByte(rom, rl, rec + 2) == 0xFF;
    uint8_t* s = CtWramSys(fieldWram());
    memcpy(s, base, sizeof base);
    fieldMapBuildA33B(s, loc);
    memcpy(o->ram, base, sizeof base);
    CtCallSetup in; memset(&in, 0, sizeof in);
    in.addr = 0xC0A33B; in.dp = 0x0100; in.db = 0x00; in.m8 = 1; in.maxOps = 8000000; in.noNmi = 1;
    CtCallResult r; memset(&r, 0, sizeof r);
    if (!CtOracleCallRoutine(o, &in, &r)) { lost++; continue; }
    int bad = 0;
    for (int k = 0x0700; k < 0x20000; k++) if (!(k >= 0x1D50 && k < 0x1D5E) && (k & ~1) != 0x1D04 && s[k] != o->ram[k] && bad++ < 4 && differ < 12)
      printf("  loc %03X $7%c:%04X port %02X ROM %02X\n", loc, k < 0x10000 ? 'E' : 'F', k & 0xFFFF, s[k], o->ram[k]);
    if (bad) differ++; else same++;
    noBg3 += base[FR_NO_BG3_TILESET]; whole += CtRomByte(rom, rl, rec + 10) >> 7;
    const uint8_t* h = o->ram + 0xB500;                    // the map image's header, where the ROM left it
    scrolls += h[2] || h[3]; math += h[5] != 0;
  }
  printf("mapbuildtest: fieldMapBuildA33B vs C0/A33B on the oracle -> %d/512 locations the same (%d differ, %d lost; %d without a "
         "BG3 tileset, %d whole-map bounds, %d with a layer's own scroll, %d with colour math)\n", same, differ, lost, noBg3, whole, scrolls, math);
  CtOracleDestroy(o); free(rom);
  return differ || lost;
}
