// field.c main()'s frame-loop block for the sound (field_audioloop.h).
#include "SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <math.h>
#ifdef __APPLE__
#endif
#include "ct_vm.h"
#include "settings.h"    // player options (ct_settings.ini)
#include "touchpad.h"    // on-screen gamepad (on by default on Android only)
#ifdef __ANDROID__
#endif
#include "soundpack.h"   // a pack's songs (a mod)
#include "present.h"     // window and render backend
#ifdef CT_DATAFREE
#endif
#include "menu.h"
#include "field_cost.h"        // the reload after a menu close, priced (C0/01A5, C0/286C)
#include "title_intro.h"        // the X-button menu entry (C0/192F -> C2/8000 mode 1)
#include "audio.h"       // sound: driver upload, $2140-43 ports
#include "seq_gwarp.h"   // the gate warp (op 0xFF $80-$8F, bank $FD)
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "field_collide.h"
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
#define BTCHK(cond, ...) do { tot++; if (cond) ok++; else { printf("battletest: MISMATCH "); printf(__VA_ARGS__); printf("\n"); } } while (0)
#undef BTCHK
#include "field_menuloop.h"
#include "field_worldloop.h"
#include "field_audioloop.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "world_ram.h"

// main()'s frame loop, the block under `if (fm->sound.spc)`: moved out unchanged (D8).
void fieldAudioFrame(FieldMain* fm, Field* fq) {
  // The mailbox is serviced unconditionally, scene or no scene: $7E belongs to the host for the whole run (fieldWram),
  // and a location change never wipes the page (wram_lifetime.md 1-2). The overworld's own song change (C2/2F25 ->
  // $02AE, C2/3009's region compare) is world.c's (overworld_music.md). CT_MAILTRACE: the mailbox at the moment it is
  // serviced.
  { static int mt = -1; if (mt < 0) { const char* e = getenv("CT_MAILTRACE"); mt = (e && *e) ? 1 : 0; }
    if (mt) { uint8_t* mm = CtWramSys(fieldWram());
      static uint32_t last = 0xFFFFFFFFu;         // print on change: a mailbox that reads 00 with its
      uint32_t now = (uint32_t)mm[BR_SOUND_CMD] << 24 | (uint32_t)mm[BR_SOUND_CMD + 1] << 16   // operands still staged is
                   | (uint32_t)mm[BR_SOUND_CMD + 2] << 8  | (uint32_t)mm[BR_SOUND_CMD + 3];        // the eaten-command
      if (now != last) {                                                        // signature, so 00 must be
        last = now;                                                             // printable, not filtered.
        fprintf(stderr, "mailtrace f%d SERVICE inWorld=%d $1E00=%02X %02X %02X %02X buf=%p\n",
                fm->frameNo, fm->world.on, mm[BR_SOUND_CMD], mm[BR_SOUND_CMD + 1], mm[BR_SOUND_CMD + 2], mm[BR_SOUND_CMD + 3], (void*)mm);
      } } }
  // C2/0454: the overworld post is gated on $1BEC (C2/0458 `LDA $1BEC / BEQ`, C2/045D `LDA #FF / STA $1BEC`, C2/0462
  // `JSL C7/0004`, C2/0466 `STZ $1BEC`; CtWorldSoundRequest, C2/2ED9, sets it to 1), so the gate applies only while
  // world.on. Not while a stage program owns the SPC (gate.native), nor while the menu program runs: its posts are inline
  // (C2/EB03, C2/EB1A) and a throttled one (C2/EB0E BNE) ships nothing. audio_commands.md.
  // The menu block's two waits on the overworld (C2/252F, C2/257F `LDX #0011 / JSR C2/0454`) are that same loop: a look
  // after each of their 17 NMIs, menuT 2..18 here (the pass before this frame's was the wait's 1..17).
  const int owMenuWait = fm->world.on && (fm->menu.phase == MENU_PHASE_OPENING || fm->menu.phase == MENU_PHASE_RESUME) && fm->menu.t >= 2 && fm->menu.t <= 0x12;
  fm->world.run.mainBusy = fm->world.run.mainStall > 0;
  if (!fm->gate.native && (!fm->menu.phase || owMenuWait))
  { uint8_t* mm = CtWramSys(fieldWram());
    int gated = fm->world.on;
    // (the NMI that ended with a 5 or a 9 in `$027C`: C2/23CF goes to C2/251E, past C2/23EF's look)
    if (gated && !fm->menu.phase && (mm[MR_WORLD_LOOP_STATE] == 5 || mm[MR_WORLD_LOOP_STATE] == 9)) gated = 2;
    // the main loop's C2/0454 does not run while the world's NMI is held in its pass's JSL (owPassHold / owPassResume)
    if (gated && (fm->world.run.passHold > 0 || fm->world.run.passResume)) gated = 2;
    // ...nor while the main loop is still inside an earlier post's JSL (owMainStall), nor in its state 3, whose
    // eighteen waits are C2/0346's alone (a request staged then is never posted: the exit's `82` overwrites it)
    if (gated && fm->world.run.mainStall > 0) { gated = 2; if (--fm->world.run.mainStall == 0) mm[WR_SOUND_REQ_PENDING] = 0x00; }   // 20466, the JSL back
    else if (gated && (mm[MR_WORLD_LOOP_STATE] == 3 || fm->world.run.exitWait || fm->world.run.exit3Pend)) gated = 2;
    // ...nor after the world's first NMI when the loader turned the NMI on inside a vblank (owEntryEarly, above)
    if (gated == 1 && fm->world.run.entryEarly && fm->fade.phase != FADE_LOAD) { fm->world.run.entryEarly = 0; gated = 2; }
    if (gated == 2) {}
    else if (!gated || mm[WR_SOUND_REQ_PENDING]) {
      if (gated) mm[WR_SOUND_REQ_PENDING] = 0xFF;                 // 2045D
      CtAudioService(fm->sound.spc, mm);                    // 20462
      int fr = 0;
      if (gated && fm->sound.spc && g_ruleAudio) CtAudioLastPostRaster(fm->sound.spc, &fr, NULL, NULL);
      if (gated && fr > 0 && !hostSoundInstant()) fm->world.run.mainStall = fr;   // the JSL crossed `fr` vblanks: the loop is in it
      else if (gated) mm[WR_SOUND_REQ_PENDING] = 0x00;            // 20466
    } }
  // CT_AUDIO_VOICETRACE=1: the DSP voice count every frame. A post only writes the APU ports; the key-on happens
  // when the driver next runs (CtAudioFrame, below), so this trace against the `battlesfxout` frames shows whether
  // a staged effect turned into sound.
  if (getenv("CT_AUDIO_VOICETRACE"))
    fprintf(stderr, "voices f%d n=%d\n", fm->frameNo, CtAudioVoicesSounding(fm->sound.spc));
  // CT_AUDIO_SILENCE=<from>:<to> (debug, meant with CT_AUDIO_LOCKSTEP): over that frame window, how many
  // frames had a voice sounding and the longest stretch with none -- "the music starts and stops" as a number.
  { static int silFrom = -2, silTo = -1, silN = 0, silRun = 0, silMax = 0;
    if (silFrom == -2) { const char* e = getenv("CT_AUDIO_SILENCE"); silFrom = -1;
                         if (e && sscanf(e, "%d:%d", &silFrom, &silTo) != 2) silFrom = -1; }
    if (silFrom >= 0 && fm->frameNo >= silFrom && fm->frameNo <= silTo) {
      if (CtAudioVoicesSounding(fm->sound.spc)) { silN++; silRun = 0; }
      else if (++silRun > silMax) silMax = silRun;
      if (fm->frameNo == silTo) { printf("audiosilence: f%d-%d sounding %d/%d frames, longest silent run %d\n",
                                     silFrom, silTo, silN, silTo - silFrom + 1, silMax); fflush(stdout); } } }
  // ---- how many SPC frames this pass runs ----
  // A host mechanism, not a ROM one: the SPC runs one frame per engine frame, paced (hostPace) or not, so the picture
  // and the song are one counter; the level gate below bounds the queue. audio_output_pacing.md.
  { static long paceTicks = 0, paceQueued = 0, paceSkipped = 0, paceMaxQ = 0, paceIrregular = 0;
    int ticks = 1;
    // The load's sound posts come before this frame's SPC (field_load_cost.md sec. 11): the iteration that loads a
    // location runs its slice after the load, so the posts (C0/1B73's `JSL C7/0004`, the $81, then C0/1B8B's $10) start
    // where the cartridge's do, and the slice is owed to the next iteration. LOAD_SPC_LEAD for a change C0/0C9A commits
    // ($0117 bit 7) and a load from the world (next.kind 3), REBOOT_SPC_LEAD for ops DF / E1's reboot; C3's `JML
    // C0:0000` and a world-to-world exit (next.kind 2) keep the plain order.
    { static int owed = 0;
      uint8_t* rw = CtWramSys(fieldWram());
      int rf = rw && (rw[FR_TRANSFER_REQ] & 0x80) && !fm->world.on && fq->vm && !fm->gate.phase;
      int fb = rf ? rw[FR_INIDISP_SHADOW] : fm->fade.level - FADE_STEP;
      if (fm->menu.phase == MENU_PHASE_PAUSE) fb = 1;            // (C0/18D9's pause halves $0119 and holds the drain: no commit)
      int owLoad = g_owExitPosted && !rf && fm->fade.phase == FADE_OUT && fb <= 0 && fm->next.kind == NEXT_ROOM_FROM_WORLD;
      int stLoad = g_stageRebootLoad && !rf && fm->fade.phase == FADE_OUT && fb <= 0 && fm->next.kind == NEXT_ROOM;
      int dfLoad = g_dfRebootLoad && !rf && fm->fade.phase == FADE_OUT && fb <= 0 && fm->next.kind == NEXT_ROOM;
      // The title's opening the same way: the iteration that opens `FF 02` (the op's own fade over -- the jump has come -- or it
      // jumped in its own frame) posts the driver reset and the song inside the NMI-off stretch that starts after the
      // vblank (TITLE_OPEN_AT, below at the open), so its slice is owed like a load's.
      int tlOpen = fq->vm && CtSceneSequence(fq->vm) == 2 && !fm->stage.open &&
                   (fm->leaving.step == LEAVE_BLACK || (fm->leaving.step == 0 && !CtSceneFfFading(fq->vm)));
      const int stKind = g_stageRebootLoad;     // 1 an overlay machine's END, 2 its teardown's, 3 the Gate warp's
      g_loadSpcLead = 0; g_owExitPosted = 0; g_stageRebootLoad = 0; g_dfRebootLoad = 0; g_titleOpenSpc = 0;
      // (A teardown's END -- kind 2 -- takes the plain END's lead: STAGE_TEARDOWN_SPC_LEAD was never applied -- the flag
      // was read here after it had been cleared -- and with it the demo's last scenes come a frame off the cartridge's
      // (attract-1b0-cockpit, the two 1F0 Epoch checks: measured 2026-11-20), so the measured figure is not the whole
      // of that stretch. Left as it ran.)
      if (fm->sound.spc && ((rf && fb <= 0 && fm->next.kind == NEXT_ROOM) || owLoad || stLoad || dfLoad) && !hostSyncFree()) {
        owed += ticks; ticks = 0; g_loadSpcLead = owLoad ? 2 : stLoad ? (stKind == 3 ? 6 : 3) : dfLoad ? 4 : 1; }
      else if (fm->sound.spc && g_ruleAudio && tlOpen && !hostSyncFree()) { owed += ticks; ticks = 0; g_titleOpenSpc = 1; }
      else if (owed) { ticks += owed; owed = 0; } }
    if (ticks != 1) paceIrregular++;
    for (int t = 0; t < ticks; t++) {
      // (the rule, an SPC seeded from the lockstep oracle's state: the state stands at a vblank and the first frame's
      // posts belong to that slice, so the first slice runs after them -- one pass later, as --vmdiff runs it)
      static int ruleSeededFirst = 1;
      if (fm->sound.ruleSeeded && ruleSeededFirst) { ruleSeededFirst = 0; continue; }
      CtAudioSetInstant(fm->sound.spc, hostSoundInstant());   // (the mod: the next frames' uploads cost none)
      CtAudioSetKeepMusic(fm->sound.spc, hostKeepMusic());    // (the mod: an effect leaves the song its voices)
      { int turn; const CtSongFiles* songs = CtSoundPackSongs(&turn); CtAudioSetSongs(fm->sound.spc, songs, turn); }   // (the mod: a pack's songs)
      CtSoundPackNow(CtAudioSongNow(fm->sound.spc));
      CtAudioFrame(fm->sound.spc);
      if (fm->sound.dev && fm->sound.buf) {
        // The level gate, from the vendored LakeSnes reference (_vendor_LakeSnes/main.c:323
        // `if (SDL_GetQueuedAudioSize(dev) <= wantedSamples * 4 * 6)`): queue only while the device holds at
        // most 6 frames (100 ms). The device drains at 48000 Hz, so the queue self-levels and never needs a
        // clear; the dropped block is one 1/60 s at a 100 ms backlog.
        Uint32 q = SDL_GetQueuedAudioSize(fm->sound.dev);
        if ((long)q > paceMaxQ) paceMaxQ = (long)q;
        // The frame's samples are taken every tick and only queued under the gate -- the reference's own order
        // (it generates a frame of audio whether or not it hands it over), so the output stream a probe reads
        // (CT_AUDIO_PCM) does not depend on how fast the device drains.
        CtAudioSamples(fm->sound.spc, fm->sound.buf, fm->sound.perFrame);
        g_paceQueueB = (long)q;
        if (g_dispSyncOn) { hostSyncSound(fm->sound.dev, fm->sound.buf, fm->sound.perFrame, q, fm->frameNo); paceQueued++; }
        else if (q <= (Uint32)fm->sound.perFrame * 4 * 6) {
          { const CtSettings* st = CtSettingsGet();           // the player's volume (settings.h), on the output only
            if (st->mute || st->volume < 100) {
              int g = st->mute ? 0 : st->volume;
              for (int i = 0; i < fm->sound.perFrame * 2; i++) fm->sound.buf[i] = (int16_t)(fm->sound.buf[i] * g / 100);
            } }
          SDL_QueueAudio(fm->sound.dev, fm->sound.buf, (Uint32)fm->sound.perFrame * 4);
          paceQueued++;
        } else { paceSkipped++;
                 if (hostTrace()) fprintf(stderr, "host: frame %d audio block dropped by the level gate (queue %u B)\n", fm->frameNo, (unsigned)q); }
      }
      paceTicks++;
    }
    // CT_AUDIO_PACE=<iterations>: the pacing signature over the window from pass 60 (past the boot's loads) to
    // <iterations>: engine frames against the wall clock's 1/60 s, SPC ticks against frames. verdict=OK iff |frames -
    // expect| < 2, ticks == frames and irregular == 0. audio_output_pacing.md.
    { static int paceAt = -2, paceDone = 0, paceWarm = 0;
      static double w0Ms = -1.0, w0Drop = 0.0; static long w0Frame = 0, w0Ticks = 0, w0Irr = 0, w0Skips = 0, w0Re = 0;
      if (paceAt == -2) { const char* e = getenv("CT_AUDIO_PACE"); paceAt = e ? atoi(e) : -1;
                          paceWarm = paceAt > 120 ? 60 : 0; }
      if (paceAt > 0 && w0Ms < 0 && fm->frameNo >= paceWarm) {
        w0Ms = hostNowMs(); w0Drop = g_hostDroppedMs; w0Frame = fm->frameNo; w0Ticks = paceTicks;
        w0Irr = paceIrregular; w0Skips = g_hostPresentSkips; w0Re = g_hostReanchors;
      }
      if (paceAt > 0 && !paceDone && fm->frameNo >= paceAt) {
        paceDone = 1;
        double elapsed = hostNowMs() - w0Ms, dropped = g_hostDroppedMs - w0Drop;
        double expect = (elapsed - dropped) * 60.0 / 1000.0;
        long frames = fm->frameNo - w0Frame, ticks = paceTicks - w0Ticks, irregular = paceIrregular - w0Irr;
        double drift = (double)frames - expect;
        printf("audiopace: iters=%d frames=%ld ticks=%ld irregular=%ld queued=%ld skipped=%ld maxq=%ld"
               " elapsedMs=%.0f expect=%.1f drift=%+.1f presentskips=%ld reanchors=%ld droppedMs=%.0f verdict=%s\n",
               fm->frameNo, frames, ticks, irregular, paceQueued, paceSkipped, paceMaxQ, elapsed, expect, drift,
               g_hostPresentSkips - w0Skips, g_hostReanchors - w0Re, dropped,
               (drift > -2.0 && drift < 2.0 && ticks == frames && irregular == 0) ? "OK" : "DRIFT");
        fflush(stdout); fm->running = 0;
      } }
  }
  // CT_AUDIO_PROBE=<frame>: the end-to-end audio signature: the song shadow the engine committed, the live
  // command channel and how many DSP voices are sounding, so a check can pin that the scene's music plays, not
  // merely that the upload matched.
  { static int probeAt = -2;
    if (probeAt == -2) { const char* e = getenv("CT_AUDIO_PROBE"); probeAt = e ? atoi(e) : -1; }
    if (probeAt >= 0 && fm->frameNo == probeAt) {
      uint8_t pin[4], pout[4]; CtAudioPorts(fm->sound.spc, pin, pout);
      printf("audioprobe: f%d scene=%d inWorld=%d vm=%d song$29AE=%02X ports in=%02X %02X %02X %02X out=%02X %02X %02X %02X voices=%d aramfnv=%08X\n",
             fm->frameNo, fm->scene, fm->world.on, fq->vm ? 1 : 0, fq->vm ? CtSceneMem7E(fq->vm)[MR_FIELD_SONG_ID] : 0xFF, pin[0], pin[1], pin[2], pin[3],
             pout[0], pout[1], pout[2], pout[3], CtAudioVoicesSounding(fm->sound.spc), CtAudioAramFnv(fm->sound.spc));
      { const char* ap = getenv("CT_AUDIO_PROBE_ARAM");      // ...and the 64 KB ARAM itself, beside an oracle APU
        if (ap && *ap && CtAudioAram(fm->sound.spc)) { FILE* fo = fopen(ap, "wb");
          if (fo) { fwrite(CtAudioAram(fm->sound.spc), 1, 0x10000, fo); fclose(fo); } } }
      fflush(stdout);
      fm->running = 0;                                 // env-gated probe: print and exit, like the
    } }                                            //   return probe (interactive mode has no frame cap)
}
