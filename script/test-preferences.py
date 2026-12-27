#!/usr/bin/python3
"""Comprehensive UI & functional test suite for hkrime-setup (GTK4 + Libadwaita).

Run headless with:
    xvfb-run -a /usr/bin/python3 script/test-preferences.py
"""
import ast
import builtins
from importlib.machinery import SourceFileLoader
from importlib.util import module_from_spec, spec_from_loader
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
from unittest.mock import MagicMock, patch


def children(widget):
    yield widget
    child = widget.get_first_child()
    while child:
        yield from children(child)
        child = child.get_next_sibling()


def check_static_undefined_names(script_path: Path) -> None:
    """AST audit: fail on any undefined free-variable references in hkrime-setup.

    Catches latent NameError bugs inside infrequently-executed UI callbacks or
    background threads (e.g. calling an undefined helper in _on_sync_now).
    """
    source = script_path.read_text(encoding="utf-8")
    tree = ast.parse(source, filename=str(script_path))

    builtin_names = set(dir(builtins)) | {"__file__", "__name__", "__package__", "__spec__"}
    module_bindings: set[str] = set()

    def collect_targets(node: ast.AST, out: set[str]) -> None:
        if isinstance(node, ast.Name):
            out.add(node.id)
        elif isinstance(node, (ast.Tuple, ast.List)):
            for elt in node.elts:
                collect_targets(elt, out)
        elif isinstance(node, ast.Starred):
            collect_targets(node.value, out)

    def collect_scope_bindings(stmts: list[ast.stmt]) -> set[str]:
        bound: set[str] = set()
        for node in stmts:
            for sub in ast.walk(node):
                if sub is not node and isinstance(
                    sub, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef, ast.Lambda)
                ):
                    if not isinstance(sub, ast.Lambda):
                        bound.add(sub.name)
                    continue
                if isinstance(sub, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
                    bound.add(sub.name)
                elif isinstance(sub, (ast.Import, ast.ImportFrom)):
                    for alias in sub.names:
                        bound.add(alias.asname or alias.name.split(".")[0])
                elif isinstance(sub, ast.Assign):
                    for t in sub.targets:
                        collect_targets(t, bound)
                elif isinstance(sub, ast.AnnAssign):
                    collect_targets(sub.target, bound)
                elif isinstance(sub, ast.AugAssign):
                    collect_targets(sub.target, bound)
                elif isinstance(sub, (ast.For, ast.AsyncFor)):
                    collect_targets(sub.target, bound)
                elif isinstance(sub, (ast.With, ast.AsyncWith)):
                    for item in sub.items:
                        if item.optional_vars is not None:
                            collect_targets(item.optional_vars, bound)
                elif isinstance(sub, ast.ExceptHandler) and sub.name:
                    bound.add(sub.name)
                elif isinstance(sub, ast.NamedExpr):
                    bound.add(sub.target.id)
        return bound

    def collect_direct_bindings(stmts: list[ast.stmt]) -> set[str]:
        """Collect bindings in the current function/module scope without descending into nested defs."""
        bound: set[str] = set()

        def walk(n: ast.AST) -> None:
            if isinstance(n, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
                bound.add(n.name)
                return
            if isinstance(n, ast.Lambda):
                return
            if isinstance(n, (ast.Import, ast.ImportFrom)):
                for alias in n.names:
                    bound.add(alias.asname or alias.name.split(".")[0])
                return
            if isinstance(n, ast.Assign):
                for t in n.targets:
                    collect_targets(t, bound)
            elif isinstance(n, ast.AnnAssign):
                collect_targets(n.target, bound)
            elif isinstance(n, ast.AugAssign):
                collect_targets(n.target, bound)
            elif isinstance(n, (ast.For, ast.AsyncFor)):
                collect_targets(n.target, bound)
            elif isinstance(n, (ast.With, ast.AsyncWith)):
                for item in n.items:
                    if item.optional_vars is not None:
                        collect_targets(item.optional_vars, bound)
            elif isinstance(n, ast.ExceptHandler) and n.name:
                bound.add(n.name)
            elif isinstance(n, ast.NamedExpr):
                bound.add(n.target.id)
            elif isinstance(n, (ast.ListComp, ast.SetComp, ast.DictComp, ast.GeneratorExp)):
                # Comprehensions have their own scope; don't leak loop targets out.
                return
            for child in ast.iter_child_nodes(n):
                walk(child)

        for s in stmts:
            walk(s)
        return bound

    module_bindings = collect_direct_bindings(tree.body)
    errors: list[str] = []

    def check_node(node: ast.AST, env: set[str]) -> None:
        if isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef)):
            for d in node.decorator_list:
                check_node(d, env)
            for d in node.args.defaults:
                check_node(d, env)
            for d in node.args.kw_defaults:
                if d is not None:
                    check_node(d, env)
            local = set(env)
            for arg in (
                list(node.args.posonlyargs)
                + list(node.args.args)
                + list(node.args.kwonlyargs)
            ):
                local.add(arg.arg)
            if node.args.vararg:
                local.add(node.args.vararg.arg)
            if node.args.kwarg:
                local.add(node.args.kwarg.arg)
            local |= collect_direct_bindings(node.body)
            for stmt in node.body:
                check_node(stmt, local)
            return

        if isinstance(node, ast.ClassDef):
            for d in node.decorator_list:
                check_node(d, env)
            for b in node.bases:
                check_node(b, env)
            for kw in node.keywords:
                check_node(kw.value, env)
            class_env = set(env) | collect_direct_bindings(node.body)
            for stmt in node.body:
                check_node(stmt, class_env)
            return

        if isinstance(node, ast.Lambda):
            for d in node.args.defaults:
                check_node(d, env)
            local = set(env)
            for arg in (
                list(node.args.posonlyargs)
                + list(node.args.args)
                + list(node.args.kwonlyargs)
            ):
                local.add(arg.arg)
            if node.args.vararg:
                local.add(node.args.vararg.arg)
            if node.args.kwarg:
                local.add(node.args.kwarg.arg)
            check_node(node.body, local)
            return

        if isinstance(node, (ast.ListComp, ast.SetComp, ast.DictComp, ast.GeneratorExp)):
            comp_env = set(env)
            for gen in node.generators:
                check_node(gen.iter, comp_env)
                collect_targets(gen.target, comp_env)
                for cond in gen.ifs:
                    check_node(cond, comp_env)
            if isinstance(node, ast.DictComp):
                check_node(node.key, comp_env)
                check_node(node.value, comp_env)
            else:
                check_node(node.elt, comp_env)
            return

        if isinstance(node, ast.Name) and isinstance(node.ctx, ast.Load):
            if node.id not in env:
                errors.append(f"line {node.lineno}: undefined name '{node.id}'")
            return

        # Skip type annotations (not evaluated at runtime with `from __future__ import annotations`
        # or only evaluated for typing).
        if isinstance(node, ast.AnnAssign):
            if node.value is not None:
                check_node(node.value, env)
            return

        for child in ast.iter_child_nodes(node):
            check_node(child, env)

    top_env = builtin_names | module_bindings
    for stmt in tree.body:
        check_node(stmt, top_env)

    assert not errors, "Static undefined-name check failed in hkrime-setup:\n  " + "\n  ".join(errors)


def load_setup_module(root: Path):
    loader = SourceFileLoader("hkrime_setup_mod", str(root / "hkrime-setup"))
    setup = module_from_spec(spec_from_loader(loader.name, loader))
    with patch.object(sys, "dont_write_bytecode", True):
        loader.exec_module(setup)
    return setup


def pump_glib(GLib, duration_s: float = 0.05) -> None:
    ctx = GLib.MainContext.default()
    deadline = time.monotonic() + duration_s
    while time.monotonic() < deadline:
        while ctx.pending():
            ctx.iteration(False)
        time.sleep(0.005)


def test_config_and_dir_pointer(setup, temp_dir: Path) -> None:
    """Unit-test config.toml round-trip (including [sync] and quick_menu) and hkrime-dir.conf."""
    default_dir = setup.default_user_config_dir()
    assert setup.user_config_dir() == default_dir

    patch_in = {
        "input/traditional": True,
        "input/emoji": False,
        "input/kaomoji": True,
        "input/english_mix": False,
        "input/custom_phrase": True,
        "input/quick_menu": False,
        "peripheral/horizontal": False,
        "peripheral/inline_preedit": False,
        "peripheral/preedit_style": "preview",
        "peripheral/comment_mode": "always",
        "peripheral/color_scheme": "mac_light",
        "peripheral/color_mode": "dark",
        "sync/dir": str(temp_dir / "cloud-sync"),
        "sync/device_id": "linux-test-box",
    }
    setup.save_patch(patch_in)
    loaded = setup.load_patch()
    for k, v in patch_in.items():
        assert loaded.get(k) == v, f"load_patch mismatch for {k}: got {loaded.get(k)!r}, expected {v!r}"

    # Verify hkrime-dir.conf redirection and fallback
    custom_dir = temp_dir / "custom-hkrime-home"
    custom_dir.mkdir(parents=True, exist_ok=True)
    ptr = setup.user_dir_pointer_path()
    ptr.parent.mkdir(parents=True, exist_ok=True)
    ptr.write_text(str(custom_dir) + "\n", encoding="utf-8")
    assert setup.user_config_dir() == custom_dir
    ptr.unlink()
    assert setup.user_config_dir() == default_dir


def test_ui_end_to_end(root: Path, temp: str) -> None:
    os.environ.update(XDG_CONFIG_HOME=temp, GSETTINGS_BACKEND="memory", GTK_A11Y="none")
    schemas = root / "gnome-extension/hkrime-theme@hazukieq/schemas"
    subprocess.run(["glib-compile-schemas", "--targetdir", temp, schemas], check=True)

    setup = load_setup_module(root)
    Gtk, Gio, GLib = setup.Gtk, setup.Gio, setup.GLib

    # 1. Pure config & pointer tests
    test_config_and_dir_pointer(setup, Path(temp))

    # Clean config before UI launch so we test fresh defaults
    cfg = setup.config_toml_path()
    if cfg.exists():
        cfg.unlink()

    source = Gio.SettingsSchemaSource.new_from_directory(temp, None, False)
    schema = source.lookup(setup.EXT_SCHEMA_ID, False)
    settings = Gio.Settings.new_full(schema, None, None)

    app = setup.HkrimeSetupApp()
    app.set_flags(Gio.ApplicationFlags.NON_UNIQUE)
    app.register(None)

    def create_window():
        app.activate()
        return app.get_active_window()

    def select_toggle(parent, label):
        button = next(
            x for x in children(parent)
            if isinstance(x, Gtk.ToggleButton) and x.get_label() == label
        )
        button.set_active(True)
        return button

    def find_button(parent, label):
        return next(
            x for x in children(parent)
            if isinstance(x, Gtk.Button) and x.get_label() == label
        )

    def find_action_row(parent, title):
        return next(
            x for x in children(parent)
            if isinstance(x, setup.Adw.ActionRow) and x.get_title() == title
        )

    with patch.multiple(
        setup,
        open_theme_settings=lambda: settings,
        get_gnome_extension_state=lambda: "missing",
        disable_ibus_tweaker_ms_theme=lambda: None,
        disable_ibus_tweaker_orientation_lock=lambda: None,
        schema_request=lambda identifier=None: ("hakka", True, ""),
    ):
        win = create_window()
        toasts: list[str] = []
        orig_add_toast = win.add_toast

        def capture_toast(toast):
            toasts.append(toast.get_title())
            orig_add_toast(toast)

        win.add_toast = capture_toast

        # 2. Verify all 6 sidebar pages exist and switch cleanly
        expected_pages = ("input", "schemes", "popup", "colors", "resources", "about")
        assert tuple(win._page_rows.keys()) == expected_pages
        for page_key in expected_pages:
            win._nav.select_row(win._page_rows[page_key])
            assert win._stack.get_visible_child_name() == page_key

        # 3. About page -> Wiki detail view & back navigation
        win._nav.select_row(win._page_rows["about"])
        wiki_row = find_action_row(win._about_page, "使用文档 / Wiki")
        wiki_row.emit("activated")
        assert win._stack.get_visible_child_name() == "detail"
        assert win._detail_key == "__wiki__"
        assert win._page_title.get_title() == "使用文档 / Wiki"
        assert win._back.get_visible()
        win._back.emit("clicked")
        assert win._stack.get_visible_child_name() == "about"
        assert not win._back.get_visible()

        # 4. General page: TOML schemas, models, copy popover, input feature switches
        data = setup.user_config_dir()
        for folder in ("schemas", "models", "userdb"):
            (data / folder).mkdir(parents=True, exist_ok=True)
        (data / "schemas/hakka.toml").write_text(
            '[schema]\nid = "hakka"\nname = "高峰客语"\nversion = "2.0.0"\n'
            'description = "高峰客语测试"\n',
            encoding="utf-8",
        )
        (data / "schemas/rime_ice.toml").write_text(
            '[schema]\nid = "rime_ice"\nname = "雾凇拼音"\nversion = "1.0.0"\n',
            encoding="utf-8",
        )
        (data / "models/hakka.klm").write_bytes(b"x" * 2048)
        (data / "models/partial.klm.part").write_bytes(b"x" * 2048)
        win._refresh_general_info()
        assert [count.get_label() for _, count in win._counts] == ["2", "1"]
        for (button, _), expected in zip(
            win._counts, ({"高峰客语", "雾凇拼音"}, {"客语文法模型"})
        ):
            labels = [x for x in children(button.get_popover()) if isinstance(x, Gtk.Label)]
            assert expected <= {label.get_label() for label in labels}
            assert not any(label.get_selectable() for label in labels)
        copy = next(x for x in children(win._counts[0][0].get_popover()) if isinstance(x, Gtk.Button))
        with patch.object(Gtk.Button, "get_clipboard") as clipboard:
            copy.emit("clicked")
            clipboard.return_value.set.assert_called_once_with("hakka\nrime_ice")

        # Toggle input features including quick_menu and english_mix
        win._nav.select_row(win._page_rows["input"])
        select_toggle(win._general_page, "繁體")
        assert win._patch.get("input/traditional") is True
        for row_title, key in (
            ("中英混输", "input/english_mix"),
            ("快捷菜单", "input/quick_menu"),
            ("Emoji 联想", "input/emoji"),
        ):
            row = find_action_row(win._general_page, row_title)
            sw = row.get_activatable_widget()
            assert isinstance(sw, Gtk.Switch)
            assert sw.get_active() is True
            sw.set_active(False)
            assert win._patch.get(key) is False

        # 5. Directory switch & reset (without overwriting existing target files)
        custom_dir = Path(temp) / "relocated-hkrime"
        custom_dir.mkdir(parents=True, exist_ok=True)
        with patch.object(subprocess, "Popen") as popen:
            win._apply_user_dir_change(custom_dir)
            popen.assert_called_once_with(
                ["ibus", "restart"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
            )
        assert setup.user_config_dir() == custom_dir
        assert (custom_dir / "schemas/hakka.toml").is_file()
        assert win._reset_user_dir_btn.get_sensitive() is True
        assert str(custom_dir) in win._user_dir_row.get_subtitle()

        with patch.object(subprocess, "Popen") as popen:
            win._on_reset_user_dir(None)
            popen.assert_called_once_with(
                ["ibus", "restart"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
            )
        assert setup.user_config_dir() == setup.default_user_config_dir()
        assert win._reset_user_dir_btn.get_sensitive() is False

        # 6. Cross-device sync UI: guard against same dir, save [sync], invoke D-Bus SyncNow
        win._patch["sync/dir"] = str(setup.user_config_dir())
        toasts.clear()
        win._on_sync_now(None)
        assert any("不能与配置目录相同" in t for t in toasts), f"Expected guard toast, got {toasts}"

        sync_dir = Path(temp) / "syncthing-hkrime"
        sync_dir.mkdir(parents=True, exist_ok=True)
        win._patch["sync/dir"] = str(sync_dir)
        win._patch["sync/device_id"] = "linux-ci-box"
        setup.save_patch(win._patch)

        fake_bus = MagicMock()
        fake_res = MagicMock()
        fake_res.unpack.return_value = (True,)
        fake_bus.call_sync.return_value = fake_res
        toasts.clear()
        with patch.dict(os.environ, {"IBUS_ADDRESS": "unix:path=/tmp/fake-ibus"}):
            with patch.object(Gio.DBusConnection, "new_for_address_sync", return_value=fake_bus):
                win._on_sync_now(None)
                pump_glib(GLib, 0.15)
        fake_bus.call_sync.assert_called_once()
        call_args = fake_bus.call_sync.call_args[0]
        assert call_args[0] == "im.hkrime.Hkrime"
        assert call_args[3] == "SyncNow"
        assert call_args[4].unpack() == (str(sync_dir), "linux-ci-box")
        assert win._sync_now_btn.get_sensitive() is True
        assert any("跨设备词库同步完成" in t for t in toasts), f"Expected sync success toast, got {toasts}"

        # 7. Candidate page: page sizes 3..9 x horizontal/vertical + inline preedit
        page = win._candidate_page
        win._nav.select_row(win._page_rows["popup"])
        assert win._extension_link.get_visible()
        win._extension_link.emit("clicked")
        assert win._stack.get_visible_child_name() == "resources"
        win._nav.select_row(win._page_rows["popup"])

        spin = next(x for x in children(page) if isinstance(x, setup.Adw.SpinRow))
        for size in range(3, 10):
            spin.set_value(size)
            for label in ("横排", "竖排"):
                select_toggle(page, label)
                menu = next(x for x in children(win._preview) if x.has_css_class("sample-menu"))
                words = [
                    x for x in children(menu)
                    if isinstance(x, Gtk.Label) and x.get_label() != "yun"
                ]
                assert len(words) == size
                assert (menu.get_orientation() == Gtk.Orientation.HORIZONTAL) == (label == "横排")

        win._inline.set_active(False)
        assert win._patch["peripheral/inline_preedit"] is False
        assert win._apply.get_sensitive()

        # 8. Theme page: all built-in palettes x color modes
        theme = win._theme_page
        win._nav.select_row(win._page_rows["colors"])
        tiles = [x for x in children(theme) if x.has_css_class("theme-card")]
        assert len(tiles) == len(setup.HKRIME_THEMES)
        for mode, label in setup.COLOR_MODES:
            tiles[1].set_active(True)
            tiles[0].set_active(True)
            select_toggle(theme, label)
            assert settings.get_string("color-mode") == mode
            for button, (key, name, *_) in zip(tiles, setup.HKRIME_THEMES):
                button.set_active(True)
                assert sum(b.get_active() for b in tiles) == 1
                assert win._theme_name.get_label() == name
                assert settings.get_string("theme-id") == key
                assert win._mode_row.get_sensitive() == (key not in ("dark", "system"))
                assert setup.load_patch().get("peripheral/color_scheme") == key

        # 9. Apply & restart persists everything; reopening window restores sync & toggles
        with patch.object(subprocess, "Popen") as popen:
            win._apply.emit("clicked")
            popen.assert_called_once_with(["ibus", "restart"])
        assert setup.load_page_size() == 9
        persisted = setup.load_patch()
        assert persisted["sync/dir"] == str(sync_dir)
        assert persisted["sync/device_id"] == "linux-ci-box"
        assert persisted["input/quick_menu"] is False
        assert persisted["input/english_mix"] is False
        assert persisted["input/traditional"] is True
        win.destroy()

        # Re-open window to ensure [sync] & feature switches survive restart (regression test)
        win2 = setup.HkrimePreferencesWindow(app)
        assert win2._sync_dir_row.get_subtitle() == str(sync_dir)
        assert find_action_row(win2._general_page, "快捷菜单").get_activatable_widget().get_active() is False
        assert find_action_row(win2._general_page, "中英混输").get_activatable_widget().get_active() is False
        win2.destroy()


if __name__ == "__main__":
    repo_root = Path(__file__).resolve().parents[1]
    check_static_undefined_names(repo_root / "hkrime-setup")
    with tempfile.TemporaryDirectory() as tmp:
        test_ui_end_to_end(repo_root, tmp)
    print(
        "hkrime-setup tests passed: AST audit, TOML/sync persistence, "
        "6 pages + Wiki detail, user dir switch, D-Bus SyncNow, 14 layouts, 27 palette/mode combos."
    )
