# A sound handshake inside a battle action puts the rest off, it drops nothing (2026-12-24)

Found on the playthrough's leg 155h (the Black Omen's second fight, on the cartridge's clock): Ayla's critical blow, the
same roll and the same damage on both sides, played on the port with no script -- no sound E8, 125 frames instead of 160.

## 1. The ROM: one thread, one wait after the other

`romdis.py 014841 90 1 0` (the action's staging, C1/4623's script header already loaded):

```
14841 JSR C1/007E                     ; a wait: INC $9E, spin until the NMI clears it
14844 LDA $AE93 ... 14857 JSL CD0018  ; the effect's load
1485B JSR C1/007E / JSR C1/10FA       ; a wait, then the menu pass
14861 JSR C1/48EC / JSR C1/007E / JSR C1/10FA
1486A ... 14880 JSL C30002 / 1488D JSR C1/007E / JSR C1/10FA
```

and the same from there to C1/48EB, in the action loop C1/40B0-40CE and in the close C1/40E1-41BA. The sounds are posted by
the same thread (`JSL C7/0004`: the menu pass C1/10FA's blip, a script's ops 78-7D). While that JSL waits for the SPC the
thread makes no wait: the frames go by (the NMI's service runs), and the staging, the script or the close goes on from the
same instruction when it returns. No count of frames is compared anywhere, so nothing can be stepped over.

## 2. The port: the action's clock was the fight's

The port holds the main thread for the frames a handshake crosses (`sndStall`, battleSndPostJsl), and placed every step of an
action on `rel = frames - actStart`, which went on during the stall. A step tested with `==` was lost when the stall stood
over its frame. Leg 155h: a 17-frame stall over rel 21, the frame the staging ends, and the script was never loaded.

Now a stalled frame is not a frame of the action (`battleActClockHold`: `actStart` moves with it), so every step below keeps
its own frame. The four copies of the script's load are one function (`battleActScriptFrame`), which loads it on the first
frame at or past the staging's end.

The places that compare the action's frame with one exact frame, all of them held by the same clock:

| where | the step | before |
|---|---|---|
| battle_action.c battleActScriptFrame | the script's load (four copies) | lost |
| battle_action.c battleAdvanceAction | battleFxLoadPalArm, the load's fade (`pr - ... - 8 - w`) | lost |
| battle_action.c battleAdvanceAction | the close: `actEndRel`, `e2`, `e2 + 1`, `e2 + 2` (the #FF post, the wipe, the fallen pose) | lost, and with the first the action never closed by its script |
| battle_effects.c battleFxActionLoadFrame | the staging's frames | caught up by battleAdvanceAction's loop, all in one frame |
| battle_hud.c battleTypewriterHeld | C1/4841's wait (rel 9) and the close's | off by the stall |
| battle_pc.c (rel == CT_PC_ATK_ARM) | the fallback route's walk, no script | lost |

The victory's and the flee's sequences (`gLastEnd.t`, `fleeT`) count their own frames behind the stall gate: not touched.

## 3. Where a stall comes from

On leg 155h it came from a run of ours, not from the game: a scratch script that did not give the port the pad of the frame
before the leg (`last_key`; the leg begins mid-walk). The port ran one frame off the cartridge's clock tape, sent a menu
blip twice (the driver's counted poll), and `tapeHold` (src/audio/audio.c) took the resend for the cartridge's next command, which
has the same four bytes, 20 frames later. With that pad the whole leg (35,864 frames) makes the tape's 211,552 stores, no
command is sent twice and nothing stalls.

On the port's own clock (no tape) a stall inside a fight has not been seen: legs 155h (its first 4,600 frames) and 155j (39,300), run with
CT_SNDTRACE=1, four fights, print no "the main thread stalls". An SFX post is answered within one of the driver's
loops. So this is a guard on a mechanism of the ROM, not the cure of something players met.

The load goes by `actScriptEnd` (0 until the script is loaded), so every opening of an action clears it with `ascLoaded`. The
close already did; four openings did not (battle.c's enemy and PC openings, battle_move.c, battle_status.c). A temporary
warning at those four, over the 416 fight checks: 2,283 openings, none with the field still set.

## 4. Checked

`tools/battle_stall.py` (check `battle-action-stalled-by-a-sound-drops-nothing`): GATO's fight, the port on its own clock,
no tape. A stall of 17 frames is put on sixteen frames of an action (`CT_BATTLE_SNDSTALL`) -- the staging, its end, the script,
the close's waits -- for a PC's blow, tech and item and for an enemy's action: the script's trace is the same line for line and
the close moves by 17 frames each time.
