"""A content-addressed cache of oracle runs (build/ct.exe --peek / --monitor / --hdma / --fb), so a re-run of the suite pays
only for what changed.

A run of those modes is a pure function of the binary, its arguments, its environment and the files it reads; the key
holds all of them:

  * sha256 of the binary that runs it, minus its link identity (_exe_sha): build/ct_oracle.exe when present (the oracle
    alone: main.c's four modes + snes/*.c + the CPU infra and state loader, CMakeLists.txt), so a rebuilt oracle misses
    and an edit to the port (battle.c, ct_vm.c, field.c ...) does not;
  * the arguments and the working directory, minus the output paths (`--peek <state> <OUT>`, and the env outputs below);
    under CT_ORACLE_CACHE_ALIAS=<root>|<as root> (a mutation lab: tools/ctlib/mutlabs.py) a path under <root> in any of
    them, or in the environment, keys as the same path under <as root>;
  * the environment variables the binary can read: a name it holds as a C string (`getenv("CT_ORACLE_LOGICAL")` puts
    "CT_ORACLE_LOGICAL\0" in it; no oracle source builds a name at run time), minus the operating system's own (PATH,
    TEMP, ...). A variable only the port reads (CT_AUDIO_LOCKSTEP, CT_SHOTS ...) or the host sets (a per-command trace
    id such as TRACEPARENT) does not split the cache;
  * the content of every argument or environment value that names an existing file (a state, a .lakewram, the ROM given
    by --rom, CT_ORACLE_SRAM ...), and of the ROM ct.exe opens by default in the working directory.

Its outputs are enumerated, never guessed: `--peek`'s <OUT> and <OUT>.wram/.vram/.oam, `--fb`'s <OUT> and <OUT>.wram,
PEEK_SAVE, PEEK_THUMBS, PEEK_HASHES, PEEK_PCM, PEEK_ARAM, CT_DSP_RAWPCM, and PEEK_SHOTS' <prefix>_f<n>.raw (+ sidecars) for each n of
PEEK_SHOTS_AT. They are stored by role (argument OUT, env PEEK_SAVE, ...) and a hit writes them to the paths this call
names, so a tool that puts its pid in a temporary name still hits. A hit returns the same CompletedProcess (stdout,
stderr, exit code).

A run writes in a folder of its own (<cache>/_run/<name>.tmp) and the entry is made from there; only then does each file
take its place at the path the call named, by a rename. Two runs that name one path at the same time (two suites in one
tree, a check that outlived its time limit) so never mix their bytes in the cache. At the path the last rename wins, but
for Windows, which refuses a rename over a file somebody holds open: the file is then copied over it (_hand_over), and
whoever is reading or writing that path at the moment may see the two mixed. The entry is whole all the same.

Opt-in by environment: CT_ORACLE_CACHE=<dir> turns it on (tools/regress.py sets build/_oracle_cache for its checks and
their tools, through tools/oracle_cache_site/sitecustomize.py; `--no-oracle-cache` turns it off, `--clear-oracle-cache`
empties it; CT_ORACLE_FRESH=1 makes every run again and replaces its entry). Only subprocess.run / check_output calls are
routed (a Popen is not), and only for the modes above.
"""
import hashlib
import json
import os
import shutil
import subprocess
import tempfile
import time
import zlib

MODES = ('--peek', '--monitor', '--hdma', '--fb')


def mode_of(argv):
    """The run's mode and the index of its OUTPUT argument (None): `--peek <state> <OUT>`, `[rom] --fb <OUT>` (a ROM path
    may come first). A --fb that runs the play script (--script, harness_drive.c) is not cached."""
    for i, a in enumerate(argv[1:3], 1):
        if a in MODES:
            if a == '--peek':
                return a, (i + 2 if len(argv) > i + 2 else None)
            if a == '--fb':
                return (None, None) if '--script' in argv else (a, (i + 1 if len(argv) > i + 1 else None))
            return a, None
    return None, None
ENV_OUTS = ('PEEK_SAVE', 'PEEK_THUMBS', 'PEEK_HASHES', 'PEEK_PCM', 'PEEK_ARAM', 'CT_DSP_RAWPCM', 'PEEK_SHOTS')
_OS_VARS = {
    'PATH', 'PATHEXT', 'TEMP', 'TMP', 'TMPDIR', 'HOME', 'HOMEDRIVE', 'HOMEPATH', 'USERPROFILE', 'USERNAME', 'USERDOMAIN',
    'USERDOMAIN_ROAMINGPROFILE', 'COMPUTERNAME', 'APPDATA', 'LOCALAPPDATA', 'PROGRAMDATA', 'PROGRAMFILES',
    'PROGRAMFILES(X86)', 'PROGRAMW6432', 'COMMONPROGRAMFILES', 'COMMONPROGRAMFILES(X86)', 'COMMONPROGRAMW6432',
    'SYSTEMROOT', 'SYSTEMDRIVE', 'WINDIR', 'COMSPEC', 'OS', 'PROCESSOR_ARCHITECTURE', 'PROCESSOR_IDENTIFIER',
    'PROCESSOR_LEVEL', 'PROCESSOR_REVISION', 'NUMBER_OF_PROCESSORS', 'PUBLIC', 'ALLUSERSPROFILE', 'LOGONSERVER',
    'SESSIONNAME', 'PROMPT', 'PSMODULEPATH', 'PWD', 'OLDPWD', 'SHLVL', 'TERM', 'SHELL', 'LANG', 'MSYSTEM', 'ORIGINAL_PATH',
    'EXEPATH', 'MSYS', 'MINGW_PREFIX', 'MSYSTEM_PREFIX', 'HOSTNAME', 'INFOPATH', 'MANPATH', 'ACLOCAL_PATH',
    'PKG_CONFIG_PATH', 'CONFIG_SITE', 'DISPLAY', 'PYTHONPATH', 'PYTHONIOENCODING', 'PYTHONUTF8', 'PYTHONHASHSEED',
    'CT_ORACLE_CACHE', 'CT_ORACLE_CACHE_ALIAS', 'CT_ORACLE_VERIFY', 'CT_ORACLE_FRESH', 'ONEDRIVE', 'ONEDRIVECONSUMER', 'DRIVERDATA', 'CHROME_CRASHPAD_PIPE_NAME', '_', 'TERM_PROGRAM',
    'TERM_PROGRAM_VERSION', 'COLORTERM', 'WT_SESSION', 'WT_PROFILE_ID', 'VSCODE_GIT_IPC_HANDLE', 'GIT_ASKPASS',
    'SDL_VIDEODRIVER', 'SDL_AUDIODRIVER',
}
DEFAULT_ROM = 'Chrono_Trigger_USA_SNES.sfc'
ORACLE_REFUSED = (97, b'ct_oracle: not an oracle mode')   # src/verify/main.c ctOracleOnlyRefuse
_hash_memo = {}


def _file_sha(path):
    st = os.stat(path)
    k = (os.path.abspath(path), st.st_size, st.st_mtime_ns)
    h = _hash_memo.get(k)
    if h is None:
        d = hashlib.sha256()
        with open(path, 'rb') as fh:
            for chunk in iter(lambda: fh.read(1 << 20), b''):
                d.update(chunk)
        h = _hash_memo[k] = d.hexdigest()
    return h


def _pe_identity_spans(b):
    """[(offset, length)] of the bytes a Windows linker writes fresh on every link of the same code: the COFF header's
    TimeDateStamp, the optional header's CheckSum, each debug directory entry's TimeDateStamp, the CodeView record's PDB
    GUID + age, and the REPRO entry's hash. With /Brepro and /INCREMENTAL:NO (CMakeLists.txt) these are the only bytes two
    links of the same objects differ in. None for a file that is not a PE32+ image."""
    u16 = lambda o: int.from_bytes(b[o:o + 2], 'little')
    u32 = lambda o: int.from_bytes(b[o:o + 4], 'little')
    if len(b) < 0x40 or b[:2] != b'MZ':
        return None
    pe = u32(0x3C)
    if b[pe:pe + 4] != b'PE\0\0':
        return None
    nsec, optsz, opt = u16(pe + 6), u16(pe + 20), pe + 24
    if u16(opt) != 0x20B:
        return None
    spans = [(pe + 8, 4), (opt + 64, 4)]
    drva, dsize = u32(opt + 112 + 6 * 8), u32(opt + 112 + 6 * 8 + 4)
    sec = opt + optsz
    def file_off(rva):
        for i in range(nsec):
            s = sec + 40 * i
            va, vsz, raw = u32(s + 12), max(u32(s + 8), u32(s + 16)), u32(s + 20)
            if va <= rva < va + vsz:
                return raw + (rva - va)
        return None
    d = file_off(drva) if dsize else None
    if d is None:
        return spans
    for e in range(d, d + dsize - 27, 28):
        spans.append((e + 4, 4))
        typ, size, ptr = u32(e + 12), u32(e + 16), u32(e + 24)
        if typ == 2 and b[ptr:ptr + 4] == b'RSDS':      # IMAGE_DEBUG_TYPE_CODEVIEW: 'RSDS' GUID[16] age[4] path
            spans.append((ptr + 4, 20))
        elif typ == 16:                                  # IMAGE_DEBUG_TYPE_REPRO: the linker's own content hash
            spans.append((ptr, size))
    return spans


def _exe_sha(path):
    """sha256 of an executable minus its link identity (_pe_identity_spans): two links of the same code key the same, so a
    rebuild that changed nothing keeps the cache. Any other file (not a PE32+) hashes whole, like _file_sha."""
    st = os.stat(path)
    k = ('exe', os.path.abspath(path), st.st_size, st.st_mtime_ns)
    h = _hash_memo.get(k)
    if h is None:
        with open(path, 'rb') as fh:
            b = bytearray(fh.read())
        for off, n in _pe_identity_spans(b) or []:
            b[off:off + n] = bytes(n)
        h = _hash_memo[k] = hashlib.sha256(b).hexdigest()
    return h


def _reads(path, name):
    """Can the executable at `path` read the environment variable `name`? Its name is in the binary as a C string."""
    st = os.stat(path)
    k = ('strings', os.path.abspath(path), st.st_size, st.st_mtime_ns)
    b = _hash_memo.get(k)
    if b is None:
        with open(path, 'rb') as fh:
            b = _hash_memo[k] = fh.read()
    return (name.encode('utf-8', 'replace') + b'\0') in b


def _abs(p, cwd):
    return p if os.path.isabs(p) else os.path.join(cwd, p)


def _outputs(argv, env, cwd):
    """{role: absolute path} of every file this run may write."""
    outs = {}
    mode, oi = mode_of(argv)
    if oi is not None:
        o = _abs(argv[oi], cwd)
        for ext in (('', '.wram', '.vram', '.oam') if mode == '--peek' else ('', '.wram')):
            outs['out' + ext] = o + ext
    for k in ENV_OUTS:
        v = env.get(k)
        if not v:
            continue
        if k == 'PEEK_SHOTS':
            side = env.get('PEEK_SHOTS_SIDECARS') not in (None, '', '0')
            for n in (env.get('PEEK_SHOTS_AT') or '').split(','):
                if n.strip().lstrip('-').isdigit():
                    for ext in (('', '.wram', '.vram', '.oam') if side else ('',)):
                        outs['shot%s%s' % (int(n), ext)] = _abs('%s_f%d.raw%s' % (v, int(n), ext), cwd)
        else:
            outs['env:' + k] = _abs(v, cwd)
    return outs


# The exact size of every dump whose format fixes it (src/verify/main.c runPeek / runDumpFb / PEEK_SHOTS): 512x480 [pad,B,G,R],
# the 128 KB WRAM, the 64 KB VRAM, OAM 544 + CGRAM 512 (+ the high table: 2*512 + 32 + 2*256). A file of another size is
# a run that did not finish writing it (e.g. a full disk); such a dump is never stored or replayed.
_SIZES = {'': 512 * 480 * 4, '.wram': 0x20000, '.vram': 0x10000, '.oam': 2 * 512 + 32 + 2 * 256}


def _want_size(role):
    if role.startswith('env:'):
        return None
    for ext in ('.wram', '.vram', '.oam'):
        if role.endswith(ext):
            return _SIZES[ext]
    return _SIZES['']


def _alias(env):
    """CT_ORACLE_CACHE_ALIAS=<root>|<as root>: a run made under <root> keys as if it were made under <as root>. A mutation
    lab (tools/ctlib/mutlabs.py) is a copy of the repo at build/_mutlabs/<k>; its checks run there with their own paths, and
    under the alias the same run keys the same in every lab and at the repo itself. (None when unset.)"""
    root, sep, as_root = (env.get('CT_ORACLE_CACHE_ALIAS') or '').partition('|')
    return (os.path.normcase(os.path.normpath(root)), as_root) if sep and root and as_root else None


def _canon(s, alias):
    """s with the alias's root, when s is a path under it, replaced by the root it stands for (the rest kept as written)."""
    if alias and isinstance(s, str):
        t = os.path.normcase(s.replace('/', os.sep))
        if t == alias[0] or t.startswith(alias[0] + os.sep):
            return alias[1] + s[len(alias[0]):]
    return s


def _key(argv, env, cwd):
    oi = mode_of(argv)[1]
    out_args = {oi} if oi is not None else set()
    keyenv = {k: v for k, v in env.items() if k.upper() not in _OS_VARS and k not in ENV_OUTS and _reads(argv[0], k)}
    al = _alias(env)
    parts = {'exe': _exe_sha(argv[0]), 'argv': [_canon(a, al) for i, a in enumerate(argv[1:], 1) if i not in out_args],
             'cwd': _canon(cwd, al), 'env': sorted((k, _canon(v, al)) for k, v in keyenv.items()), 'files': []}
    for tag, v in [('a%d' % i, a) for i, a in enumerate(argv[1:], 1) if i not in out_args] + sorted(keyenv.items()):
        if isinstance(v, str) and v and len(v) < 1024:
            p = _abs(v, cwd)
            if os.path.isfile(p):
                parts['files'].append((str(tag), _file_sha(p)))
    rom = os.path.join(cwd, DEFAULT_ROM)
    if os.path.isfile(rom):
        parts['files'].append(('rom', _file_sha(rom)))
    return hashlib.sha256(json.dumps(parts, sort_keys=True).encode()).hexdigest()


def _streams(kwargs, out, err):
    so, se, cap = kwargs.get('stdout'), kwargs.get('stderr'), kwargs.get('capture_output')
    want_out = cap or so == subprocess.PIPE
    want_err = cap or se == subprocess.PIPE
    if se == subprocess.STDOUT:
        out, err, want_err = (out or b'') + (err or b''), None, False
    text = kwargs.get('text') or kwargs.get('universal_newlines') or kwargs.get('encoding') or kwargs.get('errors')

    def dec(b):
        if b is None or not text:
            return b
        return b.decode(kwargs.get('encoding') or 'utf-8', kwargs.get('errors') or 'strict').replace('\r\n', '\n')
    return (dec(out) if want_out else None), (dec(err) if want_err else None)


def _finish(argv, kwargs, rc, out, err):
    o, e = _streams(kwargs, out, err)
    if kwargs.get('check') and rc:
        raise subprocess.CalledProcessError(rc, argv, o, e)
    return subprocess.CompletedProcess(argv, rc, o, e)


def _own_outputs(argv, env, cwd, folder):
    """The same call with every output in `folder`: (argv, env, [(output folder in it, the folder the call named)],
    [(the path the run is given, the path the call wrote)]). An output that is no file (NUL, /dev/null) stays as named."""
    argv, env, places, names = list(argv), dict(env), [], []

    def own(path, prefix=False):
        dst = _abs(path, cwd)
        named_dir, base = os.path.split(dst)
        if not prefix and (base.lower() in ('', 'nul') or os.path.exists(dst) and not os.path.isfile(dst)):
            return path
        sub = os.path.join(folder, str(len(places)))
        os.makedirs(sub)
        places.append((sub, named_dir))
        names.append((os.path.join(sub, base), path))
        return names[-1][0]
    oi = mode_of(argv)[1]
    if oi is not None:
        argv[oi] = own(argv[oi])
    for k in ENV_OUTS:
        if env.get(k):
            env[k] = own(env[k], k == 'PEEK_SHOTS')
    return argv, env, places, names


def _hand_over(src, dst):
    """Move the finished file src to dst in one step, so nobody reads or writes half of it."""
    dst = os.path.realpath(dst)
    os.makedirs(os.path.dirname(dst) or '.', exist_ok=True)
    try:
        os.replace(src, dst)
        return
    except OSError:
        pass                               # another disk, or (Windows) somebody holds dst open: see the top of the file
    beside = '%s.%d.part' % (dst, os.getpid())
    try:
        shutil.copyfile(src, beside)
        os.replace(beside, dst)
    except OSError:
        shutil.copyfile(src, dst)
    finally:
        if os.path.exists(beside):
            os.remove(beside)


def _ct_run_snapshot(argv, outs, real_run, kw):
    """CT_ORACLE_VERIFY=1 (a measurement switch): run ct.exe itself first and keep what it printed and wrote."""
    t0 = time.time()
    r = real_run(argv, stdout=subprocess.PIPE, stderr=subprocess.PIPE, **kw)
    files = {}
    for role, p in outs.items():
        if os.path.isfile(p) and os.stat(p).st_mtime >= t0 - 2:
            with open(p, 'rb') as fh:
                files[role] = fh.read()
            os.remove(p)                                       # so the second run's file is its own
    return r.returncode, r.stdout or b'', r.stderr or b'', files


def _verify_report(argv, cwd, ref, r, outs, t0):
    """...then compare ct_oracle.exe's run of the same call with it, byte for byte; one line per call in
    build/_oracle_verify.log (SAME, or DIFF and what differed)."""
    rc, so, se, files = ref
    bad = []
    if rc != r.returncode:
        bad.append('rc %d/%d' % (rc, r.returncode))
    if so != (r.stdout or b''):
        bad.append('stdout')
    if se != (r.stderr or b''):
        bad.append('stderr')
    for role, p in outs.items():
        mine = None
        if os.path.isfile(p) and os.stat(p).st_mtime >= t0 - 2:
            with open(p, 'rb') as fh:
                mine = fh.read()
        if files.get(role) != mine:
            bad.append('file ' + role)
    line = '%s %s\n' % ('SAME' if not bad else 'DIFF[' + ','.join(bad) + ']', json.dumps(argv[1:]))
    with open(os.path.join(cwd, 'build', '_oracle_verify.log'), 'a', encoding='utf-8') as fh:
        fh.write(line)


def _run_folder(cache):
    """A new folder for one run's files; prune() drops one a killed run left behind (`.tmp`, an hour old)."""
    os.makedirs(os.path.join(cache, '_run'), exist_ok=True)
    return tempfile.mkdtemp(prefix='%d_' % os.getpid(), suffix='.tmp', dir=os.path.join(cache, '_run'))


def run(argv, kwargs, real_run, cache=None):
    """subprocess.run(argv, **kwargs) through the cache `cache` (default: CT_ORACLE_CACHE), when this is a cacheable
    oracle run."""
    cache = cache or os.environ.get('CT_ORACLE_CACHE')
    if (not cache or not isinstance(argv, (list, tuple)) or len(argv) < 2 or not isinstance(argv[0], str)
            or os.path.basename(argv[0]).lower() != 'ct.exe' or mode_of(argv)[0] is None or not os.path.isfile(argv[0])
            or not all(isinstance(a, str) for a in argv)):
        return real_run(argv, **kwargs)
    if any(kwargs.get(k) for k in ('stdin', 'input', 'shell', 'timeout')):
        return real_run(argv, **kwargs)
    if not all(kwargs.get(k) in (None, subprocess.PIPE, subprocess.DEVNULL, subprocess.STDOUT) for k in ('stdout', 'stderr')):
        return real_run(argv, **kwargs)
    cache = os.path.abspath(cache)                             # (the run is given paths in it, and may have another cwd)
    argv = list(argv)
    env = kwargs.get('env')
    env = dict(env) if env is not None else dict(os.environ)
    cwd = os.path.abspath(kwargs.get('cwd') or os.getcwd())
    if env.get('CT_COVMAP_ORACLE_LOG'):
        # tools/covmap.py: this check made a run of the oracle alone, which leaves no coverage (ct_oracle is built
        # plain); a change to the oracle's sources selects it (tools/check_select.py)
        with open(env['CT_COVMAP_ORACLE_LOG'], 'a', encoding='utf-8') as fh:
            fh.write(' '.join(argv[1:3]) + '\n')
    # The oracle alone: ct_oracle.exe (CMakeLists.txt, src/verify/main.c CT_ORACLE_ONLY) is built beside ct.exe from the same
    # main.c with every other mode compiled out, so it links none of the port and an edit to the port leaves its bytes,
    # and this key, unchanged. The run is made by the binary the key names. A call whose flags take another branch of
    # main() gets ORACLE_REFUSED from it and is run by ct.exe itself, uncached.
    xargv = argv
    oracle = os.path.join(os.path.dirname(argv[0]), 'ct_oracle.exe')
    if os.path.isfile(oracle):
        xargv = [oracle] + argv[1:]
    try:
        key = _key(xargv, env, cwd)
    except OSError:
        return real_run(argv, **kwargs)
    outs = _outputs(argv, env, cwd)
    ent = os.path.join(cache, key[:2], key)
    meta = os.path.join(ent, 'meta.json')
    if os.environ.get('CT_ORACLE_FRESH') == '1':
        shutil.rmtree(ent, ignore_errors=True)
    if os.path.isfile(meta):
        try:
            with open(meta, encoding='utf-8') as fh:
                m = json.load(fh)
            if m['rc'] != 0:
                raise ValueError('a run that did not finish')  # stored before such runs were refused
            blobs = {}
            for role in m['roles']:
                with open(os.path.join(ent, 'r_' + role.replace(':', '_')), 'rb') as fh:
                    blobs[role] = zlib.decompress(fh.read())
                if _want_size(role) not in (None, len(blobs[role])):
                    raise ValueError('a truncated dump in the cache')
            if blobs:
                folder = _run_folder(cache)
                try:
                    for i, (role, data) in enumerate(blobs.items()):
                        src = os.path.join(folder, str(i))
                        with open(src, 'wb') as fh:
                            fh.write(data)
                        _hand_over(src, outs[role])
                finally:
                    shutil.rmtree(folder, ignore_errors=True)
            with open(os.path.join(ent, 'stdout'), 'rb') as fh:
                out = fh.read()
            with open(os.path.join(ent, 'stderr'), 'rb') as fh:
                err = fh.read()
            os.utime(meta)                                     # the entry's last use, for prune()
            return _finish(argv, kwargs, m['rc'], out, err)
        except (OSError, ValueError, KeyError, zlib.error):
            shutil.rmtree(ent, ignore_errors=True)            # a bad entry is dropped and the run made for real
    try:
        folder = _run_folder(cache)
    except OSError:
        return real_run(argv, **kwargs)
    try:
        return _run_and_store(argv, xargv, kwargs, env, cwd, real_run, ent, folder)
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def _run_and_store(argv, xargv, kwargs, env, cwd, real_run, ent, folder):
    """Make the run in `folder`, store it at `ent` when it is whole, and hand its files over to the paths argv and env name."""
    own_argv, own_env, places, names = _own_outputs(argv, env, cwd, folder)
    outs = _outputs(own_argv, own_env, cwd)
    kw = {k: v for k, v in kwargs.items() if k not in ('stdout', 'stderr', 'capture_output', 'text', 'universal_newlines',
                                                       'encoding', 'errors', 'check')}
    kw['env'] = own_env
    verify = None
    if xargv is not argv and os.environ.get('CT_ORACLE_VERIFY') == '1':
        verify = _ct_run_snapshot(own_argv, outs, real_run, kw)
    t0 = time.time()
    r = real_run(xargv[:1] + own_argv[1:], stdout=subprocess.PIPE, stderr=subprocess.PIPE, **kw)
    if xargv is not argv and r.returncode == ORACLE_REFUSED[0] and ORACLE_REFUSED[1] in (r.stderr or b''):
        return real_run(argv, **kwargs)
    if verify is not None:
        _verify_report(own_argv, cwd, verify, r, outs, t0)
    out, err = r.stdout or b'', r.stderr or b''
    for own, named in names:                                   # the run prints the path it was given ("peek: fb -> ...")
        out, err = (b.replace(os.fsencode(own), os.fsencode(named)) for b in (out, err))
    own_dirs = [sub for sub, _ in places]
    roles, whole = [], True
    for role, p in outs.items():
        if os.path.dirname(p) in own_dirs and os.path.isfile(p):
            roles.append(role)
            if _want_size(role) not in (None, os.stat(p).st_size):
                whole = False                                 # a dump cut short: never stored
    if mode_of(argv)[1] is not None and 'out' not in roles:
        whole = False                                         # --peek / --fb wrote no dump: nothing to replay
    if r.returncode != 0:
        whole = False                                         # a run that did not finish (killed, crashed): never stored
    if whole:
        _store(ent, argv, cwd, roles, outs, out, err, t0)
    for sub, named_dir in places:
        for f in os.listdir(sub):
            _hand_over(os.path.join(sub, f), os.path.join(named_dir, f))
    return _finish(argv, kwargs, r.returncode, out, err)


def _store(ent, argv, cwd, roles, outs, out, err, t0):
    tmp = '%s.tmp%d_%d' % (ent, os.getpid(), int(t0 * 1e6) % 1000000)
    try:
        os.makedirs(tmp, exist_ok=True)
        for role in roles:
            with open(outs[role], 'rb') as fh:
                data = zlib.compress(fh.read(), 1)             # a frame buffer is mostly runs: ~1 MB -> ~30 KB
            with open(os.path.join(tmp, 'r_' + role.replace(':', '_')), 'wb') as fh:
                fh.write(data)
        with open(os.path.join(tmp, 'stdout'), 'wb') as fh:
            fh.write(out)
        with open(os.path.join(tmp, 'stderr'), 'wb') as fh:
            fh.write(err)
        with open(os.path.join(tmp, 'meta.json'), 'w', encoding='utf-8') as fh:
            json.dump({'rc': 0, 'roles': roles, 'argv': argv, 'cwd': cwd}, fh)
        if os.path.exists(ent):
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            os.makedirs(os.path.dirname(ent), exist_ok=True)
            os.replace(tmp, ent)
    except OSError:
        shutil.rmtree(tmp, ignore_errors=True)


def install():
    """Route subprocess.run / check_output through the cache (tools/oracle_cache_site/sitecustomize.py calls this)."""
    if getattr(subprocess, '_ct_oracle_cache', False):
        return
    real_run = subprocess.run

    def cached_run(*args, **kwargs):
        if len(args) > 1:
            return real_run(*args, **kwargs)
        argv = args[0] if args else kwargs.pop('args')
        return run(argv, kwargs, real_run)

    def cached_check_output(*args, **kwargs):
        if len(args) > 1 or 'stdout' in kwargs:
            return real_check_output(*args, **kwargs)
        argv = args[0] if args else kwargs.pop('args')
        return cached_run(argv, stdout=subprocess.PIPE, check=True, **kwargs).stdout

    real_check_output = subprocess.check_output
    subprocess.run = cached_run
    subprocess.check_output = cached_check_output
    subprocess._ct_oracle_cache = True


def prune(cache, max_bytes):
    """Drop the least recently used entries until the cache holds at most max_bytes. Returns (entries, bytes) kept."""
    ents = []
    for d1 in (os.listdir(cache) if os.path.isdir(cache) else []):
        p1 = os.path.join(cache, d1)
        for d2 in (os.listdir(p1) if os.path.isdir(p1) else []):
            ent = os.path.join(p1, d2)
            meta = os.path.join(ent, 'meta.json')
            if not os.path.isfile(meta):
                if '.tmp' in d2 and time.time() - os.stat(ent).st_mtime > 3600:
                    shutil.rmtree(ent, ignore_errors=True)
                continue
            size = sum(os.stat(os.path.join(ent, f)).st_size for f in os.listdir(ent))
            ents.append((os.stat(meta).st_mtime, size, ent))
    ents.sort(reverse=True)
    total, kept = 0, 0
    for _, size, ent in ents:
        if total + size > max_bytes:
            shutil.rmtree(ent, ignore_errors=True)
            continue
        total += size
        kept += 1
    return kept, total
