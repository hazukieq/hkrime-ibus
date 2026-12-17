"""Private engine exercise. Run through test-schemas.sh only."""
import os
import runpy
import sys
import time
from unittest.mock import patch
from gi.repository import Gio, GLib

assert os.environ["IBUS_ADDRESS"] == "unix:path=" + os.environ["HOME"] + "/ibus"
stage = int(sys.argv[1])
setup = runpy.run_path("ibus-setup-rime", run_name="setup")
bus = Gio.DBusConnection.new_for_address_sync(
    os.environ["IBUS_ADDRESS"],
    Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION,
    None, None)


def call(path, interface, name, args=None):
    return bus.call_sync("im.rime.Rime", path, "org.freedesktop.IBus." + interface,
                         name, args, None, Gio.DBusCallFlags.NONE, 5000, None).unpack()


for attempt in range(100):
    try:
        path, = call("/org/freedesktop/IBus/Factory", "Factory", "CreateEngine",
                     GLib.Variant("(s)", ("rime",)))
        break
    except GLib.Error:
        time.sleep(.1)
else:
    raise RuntimeError("IBus engine did not start")
call(path, "Engine", "FocusIn")
request = setup["schema_request"]
for attempt in range(300):
    try:
        state = request()
        break
    except GLib.Error:
        time.sleep(.1)
else:
    raise RuntimeError("Maintenance did not finish")

app = setup["RimeSetupApp"]()
app.register(None)
app.activate()
win = app.get_active_window()


def settle():
    for _ in range(500):
        while GLib.MainContext.default().iteration(False):
            pass
        if not win._schema_pending:
            return
        time.sleep(.01)
    raise RuntimeError("No UI response")


win._nav.select_row(win._page_rows["schemes"])
settle()
rows = win._schema_rows
assert win._active_schema == ("rime_ice" if stage == 3 else "hakka"), state
assert not rows[win._active_schema][2].get_sensitive()
assert setup["load_page_size"]() == 5


def select(key):
    assert rows[key][1].get_sensitive()
    rows[key][1].emit("clicked")
    settle()
    assert win._active_schema == key
    return request()


def save():
    with patch("subprocess.Popen") as restart:
        win._apply.emit("clicked")
        for _ in range(200):
            if restart.called:
                break
            settle()
            time.sleep(.01)
        restart.assert_called_once_with(["ibus", "restart"])


if stage == 1:
    assert state == ("hakka", True, False)
    assert select("rime_ice") == ("rime_ice", True, False)
    assert select("double_pinyin_flypy") == ("double_pinyin_flypy", True, False)
    assert select("stroke") == ("stroke", False, False)
    assert select("hakka") == state
    rows["stroke"][2].set_active(False)
    def switches(widget):
        if isinstance(widget, setup["Adw"].SwitchRow):
            yield widget
        child = widget.get_first_child()
        while child:
            yield from switches(child)
            child = child.get_next_sibling()

    for key, row in zip(rows, win._schema_widgets):
        settings = list(switches(row))
        assert len(settings) == {"hakka": 2, "double_pinyin_flypy": 1, "rime_ice": 1}.get(key, 0)
        if key == "hakka":
            row.set_expanded(True)
            grammar, neural = settings
            assert grammar.get_active() and not neural.get_active()
            assert neural.get_sensitive() == setup["resource_ready"](setup["user_rime_dir"]() / "models/hkrime_bilingual_lm.bin")
            grammar.set_active(False)
            neural.set_active(True)
    save()
elif stage == 2:
    assert state == ("hakka", False, True), state
    assert not rows["stroke"][2].get_active()
    try:
        request("stroke")
    except GLib.Error as error:
        assert error.matches(Gio.io_error_quark(), Gio.IOErrorEnum.NOT_FOUND), error
    else:
        raise AssertionError("disabled schema accepted")
    assert select("rime_ice") == ("rime_ice", True, False)
    assert select("hakka") == state
    assert select("rime_ice") == ("rime_ice", True, False)
    rows["stroke"][2].set_active(True)
    save()
else:
    assert select("stroke") == ("stroke", False, False)
    assert select("hakka") == ("hakka", False, True)
    assert call(path, "Engine", "ProcessKeyEvent", GLib.Variant("(uuu)", (ord("n"), 0, 0))) == (True,)
win.destroy()
print("PASS", stage, state)
