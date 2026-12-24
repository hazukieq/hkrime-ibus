#!/usr/bin/python3
"""Run with xvfb-run -a script/test-preferences.py from a GTK4 desktop build."""
import os
from pathlib import Path
from importlib.machinery import SourceFileLoader
from importlib.util import module_from_spec, spec_from_loader
import subprocess
import sys
import tempfile
from unittest.mock import patch


def children(widget):
    yield widget
    child = widget.get_first_child()
    while child:
        yield from children(child)
        child = child.get_next_sibling()


def check(root, temp):
    os.environ.update(XDG_CONFIG_HOME=temp, GSETTINGS_BACKEND="memory", GTK_A11Y="none")
    schemas = root / "gnome-extension/hkrime-theme@hazukieq/schemas"
    subprocess.run(["glib-compile-schemas", "--targetdir", temp, schemas], check=True)
    loader = SourceFileLoader("setup", str(root / "ibus-setup-hkrime"))
    setup = module_from_spec(spec_from_loader(loader.name, loader))
    with patch.object(sys, "dont_write_bytecode", True):
        loader.exec_module(setup)
    Gtk, Gio = setup.Gtk, setup.Gio
    source = Gio.SettingsSchemaSource.new_from_directory(temp, None, False)
    schema = source.lookup(setup.EXT_SCHEMA_ID, False)
    settings = Gio.Settings.new_full(schema, None, None)
    app = setup.RimeSetupApp()
    app.set_flags(Gio.ApplicationFlags.NON_UNIQUE)
    app.register(None)
    # Never contact Shell or change ibus-tweaker on the host.
    with patch.multiple(setup, open_theme_settings=lambda: settings,
                        get_gnome_extension_state=lambda: "missing",
                        disable_ibus_tweaker_ms_theme=lambda: None,
                        disable_ibus_tweaker_orientation_lock=lambda: None):
        app.activate()
        win = app.get_active_window()
        page = win._candidate_page
        theme = win._theme_page

        data = setup.user_rime_dir()
        for folder in ("schemas", "models"):
            (data / folder).mkdir(parents=True, exist_ok=True)
        (data / "schemas/hakka.schema.yaml").write_text(
            "schema: {schema_id: hakka, name: 高峰客语, version: '2.0.0'}")
        (data / "schemas/extra.schema.yaml").write_text("schema: [")
        (data / "models/hakka.klm").write_bytes(b"x" * 1024)
        (data / "models/partial.klm.part").write_bytes(b"x")
        win._refresh_general_info()
        assert [count.get_label() for _, count in win._counts] == ["2", "1"]
        for (button, _), expected in zip(win._counts, ({"高峰客语", "2.0.0", "extra"}, {"高峰客语语法模型"})):
            labels = [x for x in children(button.get_popover()) if isinstance(x, Gtk.Label)]
            assert expected <= {label.get_label() for label in labels}
            assert not any(label.get_selectable() for label in labels)
        copy = next(x for x in children(win._counts[0][0].get_popover()) if isinstance(x, Gtk.Button))
        with patch.object(Gtk.Button, "get_clipboard") as clipboard:
            copy.emit("clicked")
            clipboard.return_value.set.assert_called_once_with("extra\nhakka")

        def select(parent, label):
            button = next(x for x in children(parent)
                          if isinstance(x, Gtk.ToggleButton) and x.get_label() == label)
            button.set_active(True)

        assert win._extension_link.get_visible()
        win._extension_link.emit("clicked")
        assert win._stack.get_visible_child_name() == "resources"
        spin = next(x for x in children(page) if isinstance(x, setup.Adw.SpinRow))
        for size in range(3, 11):
            spin.set_value(size)
            for label in ("横排", "竖排"):
                select(page, label)
                menu = next(x for x in children(win._preview) if x.has_css_class("sample-menu"))
                words = [x for x in children(menu) if isinstance(x, Gtk.Label)
                         and x.get_label() != "yun"]
                assert len(words) == size
                assert (menu.get_orientation() == Gtk.Orientation.HORIZONTAL) == (label == "横排")

        select(page, "输入编码")
        select(page, "插入位置")
        assert any(isinstance(x, Gtk.Label) and x.get_label() == "yun"
                   and x.has_css_class("inline-text") for x in children(page))
        win._inline.set_active(False)
        assert not win._patch["style/inline_preedit"]
        assert win._apply.get_sensitive()

        tiles = [x for x in children(theme) if x.has_css_class("theme-card")]
        assert len(tiles) == len(setup.HKRIME_THEMES)
        for mode, label in setup.COLOR_MODES:
            tiles[1].set_active(True)
            tiles[0].set_active(True)
            select(theme, label)
            assert settings.get_string("color-mode") == mode
            for button, (key, name, *_) in zip(tiles, setup.HKRIME_THEMES):
                button.set_active(True)
                assert sum(b.get_active() for b in tiles) == 1
                assert win._theme_name.get_label() == name
                assert settings.get_string("theme-id") == key
                assert win._mode_row.get_sensitive() == (key not in ("dark", "system"))
                assert setup.load_patch() == ({} if key == "system" else {"style/color_scheme": key})

        with patch.object(subprocess, "Popen") as popen:
            win._apply.emit("clicked")
            popen.assert_called_once_with(["ibus", "restart"])
        assert setup.load_page_size() == 10
        assert setup.load_patch() == win._patch
        win.destroy()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        check(Path(__file__).resolve().parents[1], tmp)
    print("Preferences passed: 16 layouts, 27 palette/mode combinations, isolated saves.")
