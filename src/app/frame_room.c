// frame_room.c -- the room's logic phases: the text box, what a script asked for, the head of the main loop, the lead, the script machine, the ways out.
#include "rom_tables.h"
#include "romview.h"
#include "SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <math.h>
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "battle.h"
#include "settings.h"
#include "overlay.h"
#include "touchpad.h"
#include "launcher.h"
#include "present.h"
#include "motion.h"
#include "fieldnative.h"
#include "widext.h"
#include "tables/ow_gullmap.h"
#include "menu.h"
#include "field_cost.h"
#include "title_intro.h"
#include "title_pic.h"
#include "audio.h"
#include "seq_gwarp.h"
#include "seq_pic.h"
#include "obj_limits.h"
#include "seq_entry7.h"
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "world_pic.h"
#include "field_canvas.h"
#include "battle_draw.h"
#include "scene_art.h"
#include "tables/ct_charbase.h"
#include "player.h"
#include "move.h"
#include "draw_list.h"
#include "tables/ct_ng_pan.h"
#include "world.h"
#include "tables/ow_era_placard.h"
#include "artmap.h"
#include "artpack.h"
#include "field_modes.h"
#include "field_window.h"
#include "field_hd.h"
#include "menu_sfx.h"
#include "plain_post.h"
#include "door_chest.h"
#include "timing_rule.h"
#include "field_caption.h"
#include "field_collide.h"
#include "field_wide.h"
#include "field_wide_rooms.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "field_load.h"
#include "field_battle.h"
#include "field_pad.h"
#include "menu_tilebuf.h"
#include "field_lock.h"
#include "field_main.h"
#include "field_menu.h"
#include "field_setup.h"
#include "field_tests.h"
#include "field_menuloop.h"
#include "field_worldloop.h"
#include "field_audioloop.h"
#include "field_bcompose.h"
#include "field_tall.h"
#include "field_frameloop.h"
#include "field_flow.h"
#include "field_wide_scenes.h"
#include "field_nmi.h"
#include "field_sound.h"
#include "field_scene.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "world_ram.h"
#include "field_state.h"
#include "field_maphd.h"
#include "field_frames.h"
#include "field_fill.h"
#include "field_fight.h"
#include "field_snapshot.h"
#include "map_layers.h"
#include "tile_ids_check.h"
#include "crash_report.h"
#include "ct_need.h"
#include "exits.h"
#include "treasure.h"
#include "bank7f_ram.h"
#include "frame_phases.h"
#include "host_screen.h"

// The text box a script or a chest holds up.
void frameTextBox(FieldMain* fm) {
  fm->text.table = 0; fm->text.index = 0;
  fm->text.active = fm->f.vm ? CtSceneTextbox(fm->f.vm, &fm->text.table, &fm->text.index) : 0;
  // A dismissed box still parks the VM for its close ramp (CtSceneAdvance), but it is closing from the
  // press frame (the ROM's C0/2032 ramp runs while $0129 = 0x0D). Treat it as inactive here so the 1->0
  // edge arms the window's close on that frame; the script resumes 12 frames later, as in the ROM.
  if (fm->text.active && CtSceneTextboxUnparking(fm->f.vm)) fm->text.active = 0;
  // The treasure box uses the same window. It is not an event box (no script runs; the ROM's is C0/1F87 +
  // C2/0003, its own machine), so the host owns its string and its dismiss; the window bitmap, position,
  // reveal and ramps are the field textbox's. An event box takes precedence: the ROM's probe cannot run
  // while $0129 is set, so the two are never up together.
  fm->text.chest = 0;
  if (g_chestMsgLen > 0 && g_chestUp && fm->f.vm) {              // the machine ran the close ramp to its end
    const uint8_t* c7 = CtSceneMem7E(fm->f.vm);                  // (204D STZ $29): the host's message goes with it
    if (c7 && c7[MR_FIELD_TEXTBOX_STATE] == 0) { g_chestMsgLen = 0; g_chestUp = 0; }
  }
  if (!fm->text.active && g_chestMsgLen > 0) {
    fm->text.chest = 1; fm->text.active = 1; fm->text.table = -1; fm->text.index = -1000 - g_chestMsgSeq;   // != any real (table,index)
  }

  fm->text.choice = (fm->text.active && !fm->text.chest) ? CtSceneTextboxChoice(fm->f.vm) : 0;
  // a newly-opened box: fetch its string + lay it out, reset the typewriter, position the
  // window per the opening opcode (0xC1/C3 top, 0xC2/C4 bottom, 0xBB/C0 auto by the
  // player's screen half)
  fieldTextboxOpenFrame(fm);   // a newly opened box: its string, layout and window position.
}

// The reboot, the stage, the gate warp or the loader a script asked for.
void frameScriptRequests(FieldMain* fm) {
  // The reboot both of this frame's exits end in: C2/8320 (the menu shell) and $7E:303B (a $C3 sequence)
  // both finish `LDX #06FF / TXS / JML $C0:0000`, and C0/0000 -> C0/005D -> C0/0066 reads $0100.
  fm->reset.reboot = 0; fm->reset.loadedSlot = -1;
  fm->stage.exited = 0;                     // this frame's reboot is a $C3 stage's / a gate warp's exit (the play clock)
  // ---- The load / new-game shell, menu mode 0 (disasm/notes/boot_loader.md) ----
  // Scene 0's `C8 41` opens menu mode 0 (C0/0CF8 -> C0/0D00); C2/8000's prologue runs the load list (screen $0E) or,
  // on a blank cart, the new-game wipe C2/956E and the reboot C2/832F. What reaches here is the shell's exit,
  // C2/832F's `JML $C0:0000` (ldrRebootPend); the loader request is never cleared, so the VM stays parked until the
  // transition frees the scene.
  fm->ldrArg = fm->f.vm ? CtSceneLoader(fm->f.vm) : -1;
  fieldLoaderFrame(fm);   // the loader's C8 arm (reboot / load).

  // ---- The $C3 special sequences (event op 0xFF, operand < $90; disasm/notes/sequence_table.md) ----
  // C0/3FBB fades to black, C0/3FD6 resets the stack, C0/3FE0 `JML $C3:0000`: $C3:0038 stores the operand at $0384,
  // the overlay runs at $7E:3000 and dispatches `$0384 & 1F` ($7E:3043); every sequence ends with $7E:303B's `JML
  // $C0:0000`.
  // ---- op 0xFF operand $80-$8F: the gate warp (bank $FD; disasm/notes/gate_warp_fd_family.md) ----
  // 3FE8/3FF0/3FF8/3FFC JML into FD/DA00 / DA5F / DABE / DB1D: FD/DB97's setup, the loop on counter $1B, FD/EAC8,
  // FD/EAB7, `JML $C0:0000`. Native in src/core/stages/seq_gwarp.c; CT_GWARP_FLOWONLY=1 keeps the flow-only machine here.
  // ---- The DF/E1 reboot (event op 0xDF = C0/3B98, 0xE1 = C0/3B4B; disasm/notes/oracle_rdnmi_rule.md) ----
  // The op staged $0112/$0114/$0116 and spun on `LDA $4210 / BPL`; under the rule $0100 is stored one frame after the
  // visit: this block, at the head of the next iteration. Then C0/0B4E, $0105..$0109, $0100..$0104 and the reboot.
  if (fm->f.vm && CtSceneReboot(fm->f.vm) && !fm->reset.reboot) {
    uint8_t* w = CtWramSys(fieldWram());
    roomRebootPlaces(w);
    CtSceneRebootDone(fm->f.vm); fm->reset.reboot = 1; g_dfRebootLoad = 1;   // (its load's posts lead by REBOOT_SPC_LEAD)
    printf("reboot: op 0xDF/0xE1 at the vblank -> $0100=%03X, $0105=%03X\n",
           w[MR_FIELD_LOCATION] | (w[MR_FIELD_LOCATION + 1] << 8), w[WR_RETURN_LOCATION] | (w[WR_RETURN_LOCATION + 1] << 8));
  }
  // op FF 96 (C0/4181) spins on the same flag, then `JSR C0/0B4E / LDX #06FF / TXS / JML FD/C000`: the reset entry,
  // the path CF/E702's `JML C0:FF00` takes too. Its spin ends at this vblank as the DF/E1 one does (the rule's poll),
  // and the cold init below runs in this frame.
  if (fm->f.vm && CtSceneColdReset(fm->f.vm) && !fm->reset.reboot && !fm->reset.cold) {
    CtSceneRebootDone(fm->f.vm);
    fm->reset.cold = 1; fm->reset.why = "C0/4181 op FF 96 JML FD:C000";
  }
  // ---- op 0xFF < $90's own fade, ahead of either target (C0/3FBB-3FD1; disasm/notes/attract_leg_clock.md sec. 6).
  // The loop runs at the head of each frame: `3FC1 DEC $19 / JSR C0/881E / JSL FD/FFF7 / JSR C0/EC60`, `3FCD LDA $19 /
  // CMP #01 / BPL ->3FC1` (no script, drain or camera). The frame whose head finds $19 = 0 is the jump's own (3FD3
  // `JSR C0/0B4E`); the target opens on the frame after it.
  { int ffOp = fm->f.vm && !fm->reset.reboot && ((CtSceneSequence(fm->f.vm) >= 0 && !fm->stage.open) || (CtSceneGateWarp(fm->f.vm) >= 0 && fm->gate.phase <= 1));
    const int warps = ffOp && CtSceneGateWarp(fm->f.vm) >= 0;
    if (roomLeaveFadeStep(&fm->leaving, ffOp, warps, CtWramSys(fieldWram()), fm->f.vm, &fm->fade.level)) fm->fade.phase = 0;
  }
  fieldGateWarpRequest(fm);
  if (fm->gate.phase && !fm->reset.reboot) {
    fieldGateWarpFrame(fm);   // the gate warp's frame (moved out of main() unchanged, D8)
  }
  fm->stage.id = fm->f.vm ? CtSceneSequence(fm->f.vm) : -1;
  if (fm->stage.id >= 0 && !fm->reset.reboot && (fm->stage.open || fm->leaving.go)) fieldSequenceFrame(fm);   // (not before the op's own fade is over) (D8)
  // ---- The shared reboot: C0/0000 -> C0/005D -> C0/0066 `LDX $0100`. The location word, its arrival tile
  // $0102/$0103 and arrival bits $0104 (record 3 of a save covers $0100..$010F) are where the game resumes.
  // The port expresses it with the at-black transition machinery, which lands there through the same loader.
  // (FIELD_REBOOT_PEND: the reboot's at-black pend from $0100-$0104, here and in a native stage's end frame, below)
  // (FIELD_REBOOT_PEND: field_main.h)
  if (fm->reset.reboot) {
    uint8_t* w = CtWramSys(fieldWram());
    FIELD_REBOOT_PEND(w);
  }
}

// The naming screen's wait, and the lines of the box that this frame shows.
void frameTextLines(FieldMain* fm) {
  // ---- The naming screen is the shell's: op 0xC8 $C0-$FF opens screen $0D through C0/0CC7, like the shop (the menu
  // block). CT_NAMEAS under --selftest is a test-harness bypass: it commits the name at the park and steps over the
  // screen with the RAM it would have left; nothing is drawn and no time passes (tools/naming_cmp.py grades the
  // screen).
  fm->nameId = -1; fm->turn.atbGate = 0;                      // (the field's own gates: the screen never shares their frame)
  { int nameIdRaw = fm->f.vm ? CtSceneNaming(fm->f.vm) : -1;
    if (nameIdRaw >= 0 && fm->args.selftest && dbg.nameAs && *dbg.nameAs) {
      uint8_t* n7 = CtSceneMem7E(fm->f.vm);
      int id = nameIdRaw & 0x3F;
      { uint8_t keep[14]; memcpy(keep, n7 + 0x0D38, sizeof keep);   // the shell's open, C2/8139 -> C2/9875: the bag
        CtMenuOpenSheets(n7);                                       // cleanup and the seven sheets' derived blocks
        memcpy(n7 + 0x0D38, keep, sizeof keep); }                   // ($0D38 lies in the block the RTL puts back)
      n7[MR_NAMING_DONE] |= (uint8_t)id;                       // C2/E1ED
      if (!n7[MR_NAMING_DONE]) {                               // C2/E24C with the row CT_ATBSEL names
        int row = (dbg.atbSel && *dbg.atbSel && atoi(dbg.atbSel)) ? 1 : 0;
        CtSceneSetAtbMode(fm->f.vm, row == 0);
        printf("atbselcfg: row=%d 2990=%02X bit6=%s\n", row, n7[BR_CONFIG_ATB], (n7[BR_CONFIG_ATB] & 0x40) ? "SET" : "CLEAR");
        n7[MR_NAMING_DONE] = 0x7F;                             // C2/E534 (the prompt's $0D13)
      } else n7[MR_NAMING_DONE] = 0x1D;
      const char* forced = dbg.nameAs;
      char nm[6]; int e = 0;
      for (int i = 0; forced[i] && i < 5; i++) nm[e++] = forced[i];
      while (e > 0 && nm[e - 1] == ' ') e--;
      nm[e] = 0;
      if (e > 0) battleHudSeedName7E(n7, id, nm);
      CtSceneNameDone(fm->f.vm);
    } }
  fm->text.pageEnd = (fm->text.page + 1 < fm->text.pages) ? fm->text.pageStart[fm->text.page + 1] : fm->text.len;
  fm->text.pageLen = (fm->text.str) ? pageChars(fm->text.str, fm->text.pageStart[fm->text.page], fm->text.pageEnd) : 0;
  // the line window: last visible line (stops at hard breaks), reveal limit, more-text flag
  fm->text.last = fm->text.line;
  if (!fm->text.choice) for (int k = fm->text.line + 1; k <= fm->text.line + TB_LINES - 1 && k < fm->text.lines && !fm->text.lineBreak[k]; k++) fm->text.last = k;
  fm->text.winEnd = (fm->text.last + 1 < fm->text.lines) ? fm->text.lineStart[fm->text.last + 1] : fm->text.len;
  fm->text.limit = (fm->text.str) ? pageChars(fm->text.str, fm->text.lineStart[fm->text.line], fm->text.winEnd) : 0;
  fm->text.more = (fm->text.last + 1 < fm->text.lines);
  if (fm->text.choice) { fm->text.limit = fm->text.pageLen; fm->text.more = (fm->text.page + 1 < fm->text.pages); }

  // options on the current page: the decision op's operand2 gives the option-line range ($64..$65) on the
  // last (\f) page. The prompt's continuation lines and the option lines are both indented with spaces, so
  // indentation cannot tell them apart; use operand2, and only on the option page (the last page).
  fm->text.optFirst = -1; fm->text.optLast = -1; fm->text.options = 0;
  if (fm->text.choice && fm->f.vm && fm->text.page == fm->text.pages - 1 && CtSceneTextboxOptLines(fm->f.vm, &fm->text.optFirst, &fm->text.optLast))
    fm->text.options = fm->text.optLast - fm->text.optFirst + 1;
  // The decision cursor is the ROM's $0163, moved by C0/1ADF (CtSceneDecisionInput) in C0/1927's slot
  // (`LDA $62 / BEQ ->192E / JSR C0/1ADF / RTS`). While $0162 != 0 that arm is the input frame: the
  // ordinary handler bails on the same byte (C0/1934), so the A press is never the box's $0134 latch and
  // the d-pad never reaches the player. choiceSel is a view of $0163 for the renderer (below).
  fm->text.dbx = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;   // ($0162 is read before `bx` exists below)
  fm->text.decision = fm->text.dbx ? fm->text.dbx[FR_DECISION_STATE] : 0;
}

// The head of the main loop: the exit, the doors, the box's button, the talk, the decision.
void frameLoopHead(FieldMain* fm) {
  // ---- C0/0C76, the main loop's request consumer (C0/00A4): its door and chest arms. It runs at the head of an
  // iteration, before C0/881E (whose commit raises the door request, C0/9D35) and C0/1AAC (the chest request,
  // C0/1E4C), so a request is consumed by the next iteration. Guards: `0C8A LDA $17 / BNE / RTS`, `0C8F BPL ->0CC7`
  // (bit 7 the exit arm, bit 6 the shop's fade). Not run while C0/1770 holds the loop (turn.head), except on the ENTER
  // frame. field_doors_occluders_decisionbox.md.
  if (fm->f.vm) CtSceneHeadLatch(fm->f.vm);                // the same head's $0117 for the tick's exit drain (C0/0C8A)
  g_fieldExitDue = fm->f.vm && fm->turn.head && CtSceneExitDrainDue(fm->f.vm);   // C0/0C8A commits this frame: the loop is left at C0/00A4, before C0/881E
  fieldDoorFrame(fm);   // the door machine C0/0D3E ($0117 bit 4 / $015B).
  // ---- The A press is the box's only in its wait state ($0129 == 7 / $0134 == $FFFF) ----
  // disasm/notes/field_textbox_a_press.md. C0/1AAC (C0/00AA, before the box machine C0/1F87 at 00AD) has one box gate:
  // 1AB4 `LDX $34 / BEQ ->1AC1`, 1AB8 `CPX #FFFF / BNE ->1AC1`, 1ABD `INX / STX $34 / RTS` (the press spent). $0134's
  // only reader is state 7 (C0/20A5); state 6, the typewriter, ignores the buttons.
  fm->bx = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
  fm->text.waiting = fm->text.active && fm->bx && fm->bx[MR_FIELD_TEXTBOX_STATE] == 7 && fm->bx[FR_TEXTBOX_WAIT] == 0xFF && fm->bx[FR_TEXTBOX_WAIT + 1] == 0xFF;
  // The machine turned the page itself (C0/20A5 `LDX $34 / BEQ ->2058` with no press): a self-turning page code
  // (0x09/0x0A) left $0134 at 0 (tbMachineTick). The window follows the machine into its page ramp (8..C) as
  // it does a pressed page below; a pressed page sets text.pageFollowed itself, so it is not moved twice.
  if (fm->text.active && !fm->text.choice && fm->bx) {
    int st = fm->bx[MR_FIELD_TEXTBOX_STATE];
    if (st >= 8 && st <= 0x0C) {
      if (!fm->text.pageFollowed && fm->text.more) { fm->text.line = fm->text.last + 1; fm->text.shown = 0; fm->text.lineStepDue = 0; fm->text.breakAt = -1; fm->text.bufPos = -1; fm->text.bufN = 0; }
      fm->text.pageFollowed = 1;
    } else fm->text.pageFollowed = 0;
  }
  // talk: pick (options) / advance (turn the page) / dismiss
  if ((fm->pad.pressed & CT_PAD_CONFIRM) && dbg.actDbg)
    fprintf(stderr, "[act f%d] Confirm pressed: vm=%d tb=%d nopt=%d choice=%d name=%d atb=%d over=%d | waiting=%d anim=%d reveal=%d limit=%d strlen=%d more=%d tbl=%d idx=%d ctl=%02X lock=%02X tbObj=%d\n",
            fm->frameNo, fm->f.vm ? 1 : 0, fm->text.active, fm->text.options, fm->text.choice, fm->nameId, fm->turn.atbGate, fm->gameOver, fm->text.waiting, fm->text.anim, fm->text.shown, fm->text.limit, fm->text.len, fm->text.more, fm->text.table, fm->text.index, fm->bx ? fm->bx[FR_PLAYER_CONTROL] : -1, fm->bx ? fm->bx[FR_DECISION_STATE] : -1, fm->f.vm ? CtSceneTextboxObj(fm->f.vm) : -1);
  fieldTalkFrame(fm);   // the A press's talk scan (C0/1AAC).
  // C0/1916's slot (`LDA $00F6 / BIT #01 / BEQ ->1923 / JSR C0/1985`): the party button (Y) moves an open window
  // to the other side (1989 `EOR #03 / STA $26`). The no-window arm 198E (the exchange screen) is not ported here.
  // C0/1927's slot follows (`LDA $62 / BEQ ->192E / JSR C0/1ADF`): the decision's cursor arm, every frame while $0162
  // != 0; it runs after the press block (its 1B0C leg spends $0134). field_textbox_y_flip.md.
  if (fm->f.vm && fm->nameId < 0 && !fm->turn.atbGate && !fm->gameOver && fm->turn.head) {
    uint8_t* yx = CtSceneMem7E(fm->f.vm);
    if ((fm->pad.pressed & CT_PAD_PARTY) && yx[MR_FIELD_TEXTBOX_SIDE]) yx[MR_FIELD_TEXTBOX_SIDE] ^= 0x03;
  }
  if (fm->f.vm && fm->text.decision && fm->nameId < 0 && !fm->turn.atbGate && !fm->gameOver && fm->turn.head)
    CtSceneDecisionInput(fm->f.vm, fm->pad.pressed, fm->pad.held);
  // choiceSel is a view of the ROM's cursor line $0163 ($0164 = the first option line), for the
  // renderer, which wants a 0-based option index.
  if (fm->text.decision && fm->f.vm) { const uint8_t* dz = CtSceneMem7E(fm->f.vm);
                       int ln = dz[FR_DECISION_CURSOR_LINE], first = dz[FR_DECISION_FIRST_LINE];
                       if (ln != 4 && !(ln & 0x80) && ln >= first) fm->text.choiceSel = ln - first; }
  if (fm->args.selftest && fm->args.doSelect && !fm->probe.didSelect && fm->text.active && fm->text.options > 0 && fm->bx && fm->bx[MR_FIELD_TEXTBOX_STATE] == 7) { CtSceneChoose(fm->f.vm, fm->text.choiceSel); fm->probe.didSelect = 1; }  // headless pick (once), on the wait state
}

// The box after the head has answered it: its page, its height, its closing.
void frameTextAdvance(FieldMain* fm) {
  // recompute the reveal limit (page/line may have changed above)
  fm->text.pageEnd = (fm->text.page + 1 < fm->text.pages) ? fm->text.pageStart[fm->text.page + 1] : fm->text.len;
  fm->text.pageLen = (fm->text.str) ? pageChars(fm->text.str, fm->text.pageStart[fm->text.page], fm->text.pageEnd) : 0;
  fm->text.last = fm->text.line;
  if (!fm->text.choice) for (int k = fm->text.line + 1; k <= fm->text.line + TB_LINES - 1 && k < fm->text.lines && !fm->text.lineBreak[k]; k++) fm->text.last = k;
  fm->text.winEnd = (fm->text.last + 1 < fm->text.lines) ? fm->text.lineStart[fm->text.last + 1] : fm->text.len;
  fm->text.limit = (fm->text.str) ? (fm->text.choice ? fm->text.pageLen : pageChars(fm->text.str, fm->text.lineStart[fm->text.line], fm->text.winEnd)) : 0;
  fm->text.more = fm->text.choice ? (fm->text.page + 1 < fm->text.pages) : (fm->text.last + 1 < fm->text.lines);
  // The window ramp (C0/1FF8 open, C0/2032 close): the machine's own counter $0127 (tbMachineTick, ct_vm.c), four steps
  // a frame to 0x28. $0129 = 0D is the close in flight (set by the A press, C0/2085); C0/204D clears $0129/$0126 when
  // $0127 reaches 0. textbox.md.
  fm->text.anim = fm->bx ? fm->bx[MR_FIELD_TEXTBOX_HEIGHT] : 40;
  fm->text.close = fm->bx && fm->bx[MR_FIELD_TEXTBOX_STATE] == 0x0D;
  fm->text.wasActive = fm->text.active;
  // ...and whether the box that is closing was a decision box. `text.choice` is forced to 0 whenever
  // tbActive is 0, and tbActive drops the moment the close ramp starts, so without a latch the
  // renderer forgets one frame too early -- see the draw below.
  if (fm->text.active) fm->text.wasChoice = fm->text.choice;
  else if (!fm->text.close) fm->text.wasChoice = 0;
  if (dbg.tbTrace && fm->f.vm) {                       // CT_TBTRACE: the box machine's own bytes vs what we draw
    const uint8_t* tm = CtSceneMem7E(fm->f.vm);
    int rawTb = CtSceneTextbox(fm->f.vm, NULL, NULL);
    static int pAct = -1, pRaw = -1, p29 = -1, pAnim = -1, pVm = 0, pOn = 0;
    int c29 = tm ? tm[MR_FIELD_TEXTBOX_STATE] : -1, c27 = tm ? tm[MR_FIELD_TEXTBOX_HEIGHT] : -1;
    if (rawTb && !pVm) g_tbBoxes++;                // the script opened a box (op 0xBB/0xC0-0xC4)
    if (fm->text.active && !pOn) { g_tbWindows++;         // the host put a window on screen...
      if (pVm && rawTb) g_tbReopen++; }            // ...for a box already up = something the ROM cannot do
    pVm = rawTb; pOn = fm->text.active;
    if (rawTb != pRaw || fm->text.active != pAct || c29 != p29 || fm->text.anim != pAnim) {
      printf("tbtrace: f%-4d vmTb=%d $0129=%02X $0127=%02X | tbActive=%d tbAnim=%d tbClose=%d\n",
             fm->frameNo, rawTb, c29, c27, fm->text.active, fm->text.anim, fm->text.close);
      pAct = fm->text.active; pRaw = rawTb; p29 = c29; pAnim = fm->text.anim;
    }
  }
  // (the capture helpers act on the machine's wait state, state 7 -- the typewriter's count reaches its limit one
  //  iteration earlier, the end iteration being the one that leaves for 7)
  if (fm->args.selftest && fm->text.active && fm->bx && fm->bx[MR_FIELD_TEXTBOX_STATE] == 7 && fm->text.more &&
      (fm->probe.textAdvances < fm->args.targetPage || (dbg.tbAutoAdv && fm->frameNo % 24 == 23))) {   // auto-advance for capture (window-sized jumps)
    if (fm->text.choice) { fm->text.page++; fm->text.shown = 0; }
    else { fm->text.line = fm->text.last + 1; fm->text.shown = 0; }
    fm->probe.textAdvances++;
    if (fm->f.vm) { CtSceneTextboxPage(fm->f.vm); fm->text.lineStepDue = 0; fm->text.breakAt = -1; fm->text.bufPos = -1; fm->text.bufN = 0; fm->text.pageFollowed = 1; }   // 2086
  }
  if (fm->args.selftest && dbg.tbAutoAdv && fm->text.active && fm->f.vm && fm->bx && fm->bx[MR_FIELD_TEXTBOX_STATE] == 7 && !fm->text.more && fm->text.anim >= 40 && fm->frameNo % 24 == 23) {
    uint8_t* ax = CtSceneMem7E(fm->f.vm); if (ax) { ax[FR_TEXTBOX_WAIT] = 0; ax[FR_TEXTBOX_WAIT + 1] = 0; }   // the press latch, spent
    CtSceneAdvance(fm->f.vm);                         // capture aid: dismiss -> the script's next box
  }
  if (fm->text.page >= fm->text.pages) fm->text.page = fm->text.pages - 1; if (fm->text.page < 0) fm->text.page = 0;
}

// The lead's step: who steers, the move, the camera's request, the touch.
void frameLead(FieldMain* fm) {
  // movement (frozen while a textbox is up). Not frozen during a scene-transition fade: the field loop
  // keeps running while the screen fades (the door trigger C0/9CA1 only sets door side-state; it does not
  // lock the controller $0162/$0138), so the player keeps walking as it fades.
  fm->lead.dx = 0; fm->lead.dy = 0; fm->lead.moved = 0; fm->lead.running = 0;   // prun = the latched Dash bit ($00F8 bit 1) this frame
  // Field movement gate (player controller C0/8833): the d-pad moves the lead iff $0162 == 0 && $011F != 0 (op 0xE3,
  // C0/3C05; CtSceneExplore mirrors it); a box alone does not lock the player. The controller runs inside the lead's
  // control loop, so a lead running its own event function ignores input. field_sprite_prio_and_player_gate.md.
  fm->turn.leadBusy = fm->f.vm && CtSceneActorScripted(fm->f.vm, fm->pObj);
  fm->turn.locked = fm->f.vm && (!CtSceneExplore(fm->f.vm) || fm->turn.leadBusy);
  if (fm->f.vm) CtSceneLeadHostLive(fm->f.vm, !CtSceneExplore(fm->f.vm) || CtSceneMem7E(fm->f.vm)[0x0162] != 0);   // (the B0's 9E84, ct_vm.c)
  // Camera d-pad (C0/88EE): read on the camera flag (explore $011F, not a choice/naming box), not
  // leadBusy, so the camera pans during a knockdown while the lead's own event fn holds it; the lead's
  // movement below stays gated on !ctlLocked.
  fm->lead.padX = 0; fm->lead.padY = 0; fm->lead.padRun = 0;
  if (!fm->fight.phase && fm->f.vm && CtSceneExplore(fm->f.vm) && !fm->fade.loading && !fm->turn.held &&                          // frozen in battle
      !(fm->text.active && fm->text.choice) && fm->nameId < 0 && !fm->turn.atbGate) {   // ...and while C0/2848 holds $011F at 0
    leadPadRead(&fm->lead, CtSceneMem7E(fm->f.vm));
  }
  // field_camera_unification.md G.1.2: the lead's start-of-frame foot and this frame's post-collision scroll request go
  // to the VM camera tick (CtSceneCameraInput) before CtSceneTick. The request flows even while the lead is
  // script-locked; the move stays gated on !ctlLocked.
  fm->lead.camReqX = 0; fm->lead.camReqY = 0; fm->lead.startX = (int)fm->lead.px; fm->lead.startY = (int)fm->lead.py;
  fm->lead.fromX = fm->lead.px; fm->lead.fromY = fm->lead.py;            // the step this frame, for the door test (C0/9C5C -> 9CA1, below)
  // CT_DRIVEDBG=1: why the player is (not) moving this frame: every term of the movement gate below,
  // plus the direction the driver asked for, so a refused drive can be told from an idle one.
  { static int dd = -1; if (dd < 0) { const char* e = getenv("CT_DRIVEDBG"); dd = (e && *e) ? 1 : 0; }
    static int lastGate = -1;
    if (dd) {
      int gate = !fm->fight.phase && !fm->turn.locked && !(fm->text.active && fm->text.choice) && fm->nameId < 0 && !fm->turn.atbGate && !fm->gameOver;
      if (gate != lastGate || (fm->lead.padX || fm->lead.padY)) {
        lastGate = gate;
        fprintf(stderr, "drivedbg f%d gate=%d ask=(%d,%d) pObj=%d pos=(%.0f,%.0f) z=%d | battlePhase=%d "
                        "ctlLocked=%d explore=%d leadBusy=%d tb=%d choice=%d name=%d atb=%d over=%d "
                        "| coll shp=%d cw=%d ch=%d\n",
                fm->frameNo, gate, fm->lead.padX, fm->lead.padY, fm->pObj, fm->lead.px, fm->lead.py, fm->lead.plane, fm->fight.phase, fm->turn.locked,
                fm->f.vm ? CtSceneExplore(fm->f.vm) : -1, fm->turn.leadBusy, fm->text.active, fm->text.choice, fm->nameId, fm->turn.atbGate, fm->gameOver,
                fm->f.C.shp ? 1 : 0, fm->f.C.cw, fm->f.C.ch);   // shp=0 -> fieldPlayerCollide always returns 0
        // ...and which tile refused: the foot tile and the one being stepped into, with their raw shape/z
        // bytes (a wrong map, plane or z-test each look different here).
        if (fm->f.C.shp && (fm->lead.padX || fm->lead.padY)) {
          int ftx = (int)fm->lead.px >> 4, fty = (int)fm->lead.py >> 4;
          int ttx = ftx + (fm->lead.padX > 0 ? 1 : fm->lead.padX < 0 ? -1 : 0), tty = fty + (fm->lead.padY > 0 ? 1 : fm->lead.padY < 0 ? -1 : 0);
          #define DDT(tx, ty) (((tx) >= 0 && (ty) >= 0 && (tx) < fm->f.C.cw && (ty) < fm->f.C.ch) \
                                ? fm->f.C.shp[(ty) * fm->f.C.cw + (tx)] : 0xFF)
          #define DDZ(tx, ty) (((tx) >= 0 && (ty) >= 0 && (tx) < fm->f.C.cw && (ty) < fm->f.C.ch) \
                                ? fm->f.C.zb[(ty) * fm->f.C.cw + (tx)] : 0xFF)
          fprintf(stderr, "drivedbg      foot(%d,%d) shp=%02X zb=%02X -> step(%d,%d) shp=%02X zb=%02X"
                          " mv=%02X walkable=%d\n",
                  ftx, fty, DDT(ftx, fty), DDZ(ftx, fty), ttx, tty, DDT(ttx, tty), DDZ(ttx, tty),
                  fm->f.C.mv ? DDT(ttx, tty) : 0xFF, fieldTileWalkable(&fm->f.C, ttx, tty, fm->lead.plane));
          #undef DDT
          #undef DDZ
        }
      }
    } }
  // The party ring's input (party_follower_ring.md): C0/9E3F pushes the lead's velocity $1D32/$1D33 and C0/A26B tests
  // them. Only C0/881E writes them, so a frame without it shows zero -- except while a script's `JSL C7/0004` parks the
  // loop (CtSceneMainLoopParked), where the bytes keep what C0/881E last wrote.
  if (fm->f.vm && !CtSceneMainLoopParked(fm->f.vm)) { uint8_t* lw0 = CtSceneMem7E(fm->f.vm); lw0[FV_LEAD_VEL_X] = lw0[FV_LEAD_VEL_X + 1] = 0; }
  fieldMoveFrame(fm);   // the player's movement chain (C0/881E's mover and its frozen / explore arms).
  // The touch latch `$01EB`: C0/881E's head writes 80 on every iteration that runs it (C0/00A7), whether or not a scan
  // follows, so a frame of the main loop's body on which this host ran no scan leaves no hit; a frame that is not the
  // body's (the camera's align loop C0/1781, a transfer, a parked loop) leaves the latch as it stood (ct_vm.c, the
  // lead's op 0xB0).
  if (fm->f.vm && (fm->turn.body || fm->turn.stepHeld) && g_touchLatchSeq == fm->lead.touchSeq) CtSceneSetTouchHit(fm->f.vm, -1);
  if (fm->f.vm) CtSceneCameraInput(fm->f.vm, fm->lead.camReqX, fm->lead.camReqY, fm->lead.startX, fm->lead.startY, 1);   // hand the request + lead foot to the VM camera
  if (!fm->fight.phase && fm->f.vm && fm->turn.locked && CtSceneActorCount(fm->f.vm) > 1) {   // the script drives Crono: follow
    int pl, sp, ax, ay, fa;                                 // PC1's position/facing while a
    CtSceneActor(fm->f.vm, fm->pObj, &pl, &sp, &ax, &ay, &fa);     // cutscene runs (get-out-of-bed)
    if (pl) {
      // (px, py) is the lead's word / 16 (fieldPlayerCollide's note on C0/8AB5), and a script can leave it mid-pixel
      // (loc 00C's wake-up vectors `92 80 38 / 92 40 4A` end on 39F8/08A6), so read the words, not CtSceneActor's pixel.
      const uint8_t* lw = CtSceneMem7E(fm->f.vm);
      fm->lead.px = (lw[0x1800 + fm->pObj * 2] | (lw[0x1801 + fm->pObj * 2] << 8)) / 16.0;
      fm->lead.py = (lw[0x1880 + fm->pObj * 2] | (lw[0x1881 + fm->pObj * 2] << 8)) / 16.0; fm->lead.facing = fa;
      // The plane is not re-derived here. A scripted move (op 0x96 -> C0/A810, op 0xD9's programs) never
      // writes $0155 (only the step commit C0/9D5A and the load, C0/0C4C / C0/9DFE, do), so the lead leaves a
      // cutscene on the plane it entered it with. disasm/notes/field_plane_0155.md.
      fm->lead.plane = lw[FR_LEAD_PLANE] & 3;
    }
  }

  // Field idle-blink timer (C0/A1F7): the idle counter ($58) climbs while the player stands still; from 0x2FF on it
  // re-rolls at every 0x80-frame boundary (C0/A232 reads $FE00[$F8++]: < 8 arms the blink anim 0x21 at C0/A246, >= 8
  // stops it at C0/A211). Any input (or a cutscene/textbox/fade) resets it.
  fm->pose.rng = fm->pose.rng * 1103515245u + 12345u;
  if (fm->fight.phase || fm->turn.locked || fm->text.active || fm->lead.dx || fm->lead.dy || fm->nameId >= 0 || fm->turn.atbGate || fm->fade.phase) { fm->pose.idle = 0; fm->pose.blink = 0; }  // battle interrupts the idle timer
  else {
    if (fm->pose.idle < 0x7FFF) fm->pose.idle++;
    if (fm->pose.idle >= 0x2FF && (fm->pose.idle & 0x7F) == 0x7F)      // a roll boundary -> re-roll the RNG
      fm->pose.blink = (((fm->pose.rng >> 16) & 0xFF) < 8) ? 1 : 0;          // < 8 keep/arm blink, else stop it
  }

  // Doors: an exit stages its destination (a scene, or the overworld for a kind-0 exit). C0/9CA1's one guard is the
  // pending-transfer latch `LDA $0117 / BIT #80` (field_exit_scan_guard.md). The port tests the foot tile on a frame the
  // player's own step moved the lead (C0/8A6D reaches 9C5C only on an accepted step). Not ported: the test against the
  // step's destination cell rather than the foot's.
  { const uint8_t* w17 = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
  // A textbox does not block the door (C0/9CA1 tests only the latch). `battlePhase` stands in for "the field main loop
  // is not running", `ctlLocked` for "the player controller is not running" (C0/881E -> 8A6D -> 9C5C), and no $C3
  // stage: a stage runs instead of the field's main loop. field_exit_scan_guard.md.
  if (!fm->fight.phase && !fm->turn.locked && fm->stage.open <= 0 && !(w17 && (w17[FR_TRANSFER_REQ] & 0x80)) && fm->turn.body && (fm->lead.dx || fm->lead.dy) && (fm->lead.px != fm->lead.fromX || fm->lead.py != fm->lead.fromY)) {
    // An exit only stages: the drain commits at black and the one handler below (CtScenePollLocChange) reads
    // $0100/$0102/$0104 and decides field vs overworld for every trigger alike ($0100 >= 0x1F0, C0/0066 CPX #01F0).
    fieldExitScan(CtWramSys(fieldWram()), fm->scene, ((int)fm->lead.px) >> 4, ((int)fm->lead.py) >> 4);
  } }

  if (getenv("CT_LOCALDBG") && fm->f.vm) {                 // the intra-frame order probe: the script local
    // obj0 mirrors the lead tile into with `22 00 06 07`. The ROM reads $1801 before committing the
    // position (C0/00C4 VM, then C0/00D3 -> AAFD -> AB25), so this local trails the lead by one
    // frame. Compare against the oracle: build/ct.exe --monitor "7F020C:1,7E1802:2" --from
    // saves/battle_re/party3_field.state --input 40:N --frames N --writer --diff
    uint8_t* L = CtSceneMemLoc(fm->f.vm);
    int pl2, sp2, ax2, ay2, fa2, po2 = CtScenePlayerObj(fm->f.vm);
    CtSceneActor(fm->f.vm, po2, &pl2, &sp2, &ax2, &ay2, &fa2);
    fprintf(stderr, "[local] f%-4d $7F020C=%02X leadTile=%02X\n", fm->frameNo, L[0x0C], (ax2 >> 4) & 0xFF);
  }
}

// The script machine, the fight or the defeat, and what the NMI does after them.
void frameTick(FieldMain* fm) {
  // The play clock, C2/85AE: the pad latch C2/84D2's third routine, run by every NMI that reaches `JSL C2/8002` (the
  // field's C0/EC15, the world's C2/031B, the fight's CD/091A / CD/09C6). No tick at the head of C0/2848's entry frame
  // (C0/286C's C0/0B28, the NMI still off) nor of the reboot out of a $C3 stage or a gate warp (C0/0B4E); the warp's
  // opening frame and C0/260E's waits before entry 5's JML do tick. field_f8_cursor_play_clock.md.
  fm->stage.e5Tick = fm->stage.e5FieldWaits > 0 && fm->stage.open > 0;
  if (fm->stage.e5Tick) fm->stage.e5TickFrame = fm->frameNo;
  if (fm->stage.e5FieldWaits > 0 && --fm->stage.e5FieldWaits == 0 && fm->f.vm) {         // the last wait over: C0/263D and the JML's C3/0038
    uint8_t* ew = CtSceneMem7E(fm->f.vm); ew[FR_IRQ_SERVICE_OFF] = 0x80; ew[FR_SEQUENCE_ENTRY] = (uint8_t)fm->stage.e5Seq; }
  if (!fm->fight.phase && fm->f.vm && fm->fade.phase != 3 && !fm->reset.hold && (fm->stage.open <= 0 || fm->stage.e5Tick) && (fm->gate.phase != 3 || fm->gate.openFrame == fm->frameNo) && !fm->fade.entryFrame && !fm->stage.exited)
    CtMenuClockTick(fm->gate.phase == 3 ? g_gwWram : CtSceneMem7E(fm->f.vm));   // (the warp's own image from its hand-off on)
  if (fm->pauseEnd) fm->s7[FR_PLAY_CLOCK_PAUSE] = 0;           // C0/1913 STZ $0407, after this frame's NMI
  // The field's legs do not run on the overworld: the world owns $7E:0B30..$1B2F (its 64 object blocks), which holds
  // the field's $0E00..$0EFF draw list, so the VM tick below is gated rather than the world relocated. (worldInit writes
  // the blocks at worldEnterAt, one frame after the location flip.)
  if (fm->sound.spc) CtAudioSetEngineMode(fm->sound.spc, fm->fight.phase ? 1 : 0);   // the loader clock's per-frame background: field or battle NMI/HDMA
  // Under the rule (g_ruleAudio): the V-IRQ a field script's JSL meets (fieldSoundPost / fieldSoundPostVm) is the field's
  // C0/ECCC at line 211 (VTIME $D3, C0/0B44), re-armed by every field NMI (C0/EA70), whose H-blank wait is the beam's;
  // none while $010F bit 7 is set (C0/ECD5 `BMI ->ED0C`), in the world or in a fight. The battle's posts and the C2
  // program's never reach line 211 (oracle_logical_frames.md 7).
  { const uint8_t* irqW = fm->f.vm ? CtSceneMem7E(fm->f.vm) : NULL;
    g_fieldIrqLine = (!fm->fight.phase && !fm->world.on && irqW && !(irqW[FR_IRQ_SERVICE_OFF] & 0x80)) ? 211 : -1; }
  // C0/2848's ramp calls C0/00BF every iteration but not on its entry frame (2848 `JSR C0/286C`, the draw
  // pipeline alone), so the new location's objects run their scripts and animate while it fades up; only the
  // main loop's own legs are missing (CtSceneSetLoadFadeIn).
  if (fm->f.vm) CtSceneSetLoadFadeIn(fm->f.vm, fm->fade.loading);
  // ...and frozen while an op-0xFF sequence is parked and on the frame its reboot is taken. C0/3FD3-3FE0 is `JSR C0/0B4E
  // / LDX #06FF / TXS / JML $C3:0000`: the field main loop is left for good, and nothing of it (no script, no mover,
  // no pending change's drain) runs again until C0/0000 loads whatever $0100 says.
  fieldResumeRebuildRun(fieldWram(), fm->f.vm, g_sndTraceFrame);                       // a tail run at once: its WRAM half (fieldBattleResume)
  if (fm->fightEnd.hold > 0) {                        // C0/000B + C0/0304 after a battle: the VM waits it out
    // (under the rule each of these frames is one of the chain's C0/00EB waits: CtSceneReturnWaitFrame, see the ack)
    // A segment whose sound post waits on the SPC (C0/0330's C0/595C, C7/0A5A's counted poll) holds the chain there: the
    // poll is inside the segment, before its C0/00EB, so no leg advances and no wait's work runs. battle_end.md.
    if (fightReturnSteps(&fm->fightEnd, fm->f.vm)) battleObjVramLeave();   // the fight's OBJ uploads stay in the field's VRAM
    fightReturnFrame(&fm->fightEnd, fieldWram(), fm->f.vm, fm->fight.host.glb[B7_BATTLE_OUTCOME], g_sndTraceFrame, &fm->irq.preFlip);
  }
  // ...and frozen through the defeat sequence C0/02A0: its passes are `JSR C0/00EB` (C0/881E, C0/00DE, the NMI wait) and
  // then C0/881E + FD/FFF7, with no C0/00BF, so no script, no mover, no drain: the fallen party lies where the fight left
  // it until the press and the fade (a parked op D8 does not complete).
  else if (!fm->fight.phase && !fm->world.on && fm->f.vm && !fm->fade.entryFrame && fm->fade.phase != 3 && !fm->reset.hold && !fm->turn.held &&
      !fm->gameOver && CtSceneSequence(fm->f.vm) < 0 && !fm->reset.reboot && fm->leaving.step != LEAVE_FADES && fm->leaving.step != LEAVE_BLACK) {   // (op 0xFF's own fade: the
    if (g_fieldAudio) CtAudioPorts(g_fieldAudio, NULL, g_ctApuOut);   // what a script's pointer read of $2140-3 finds
      CtSceneTick(fm->f.vm); g_vmTickedFrame = 1;     // the event VM: frozen in battle and on the overworld      //  scheduler is inside its visit)
      if (CtSceneIrqBeforeFlip()) fm->irq.preFlip = 1;   // (a song's upload came back below line 211)
      // A gate op that finds the screen black has no fade to run: 3FBB `LDA $19 / BEQ ->3FD3`, the quiesce and the
      // `JML $FD:FFxx` all in this visit, so the warp's program opens on the op's own frame (gate_warp_fd_family.md).
      if (!fm->gate.phase && CtSceneGateWarp(fm->f.vm) >= 0 && !CtSceneFfFading(fm->f.vm)) {
        fm->leaving.step = LEAVE_JUMPED; fm->leaving.go = 1; fieldGateWarpRequest(fm); fieldGateWarpFrame(fm); } }
  else if (fm->gameOver && !fm->fight.phase && fm->f.vm) {      // ...what the defeat's passes DO run: C0/02A0's `JSR C0/00EB` (the camera,
    if (fm->defeat.phase == DEFEAT_FADES) CtSceneDefeatFadeFrame(fm->f.vm);  //   FD/C2C1, FD/E39C -- the room's colour animation goes on) and the fade's
    else CtSceneReturnWaitFrame(fm->f.vm);               //   C0/881E + FD/FFF7
  }
  // C0/EC60, the field frame's wait, opens with `LDA $0158 / INC A / AND #83FF / STA $0158`: $0158 counts the field's
  // frames (zeroed by C0/0C1A at a load and by the walk / run arms C0/A171 / A18C; read by the idle chain C0/A1FD). A
  // frame parked in a sound upload never reaches the wait; one inside entry 0C's C0/264F loops does (ctEntry0CFrame).
  if (fm->f.vm && !fm->fight.phase && !fm->world.on && !fm->menu.phase && (!CtSceneMainLoopParked(fm->f.vm) || CtSceneEntry0CHold(fm->f.vm)) && fm->fade.phase != 3) {   // (the load's NMI-off frames: no wait)
    uint8_t* iw = CtSceneMem7E(fm->f.vm);
    int c = ((iw[BR_FIELD_IDLE_COUNTER] | (iw[BR_FIELD_IDLE_COUNTER + 1] << 8)) + 1) & 0x83FF;
    iw[BR_FIELD_IDLE_COUNTER] = (uint8_t)c; iw[BR_FIELD_IDLE_COUNTER + 1] = (uint8_t)(c >> 8);
  }
  // The lead's step as C0/A810 took it. The host moved him above (C0/881E's step), but A810 integrates it only on the
  // ticket his op B0 armed this pass (C0/3044) -- not when he sat on another op (B2) or was not queued, nor when an
  // invoke later in the pass dropped it (C0/6199 `STZ $1A01,X`): the tick put his words back (ct_vm.c vmLeadStepAtA810),
  // and the host's copy follows them.
  if (fm->f.vm && !fm->fight.phase && CtSceneLeadStepDropped(fm->f.vm)) {
    const uint8_t* lw = CtSceneMem7E(fm->f.vm);
    fm->lead.px = (lw[0x1800 + fm->pObj * 2] | (lw[0x1801 + fm->pObj * 2] << 8)) / 16.0;
    fm->lead.py = (lw[0x1880 + fm->pObj * 2] | (lw[0x1881 + fm->pObj * 2] << 8)) / 16.0;
  }
  // The scripted lead is drawn where this frame's C0/A810 put him. The follow above read the VM before its tick (the
  // previous frame's commit), and the lead is drawn from px/py, while every other object's sprite is built after A810
  // in the same frame (C0/00D3 A810, C0/00D6 CA76). Re-read after the tick; the camera already had the start-of-frame
  // foot (leadStart).
  if (!fm->fight.phase && fm->f.vm && fm->turn.locked && CtSceneActorCount(fm->f.vm) > 1) {
    int pl, sp, ax, ay, fa; CtSceneActor(fm->f.vm, fm->pObj, &pl, &sp, &ax, &ay, &fa);
    if (pl) { const uint8_t* lw = CtSceneMem7E(fm->f.vm);       // the word / 16, as the follow above
              fm->lead.px = (lw[0x1800 + fm->pObj * 2] | (lw[0x1801 + fm->pObj * 2] << 8)) / 16.0;
              fm->lead.py = (lw[0x1880 + fm->pObj * 2] | (lw[0x1881 + fm->pObj * 2] << 8)) / 16.0; fm->lead.facing = fa; }
  }
  // The typewriter, C0/2126 (textbox.md): one iteration per frame in state 6 (C0/2018), the first on the frame the open
  // ramp (2045) or a page ramp (1FC5) completes. A break costs its own iteration (the next one's head, 215B, steps
  // $0131), and so does the end of a window (21C2-21D8 leave for state 7).
  if (fm->text.active && fm->f.vm && fm->text.str && fm->text.shown <= fm->text.limit && fm->turn.body) {
    fieldTextRevealFrame(fm);   // the text's reveal (moved out of main() unchanged, D8)
  }
  // C0/EB79, the field NMI's text upload: `LDA $36 / BEQ` skip, bit 7 (21D8's $81) -> STZ $36 first; C0/6ECB DMAs $400
  // bytes of the line buffer $7E:F000 to VRAM $5800 + $31 * $200. It is the NMI that ends this frame, so it runs here,
  // after the box machine and the typewriter. textbox.md.
  if (fm->f.vm) {                                       // (the NMI does it whatever the frame holds -- unless a style tilemap
    uint8_t* nb = CtSceneMem7E(fm->f.vm);               //  took it: `EAD1 LDA $46 / BNE` BRLs past EB79, CtFieldNmiTilemapArm)
    if (nb && nb[FR_TEXTBOX_UPLOAD_REQ] && !CtFieldNmiTilemapArm(nb[FR_NMI_TILEMAP_JOB])) {
      if (nb[FR_TEXTBOX_UPLOAD_REQ] & 0x80) nb[FR_TEXTBOX_UPLOAD_REQ] = 0;
      int k = nb[FR_TEXTBOX_LINE] & 3;
      fm->text.slotPos[k] = fm->text.bufPos; fm->text.slotN[k] = fm->text.bufN;
      CtTextLineChars(g_fieldVram + 0x5800 + k * 0x200, g_font, fm->text.str, fm->text.len, fm->text.bufPos, fm->text.bufN);
      fieldLowKnown(0x5800 + k * 0x200, 0x200, 1);       // (BG3's characters 100-1FF: a room's map can name them)
    }
  }
  // (needs CT_DUMPWRAM=<path> too: the flat 128 KB image, $7E then the whole of bank $7F. fopen(NULL) aborts the
  //  MSVC CRT with no output, so the path is required.)
  // probe: CT_DUMPLIST=<prefix> with CT_DUMPLIST_AT=<n,n,a-b,...> -- on each listed frame, the scene's 128 KB WRAM and the
  // field's VRAM image (<prefix>_f<n>.wram / .vram), in one run: tools/field_objdata_cmp.py reads them beside the oracle's
}

// The transfers out of the room (a door, a fight, the world), and the resets.
void frameTransfers(FieldMain* fm) {
  // (the party trail, CtSceneUpdateFollowers, runs inside CtSceneTick, in the runner's slot where the ROM's
  //  op 0xB0 runs it; the song-upload / copy freezes gate it there as they gate the runner)
  fieldTransferConsumer(fm);   // the $0117 transfer consumer (C0/1770-18D6).
  // The cold init (C0/000E) a running game jumped into this frame -- see the demo battle's CF/E702 and the defeat's
  // C0/02CA above. Here, below both, so each reaches it in the frame it jumps.
  if (!fieldSoftReset(fm, 0)) fieldColdResetFrame(fm);   // C2/851B's, or the reset another path asked for (C0/000E)
  if (fm->args.battleTest && fm->f.vm) {                            // --battletest: verify the pinned oracle bytes once the
    uint8_t* s = CtSceneMem7E(fm->f.vm);                   // post-battle script persisted the Silver Points
    uint8_t* g = CtSceneMemGlb(fm->f.vm);
    int locW = s[MR_FIELD_LOCATION] | (s[MR_FIELD_LOCATION + 1] << 8);             // enemy-agnostic scenario dispatch: which staged fight
                                                        //   is this WRAM seed? (6=GATO, 19=FOREST/3x Hetake)
    int ackedBack = !(s[FR_TRANSFER_REQ] & 0x01) && (s[FR_ACK_FADE_FLAGS] & 0x01);   // C0/18B9 ack: battle handed control back
                                                                 // to the field (bit0 cleared/set resp.)
    int btDone = (fm->probe.battleFrame && g[0x52] == 0x0F)            // GATO: Silver Points persisted
               || (fm->probe.battleFrame && locW == 19 && ackedBack);  //   (this branch never affects the GATO path)
                                                                 // FOREST: this wild ambush has no reward-persist op
                                                                 // (the glb $7F page is unchanged after it, unlike
                                                                 // GATO's op-0x5B/0x58 Silver Points write), so the
                                                                 // check pins the clean ack instead.
    if (btDone || fm->frameNo >= fm->args.selftestFrames - 1) {
      fieldBattleTestEnd(fm, s, g, locW, ackedBack);   // the --battletest end (moved out of main() unchanged, D8; s / g / locW / ackedBack by value: never assigned there)
    }
  }
  // Reachable at black as well as when idle: a deferred change commits when the screen reaches 0. Not while an op-0xC8
  // menu request or an op-0xFF sequence is parked: both leave the field main loop (C0/0CEA before `JSL $C2:8000`,
  // C0/3FD3-3FE0 before `JML $C3:0000`), so the drain never runs again and the C0/0000 reboot reads $0100.
  if (fm->f.vm && (!fm->fade.phase || fm->fade.level <= 0) &&
      CtSceneLoader(fm->f.vm) < 0 && CtSceneSequence(fm->f.vm) < 0 &&
      CtSceneGateWarp(fm->f.vm) < 0) {                       // ...and a parked gate warp is the third:
                                                         // C0/3FD6 leaves the loop, so no drain
                                                         // commits -- the warp's own C0/0000
                                                         // reboot reads $0100 at the far end instead.
    // the pending change's commit (C0/0C9A: op 0xE0 or a positional exit)
    int lc, lx, ly, lf, lst;
    if (CtScenePollLocChange(fm->f.vm, &lc, &lx, &ly, &lf, &lst)) {
      fieldLocChangeFrame(fm, lc, lx, ly, lf, lst);   // the location change's commit (moved out of main() unchanged, D8; lc..lst by value: read after it nowhere)
    }
  }
}

// The pieces of map a script copies.
void frameTileCopies(FieldMain* fm) {
  if (fm->f.vm && fm->f.sd) {                              // scripted map tile copies (0xE4/0xE5)
    int dirty = 0;
    const uint8_t* pg = CtSceneMem7E(fm->f.vm);        // the field page: under a fight, the copy C0/0918 left at $7F:2000
    if (fm->fight.phase && g_battleObjSaved) pg = pg + 0x12000 - 0x0920;
    if (fieldPicStream(fm->f.sd, pg)) dirty = 1;       // the camera tick's edges, then the VM pass's copies
    if (fieldTileCopyDrain(&fm->f, pg, fm->frameNo, 1)) dirty = 1;
    if (dirty) {
      fieldMapBake(&fm->f);
    }
  }
  { const char* da = dbg.dumpMapAt;                  // probe: live post-copy base dump
    if (da && fm->frameNo == atoi(da)) {
      FILE* mf = fopen("build/livebase.raw", "wb");
      if (fm->f.sd) CtMapCanvasNeedAll();
      if (mf) { uint32_t dm[2] = {(uint32_t)fm->f.W, (uint32_t)fm->f.H};
                fwrite(dm, 8, 1, mf); fwrite(fm->f.base, (size_t)fm->f.W * fm->f.H * 3, 1, mf);
                if (fm->f.prio) fwrite(fm->f.prio, (size_t)fm->f.W * fm->f.H, 1, mf); fclose(mf); }
      if (fm->f.sd) CtFieldSceneDumpTiles(fm->f.sd, 23, 5, 27, 11);
    }
  }
}
