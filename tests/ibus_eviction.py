#!/usr/bin/python3
"""REC-0002 Linux IBus idle-eviction acceptance test on an isolated bus.

Usage:
  /usr/bin/python3 tests/ibus_eviction.py build/ibus-engine-hkrime ../hkrime-builtin-schemas [models_dir]

Env vars:
  ROUNDS=10            Number of 5-schema rotation rounds (default: 10)
  IDLE_TTL_MS=1000     Override idle TTL for fast multi-round test (set 0/unset for default 60s)
  REAL_65S=0           Set to 1 to also verify real default 60s TTL (waits 65s)
"""
import os
from pathlib import Path
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

from gi.repository import Gio, GLib


SCHEMAS = [
    ('hakka_general', 'ngair '),
    ('rime_ice', 'nihao '),
    ('double_pinyin_flypy', 'nihc '),
    ('wubi86', 'gg '),
    ('stroke', 'hh '),
]


def wait_for(condition, seconds=30):
    deadline = time.monotonic() + seconds
    while not condition():
        if time.monotonic() > deadline:
            raise AssertionError('timed out waiting for condition')
        time.sleep(0.05)


def percentile(values, p):
    if not values:
        return 0.0
    s = sorted(values)
    idx = min(len(s) - 1, max(0, int(round((p / 100.0) * (len(s) - 1)))))
    return s[idx]


def read_maps(proc):
    dicts = set()
    klms = set()
    for line in (proc / 'maps').read_text().splitlines():
        parts = line.split()
        if len(parts) < 6:
            continue
        path = parts[-1]
        if '.hkdict' in path:
            dicts.add(os.path.basename(path))
        elif '.klm' in path:
            klms.add(os.path.basename(path))
    return sorted(dicts), sorted(klms)


def read_memory_kib(proc):
    stats = (proc / 'smaps_rollup').read_text().splitlines()
    anon = int(next(line.split()[1] for line in stats if line.startswith('Anonymous:')))
    rss = int(next(line.split()[1] for line in stats if line.startswith('Rss:')))
    return anon, rss


def run_session(binary, root, extra_env=None):
    profile = root / 'ibus/hkrime'
    bus_path = root / 'bus'
    if bus_path.exists():
        bus_path.unlink()
    address = 'unix:path=' + str(bus_path)
    env = os.environ.copy()
    env.update(
        XDG_CONFIG_HOME=str(root),
        XDG_RUNTIME_DIR=str(root),
        XDG_CACHE_HOME=str(root / 'cache'),
        IBUS_ADDRESS=address,
        GSETTINGS_BACKEND='memory',
        GIO_USE_VFS='local',
    )
    for key in ('DISPLAY', 'WAYLAND_DISPLAY'):
        env.pop(key, None)
    if extra_env:
        env.update(extra_env)

    subprocess.run([str(binary), '--prepare-dicts', str(profile)], env=env, check=True)
    daemon = subprocess.Popen(
        ['ibus-daemon', '--single', '--address=' + address,
         '--emoji-extension=disable', '--cache=none'],
        env=env,
    )
    engine = None
    try:
        wait_for(bus_path.exists)
        flags = Gio.DBusConnectionFlags
        bus = Gio.DBusConnection.new_for_address_sync(
            address, flags.AUTHENTICATION_CLIENT | flags.MESSAGE_BUS_CONNECTION, None, None
        )
        engine = subprocess.Popen([str(binary), '--ibus'], env=env)
        proc = Path('/proc') / str(engine.pid)
        name = 'im.hkrime.Hkrime'

        def invoke(obj, interface, method, sig='()', *args):
            return bus.call_sync(
                name, obj, interface, method, GLib.Variant(sig, args),
                None, Gio.DBusCallFlags.NONE, 15000, None
            ).unpack()

        def ready():
            assert engine.poll() is None
            return bus.call_sync(
                'org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus',
                'NameHasOwner', GLib.Variant('(s)', (name,)), None, Gio.DBusCallFlags.NONE,
                2000, None
            ).unpack()[0]

        wait_for(ready)
        obj, = invoke('/org/freedesktop/IBus/Factory', 'org.freedesktop.IBus.Factory',
                      'CreateEngine', '(s)', 'hkrime')
        return daemon, engine, proc, bus, invoke, obj
    except Exception:
        for child in (engine, daemon):
            if child and child.poll() is None:
                child.terminate()
                child.wait(timeout=10)
        raise


def exercise(binary, root):
    rounds = int(os.environ.get('ROUNDS', '10'))
    ttl_ms = int(os.environ.get('IDLE_TTL_MS', '1000'))
    real_65s = os.environ.get('REAL_65S', '0') == '1'

    # --- Phase 1: 10-round rotation + memory stability + latency ---
    daemon, engine, proc, _, invoke, obj = run_session(
        binary, root, extra_env={'HKRIME_IDLE_TTL_MS': str(ttl_ms)}
    )
    try:
        def event(*args):
            return invoke(obj, 'org.freedesktop.IBus.Engine', *args)

        def select_schema(sid):
            t0 = time.perf_counter()
            invoke('/im/hkrime/Hkrime/Schemas', 'im.hkrime.Hkrime.Schemas', 'Select', '(s)', sid)
            return (time.perf_counter() - t0) * 1000.0

        def type_keys(text):
            lat = []
            for ch in text:
                t0 = time.perf_counter()
                assert event('ProcessKeyEvent', '(uuu)', ord(ch), 0, 0) == (True,)
                lat.append((time.perf_counter() - t0) * 1000.0)
            return lat

        event('Enable')
        event('FocusIn')
        type_keys('ngair ')
        init_dicts, init_klms = read_maps(proc)
        init_anon, init_rss = read_memory_kib(proc)
        print(f'Initial: dicts={init_dicts} klms={init_klms} anon={init_anon}KiB rss={init_rss}KiB')
        assert init_dicts == ['hakka.hkdict'], init_dicts

        # FocusOut must NOT evict active schema.
        event('FocusOut')
        time.sleep(ttl_ms / 1000.0 + 0.5)
        event('FocusIn')
        fo_dicts, fo_klms = read_maps(proc)
        assert fo_dicts == init_dicts and fo_klms == init_klms, (fo_dicts, fo_klms)

        cold_ms = []
        warm_ms = []
        reactivate_ms = []
        hot_key_ms = []
        round_anons = []

        for r in range(rounds):
            # Rotate through the other 4 schemas and return to hakka_general.
            for sid, keys in SCHEMAS[1:]:
                ms = select_schema(sid)
                if r == 0:
                    cold_ms.append(ms)
                else:
                    reactivate_ms.append(ms)
                hot_key_ms.extend(type_keys(keys))

            # Return to hakka_general (which was evicted during rotation).
            ms = select_schema('hakka_general')
            reactivate_ms.append(ms)
            hot_key_ms.extend(type_keys('ngair '))

            # Quick warm switch test: stroke is the 1 retained idle schema -> warm switch!
            w1 = select_schema('stroke')
            w2 = select_schema('hakka_general')
            warm_ms.extend([w1, w2])

            # Immediately after returning: at most 2 dicts (active + 1 warm idle).
            mid_dicts, _ = read_maps(proc)
            assert len(mid_dicts) <= 2, f'expected <=2 dicts during warm window, got {mid_dicts}'

            # Wait past idle TTL -> must return to initial unique mappings!
            wait_for(lambda: read_maps(proc) == (init_dicts, init_klms),
                     seconds=max(5.0, ttl_ms / 1000.0 + 3.0))
            anon, rss = read_memory_kib(proc)
            round_anons.append(anon)
            if r in (0, rounds - 1):
                print(f'Round {r + 1}/{rounds} post-evict: dicts={read_maps(proc)[0]} '
                      f'klms={read_maps(proc)[1]} anon={anon}KiB rss={rss}KiB')

        delta_kib = round_anons[-1] - round_anons[0]
        print(f'Anonymous KiB across {rounds} rounds: {round_anons} (R{rounds}-R1={delta_kib:+d} KiB)')
        print(f'Cold switch ms     : P50={percentile(cold_ms, 50):.2f} P95={percentile(cold_ms, 95):.2f} P99={percentile(cold_ms, 99):.2f}')
        print(f'Warm switch ms     : P50={percentile(warm_ms, 50):.2f} P95={percentile(warm_ms, 95):.2f} P99={percentile(warm_ms, 99):.2f}')
        print(f'Reactivate ms      : P50={percentile(reactivate_ms, 50):.2f} P95={percentile(reactivate_ms, 95):.2f} P99={percentile(reactivate_ms, 99):.2f}')
        print(f'Hot keystroke ms   : P50={percentile(hot_key_ms, 50):.2f} P95={percentile(hot_key_ms, 95):.2f} P99={percentile(hot_key_ms, 99):.2f}')
        assert delta_kib < 5120, f'Anonymous memory grew by {delta_kib} KiB (>= 5 MiB)'

        # Post-eviction reopen failure: delete evicted stroke.hkdict, select must fail cleanly
        # while keeping hakka_general alive and triggering background rebuild.
        stroke_dict = root / 'ibus/hkrime/build/stroke.hkdict'
        assert stroke_dict.exists()
        stroke_dict.unlink()
        try:
            select_schema('stroke')
            raise AssertionError('expected stroke select to fail when dict is missing')
        except GLib.Error:
            pass
        # Active hakka_general must still work!
        type_keys('ngair ')
        # Background redeploy triggered on failure should rebuild stroke.hkdict!
        wait_for(stroke_dict.exists, seconds=15)
        wait_for(lambda: read_maps(proc)[0] == ['hakka.hkdict'], seconds=10)
    finally:
        for child in (engine, daemon):
            if child and child.poll() is None:
                child.terminate()
                child.wait(timeout=10)

    # --- Phase 2: Independent disable switch (HKRIME_IDLE_EVICTION=0) ---
    daemon, engine, proc, _, invoke, obj = run_session(
        binary, root, extra_env={'HKRIME_IDLE_EVICTION': '0', 'HKRIME_IDLE_TTL_MS': '500'}
    )
    try:
        invoke(obj, 'org.freedesktop.IBus.Engine', 'Enable')
        invoke(obj, 'org.freedesktop.IBus.Engine', 'FocusIn')
        for sid, _ in SCHEMAS:
            invoke('/im/hkrime/Hkrime/Schemas', 'im.hkrime.Hkrime.Schemas', 'Select', '(s)', sid)
        invoke('/im/hkrime/Hkrime/Schemas', 'im.hkrime.Hkrime.Schemas', 'Select', '(s)', 'hakka_general')
        time.sleep(1.2)
        kept_dicts, _ = read_maps(proc)
        print(f'Disabled switch retained dicts: {kept_dicts}')
        assert len(kept_dicts) >= 4, f'expected >=4 retained dicts when eviction disabled, got {kept_dicts}'
    finally:
        for child in (engine, daemon):
            if child and child.poll() is None:
                child.terminate()
                child.wait(timeout=10)

    # --- Phase 3 (optional): Real 60s default TTL verification (waits 65s) ---
    if real_65s:
        daemon, engine, proc, _, invoke, obj = run_session(binary, root)
        try:
            invoke(obj, 'org.freedesktop.IBus.Engine', 'Enable')
            invoke(obj, 'org.freedesktop.IBus.Engine', 'FocusIn')
            init_maps = read_maps(proc)
            for sid, _ in SCHEMAS[1:]:
                invoke('/im/hkrime/Hkrime/Schemas', 'im.hkrime.Hkrime.Schemas', 'Select', '(s)', sid)
            invoke('/im/hkrime/Hkrime/Schemas', 'im.hkrime.Hkrime.Schemas', 'Select', '(s)', 'hakka_general')
            time.sleep(65)
            after_65s = read_maps(proc)
            anon_65, rss_65 = read_memory_kib(proc)
            print(f'Default 60s TTL after 65s: maps={after_65s} anon={anon_65}KiB rss={rss_65}KiB')
            assert after_65s == init_maps, (after_65s, init_maps)
        finally:
            for child in (engine, daemon):
                if child and child.poll() is None:
                    child.terminate()
                    child.wait(timeout=10)

    print('PASS')


if __name__ == '__main__':
    if sys.argv[1] == '--child':
        exercise(Path(sys.argv[2]), Path(sys.argv[3]))
    else:
        binary = Path(sys.argv[1]).resolve()
        data = Path(sys.argv[2]).resolve()
        models = Path(sys.argv[3]).resolve() if len(sys.argv) > 3 else None
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / 'ibus/hkrime'
            for sub in ('schemas', 'dicts', 'conv', 'assoc'):
                shutil.copytree(data / sub, dest / sub)
            if models and models.is_dir():
                (dest / 'models').mkdir(parents=True, exist_ok=True)
                for klm in models.glob('*.klm'):
                    shutil.copy2(klm, dest / 'models' / klm.name)
            enabled = ', '.join(f'"{s}"' for s, _ in SCHEMAS)
            (dest / 'state.toml').write_text(
                f'active_schema = "hakka_general"\n'
                f'enabled_schemas = [{enabled}]\n'
            )
            subprocess.run(
                ['dbus-run-session', '--', sys.executable, __file__, '--child',
                 str(binary), tmp],
                check=True,
            )
