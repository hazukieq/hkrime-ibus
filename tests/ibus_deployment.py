#!/usr/bin/python3
"""Exercise the real IBus factory on a private bus with a disposable user directory.

Usage: /usr/bin/python3 tests/ibus_deployment.py build/ibus-engine-hkrime ../hkrime-builtin-schemas
Requires PyGObject, ibus-daemon and dbus-run-session. Never pass the live user directory.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

from gi.repository import Gio, GLib


def wait_for(condition, seconds=30):
    deadline = time.monotonic() + seconds
    while not condition():
        if time.monotonic() > deadline:
            raise AssertionError("timed out waiting for " + str(condition))
        time.sleep(0.05)


def exercise(binary, root):
    profile = root / 'ibus/hkrime'
    path = root / 'bus'
    address = 'unix:path=' + str(path)
    os.environ.update(XDG_CONFIG_HOME=str(root), XDG_RUNTIME_DIR=str(root),
                      XDG_CACHE_HOME=str(root / 'cache'), IBUS_ADDRESS=address,
                      GSETTINGS_BACKEND='memory', GIO_USE_VFS='local')
    for key in ('DISPLAY', 'WAYLAND_DISPLAY'):
        os.environ.pop(key, None)
    subprocess.run([binary, '--prepare-dicts', profile], check=True)
    assert not (profile / 'userdb').exists()
    assert len(list((profile / 'build').glob('*.hkdict'))) == 6
    daemon = subprocess.Popen(['ibus-daemon', '--single', '--address=' + address,
                               '--emoji-extension=disable', '--cache=none'])
    engine = None
    try:
        wait_for(path.exists)
        flags = Gio.DBusConnectionFlags
        bus = Gio.DBusConnection.new_for_address_sync(
            address, flags.AUTHENTICATION_CLIENT | flags.MESSAGE_BUS_CONNECTION, None, None)
        engine = subprocess.Popen([binary, '--ibus'])
        proc = Path('/proc') / str(engine.pid)
        name = 'im.hkrime.Hkrime'

        def invoke(obj, interface, method, sig='()', *args):
            return bus.call_sync(name, obj, interface, method, GLib.Variant(sig, args),
                                 None, Gio.DBusCallFlags.NONE, 15000, None).unpack()

        def ready():
            assert engine.poll() is None
            return bus.call_sync(
                'org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus',
                'NameHasOwner', GLib.Variant('(s)', (name,)), None, Gio.DBusCallFlags.NONE,
                2000, None).unpack()[0]

        wait_for(ready)
        obj, = invoke('/org/freedesktop/IBus/Factory', 'org.freedesktop.IBus.Factory',
                      'CreateEngine', '(s)', 'hkrime')

        def event(*args):
            return invoke(obj, 'org.freedesktop.IBus.Engine', *args)

        def type_keys(text):
            for char in text:
                assert event('ProcessKeyEvent', '(uuu)', ord(char), 0, 0) == (True,)

        def maps():
            return [line.split('/')[-1] for line in (proc / 'maps').read_text().splitlines()
                    if '.hkdict' in line]

        def memory():
            stats = (proc / 'smaps_rollup').read_text().splitlines()
            return int(next(line.split()[1] for line in stats if line.startswith('Anonymous:')))

        event('Enable')
        event('FocusIn')
        type_keys('ngair ')
        assert maps() == ['hakka.hkdict'], maps()
        samples = []
        for _ in range(int(os.environ.get('ROUNDS', '2'))):
            type_keys('ngair')
            start = time.monotonic()
            event('PropertyActivate', '(su)', 'deploy', 1)
            assert time.monotonic() - start < 1
            wait_for(lambda: 'hakka.hkdict (deleted)' in maps())
            assert event('ProcessKeyEvent', '(uuu)', ord(' '), 0, 0) == (True,)
            wait_for(lambda: maps() == ['hakka.hkdict'])
            type_keys('ngair ')
            samples.append(memory())
        print('Anonymous KiB after rebuilds:', samples)
        assert samples[-1] - samples[0] < 5120
        # Force an early builder failure. Current sessions must remain usable.
        bad = profile / 'schemas/aaa.toml'
        bad.write_text('[schema]\nid="aaa"\n[lexicon]\nsources=["absent.tsv"]\n')
        assert subprocess.run([binary, '--rebuild-dicts', profile]).returncode != 0
        event('PropertyActivate', '(su)', 'deploy', 1)
        time.sleep(1)
        type_keys('ngair ')
        assert maps() == ['hakka.hkdict']
        print('PASS')
    finally:
        for child in (engine, daemon):
            if child and child.poll() is None:
                child.terminate()
                child.wait(timeout=10)


if __name__ == '__main__':
    if sys.argv[1] == '--child':
        exercise(sys.argv[2], Path(sys.argv[3]))
    else:
        binary, data = map(Path, sys.argv[1:])
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / 'ibus/hkrime'
            for sub in ('schemas', 'dicts', 'conv', 'assoc'):
                shutil.copytree(data / sub, dest / sub)
            (dest / 'state.toml').write_text('active_schema="hakka_general"\n')
            subprocess.run(['dbus-run-session', '--', sys.executable, __file__, '--child',
                            binary.resolve(), tmp], check=True)
