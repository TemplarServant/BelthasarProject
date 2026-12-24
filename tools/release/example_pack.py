#!/usr/bin/env python3
r"""An example art pack: the party's figures with their stair-steps smoothed (docs/ART_PACKS.md).

    python tools/release/example_pack.py <folder> [--assets ct_assets.dat] [--sheets 0-6]

Exports the figures from the player's own game data (Belthasar --art-export, 1x) and writes <folder> as a pack at 4x: every
picture enlarged twice by the Scale2x rule (AdvanceMAME's), which only ever repeats a neighbour's colour. The palette stays in
its order, so the figures keep following the game's fades, tints and weapons.

The README's picture of an art pack comes from this one (tools/release/make_media.py). It is made of the game's own art: for
your eyes, not for passing on.
"""
import argparse
import glob
import os
import subprocess
import tempfile

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def scale2x(a):
    p = np.pad(a, 1, mode='edge')
    up, down, left, right = p[:-2, 1:-1], p[2:, 1:-1], p[1:-1, :-2], p[1:-1, 2:]
    edge = (up != down) & (left != right)
    out = np.empty((a.shape[0] * 2, a.shape[1] * 2), a.dtype)
    out[0::2, 0::2] = np.where(edge & (left == up), left, a)
    out[0::2, 1::2] = np.where(edge & (up == right), right, a)
    out[1::2, 0::2] = np.where(edge & (left == down), left, a)
    out[1::2, 1::2] = np.where(edge & (down == right), right, a)
    return out


def make(folder, assets, sheets='0-6'):
    """The pack in `folder`; how many pictures it has."""
    n = 0
    with tempfile.TemporaryDirectory(prefix='ct_pack_') as tmp:
        one = os.path.join(tmp, 'one')
        subprocess.run([os.path.join(ROOT, 'build', 'Belthasar.exe'), '--assets', os.path.abspath(assets), '--art-export', one, sheets,
                        '1'], check=True, stdout=subprocess.DEVNULL)
        for path in glob.glob(os.path.join(one, 'field', '*', '*.png')):
            im = Image.open(path)
            if im.mode != 'P':
                raise SystemExit('example_pack: %s is not indexed' % path)
            big = Image.fromarray(scale2x(scale2x(np.array(im))), 'P')
            big.putpalette(im.getpalette())
            to = os.path.join(folder, os.path.relpath(path, one))
            os.makedirs(os.path.dirname(to), exist_ok=True)
            clear = im.info.get('transparency')
            big.save(to, **({} if clear is None else {'transparency': clear}))
            n += 1
    with open(os.path.join(folder, 'pack.ini'), 'w') as f:
        f.write('scale=4\n')
    return n


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('folder')
    ap.add_argument('--assets', default=os.path.join(ROOT, 'ct_assets.dat'))
    ap.add_argument('--sheets', default='0-6')
    a = ap.parse_args()
    if os.path.exists(a.folder) and os.listdir(a.folder):
        raise SystemExit('example_pack: %s is not empty' % a.folder)
    print('example_pack: %d pictures in %s' % (make(a.folder, a.assets, a.sheets), a.folder))


if __name__ == '__main__':
    main()
