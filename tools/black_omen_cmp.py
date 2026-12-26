#!/usr/bin/env python3
r"""The Black Omen's story after Queen Zeal, world 1F6's three passages, the port against the rule's cartridge.

    python tools/black_omen_cmp.py [--picture] [--no-dump] [-v] [--png DIR]

After her last form falls, scene 06B and scene 1D3 send the party to world 1F6 three times; each time its script stores the
story's next step in $7F00DA (and the way in, $7F00CE) and leaves for a scene that tests it, until the shell's first form in
15B (disasm/notes/black_omen_after_zeal.md). Both sides start on one state: saves/ending_re/ending_052_f1745 (a recipe,
tools/recipes/lg_end_core_defeated.json) taken into 06B by the ROM's own loader with the story's bytes set (SEED).

**What stands in for play**: the fight is not fought. 06B starts at its second visit ($7F00DA = 02) and, on the frame it
leaves for 1F6, both sides get what the won fight writes (066 @039F-03A6: $7F00DA = 01, $7F01F6 bit 3) -- HANDOFF. All that
follows is each side's own, with A pressed every 30 frames for the text.

    black-omen: <n>/<m> steps the cartridge's, to loc <last> on f<frame>
    black-omen:   first difference: cartridge f<n> <values> port f<n> <values>
    black-omen: picture <k>/<n> frames identical over 1F6's 3 visits      (--picture)

A step is a change of the location, $7F00DA, $7F00CE, the storyline or $7F01F6, with its frame. BLACKOMEN_PORT=<exe> is
another build of the port; --no-dump runs it with no ROM image, on ct_assets.dat alone. -v lists the steps, and with --picture the frames that differ.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import endings_cmp as E  # noqa: E402
from ctlib.workdir import run_folder  # noqa: E402

FIELD = os.environ.get('BLACKOMEN_PORT') or E.FIELD
OUT = os.path.join(E.ROOT, run_folder('_blackomen'))
SEED = {0x10000: 0xD4, 0x100AA: 0, 0x100CE: 0, 0x100DA: 2, 0x100DD: 0, 0x101ED: 1, 0x101F6: 0}
HANDOFF = (441, {0x100DA: 1, 0x101F6: 8})
SCENE, SETTLE, FRAMES = 0x06B, 120, 4400
WATCH = ((0x100, 2), (0x100DA, 1), (0x100CE, 1), (0x10000, 1), (0x101F6, 1))
PAD = E.pad_of('(100:4,0:26)*200', FRAMES)


def steps_of(text, pattern):
    """[(frame, (loc, DA, CE, story, 01F6))], one for each change."""
    out = []
    for m in re.finditer(pattern, text, re.M):
        v = re.findall(r'=([0-9A-F]+)', m.group(2))
        v = ('%03X' % (int(v[0][2:] + v[0][:2], 16) & 0x1FF),) + tuple(v[1:])
        if not out or out[-1][1] != v:
            out.append((int(m.group(1)), v))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--picture', action='store_true')
    ap.add_argument('--no-dump', action='store_true')
    ap.add_argument('--png')
    ap.add_argument('-v', action='store_true')
    a = ap.parse_args()
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)
    E.OUT, E.FIELD = OUT, FIELD
    os.environ.pop('CT_NO_ROM', None)
    if a.no_dump:
        os.environ['CT_NO_ROM'] = '1'                           # (the port reads the pack alone, as a player's does)
    state = os.path.join(OUT, 'start.state')
    subprocess.run([E.CT, '--teleport', str(SCENE), '8', '9', '0', '--from', E.STATE, '--method', 'jmp', '--frames',
                    str(SETTLE), '--out', state], cwd=E.ROOT, env=dict(E.RULE, PEEK_POKE=E.poke_env(SEED)),
                   capture_output=True)
    timed = '%d:%s' % (HANDOFF[0], E.poke_env(HANDOFF[1]))
    os.environ['CT_POKEWRAM_LIST'] = timed                      # (the port's environment: endings_cmp.port_run copies it)
    E.RULE['PEEK_POKE_AT'] = timed
    r = subprocess.run([E.CT, '--monitor', ','.join('%X:%d' % (0x7E0000 + x, n) for x, n in WATCH), '--from', state,
                        '--btnscript', ','.join('%X:%d' % t for t in PAD), '--frames', str(FRAMES), '--diff'], cwd=E.ROOT,
                       env=E.RULE, capture_output=True, text=True, errors='replace')
    cart = steps_of(r.stdout, r'^\s+f(\d+)\s+(7E0100=.*)$')
    lw, vram, loc = E.seed(state, {})
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_AUDIO_LOCKSTEP='1',
               CT_AUDIO_SEEDSTATE=state, CT_SEED_VRAM=vram, CT_SRAM_FRESH='1', CT_SRAM=os.path.join(OUT, 'port.srm'),
               CT_FIELD_MEMMON=','.join('%X:%d' % x for x in WATCH), CT_SHOTS=os.path.join(OUT, 'end'),
               CT_SHOTS_AT=str(FRAMES), CT_SHOTS_EXIT='1')
    walk = ','.join(['.:1'] + ['H%X:%d' % t if t[0] else '.:%d' % t[1] for t in PAD])
    r = subprocess.run([FIELD, '--assets', 'ct_assets.dat', '--scene', str(loc), '--loadwram', lw, '--walkscript', walk],
                       cwd=E.ROOT, env=env, capture_output=True, text=True, errors='replace')
    port = steps_of(r.stdout, r'^fmemmon f(\d+) loc=\S+\s+(0100=.*)$')
    same = next((i for i, (x, y) in enumerate(zip(cart, port)) if x != y), min(len(cart), len(port)))
    print('black-omen: %d/%d steps the cartridge\'s, to loc %s on f%d' % (
        same, max(len(cart), len(port)), port[same - 1][1][0] if same else '-', port[same - 1][0] if same else -1))
    show = lambda s, i: 'f%d %s' % (s[i][0], '/'.join(s[i][1])) if i < len(s) else 'nothing more'
    if same < max(len(cart), len(port)):
        print('black-omen:   first difference: cartridge %s port %s' % (show(cart, same), show(port, same)))
    if a.v:
        for i in range(max(len(cart), len(port))):
            print('    cartridge %-34s port %s' % (show(cart, i), show(port, i)))
    for t in sorted(set(x for x in (r.stdout + r.stderr).splitlines() if 'UNDERIVED' in x or 'has no case' in x)):
        print('black-omen: port says ' + t)
    if a.picture:
        frames = [f for i, (f0, v) in enumerate(cart[:-1]) if v[0] == '1F6' for f in range(f0, cart[i + 1][0])]
        # the overworld's picture f is the cartridge's f + 1; a visit's first frame still shows the field's last picture, f + 2
        first = {f0 for f0, v in cart if v[0] == '1F6'}
        at = {f: f + (2 if f in first else 1) for f in frames}
        got_c, _ = E.cart_run(state, {}, PAD, list(at.values()), {})
        got_p, _ = E.port_run(state, {}, PAD, range(0, max(frames) + 1), {})
        bad = [f for f in frames if got_c.get(at[f]) != got_p.get(f)]
        print('black-omen: picture %d/%d frames identical over 1F6\'s %d visits' % (
            len(frames) - len(bad), len(frames), sum(v[0] == '1F6' for _, v in cart)))
        if a.v and bad:
            runs = []
            for f in bad:
                if runs and runs[-1][1] == f - 1:
                    runs[-1][1] = f
                else:
                    runs.append([f, f])
            print('    differ: ' + ' '.join('f%d-%d' % tuple(x) for x in runs[:40]))
        if a.png and bad:
            pick = bad[::max(1, len(bad) // 12)][:12]
            kc, kp = {at[f]: None for f in pick}, {f: None for f in pick}
            E.cart_run(state, {}, PAD, [at[f] for f in pick], kc)
            E.port_run(state, {}, PAD, pick, kp)
            from PIL import Image
            os.makedirs(a.png, exist_ok=True)
            for f in pick:
                im = Image.new('RGB', (512, 224))
                im.paste(Image.frombytes('RGB', (256, 224), kc[at[f]]), (0, 0))
                im.paste(Image.frombytes('RGB', (256, 224), kp[f]), (256, 0))
                im.save(os.path.join(a.png, 'f%d.png' % f))
                n = sum(kc[at[f]][i:i + 3] != kp[f][i:i + 3] for i in range(0, 256 * 224 * 3, 3))
                print('    f%d %d px' % (f, n))
    shutil.rmtree(OUT, ignore_errors=True)


if __name__ == '__main__':
    main()
