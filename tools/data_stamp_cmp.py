#!/usr/bin/env python3
r"""The data's revision stamp, as the build reads it (src/assets/assets.c CtAssetsFileCurrent, the launcher's test).

    python tools/data_stamp_cmp.py [ct_assets.dat]

Asks `ct.exe --datastamp` about the container, about a copy whose stamp has one bit turned, and about a copy with no
stamp entry (what every container made before the stamp is). One line:

    datastamp: ct_assets.dat current; one bit turned NOT current; no stamp NOT current

tools/gen/data_revision.py has the stamp's definition.
"""
import os
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.environ.get('CT_BUILD_DIR') or 'build'
OUT = os.path.join(ROOT, BUILD, '_datastamp')
T_REVISION = 38


def ask(path):
    r = subprocess.run([os.path.join(ROOT, BUILD, 'ct.exe'), '--datastamp', path], capture_output=True, text=True)
    return 'current' if r.stdout.startswith('datastamp: current') else 'NOT current'


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'ct_assets.dat')
    d = open(src, 'rb').read()
    n = struct.unpack_from('<I', d, 8)[0]
    at = [i for i in range(n) if struct.unpack_from('<II', d, 12 + 16 * i) == (T_REVISION, 0)]
    if len(at) != 1:
        print('datastamp: %s holds %d stamp entries -- python tools/setup.py --rom <file>' % (os.path.basename(src), len(at)))
        return 1
    e = 12 + 16 * at[0]
    off = struct.unpack_from('<I', d, e + 8)[0]
    os.makedirs(OUT, exist_ok=True)
    turned = bytearray(d); turned[off] ^= 1
    none = bytearray(d); struct.pack_into('<I', none, e, 0x7FFF)          # the entry under a type nothing reads
    res = [ask(src)]
    for name, data in (('turned.dat', turned), ('none.dat', none)):
        p = os.path.join(OUT, name)
        open(p, 'wb').write(data)
        res.append(ask(p))
        os.remove(p)
    print('datastamp: %s %s; one bit turned %s; no stamp %s' % (os.path.basename(src), res[0], res[1], res[2]))
    return 0 if res == ['current', 'NOT current', 'NOT current'] else 1


if __name__ == '__main__':
    sys.exit(main())
