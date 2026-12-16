<p align="center">
  <img src="assets/poster.jpg" alt="hkrime-ibus desktop banner" width="100%" />
</p>

<h1 align="center">hkrime-ibus</h1>

<p align="center">
  <b>Linux IBus Desktop Frontend for hkrime</b><br/>
  Custom statically-linked <code>librime</code> (v2 declarative schemas · KenLM &amp; NeuralLM) · GTK4/Libadwaita Preferences · macOS-inspired GNOME Shell Candidate Theme
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-GPLv3--or--later-blue.svg" alt="License: GPLv3-or-later" /></a>
  <img src="https://img.shields.io/badge/Desktop-GNOME%2045--48%20%2F%20Wayland-4A86CF.svg" alt="GNOME 45-48 / Wayland" />
  <img src="https://img.shields.io/badge/UI-GTK4%20%2B%20Libadwaita-3584E4.svg" alt="GTK4 + Libadwaita" />
  <img src="https://img.shields.io/badge/Engine-librime%201.17.0%20(custom)-2E7D64.svg" alt="librime 1.17.0 custom" />
</p>

---

## Introduction / 项目简介

**hkrime-ibus** is the Linux IBus desktop frontend derived from upstream [`rime/ibus-rime`](https://github.com/rime/ibus-rime), tailored for the **hkrime** input method ecosystem (supporting Hakka dialects, Mandarin, Double Pinyin, Wubi, Stroke, and arbitrary Rime v2 declarative schemas).

Instead of depending on a system `librime.so` or LevelDB, `hkrime-ibus` statically links the customized `hkrime` `librime 1.17.0` engine—bringing Android `hkrime`'s full decoding pipeline, KenLM + INT8 NeuralLM sentence rescoring, binary userdb, and `ThemeTokens` color palettes directly to the Linux GNOME desktop.

### Key Features / 核心特性

- **Statically-Linked Custom `librime` Engine**：内置 `hkrime` 定制版 `librime 1.17.0`（零外部 `librime.so` / `libleveldb.so` 依赖），原生支持 v2 声明式方案编译、ONCT 音位槽解码器、高性能二进制用户词库（`BinaryUserDb`）、KenLM 语法模型与端侧 INT8 神经句级精排（`NeuralLmEngine` + Continuous Cache）。
- **Native GTK4 / Libadwaita Preferences (`ibus-setup-rime`)**：原生 GNOME 风格首选项应用，同时接入 **GNOME 设置 → 键盘 → 输入源 → 首选项** 与顶栏 IBus 托盘菜单，支持一键切换繁体输出、Emoji/颜文字联想、自定义短语、KenLM 语法、每页候选词数量（3–10）、横/竖排与行内预编辑样式。
- **macOS-Inspired GNOME Shell Theme Extension (`hkrime-theme@hazukieq`)**：完整移植 Android 端 `ThemeTokens` 的 8 套内置主题（苹果浅色 / 苹果深色 / 暖纸护眼 / 樱花浅粉 / 抹茶青绿 / 经典白蓝 / GitHub / MD3 主题色）及 HSL 深色自动派生，支持实时热切换、隐藏空翻页栏、以及面向 GNOME Wayland 的工作区迟滞防抖定位。
- **Isolated User Data Directory**：独立使用 `~/.config/ibus/hkrime`（遵循 `XDG_CONFIG_HOME`），与系统原版 `ibus-rime` 数据互不干扰。

---

## Build & Installation / 构建与安装

### Build Dependencies

- `cmake >= 3.18`、`pkg-config`、C++17 compiler
- `libibus-1.0` (development package)
- `libnotify` (development package)
- `glog`、`yaml-cpp`、`marisa`、`opencc`、`boost_regex` (development packages)
- `hkrime` customized `rime-jni` source tree (passed via `-DHKRIME_JNI_DIR=...`)

### Runtime Dependencies

- `ibus`、`libibus-1.0`、`libnotify`
- `python3`、`python3-gi`、`python3-yaml`、`gir1.2-gtk-4.0`、`gir1.2-adw-1` (for `ibus-setup-rime`)
- `gnome-shell` 45–48 (optional, for the `hkrime-theme@hazukieq` candidate popup theme extension)

### Build & Install

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release \
  -DHKRIME_JNI_DIR=/path/to/rime-jni \
  -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j"$(nproc)"
sudo cmake --install build
sudo ibus write-cache --system
```

Install the optional GNOME Shell candidate popup theme extension:

```bash
EXT_DST="$HOME/.local/share/gnome-shell/extensions/hkrime-theme@hazukieq"
mkdir -p "$EXT_DST"
cp -r gnome-extension/hkrime-theme@hazukieq/* "$EXT_DST/"
glib-compile-schemas "$EXT_DST/schemas/"
gnome-extensions enable hkrime-theme@hazukieq
```

Restart IBus after installation:

```bash
ibus restart
```

> **User data directory**: place your v2 `schemas/`, `dicts/`, `models/`, `opencc/`, and `default.yaml` under `~/.config/ibus/hkrime/`.

---

## Upstream & Credits / 上游与致谢

This project is built upon the upstream **Rime** and **ibus-rime** ecosystem:

- **Rime Project Home**: [rime.im](https://rime.im)
- **Upstream `ibus-rime`**: https://github.com/rime/ibus-rime (Author: GONG Chen)
- **Upstream `librime`**: https://github.com/rime/librime
- **Rime with IBus Wiki**: https://github.com/rime/home/wiki/RimeWithIBus
- **License**: [GPLv3-or-later](LICENSE)

---

## Citation / 引用

If you use **hkrime-ibus** or its customized desktop engine / GNOME candidate theming workflow in your research, dialect input tooling, or derived projects, please cite:

```bibtex
@software{hazukieq_hkrime_ibus_2026,
  author       = {hazukieq},
  title        = {{hkrime-ibus}: Linux IBus Desktop Frontend for hkrime},
  year         = {2026},
  url          = {https://github.com/hazukieq/hkrime-ibus},
  license      = {GPL-3.0-or-later},
  note         = {Based on upstream rime/ibus-rime and customized librime 1.17.0}
}
```
