"""Loaded by every Python child of tools/regress.py (PYTHONPATH): routes its oracle runs through the content-addressed
cache of tools/ctlib/oracle_cache.py when CT_ORACLE_CACHE is set. Loaded by file path, so tools/ is not put on every
child's sys.path."""
import importlib.util
import os

if os.environ.get('CT_ORACLE_CACHE'):
    _p = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'ctlib', 'oracle_cache.py')
    _spec = importlib.util.spec_from_file_location('_ct_oracle_cache', _p)
    _m = importlib.util.module_from_spec(_spec)
    _spec.loader.exec_module(_m)
    _m.install()

if os.environ.get('CT_COVMAP_PYLOG'):
    # tools/covmap.py: the repository's Python files this process ran, appended at exit, so a change to one selects the
    # checks that ran it (tools/check_select.py)
    import atexit
    import sys
    _ct_covmap_bypath = set()
    _ct_covmap_sffl = importlib.util.spec_from_file_location

    def _ct_covmap_spec(name, location=None, *a, **kw):
        # a module loaded by path (playthrough.py, wdis.py ...) is in no sys.modules entry
        if location:
            _ct_covmap_bypath.add(os.path.abspath(str(location)))
        return _ct_covmap_sffl(name, location, *a, **kw)
    importlib.util.spec_from_file_location = _ct_covmap_spec
    # the files it reads as data (a lint reads src/*.c, a census its JSON): a change to one selects the check
    import builtins
    import io
    _ct_covmap_reads = set()
    _ct_covmap_open = builtins.open

    def _ct_covmap_open_logged(file, mode='r', *a, **kw):
        if isinstance(file, (str, bytes, os.PathLike)) and not any(ch in str(mode) for ch in 'wax+'):
            try:
                _ct_covmap_reads.add(os.path.abspath(os.fsdecode(file)))
            except (TypeError, ValueError):
                pass
        return _ct_covmap_open(file, mode, *a, **kw)
    builtins.open = io.open = _ct_covmap_open_logged

    def _ct_covmap_pylog():
        files = set(_ct_covmap_bypath)
        for m in list(sys.modules.values()):
            f = getattr(m, '__file__', None)
            if f:
                files.add(os.path.abspath(f))
        if sys.argv and sys.argv[0].endswith('.py') and os.path.isfile(sys.argv[0]):
            files.add(os.path.abspath(sys.argv[0]))   # the script itself: __main__ has no __file__ by now
        if os.environ.get('CT_ORACLE_CACHE'):
            files.add(os.path.abspath(_p))       # loaded by path above, so in no sys.modules entry
        with _ct_covmap_open(os.environ['CT_COVMAP_PYLOG'], 'a', encoding='utf-8') as fh:
            for f in sorted(files):
                fh.write(f + '\n')
            for f in sorted(_ct_covmap_reads - files):
                fh.write('read ' + f + '\n')
    atexit.register(_ct_covmap_pylog)

