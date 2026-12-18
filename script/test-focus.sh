#!/bin/bash
# Exercise the compiled IBus engine over a private bus using deployed Hakka data.
set -eu
cd "$(dirname "$0")/.."
source_dir=${1:-${XDG_CONFIG_HOME:-$HOME/.config}/ibus/hkrime}
export engine=${HKRIME_IBUS_ENGINE:-build-hkrime/ibus-engine-rime}
test -x "$engine"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export HOME="$work" XDG_CONFIG_HOME="$work/config" XDG_CACHE_HOME="$work/cache"
export XDG_RUNTIME_DIR="$work" GSETTINGS_BACKEND=memory GIO_USE_VFS=local
target="$XDG_CONFIG_HOME/ibus/hkrime"
mkdir -p "$target/build"
cp -L "$source_dir/build/"{default.yaml,hakka.*} "$target/build/"
cp -rL "$source_dir/opencc" "$target/"
if test -f "$source_dir/schemas/hakka.toml"; then
    mkdir -p "$target/schemas"
    cp -L "$source_dir/schemas/hakka.toml" "$target/schemas/"
    cp -rL "$source_dir/dicts" "$target/"
fi
# Use the compiled schema as-is without triggering workspace maintenance.
failed=0
for inline in true false; do
    echo "inline=$inline"
    echo "patch: {style/inline_preedit: $inline}" > "$target/ibus_rime.custom.yaml"
    rm -f "$target/build/ibus_rime.yaml"
    echo "var: {last_build_time: $(date +%s), previously_selected_schema: hakka}" > "$target/user.yaml"
    dbus-run-session -- bash -eu -c '
        export IBUS_ADDRESS="$DBUS_SESSION_BUS_ADDRESS"
        "$engine" --ibus &
        pid=$!
        trap "kill $pid; wait $pid" EXIT
        gdbus wait --session --timeout 5 im.rime.Rime
        /usr/bin/python3 - "$1"
    ' test "$inline" <<'PY' || failed=1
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
                     Gio.DBusSignalFlags.NONE, lambda *a: events.append((a[4], a[5].unpack())))

def send(name, *args):
    events.clear()
    result = call(path, "Engine", name, GLib.Variant("(uuu)", args) if args else None)
    while GLib.MainContext.default().iteration(False):
        pass
    if name == "ProcessKeyEvent" and args[0] == ord("i") and not focused:
        check("unfocused key ignored", result == (False,) and not events)
    names = [event for event, _ in events]
    print(name, args, result, names)
    return names

failures = []
def check(test, condition):
    if not condition:
        failures.append(test)
        print("FAIL", test)

def candidates():
    return [item[2].split()[0] for name, args in events if name == "UpdateLookupTable"
            for item in args[0][7] if item[2].strip()]

focused = True
send("Enable")
send("FocusIn")
check("initial lookup", "UpdateLookupTable" in send("ProcessKeyEvent", ord("n"), 0, 0))
hidden = send("FocusOut")
focused = False
check("hide lookup", "HideLookupTable" in hidden)
check("hide inline", ("HidePreeditText" in hidden) == (sys.argv[1] == "true"))
for action in [("PageDown",), ("CandidateClicked", 0, 1, 0), ("ProcessKeyEvent", ord("i"), 0, 0), ("FocusIn",)]:
    check("no stale output", not {"CommitText", "UpdateLookupTable"}.intersection(send(*action)))
focused = True
check("refocus lookup", "UpdateLookupTable" in send("ProcessKeyEvent", ord("n"), 0, 0))
check("reset", "HideLookupTable" in send("Reset"))
check("after reset", "UpdateLookupTable" in send("ProcessKeyEvent", ord("n"), 0, 0))
check("disable", "HideLookupTable" in send("Disable"))
send("FocusOut")
send("FocusIn")
check("focus cannot enable", not send("ProcessKeyEvent", ord("i"), 0, 0))
send("Enable")
check("enable", "UpdateLookupTable" in send("ProcessKeyEvent", ord("n"), 0, 0))
check("single click", "CommitText" in send("CandidateClicked", 0, 1, 0))
send("Reset")
for key in "dit":
    send("ProcessKeyEvent", ord(key), 0, 0)
first = candidates()
send("PageDown")
second = candidates()
check("distinct next page", first and second and first[0] != second[0])
send("PageUp")
check("return first page", first and first == candidates())
send("PageDown")
second = candidates()
send("CandidateClicked", 0, 1, 0)
commits = [args[0][2] for name, args in events if name == "CommitText"]
check("page click matches visible text", second and commits == second[:1])
check("release does not repeat", "CommitText" not in send("ProcessKeyEvent", 32, 0, 1 << 30))
sys.exit(bool(failures))
PY
done
exit "$failed"
