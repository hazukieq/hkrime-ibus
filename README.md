<p align="center">
  <img src="assets/poster.jpg" alt="hkrime-ibus desktop banner" width="100%" />
</p>

<h1 align="center">hkrime-ibus</h1>

<p align="center">
  <b>Official Linux Desktop (IBus / GNOME) Adaptation of <a href="https://github.com/hazukieq/hkrime">hkrime</a></b><br/>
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

**hkrime-ibus** is the official **Linux desktop adaptation** of [**hkrime**](https://github.com/hazukieq/hkrime) (derived from upstream [`rime/ibus-rime`](https://github.com/rime/ibus-rime)), bringing the complete **hkrime** input method ecosystem—supporting Hakka dialects, Mandarin, Double Pinyin, Wubi, Stroke, and arbitrary Rime v2 declarative schemas—to Linux / GNOME desktops.

Instead of depending on a system `librime.so` or LevelDB, `hkrime-ibus` statically links the customized [`hkrime`](https://github.com/hazukieq/hkrime) `librime 1.17.0` engine—bringing Android `hkrime`'s full decoding pipeline, KenLM + INT8 NeuralLM sentence rescoring, binary userdb, and `ThemeTokens` color palettes directly to the Linux GNOME desktop.

### Key Features / 核心特性

- **Statically-Linked Custom `librime` Engine**：内置 `hkrime` 定制版 `librime 1.17.0`（零外部 `librime.so` / `libleveldb.so` 依赖），原生支持 v2 声明式方案编译、ONCT 音位槽解码器、高性能二进制用户词库（`BinaryUserDb`）、KenLM 语法模型与端侧 INT8 神经句级精排（`NeuralLmEngine` + Continuous Cache）。
- **Native GTK4 / Libadwaita Preferences (`ibus-setup-rime`)**：macOS 风格侧栏首选项，使用 GTK4 和 Libadwaita 构建，同时接入 **GNOME 设置 → 键盘 → 输入源 → 首选项** 与顶栏 IBus 托盘菜单，支持一键切换繁体输出、Emoji/颜文字联想、自定义短语、KenLM 语法、每页候选词数量（3–10）、横/竖排与行内预编辑样式。
- **macOS-Inspired GNOME Shell Theme Extension (`hkrime-theme@hazukieq`)**：完整移植 Android 端 `ThemeTokens` 的 8 套内置主题（苹果浅色 / 苹果深色 / 暖纸护眼 / 樱花浅粉 / 抹茶青绿 / 经典白蓝 / GitHub / MD3 主题色）及配套深色方案，支持实时热切换、隐藏空翻页栏、以及根据光标所在工作区与候选窗实际高度自动选择上下位置。
- **桌面通知**：部署和同步在 800 毫秒内结束时只通知结果。耗时较长时先显示更新提示，完成后替换为结果。通知通过会话 D-Bus 异步发送。
- **方案管理**　在「方案」页点「使用」即可切换已启用的方案。启停方案或更改模型后，点「应用并重启 IBus」。若要停用当前方案，请先切换到其他方案。支持整句的音码和双拼方案可分别设置语法模型，未单独设置时沿用原来的全局选项。高峰客语还可使用普通话神经底座，两个底座的学习记录分开保存。此选项需要本地双语神经模型，公开下载包只提供 KenLM。点击方案行进入详情，可查看方案标识、词库和输入说明。码表方案可设置满码自动上屏、编码补全和最大码长，改动保存在对应的 `<方案标识>.custom.yaml`。安装高峰客语、雾凇拼音、小鹤双拼、五笔 86 和笔画后，可用 `xvfb-run -a script/test-schemas.sh` 在独立 IBus 环境验证切换和重启。
- **候选窗与焦点**：在「候选窗」页预览横竖排、每页数量与配色。主题单独保存，输入设置需点击「应用并重启 IBus」。输入框失焦时取消未上屏的组合，重新聚焦后从空状态开始。安装高峰客语方案并完成构建后，可运行 `script/test-focus.sh` 在独立 D-Bus 中测试 `build-hkrime/ibus-engine-rime`。
- **Isolated User Data Directory**：独立使用 `~/.config/ibus/hkrime`（遵循 `XDG_CONFIG_HOME`），与系统原版 `ibus-rime` 数据互不干扰。

---

## Build & Installation / 构建与安装

### Quick Install via `.deb` (Ubuntu 24.04 amd64)

Download `hkrime-ibus_*_ubuntu24.04_amd64.deb` from [GitHub Releases](https://github.com/hazukieq/hkrime-ibus/releases), then install:

```bash
sudo apt install ./hkrime-ibus_*_ubuntu24.04_amd64.deb
gnome-extensions enable hkrime-theme@hazukieq   # optional: macOS-style candidate theme
ibus restart
```

Then open **首选项 (`ibus-setup-rime`) → 引导** to:
1. **一键部署内置方案**：离线解压内置的「高峰客语 (`hakka`)」与「雾凇拼音 (`rime_ice`)」方案、词典及 OpenCC 滤镜至 `~/.config/ibus/hkrime/`；
2. **下载公开语法模型**：按需下载并 SHA-256 校验公开版 KenLM 模型（`hakka.klm`、`zh-hans.klm`，不含任何个人语料或私密权重）。

> The `.deb` package bundles `ibus-engine-rime`, `ibus-setup-rime`, built-in `hakka` & `rime_ice` schemas (`/usr/share/hkrime-ibus/hkrime-builtin-schemas.tar.xz`), desktop/icon integration, and the system-wide GNOME Shell extension `hkrime-theme@hazukieq`.

### Build Dependencies

- `cmake >= 3.18`、`pkg-config`、C++17 compiler
- `libibus-1.0` (development package)
- `glog`、`yaml-cpp`、`marisa`、`opencc`、`boost_regex` (development packages)
- `hkrime` customized `rime-jni` source tree (passed via `-DHKRIME_JNI_DIR=...`)

### Runtime Dependencies

- `ibus`、`libibus-1.0`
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

## Related Projects & References / 关联项目与引用参考

### Project Ecosystem / 关联项目

- **Android Main Repo (`hkrime`)**: https://github.com/hazukieq/hkrime — Android 输入法本体与方案生态（本仓库为 `hkrime` 的 Linux 桌面端 IBus / GNOME 适配）
- **Hakka Dialect Digitalization**: https://github.com/hazukieq/Yulin-gaofeng-hakka — 广西玉林高峰镇客家方言数字化整理参考

### Upstream & Open-Source References / 上游与开源参考

- **Rime Project Home**: [rime.im](https://rime.im)
- **Upstream `ibus-rime`**: https://github.com/rime/ibus-rime (Author: GONG Chen) — IBus frontend foundation
- **Upstream `librime`**: https://github.com/rime/librime — Core Rime input method engine
- **Rime with IBus Wiki**: https://github.com/rime/home/wiki/RimeWithIBus
- **IBus (Intelligent Input Bus)**: https://github.com/ibus/ibus — Linux input method framework & `IBusPropType` specification
- **GNOME Shell & Libadwaita**: [GNOME Human Interface Guidelines](https://developer.gnome.org/hig/) · [GNOME Shell `ibusCandidatePopup`](https://gitlab.gnome.org/GNOME/gnome-shell) · [Libadwaita](https://gnome.pages.gitlab.gnome.org/libadwaita/)
- **OpenCC**: https://github.com/BYVoid/OpenCC — Simplified/Traditional Chinese & Emoji/Kaomoji conversion
- **Rime Ice (`rime-ice`)**: https://github.com/iDvel/rime-ice — Mandarin lexicon & dictionary reference

### Academic References / 学术参考

- **Dialect & Phonology**：广西大学硕士学位论文《玉林市高峰镇客家方言研究》、《廣韻》、Ferguson (1959) *Diglossia*。
- **Decoding & Language Models**：
  - Chen, Z. & Lee, K.-F. (2000). *A New Statistical Approach to Chinese Pinyin Input*. ACL 2000.
  - Heafield, K. (2011). *KenLM: Faster and Smaller Language Model Queries*. WMT 2011.
  - Heafield, K. et al. (2013). *Scalable Modified Kneser-Ney Language Model Estimation*. ACL 2013.
  - Cho, K. et al. (2014). *Learning Phrase Representations using RNN Encoder–Decoder for Statistical Machine Translation* (GRU). EMNLP 2014.
  - Devlin, J. et al. (2014). *Fast and Robust Neural Network Joint Models for Statistical Machine Translation* (Self-Normalization). ACL 2014.
  - Grave, E., Joulin, A. & Usunier, N. (2017). *Improving Neural Language Models with a Continuous Cache*. ICLR 2017.
- **Authorship & Attribution**：应用图标所有者与高峰客语输入方案（`hakka`）作者为 **叶月绘梨依**。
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
