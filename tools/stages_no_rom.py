"""stages_no_rom.py -- the sequence stages (op FF below 80) opened from their scene on a port with no ROM file.

The frame loop runs these ops itself, so tools/sweep_scripts.py cannot; and the route passes some of them only. Each case
starts from a state shortly before the op and plays through it with ct_assets.dat alone (tools/rooms_no_rom.py `play`): the
stage opens and nothing asks for a ROM byte no table covers. A case that takes a state another check plays from takes that
check's pad too. `poke`: the bytes of $7F that pick an arm of the script the route does not take.

  python tools/stages_no_rom.py [FF09 ...]
"""
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import playthrough as P                                         # noqa: E402
import rooms_no_rom as R                                        # noqa: E402

# op: (the check whose run it is | (leg, frames of its pad, the pad after them), frames, {address: value, or what makes it from the old one})
CASES = {
    'FF07': ('entry7-story-picture-in-the-port-vs-oracle', 2600, {}),
    'FF09': (('47_race', 3650, ''), 3650, {0x7F0136: lambda v: v | 0x80}),   # Johnny's race again: the Race Log's bit
    'FF23': ('entry3-story-picture-in-the-port-vs-oracle', 700, {}),
    'FF24': ('entry4-story-picture-in-the-port-vs-oracle', 6200, {}),
    'FF26': ('entry6-story-picture-in-the-port-vs-oracle', 2800, {}),
    'FF2A': (('160_fair_farewells_the_end', 14000, ',n:60,a:2' * 200), 24000, {0x7F006E: 1}),   # the first ending of four
    'FF2D': ('ending-ff2d-plays-to-the-end-in-the-port-vs-oracle', 3000, {}),
    'FF2F': ('ending-ff2e-story-picture-in-the-port-vs-oracle', 11000, {0x7F006E: 4}),          # the fourth
}
HEAD = b'#lakewram\nRAM:131072:'


def first(pad, n):
    """The first n frames of a pad."""
    out = []
    for keys, k in pad:
        if n <= 0:
            break
        out.append((keys, min(k, n)))
        n -= k
    return out


def from_leg(name, frames, after):
    P.TMP = os.path.join(R.OUT, 'leg')                          # (a folder of this check's own: a lab has no build/_playthrough)
    os.makedirs(P.TMP, exist_ok=True)
    legs = P.route()
    i = P.find(legs, name)
    if i > 0:
        P.ensure_states(legs, i - 1)
    state = P.start_of(legs, i)
    w = P.wram_of(state)
    walk = P.walkscript(P.argpad(first(legs[i]['pad'], frames)), P.last_key(legs, i)) + after
    return w, (w[0x100] | w[0x101] << 8) & 0x1FF, walk, dict(P.load_fade_env(state), CT_AUDIO_LOCKSTEP='1', CT_AUDIO_SEEDSTATE=state)


def from_check(name):
    with open(os.path.join(R.ROOT, 'tools', 'regress_checks.json'), encoding='utf-8') as fh:
        c = next(c for c in json.load(fh)['checks'] if c['name'] == name)
    a = c['argv']
    seed = os.path.join(R.ROOT, a[a.index('--loadwram') + 1])
    with open(seed, 'rb') as fh:
        d = fh.read()
    if not d.startswith(HEAD):
        sys.exit('stages-no-rom: %s is not a WRAM image' % a[a.index('--loadwram') + 1])
    return d[len(HEAD):len(HEAD) + 0x20000], int(a[a.index('--scene') + 1]), a[a.index('--walkscript') + 1], dict(P.load_fade_env(seed), **c['env'])


def run(op):
    src, frames, poke = CASES[op]
    w, scene, walk, env = from_check(src) if isinstance(src, str) else from_leg(*src)
    w = bytearray(w)
    for at, v in poke.items():
        w[at - 0x7E0000] = v(w[at - 0x7E0000]) if callable(v) else v
    os.makedirs(R.OUT, exist_ok=True)
    img = os.path.join(R.OUT, op + '.lakewram')
    with open(img, 'wb') as fh:
        fh.write(HEAD + w)
    bad, out = R.play(op, ['--scene', str(scene), '--loadwram', img, '--walkscript', walk], frames, env, 600)
    seen = re.search(r'op-0xFF %s -> .* sequence-table entry (\d+)' % op[2:], out)
    return bad or (None if seen else 'the op does not run'), seen and seen.group(1)


def main():
    todo, n = sys.argv[1:] or sorted(CASES), 0
    for op in todo:
        bad, entry = run(op)
        n += not bad
        print('stages-no-rom: %s %s' % (op, bad or 'opens entry %s and plays from ct_assets.dat alone' % entry), flush=True)
    print('stages-no-rom: %d of %d' % (n, len(todo)))
    sys.exit(n != len(todo))


if __name__ == '__main__':
    main()
