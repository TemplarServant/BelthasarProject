#!/usr/bin/env python3
r"""The engine's layers and its coupling to the SNES, as a ratchet (docs/DECOUPLING_PLAN.md, phase P0).

    python tools/layer_check.py [--list] [--update]

Every source file under src/ (and src/sound/) belongs to one LAYER of the plan's target:

    core      the game's logic and state (event VM, movers, collision, battle, menus, overworld, the $C3 stages' logic)
    data      the assets, the table pack, the ROM view, the LZ decoder
    render    what draws: the compositors and the lowering the reference backend will own (OAM, HDMA, the bake)
    audio     the sound command's backend (the driver upload, the SPC in C)
    mod       the options beyond the cartridge (widescreen data, frames between, the art past the edge)
    platform  window, presenter, settings, overlay, launcher, OS integration
    host      Belthasar's glue (field*.c): today's frame loop, to be split by the plan's phases
    verify    the oracle harness, the shadow, the references; the only layer allowed to speak WRAM by address
    snes      the vendored LakeSnes headers (snes/*.h): the oracle's machine

A file's layer is the table below; a header is its source's (or the table's). Two measures are taken:

  RULES   -- an #include that crosses the plan's dependency rules:
             core      may include core and data only;
             data      may include data only;
             audio     may include audio, core and data, and snes only as the reference SPC (counted);
             render    may not include platform, host or verify;
             nothing outside verify (and the vendored references in audio) may include snes.
  OFFSETS -- hex WRAM-style indexes written in the code (`[0x1D2A]`, `[0x2980 + i]`) and r8 / w8 / r16 / w16 calls
             on a literal $7E / $7F address, per file, outside the verify and snes layers. A named constant (an enum
             in a *_ram.h, as src/battle_ram.h does) does not count: naming the byte is phase P1's work.

Both are ratchets against tools/layer_baseline.json: no file may cross more rules or write more raw offsets than its
baseline, and every source must be in the table (a new file says what layer it is). --update lowers the baseline to
today's counts (it never raises one; with no baseline file it writes the first). Prints

    layer-check: <n> files: core a, data b, ...
    layer-check: rule crossings <c> (baseline <C>), raw WRAM offsets <r> (baseline <R>)
    layer-check: ratchet OK            (or one FAIL line per file that went up, and "layer-check: ratchet FAIL")
"""
import glob
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASELINE = os.path.join(ROOT, 'tools', 'layer_baseline.json')

# The target layer of each source, by basename without extension (the plan's "The target"). A prefix entry ends in '*'.
LAYERS = {
    'core': [
        'ct_vm', 'ct_vm_camera', 'ct_vm_follow', 'ct_vm_frame', 'ct_vm_mover', 'ct_vm_objload', 'ct_vm_textbox',
        'ct_vm_window', 'ct_vm_wram', 'ct_vm_priv', 'ct_vbeam', 'field_vm',
        'move', 'draw_list', 'collision', 'player', 'objslot', 'input', 'boot',
        'battle', 'battle_ai', 'battle_command', 'battle_effects', 'battle_fxmix', 'battle_formula', 'battle_hud', 'battle_move',
        'battle_pc', 'battle_script', 'battle_status', 'battle_timing', 'battle_victory', 'battle_walk',
        'battle_internal', 'battle_module', 'battle_ram', 'bank7f_ram', 'menu_ram', 'world_ram', 'field_ram', 'seq_ram', 'sound_port', 'frame', 'battle_rom', 'battle_oam_check', 'fight_list',
        'world', 'world_dactyl', 'world_epoch', 'world_map', 'world_vehicle', 'ct_owobj',
        'menu', 'menu_config', 'menu_equip', 'menu_form', 'menu_load', 'menu_save', 'save_repair', 'menu_shop', 'menu_tech',
        'menu_priv', 'menu_cost', 'field_cost',
        'title_intro',
        'seq_stage', 'seq_stagelib', 'seq_stage_int', 'seq_wram', 'seq_race', 'seq_ending', 'seq_entry3', 'seq_entry4',
        'seq_entry5', 'seq_entry6', 'seq_entry7', 'seq_entry13', 'seq_gwarp',
        'vwf', 'tileanim',
    ],
    'data': ['assets', 'ct_need', 'datapack', 'lz', 'romview', 'rom_verify', 'rom_census', 'data_revision', 'tables/*'],
    'render': [
        'scene', 'sheet', 'oam', 'hdma_table', 'wipe', 'obj_limits', 'seq_pic', 'seq_racepic', 'seq_endingpic', 'seq_entry3pic',
        'seq_entry4pic', 'seq_entry5pic', 'seq_entry6pic', 'seq_entry7pic', 'seq_entry13pic', 'battle_draw', 'battle_oam', 'battle_pieces', 'battle_pieces_cmp', 'host_text', 'host_world', 'world_pic', 'menu_pic', 'menu_equip_pic', 'menu_tech_pic', 'menu_form_pic', 'menu_config_pic', 'menu_save_pic', 'menu_shop_pic', 'menu_name_pic', 'title_pic',
        'field_canvas', 'map_layers', 'map_verify', 'tile_ids', 'tile_ids_check',
    ],
    'audio': ['audio', 'sound/coro', 'sound/driver', 'sound/keep_music', 'sound/machine', 'sound/mixer', 'sound/timing'],
    'mod': ['widext', 'fieldnative', 'hdraster', 'artpack', 'artmap', 'maphd', 'tone', 'artfile', 'png', 'motion', 'scene_art', 'title_intro_mods', 'art/*'],
    'platform': [
        'present', 'present_vk', 'settings', 'overlay', 'overlay_stub', 'launcher', 'launcher_ui', 'launcher_ui_stub',
        'macos', 'macos_menu', 'macos_paths', 'macos_window', 'android', 'player_files', 'nx', 'touchpad', 'crash_report',
        'crash_report_nx', 'debug_sections', 'omp_policy',
    ],
    'host': ['field', 'field_*', 'battle_hd'],
    'verify': [
        'main', 'main_args', 'harness_*', 'ct_shadow', 'ct_cpu_infra', 'ct_lake_state', 'ct_vm_bridge', 'seq_xlat',
        'seq_ppu', 'viewer', 'ct_world', 'sound/lockstep', 'sound/fuzz', 'sound/keep_check', 'sound/mixer_replay', 'sound/mixer_dsp',
        'sound/timing_build',
    ],
}
SNES = {'snes', 'ppu', 'apu', 'cpu', 'dma', 'cart', 'spc', 'dsp', 'statehandler'}
SYSTEM_OK = None   # system headers (<...> and names with no source here) are not layered

ALLOWED = {
    'core': {'core', 'data'},
    'data': {'data'},
    'audio': {'audio', 'core', 'data'},
    'render': {'render', 'core', 'data', 'mod', 'audio'},
    'mod': {'mod', 'render', 'core', 'data', 'platform'},
    'platform': {'platform', 'core', 'data', 'render', 'mod', 'audio'},
    'host': {'host', 'core', 'data', 'render', 'mod', 'platform', 'audio'},
    'verify': None,   # anything
}

RAW_IDX = re.compile(r'\[(0x[0-9A-Fa-f]{3,5})(\s*[-+][^\]]*)?\]')
RAW_RW = re.compile(r'\b[rw](?:8|16)\(\s*[A-Za-z_]\w*\s*,\s*0x7[EF][0-9A-Fa-f]{4}')
RAW_RAM = re.compile(r'\b(?:ram|setRam)(?:8|16)\(\s*[A-Za-z_][\w>.-]*\s*,\s*0x[0-9A-Fa-f]{3,5}')   # ct_vm_priv.h's by-name accessors handed a number


def strip_comments(src):
    src = re.sub(r'/\*.*?\*/', lambda m: '\n' * m.group(0).count('\n'), src, flags=re.S)
    return re.sub(r'//[^\n]*', '', src)


def layer_of(key):
    for layer, names in LAYERS.items():
        for n in names:
            if (n.endswith('*') and key.startswith(n[:-1])) or key == n:
                return layer
    return None


def sources():
    out = []
    for pat in ('src/*.c', 'src/*.h', 'src/*.cpp', 'src/*.m', 'src/sound/*.c', 'src/sound/*.h', 'src/art/*.h'):
        out += glob.glob(os.path.join(ROOT, pat))
    return sorted(out)


def key_of(path):
    rel = os.path.relpath(path, os.path.join(ROOT, 'src')).replace(os.sep, '/')
    return os.path.splitext(rel)[0]


def include_key(inc, from_key):
    base = os.path.splitext(inc)[0]
    if base in SNES:
        return 'snes', base
    if base.startswith('tables/') or base.startswith('sound/') or base.startswith('art/'):
        return layer_of(base), base
    if from_key.startswith('sound/') and layer_of('sound/' + base):
        return layer_of('sound/' + base), 'sound/' + base
    return layer_of(base), base


def measure():
    files, unclassified, cross, raw = {}, [], {}, {}
    for p in sources():
        k = key_of(p)
        lay = layer_of(k)
        if lay is None:
            unclassified.append(k)
            continue
        files[k] = lay
        src = strip_comments(open(p, encoding='utf-8', errors='replace').read())
        bad = []
        allowed = ALLOWED[lay]
        for inc in re.findall(r'^\s*#\s*include\s*"([^"]+)"', src, flags=re.M):
            il, ik = include_key(inc, k)
            if il is None or ik == k:
                continue
            if il == 'snes':
                if lay != 'verify':
                    bad.append(inc)
            elif allowed is not None and il not in allowed:
                bad.append(inc)
        ext = os.path.splitext(p)[1]
        rk = k + ext
        if bad:
            cross[rk] = sorted(set(bad))
        if lay not in ('verify',):
            n = len(RAW_IDX.findall(src)) + len(RAW_RW.findall(src)) + len(RAW_RAM.findall(src))
            if n:
                raw[rk] = n
    return files, unclassified, cross, raw


def main():
    args = sys.argv[1:]
    files, unclassified, cross, raw = measure()
    counts = {}
    for lay in files.values():
        counts[lay] = counts.get(lay, 0) + 1
    order = ['core', 'data', 'render', 'audio', 'mod', 'platform', 'host', 'verify']
    print('layer-check: %d files: %s' % (len(files), ', '.join('%s %d' % (l, counts.get(l, 0)) for l in order)))
    base = json.load(open(BASELINE)) if os.path.exists(BASELINE) else {'crossings': {}, 'raw': {}}
    nc = sum(len(v) for v in cross.values())
    bc = sum(len(v) for v in base['crossings'].values())
    nr, br = sum(raw.values()), sum(base['raw'].values())
    print('layer-check: rule crossings %d (baseline %d), raw WRAM offsets %d (baseline %d)' % (nc, bc, nr, br))
    by = {}
    for f, incs in cross.items():
        lay = files[os.path.splitext(f)[0]]
        by[lay] = by.get(lay, 0) + len(incs)
    print('layer-check: crossings by layer: %s' % ', '.join('%s %d' % (l, by.get(l, 0)) for l in order if by.get(l)))
    if '--list' in args:
        for f in sorted(cross):
            print('  cross %-28s [%s] -> %s' % (f, files[os.path.splitext(f)[0]], ' '.join(cross[f])))
        for f in sorted(raw, key=lambda f: -raw[f]):
            print('  raw   %-28s %d' % (f, raw[f]))
    fails = []
    for k in unclassified:
        fails.append('%s is in no layer: add it to tools/layer_check.py LAYERS' % k)
    for f, incs in cross.items():
        new = sorted(set(incs) - set(base['crossings'].get(f, [])))
        if new:
            fails.append('%s crosses the layer rules with %s (not in the baseline)' % (f, ' '.join(new)))
    for f, n in raw.items():
        if n > base['raw'].get(f, 0):
            fails.append('%s writes %d raw WRAM offsets, baseline %d: name the byte (an enum in a *_ram.h) instead'
                         % (f, n, base['raw'].get(f, 0)))
    if '--update' in args:
        if fails and os.path.exists(BASELINE):
            for m in fails:
                print('layer-check: FAIL ' + m)
            print('layer-check: --update lowers the baseline only; fix the rises first')
            return 1
        json.dump({'crossings': {f: sorted(set(v)) for f, v in sorted(cross.items())},
                   'raw': dict(sorted(raw.items()))}, open(BASELINE, 'w'), indent=1, sort_keys=True)
        open(BASELINE, 'a').write('\n')
        print('layer-check: baseline written (%d crossings, %d raw offsets)' % (nc, nr))
        return 0
    for m in fails:
        print('layer-check: FAIL ' + m)
    print('layer-check: ratchet ' + ('FAIL' if fails else 'OK'))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
