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


def detail(key):
    def widgets(widget):
        yield widget
        child = widget.get_first_child()
        while child:
            yield from widgets(child)
            child = child.get_next_sibling()
    win._schema_widgets[list(rows).index(key)].emit("activated")
    assert win._stack.get_visible_child_name() == "detail"
    return {w.get_title(): w for w in widgets(win._detail)
            if isinstance(w, (setup["Adw"].SwitchRow, setup["Adw"].ComboRow))}


def probe_table():
    assert select("wubi86") == ("wubi86", False, False)
    events = []
    token = bus.signal_subscribe(None, "org.freedesktop.IBus.Engine", None, path, None,
        Gio.DBusSignalFlags.NONE, lambda *args: events.append((args[4], args[5].unpack())))
    for char in "aaad":
        events.clear()
        call(path, "Engine", "ProcessKeyEvent", GLib.Variant("(uuu)", (ord(char), 0, 0)))
        settle()
        if char == "a":
            candidates = [item[2].split()[0] for name, args in events if name == "UpdateLookupTable"
                          for item in args[0][7] if item[2].strip()]
    commits = [args[0][2] for name, args in events if name == "CommitText"]
    if stage == 2:
        assert candidates == ["工"], candidates
    else:
        assert "工期" in candidates, candidates
    assert commits == (["工期"], ["工"], [])[stage - 1], commits
    if stage == 3:
        assert any(name == "UpdateLookupTable" and args[0][7][0][2].startswith("工期")
                   for name, args in events)
    config = setup["read_mapping"](setup["user_rime_dir"]() / "wubi86.custom.yaml")
    assert config["patch"]["menu/page_size"] == 5
    call(path, "Engine", "Reset")
    bus.signal_unsubscribe(token)
    controls = detail("wubi86")
    auto = controls["满码自动上屏（顶功）"]
    completion = controls["编码补全提示"]
    length = controls["最大码长"]
    print("TABLE", stage, candidates, commits)
    assert auto.get_active() == (stage == 1)
    assert completion.get_active() == (stage != 2)
    assert length.get_selected() == (3, 2, 0)[stage - 1]
    if stage != 3:
        auto.set_active(False)
        completion.set_active(stage == 2)
        length.set_selected(2 if stage == 1 else 0)
    win._back.emit("clicked")


if stage == 1:
    assert state == ("hakka", True, False), state
    assert select("rime_ice") == ("rime_ice", True, False)
    assert select("double_pinyin_flypy") == ("double_pinyin_flypy", True, False)
    assert select("stroke") == ("stroke", False, False)
    assert select("hakka") == state
    for key in rows:
        controls = detail(key)
        assert len(controls) == {"hakka": 3, "double_pinyin_flypy": 2, "rime_ice": 2}.get(key, 4)
        if key == "hakka":
            grammar = controls["整句语法模型"]
            neural = controls["使用普通话神经底座"]
            assert grammar.get_active() and not neural.get_active()
            assert neural.get_sensitive() == setup["resource_ready"](setup["user_rime_dir"]() / "models/hkrime_bilingual_lm.bin")
            grammar.set_active(False)
            neural.set_active(True)
        if key == "stroke":
            controls["启用方案"].set_active(False)
            assert not rows[key][2].get_active()
        win._back.emit("clicked")
        assert win._stack.get_visible_child_name() == "schemes"
    probe_table()
    assert select("hakka") == state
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
    probe_table()
    select("rime_ice")
    rows["stroke"][2].set_active(True)
    save()
else:
    probe_table()
    assert select("stroke") == ("stroke", False, False)
    assert select("hakka") == ("hakka", False, True)
    assert call(path, "Engine", "ProcessKeyEvent", GLib.Variant("(uuu)", (ord("n"), 0, 0))) == (True,)
win.destroy()
print("PASS", stage, state)
