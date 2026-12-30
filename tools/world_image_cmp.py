#!/usr/bin/env python3
r"""Two builds of Belthasar over the walkable world: is every picture of the map the same, byte for byte?

    python tools/world_image_cmp.py <A.exe> <B.exe> [--worlds 0,1,..7] [--shapes view,wide,..] [--scale 4] [--jobs 4]
                                      [--quick] [--adjust] [--maps]

The pictures are the ones that go to the screen (CT_UPSHOTS: each one's size and hash), at --scale times. Every world is
loaded by the cartridge's own loader (build/ct.exe --owforce, on saves/ow_w0.state) and entered from that memory (WALK) with the lead by a corner of the map and every block passable, and the lead walks over its four edges and
its corners, so the picture straddles them; then he walks on under a mosaic and with the sub screen's layers changed
(LOOKS). Each run is made in each shape of picture and at each moment drawn:

  shapes   view (the game's 256 x 224), wide (16:9), wider (21:9), tall (a window taller than wide), display (1920 x 1080:
           wider and taller at once)
  moments  the frame itself, and the frames between at 64, 128 and 192 of 256 (--quick: 128 alone)

The waves are two more runs: CT_OWEDGE_TEST's (the four edges of all the worlds, every fifth frame under a wave on both
layers, the view, the sides and the lines above and below), whose pictures' hashes both builds print, and world 5 after the
Ocean Palace (BG1's wave and the lights, tools/ow_wave_cmp.py's own start), in every shape and at every moment.

In the same runs the world's memory is read at every presented frame (CT_OWDUMP: the 128 KB of WRAM, and beside it the 64 KB of
VRAM and the streamed maps): a change to the drawing alone leaves each byte as it was.

--adjust turns the scene adjustments on (scene_adjustments=1: past the edge of 1999 A.D.'s patch, world 7, another era's map
stands). A has to draw something else without them, or the case is not there and the run is bad.

    world-image: world <n>: map <sum>, its blocks <sum>, the whole memory <sum> (--maps: these alone)
    world-image: world <n> <shape>: <p> pictures, <d> differ (<e> edges crossed); <f> frames' memory, <m> differ
    world-image: <p> pictures, <d> differ, <k> on one side only; <r> runs, <b> bad
    world-image: WRAM: <f> frames, <m> differ, <n> bytes; VRAM and the streamed maps: <v> frames differ

A run is bad when a side ends early, when its camera crossed fewer than four edges (WALK), or when its pictures are all one. Exit 0: pictures
and memory were compared, nothing differs and no run is bad. Bytes are counted on the first eight frames that differ in a run. It says B draws what A draws, not that either is the cartridge's.
"""
import argparse
import concurrent.futures as cf
import os
import re
import subprocess
import sys
import tempfile
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CT = os.path.join(ROOT, 'build', 'ct.exe')
STATE = os.path.join(ROOT, 'saves', 'ow_w0.state')                       # (a recipe's: tools/fixtures.py)
WAVE = os.path.join(ROOT, 'saves', 'field_re', 'pre_scene_19f.lakewram')
SHAPES = {'view': ('off', '256x224'), 'wide': ('16:9', '1920x1080'), 'wider': ('21:9', '2560x1080'),
          'tall': ('display', '500x900'), 'display': ('display', '1920x1080')}
MOMENTS = [None, 64, 128, 192]
CAMERA = 30                                                # (the view's place at the start, both ways: the lead is in its middle)
# over the top edge and the left one, back over each, then over the corner, both at once, and back (a pixel a frame)
WALK = '.:10,u:50,l:50,d:50,r:50,' + 'u:8,l:8,' * 9 + 'd:8,r:8,' * 8 + '.:200'
FRAMES = 495
# what the world's script never asks of the picture: `frame: cells` ($1F the mosaic, $41 TM, $42 TS, $45 CGWSEL, $46 CGADSUB)
LOOKS = [(376, {0x1F: 0x33}), (390, {0x1F: 0x51}), (400, {0x1F: 0xF7}), (412, {0x1F: 0x00, 0x42: 0x02, 0x41: 0x15, 0x46: 0x04}),
         (428, {0x1F: 0x23}), (440, {0x1F: 0x00, 0x42: 0x04, 0x41: 0x13, 0x46: 0x33}), (456, {0x42: 0x13, 0x41: 0x17, 0x46: 0x44, 0x45: 0x00}),
         (472, {0x45: 0x02, 0x41: 0x16}), (484, {0x41: 0x15})]


WAVE_LAST = 2400
WAVE_ARGS = ['--scene', '415', '--loadwram', WAVE, '--walkscript', 'n:%d' % WAVE_LAST]


def seed(world, tmp):
    p = os.path.join(tmp, 'w%d.lakewram' % world)
    if not os.path.exists(p):
        subprocess.run([CT, '--owforce', STATE, str(world), p + '.o'], cwd=ROOT, capture_output=True)
        d = bytearray(b'#lakewram\nRAM:131072:' + open(p + '.o.wram', 'rb').read())
        for f in ('', '.wram', '.vram', '.fb.raw'):
            os.remove(p + '.o' + f)
        at = len(d) - 0x20000
        d[at + 0x100:at + 0x102] = (0x1F0 + world).to_bytes(2, 'little')
        for a, v in ((0x283, CAMERA + 128), (0x285, CAMERA + 112),                       # the lead; $20 / $22 / $26 / $28, the
                     *((c, CAMERA) for c in (0x20, 0x22, 0x26, 0x28)), *((c, CAMERA >> 3) for c in (0xE3, 0xE5, 0xE7, 0xE9))):
            d[at + a:at + a + 2] = v.to_bytes(2, 'little')                               # camera, and the cursors of its cells
        open(p, 'wb').write(d)
    return p


def drain(pre, mem, keep, done):
    """Reads and deletes the dumps already whole (all of them once the run is over): {frame: (WRAM's hash, the rest's)}."""
    d, base = os.path.split(pre + '_m_f')
    have = sorted(int(f[len(base):]) for f in os.listdir(d) if f.startswith(base))
    for f in have if done else have[:-1]:
        p = '%s_m_f%d' % (pre, f)
        b = open(p, 'rb').read()
        os.remove(p)
        mem[f] = (zlib.crc32(b[:0x20000]), zlib.crc32(b[0x20000:])) if len(b) > 0x30000 else ('short', len(b))
        if f in keep:
            keep[f] = b[:0x20000]


def one(exe, side, world, shape, moment, scale, tmp, keep=None, adjust=0):
    """A run's pictures {frame: 'WxH hash'}, its memory {frame: hashes}, the edges its camera crossed, and what went wrong."""
    tag = '%s_w%s_%s_%s' % (side, world, shape, moment)
    pre = os.path.join(tmp, tag)
    wide, size = SHAPES[shape]
    with open(pre + '.ini', 'w') as f:
        f.write('[video]\nvsync=0\ninterpolation=0\nrender_scale=%d\nwidescreen=%s\nextra_lines_past_edge=sides\nscene_adjustments=%d\n' % (scale, wide, adjust))
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_AUDIO_LOCKSTEP='1', CT_NOPACE='1', CT_SRAM_FRESH='1',
               CT_SETTINGS=pre + '.ini', CT_OVERLAY_SHOT_SIZE=size, CT_UPSHOTS=pre, CT_UPSHOTS_EVERY='1', CT_OWCAMTRACE='1',
               CT_SHOTS=pre + '_s', CT_SHOTS_LUMA='1', CT_SHOTS_EXIT='1')
    if world == 'wave':
        last, args = WAVE_LAST, WAVE_ARGS
        env.update(CT_UPSHOTS_EVERY='5')
    else:
        last, args = FRAMES, ['--scene', '1', '--loadwram', seed(world, tmp), '--walkscript', WALK]
        free = ','.join('%X=0' % a for a in range(0x7000, 0x7200))
        env.update(CT_OWSEEDBOOT='1', CT_POKEWRAM_LIST=';'.join(['%d:%s' % (f, free) for f in (2, 20)] + [
            '%d:%s' % (f, ','.join('%X=%X' % kv for kv in c.items())) for f, c in LOOKS]))
    env.update(CT_SHOTS_AT=str(last), CT_OVERLAY_SHOT='%s.bmp@%d:9' % (pre, last + 600))
    if moment is not None:
        env['CT_UPSHOTS_T'] = str(moment)
    env.update(CT_OWDUMP=pre + '_m', CT_OWDUMP_AT='0-%d' % last)
    mem, keep, t0 = {}, {} if keep is None else keep, time.time()
    with open(pre + '.log', 'w') as log:
        r = subprocess.Popen([exe, '--assets', 'ct_assets.dat'] + args, cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT)
        while r.poll() is None:
            time.sleep(0.05)
            drain(pre, mem, keep, False)
            if time.time() - t0 > 900:
                r.kill()
                r.wait()
                return {}, {}, 0, 'out of time'
    drain(pre, mem, keep, True)
    out = open(pre + '.log', errors='replace').read()
    pics = {}
    if os.path.exists(pre + '.txt'):
        for l in open(pre + '.txt'):
            f, rest = l.split(None, 1)
            pics[int(f[1:])] = rest.strip()
    cam = [(int(a, 16), int(b, 16)) for a, b in re.findall(r'^owcam .*?\$20=(\w+) \$26=(\w+)', out, re.M)]
    cam = [(a & 0x7FF, b & 0x7FF) for a, b in cam]
    edges = sum((abs(p[0] - q[0]) > 0x300) + (abs(p[1] - q[1]) > 0x200) for p, q in zip(cam, cam[1:]))
    why = '' if pics and max(pics) >= last - 5 else 'ended at f%d of %d (exit %d)' % (max(pics, default=-1), last, r.returncode)
    for f in os.listdir(tmp):
        if f.startswith((tag + '.', tag + '_')) and not f.endswith('.txt'):
            os.remove(os.path.join(tmp, f))
    return pics, mem, edges, why


def edgetest(exe):
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', CT_NOPACE='1', CT_OWEDGE_TEST='1')
    out = subprocess.run([exe, '--assets', 'ct_assets.dat'], cwd=ROOT, env=env, capture_output=True, text=True, timeout=900).stdout
    return [l.strip() for l in out.splitlines() if l.startswith('owedge: ')]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('a')
    ap.add_argument('b')
    ap.add_argument('--worlds', default='0,1,2,3,4,5,6,7,wave,edges')
    ap.add_argument('--shapes', default=','.join(SHAPES))
    ap.add_argument('--scale', type=int, default=4)
    ap.add_argument('--jobs', type=int, default=4)
    ap.add_argument('--adjust', action='store_true', help='with the scene adjustments on')
    ap.add_argument('--maps', action='store_true', help="only the sums of the worlds' maps (with --worlds 0,1,..7)")
    ap.add_argument('--quick', action='store_true', help='the frame itself and one moment between')
    o = ap.parse_args()
    exes = [os.path.abspath(o.a), os.path.abspath(o.b)]
    worlds, shapes = o.worlds.split(','), o.shapes.split(',')
    moments = [None, 128] if o.quick else MOMENTS
    total = differ = single = runs = bad = frames = mdiff = mbytes = vdiff = 0
    with tempfile.TemporaryDirectory(prefix='world_image_') as tmp, cf.ThreadPoolExecutor(o.jobs) as pool:
        if 'edges' in worlds:
            a, b = pool.map(edgetest, exes)
            runs += 1
            n = sum(int(m.group(1)) for l in a for m in [re.match(r'owedge: world \d+: (\d+) frames', l)] if m)
            wrong = [('A', x) for x in a if x not in b][:2] + [('B', y) for y in b if y not in a][:2]
            print('world-image: the edges test: %d frames a side, %s' % (n, 'its lines and hashes are the same' if a == b else 'they differ'))
            for side, l in wrong:
                print('  %s %s' % (side, l))
            bad += a != b or not n
            worlds.remove('edges')
        maps = {}                                          # (the seeds first: the runs share them)
        for w in worlds:
            if w != 'wave':
                d = open(seed(int(w), tmp), 'rb').read()[-0x20000:]
                maps.setdefault(zlib.crc32(d[0x4000:0x7000]), []).append(w)
                print('world-image: world %s: map %08X, its blocks %08X, the whole memory %08X (one state, for both builds)'
                      % (w, zlib.crc32(d[0x4000:0x7000]), zlib.crc32(d[0x3000:0x4000]), zlib.crc32(d)), flush=True)
        for same in maps.values():
            if len(same) > 1:
                bad += 1
                print('world-image: BAD, worlds %s have one and the same map' % ', '.join(same))
        if o.maps:
            sys.exit(1 if bad else 0)
        jobs = {(w, s, m, k): pool.submit(one, exes[k], 'AB'[k], w if w == 'wave' else int(w), s, m, o.scale, tmp, None, int(o.adjust))
                for w in worlds for s in shapes for m in moments for k in (0, 1)}
        plain = {(w, s): pool.submit(one, exes[0], 'plain', w if w == 'wave' else int(w), s, None, o.scale, tmp)
                 for w in worlds for s in shapes if o.adjust}
        for w in worlds:
            for s in shapes:
                n = d = e = nm = dm = 0
                size, where = set(), []
                for m in moments:
                    (a, ma, ea, wa), (b, mb, eb, wb) = jobs[w, s, m, 0].result(), jobs[w, s, m, 1].result()
                    runs += 1
                    both = sorted(set(a) & set(b))
                    off = [f for f in both if a[f] != b[f]]
                    n, d, e = n + len(both), d + len(off), e + ea
                    single += len(set(a) ^ set(b))
                    shared = set(ma) & set(mb)
                    single += len(set(ma) ^ set(mb))
                    vdiff += sum(ma[f][1] != mb[f][1] for f in shared)
                    offm = sorted(f for f in shared if ma[f][0] != mb[f][0])
                    nm, dm = nm + len(shared), dm + len(offm)
                    if offm:                               # (the bytes: both sides again, those frames kept)
                        two = []
                        for k in (0, 1):
                            two.append(dict.fromkeys(offm[:8]))
                            one(exes[k], 'AB'[k] + 'again', w if w == 'wave' else int(w), s, m, o.scale, tmp, two[k], int(o.adjust))
                        cells = {i for f in offm[:8] for i in range(0x20000) if two[0][f][i] != two[1][f][i]}
                        mbytes += sum(two[0][f][i] != two[1][f][i] for f in offm[:8] for i in cells)
                        print('  WRAM differs from f%d: %s' % (offm[0], ', '.join('$%05X' % (0x7E0000 + i) for i in sorted(cells)[:8])))
                    size |= {a[f].split()[0] for f in both}
                    where += ['f%d%s' % (f, '' if m is None else '@%d' % m) for f in off]
                    why = wa or wb or ('' if shared else 'no memory read') or ('' if w == 'wave' or min(ea, eb) >= 4 else '%d edges crossed' % min(ea, eb)) or \
                        ('' if len(set(a.values())) > len(a) // 10 else 'only %d pictures of their own' % len(set(a.values())))
                    if why:
                        bad += 1
                        print('world-image: world %s %s %s: BAD, %s' % (w, s, 'frame' if m is None else '@%d' % m, why))
                if o.adjust:
                    a, p = jobs[w, s, None, 0].result()[0], plain[w, s].result()[0]
                    other = sum(a[f] != p[f] for f in set(a) & set(p))
                    print('world-image: world %s %s: the adjustments change %d of %d pictures' % (w, s, other, len(p)))
                    bad += not other
                total, differ, frames, mdiff = total + n, differ + d, frames + nm, mdiff + dm
                print('world-image: world %s %s (%s): %d pictures, %d differ (%d edges crossed); %d frames\' memory, %d differ%s'
                      % (w, s, ', '.join(sorted(size)), n, d, e, nm, dm, ': pictures ' + ', '.join(where[:6]) if where else ''), flush=True)
    print('world-image: %d pictures, %d differ, %d on one side only; %d runs, %d bad' % (total, differ, single, runs, bad))
    if frames:
        print('world-image: WRAM: %d frames, %d differ, %d bytes; VRAM and the streamed maps: %d frames differ' % (frames, mdiff, mbytes, vdiff))
    sys.exit(0 if total + (o.worlds == 'edges') and not differ and not mdiff and not vdiff and not single and not bad else 1)


if __name__ == '__main__':
    main()
