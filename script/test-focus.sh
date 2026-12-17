#!/bin/bash
# Exercise the compiled IBus engine over a private bus using deployed Hakka data.
set -eu
cd "$(dirname "$0")/.."
source_dir=${1:-${XDG_CONFIG_HOME:-$HOME/.config}/ibus/hkrime}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export HOME="$work" XDG_CONFIG_HOME="$work/config" XDG_CACHE_HOME="$work/cache"
export XDG_RUNTIME_DIR="$work" GSETTINGS_BACKEND=memory GIO_USE_VFS=local
target="$XDG_CONFIG_HOME/ibus/hkrime"
mkdir -p "$target/build"
cp -L "$source_dir/build/"{default.yaml,hakka.*} "$target/build/"
cp -rL "$source_dir/opencc" "$target/"
# Use the compiled schema as-is without triggering workspace maintenance.
for inline in true false; do
    echo "patch: {style/inline_preedit: $inline}" > "$target/ibus_rime.custom.yaml"
    rm -f "$target/build/ibus_rime.yaml"
    echo "var: {last_build_time: $(date +%s), previously_selected_schema: hakka}" > "$target/user.yaml"
    dbus-run-session -- bash -eu -c '
        export IBUS_ADDRESS="$DBUS_SESSION_BUS_ADDRESS"
        build-hkrime/ibus-engine-rime --ibus &
        pid=$!
        trap "kill $pid; wait $pid" EXIT
        gdbus wait --session --timeout 5 im.rime.Rime
        /usr/bin/python3 - "$1"
    ' test "$inline" <<'PY'
import os, sys
from gi.repository import Gio, GLib

bus = Gio.DBusConnection.new_for_address_sync(
    os.environ["IBUS_ADDRESS"],
    Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION,
    None, None)
def call(path, interface, name, args=None):
    return bus.call_sync("im.rime.Rime", path, "org.freedesktop.IBus." + interface,
                         name, args, None, Gio.DBusCallFlags.NONE, 5000, None).unpack()

path, = call("/org/freedesktop/IBus/Factory", "Factory", "CreateEngine", GLib.Variant("(s)", ("rime",)))
events = []
bus.signal_subscribe(None, "org.freedesktop.IBus.Engine", None, path, None,
                     Gio.DBusSignalFlags.NONE, lambda *a: events.append(a[4]))

def send(name, *args):
    events.clear()
    result = call(path, "Engine", name, GLib.Variant("(uuu)", args) if args else None)
    while GLib.MainContext.default().iteration(False):
        pass
    print(name, result, events)
    return events.copy()

send("Enable")
send("FocusIn")
assert "UpdateLookupTable" in send("ProcessKeyEvent", ord("n"), 0, 0)
hidden = send("FocusOut")
assert "HideLookupTable" in hidden
assert ("HidePreeditText" in hidden) == (sys.argv[1] == "true")
for action in [("PageDown",), ("CandidateClicked", 0, 1, 0), ("ProcessKeyEvent", ord("i"), 0, 0), ("FocusIn",)]:
    assert not {"CommitText", "UpdateLookupTable"}.intersection(send(*action))
assert "UpdateLookupTable" in send("ProcessKeyEvent", ord("n"), 0, 0)
assert "HideLookupTable" in send("Reset")
assert "UpdateLookupTable" in send("ProcessKeyEvent", ord("n"), 0, 0)
assert "HideLookupTable" in send("Disable")
send("Enable")
assert "UpdateLookupTable" in send("ProcessKeyEvent", ord("n"), 0, 0)
assert "CommitText" in send("CandidateClicked", 0, 1, 0)
PY
done
