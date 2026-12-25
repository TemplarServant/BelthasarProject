"""sweep_scripts.py -- the field scripts' instructions with the dump and with ct_assets.dat alone.

A player runs the port with no ROM file: its small ROM tables come from ct_assets.dat, and one that is missing there reads 0
without a word (op D5's slot offsets, the clear masks of ops 64 and 66). This lists every instruction the 512 rooms' scripts
hold, once each, takes the WRAM of the states named here, and hands both to `ct.exe --sweepbits` (CT_SWEEPSCRIPTS), which runs each
instruction with the dump and with the container alone and compares the whole WRAM. It also lists the ROM pages the port asked
for and no table covers (CT_ROMVIEW_MISSLOG).

  python tools/sweep_scripts.py [--exe build/ct.exe]
"""
import collections
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ctlib import script, wram                                  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROM = os.path.join(ROOT, 'Chrono_Trigger_USA_SNES.sfc')
OUT = os.path.join(ROOT, 'build', '_sweepscripts')
# The WRAM an instruction runs over: the story at 06, 0C, 12, 15, 2E, BD and D3, with one, two and three members.
STATES = [
    'saves/field_re/s439_marle_join_lake.state',
    'saves/field_re/scene8_gate_cutscene.state',
    'saves/field_re/m81_frog_pre_lake.state',
    'saves/grupo_3_mapa.state',
    'saves/battle_re/wincolour/tank_c2.state',
    'saves/race_re/race_user.state',
    'saves/blackbird_re/ff23_story_f18.state',
]


def script_ops(rom, scene, seen=None):
    """The instructions of a room's script, by linear decode from each entry; none for a room with no script or a script in `seen`."""
    dec, out = script._assets_script(), []
    try:
        objs, body, sid = script.load(rom, scene)
    except Exception:
        return out                                               # (a room with no script)
    if seen is not None:
        if sid in seen:
            return out
        seen.add(sid)
    ents = sorted({p for o in objs for p in o if p < len(body)}) + [len(body)]
    for o, end in zip(ents, ents[1:]):
        while o < end:
            try:
                n = max(1, dec.op_len(body, o))
            except Exception:
                break
            out.append(bytes(body[o:o + n][:200]))
            o += n
    return out


def instructions(rom):
    """{bytes: the first scene that holds them}: every instruction of every script."""
    out, seen = {}, set()
    for scene in range(512):
        for b in script_ops(rom, scene, seen):
            out.setdefault(b, scene)
    return out


def main():
    exe = sys.argv[sys.argv.index('--exe') + 1] if '--exe' in sys.argv else os.path.join(ROOT, 'build', 'ct.exe')
    os.makedirs(OUT, exist_ok=True)
    ops, states, miss = (os.path.join(OUT, n) for n in ('ops.txt', 'states.bin', 'miss.txt'))
    with open(ROM, 'rb') as fh:
        ins = instructions(fh.read())
    with open(ops, 'w', newline='\n') as fh:
        fh.writelines('%X %s\n' % (s, b.hex()) for b, s in ins.items())
    with open(states, 'wb') as fh:
        for n in STATES:
            fh.write(bytes(wram.load(os.path.join(ROOT, n))[:0x20000]))
    if os.path.exists(miss):
        os.remove(miss)
    r = subprocess.run([exe, ROM, '--sweepbits'], cwd=ROOT,
                       env=dict(os.environ, CT_SWEEPSCRIPTS=OUT, CT_ROMVIEW_MISSLOG=miss),
                       capture_output=True, text=True, errors='replace')
    print(r.stdout.rstrip())
    pages = collections.Counter()
    if os.path.exists(miss):
        with open(miss) as fh:
            pages.update(line.split()[0] for line in fh if line.strip())
    print('sweepscripts: %d ROM pages read with no table%s' % (len(pages), ''.join(' ' + p for p in sorted(pages))))
    sys.exit(1 if r.returncode or pages else 0)


if __name__ == '__main__':
    main()
