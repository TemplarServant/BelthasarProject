"""The folder a comparison tool works in, named after what it runs.

A state or a battery a tool makes and then hands to ct.exe is an INPUT of that run, and the oracle cache's key holds an
input's path (tools/ctlib/oracle_cache.py). A folder with the process's number, the time or a random name in it is a new
key every time: the run is made again on every suite and leaves one more entry. So the name comes from the run itself, the
tool's arguments and the CT_* settings: the same check comes back to the same folder, and two checks that run at once have
two. (A folder that only takes OUTPUTS may have any name: they are not in the key.)
"""
import hashlib
import json
import os
import re
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
_held = []             # (kept open: the system frees a lock with its process, however it ends)


def _take(path):
    """The lock file at `path`, or None while another process holds it."""
    f = open(path, 'a+')
    try:
        if os.name == 'nt':
            import msvcrt
            f.seek(0)
            msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        f.close()
        return None
    return f


def run_folder(kind, root=ROOT):
    """build/<kind>/<this run's name>, relative to `root`, with nothing in it of an earlier
    run; the caller makes it. The very same run started
    beside this one (by hand, while the suite plays it) gets a folder of its own, with its process number: it costs the
    cache an entry and neither writes over the other."""
    args = [a.replace(root, '.') for a in sys.argv[1:]]
    env = sorted((k, v.replace(root, '.')) for k, v in os.environ.items()
                 if k.startswith('CT_') and not k.startswith(('CT_ORACLE_CACHE', 'CT_COVMAP')) and k not in ('CT_ORACLE_VERIFY', 'CT_ORACLE_FRESH'))
    tool = os.path.splitext(os.path.basename(sys.argv[0]))[0]
    name = '%s-%s' % (re.sub(r'[^A-Za-z0-9]+', '-', ' '.join(args)).strip('-')[:32].strip('-') or 'run',
                      hashlib.sha256(json.dumps([tool, args, env]).encode()).hexdigest()[:10])
    os.makedirs(os.path.join(root, 'build', kind), exist_ok=True)
    lock = _take(os.path.join(root, 'build', kind, name + '.lock'))
    if lock:
        _held.append(lock)
        shutil.rmtree(os.path.join(root, 'build', kind, name), ignore_errors=True)
    else:
        name += '-%d' % os.getpid()
    return '/'.join(('build', kind, name))
