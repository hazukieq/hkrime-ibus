#!/bin/bash
# Exercise Notify on a private bus without posting test messages to the desktop.
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cc -shared -fPIC rime_notification.c -o "$work/notify.so" $(pkg-config --cflags --libs gio-2.0)
dbus-run-session -- /usr/bin/python3 - "$work/notify.so" <<'PY'
import ctypes
import sys
from gi.repository import Gio, GLib

notify = ctypes.CDLL(sys.argv[1]).ibus_rime_notify
notify.argtypes = [ctypes.c_int]
notify.restype = None
start, success, failure = range(3)
bus = Gio.bus_get_sync(Gio.BusType.SESSION)
name = "org.freedesktop.Notifications"
bus.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
              "RequestName", GLib.Variant("(su)", (name, 0)), None,
              Gio.DBusCallFlags.NONE, 2000, None)
xml = f'<node><interface name="{name}"><method name="Notify">' + ''.join(
    f'<arg type="{t}" direction="in"/>' for t in ("s","u","s","s","s","as","a{sv}","i")
) + '<arg type="u" direction="out"/></method></interface></node>'
info = Gio.DBusNodeInfo.new_for_xml(xml)
messages = []

def receive(conn, sender, path, interface, method, args, invocation):
    messages.append(args.unpack())
    # Complete the long task before the server returns its replacement ID.
    if len(messages) == 2:
        notify(failure)
    invocation.return_value(GLib.Variant("(u)", (len(messages),)))

bus.register_object("/org/freedesktop/Notifications", info.interfaces[0], receive)
loop = GLib.MainLoop()
notify(start)
notify(success)
GLib.timeout_add(300, lambda: notify(start))
GLib.timeout_add(1800, loop.quit)
loop.run()
assert len(messages) == 3, messages
quick, progress, error = messages
assert quick[:4] == ("hkrime", 0, "hkrime", "输入法已就绪")
assert quick[6]["transient"] and quick[6]["suppress-sound"]
assert progress[1] == 0 and progress[3] == "正在更新输入法…"
assert error[1] == 2 and error[3] == "输入法更新失败"
assert not error[6]["transient"] and "/tmp/rime.ibus.ERROR" in error[4]
for message in messages:
    print(message[3], "replaces", message[1])
PY
