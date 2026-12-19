<p align="center">
  <img src="assets/poster.jpg" alt="hkrime-ibus desktop banner" width="100%" />
</p>

<h1 align="center">hkrime-ibus</h1>

<p align="center">
  <b>Official Linux Desktop (IBus / GNOME) Adaptation of <a href="https://github.com/hazukieq/hkrime">hkrime</a></b><br/>
  Zero-dependency C++17 <a href="https://github.com/hazukieq/hkrime-core"><code>hkrime-core</code></a> (Native TOML · HKDC/HKUD v3 · KenLM &amp; INT8 NeuralLM) · GTK4/Libadwaita Preferences · GNOME Shell Candidate Theme
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-GPLv3--or--later-blue.svg" alt="License: GPLv3-or-later" /></a>
  <img src="https://img.shields.io/badge/Desktop-GNOME%2045--48%20%2F%20Wayland-4A86CF.svg" alt="GNOME 45-48 / Wayland" />
  <img src="https://img.shields.io/badge/UI-GTK4%20%2B%20Libadwaita-3584E4.svg" alt="GTK4 + Libadwaita" />
  <img src="https://img.shields.io/badge/Engine-hkrime--core%20(Zero--YAML)-2E7D64.svg" alt="hkrime-core Zero-YAML" />
</p>

---

## Introduction / 项目简介

**hkrime-ibus** is the official **Linux desktop adaptation** of [**hkrime**](https://github.com/hazukieq/hkrime) (derived from upstream [`rime/ibus-rime`](https://github.com/rime/ibus-rime)), bringing the complete **hkrime** input method ecosystem—supporting Hakka dialects, Mandarin, Double Pinyin, Wubi, Stroke, and arbitrary native TOML schemas—to Linux / GNOME desktops.

Powered directly by the zero-dependency C++17 [**`hkrime-core`**](https://github.com/hazukieq/hkrime-core) engine, `hkrime-ibus` has completely eliminated legacy `librime`, `yaml-cpp`, `python3-yaml`, `OpenCC`, `LevelDB`, `Boost`, `marisa`, and `glog` dependencies. All schemas, dictionaries, scoring profiles, and desktop preferences use pure **TOML** (`schemas/*.toml`, `scoring_profile.toml`, `config.toml`, `state.toml`) and minimal **TSV** (`dicts/*.tsv`, `conv/*.tsv`, `assoc/*.tsv`).

### Key Features / 核心特性

- **Zero-Dependency [`hkrime-core`](https://github.com/hazukieq/hkrime-core) Engine (Zero YAML, HKDC/HKUD v3)**：静态内嵌纯 C++17 `hkrime-core` 引擎（运行时仅依赖 `libibus-1.0` 与系统 GLib/libc），原生支持声明式 `schemas/*.toml`、无损全量 `.tsv` 自动增量编译零拷贝 CSR 音节 ID Trie 词典 `build/*.hkdict`（HKDC v3，自动检测旧版重建）、Bayesian Dirichlet-Multinomial 惰性指数衰减原子用户词库 `userdb/*.hkudb`（HKUD v3，兼容旧版自动迁移）、`scoring_profile.toml` 统一 `ScoreBreakdown` 评分、短词组合/长句分层后验门控、原生繁简/Emoji/颜文字表、KenLM 统计语法模型与端侧 INT8 GRU 神经句级精排（`NeuralLmEngine` + Continuous Cache）。
- **Native GTK4 / Libadwaita Preferences (`ibus-setup-rime`)**：基于 GTK4 + Libadwaita 与 Python 标准库 `tomllib` 构建（零 `python3-yaml` 依赖），同时接入 **GNOME 设置 → 键盘 → 输入源 → 首选项** 与顶栏 IBus 托盘菜单，所有偏好统一写入 `~/.config/ibus/hkrime/config.toml` 与 `state.toml`。
- **桌面端 `layouts` 三级适配与自动过滤**：自动读取方案 `[schema].layouts`，对仅限触屏非 26 键的音码方案（如 `9key` / `12key` / `number`）在引擎与首选项中强制灰显禁用；对非 26 键但具备可打印 ASCII 键位的码表方案（如五笔画 `h/s/p/n/z`）标注为「勉强可用」并允许物理键输入。
- **macOS-Inspired GNOME Shell Theme Extension (`hkrime-theme@hazukieq`)**：完整移植 Android 端 `ThemeTokens` 配色方案与配套深色模式，支持实时热切换、隐藏空翻页栏，以及根据光标工作区与候选窗高度自动调整弹出位置。
- **方案管理与桌面通知**：在「方案」页可一键切换已启用方案、按方案单独开关 KenLM 语法模型或普通话神经底座、或配置码表顶功/补全/最大码长（保存至 `config.toml` 的 `[schemas.<id>]` 区块）；部署与同步通知通过会话 D-Bus 异步发送。
- **Isolated User Data Directory**：独立使用 `~/.config/ibus/hkrime`（遵循 `XDG_CONFIG_HOME`），与系统其他输入法互不干扰。

---

## Build & Installation / 构建与安装

### Quick Install via `.deb` (Ubuntu 24.04 amd64)

Download `hkrime-ibus_*_ubuntu24.04_amd64.deb` from [GitHub Releases](https://github.com/hazukieq/hkrime-ibus/releases), then install:

```bash
sudo apt install ./hkrime-ibus_*_ubuntu24.04_amd64.deb
gnome-extensions enable hkrime-theme@hazukieq   # optional: candidate popup theme
ibus restart
```

Then open **首选项 (`ibus-setup-rime`) → 引导** to:
1. **一键部署内置方案**：离线解压内置的「高峰客语 (`hakka.toml`)」与「雾凇拼音 (`rime_ice.toml`)」方案、TSV 词典及繁简/联想表至 `~/.config/ibus/hkrime/`；
2. **下载公开语法模型**：按需下载并 SHA-256 校验公开版 KenLM 模型（`hakka.klm`、`zh-hans.klm`，不含任何个人语料或私密权重）。

> The `.deb` package bundles `ibus-engine-rime`, `ibus-setup-rime`, built-in `hakka` & `rime_ice` schemas (`/usr/share/hkrime-ibus/hkrime-builtin-schemas.tar.xz`), desktop/icon integration, and the system-wide GNOME Shell extension `hkrime-theme@hazukieq`.

### Build Dependencies

- `cmake >= 3.18`、`pkg-config`、C++17 compiler
- `libibus-1.0` (development package)
- [`hkrime-core`](https://github.com/hazukieq/hkrime-core) source tree (passed via `-DHKRIME_CORE_DIR=...`)

### Runtime Dependencies

- `ibus`、`libibus-1.0`
- `python3`（>= 3.11，使用标准库 `tomllib`）、`python3-gi`、`gir1.2-gtk-4.0`、`gir1.2-adw-1`（for `ibus-setup-rime`）
- `gnome-shell` 45–48（optional, for `hkrime-theme@hazukieq`）

### Build & Install

```bash
cmake -S . -B build-core -DHKRIME_USE_CORE=ON -DCMAKE_BUILD_TYPE=Release \
  -DHKRIME_CORE_DIR=/path/to/hkrime-core \
  -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build-core -j"$(nproc)"
sudo cmake --install build-core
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

> **User data directory**: `~/.config/ibus/hkrime/` stores `config.toml`, `state.toml`, `schemas/*.toml`, `dicts/*.tsv`, `conv/*.tsv`, `assoc/*.tsv`, `models/*.klm`, `build/*.hkdict`, and `userdb/*.hkudb`.

---

## Related Projects & References / 关联项目与引用参考

### Project Ecosystem / 关联项目

- **Android Main Repo (`hkrime`)**: https://github.com/hazukieq/hkrime — Android 输入法本体与方案生态（本仓库为 `hkrime` 的 Linux 桌面端 IBus / GNOME 适配）
- **Core Engine (`hkrime-core`)**: https://github.com/hazukieq/hkrime-core — 零外部依赖纯 C++17 核心解码引擎（Android 端与 Linux 桌面端共享同一解码内核）
- **Hakka Dialect Digitalization**: https://github.com/hazukieq/Yulin-gaofeng-hakka — 广西玉林高峰镇客家方言数字化整理参考

### Upstream & Open-Source References / 上游与开源参考

- **Upstream `ibus-rime`**: https://github.com/rime/ibus-rime (Author: GONG Chen) — IBus frontend foundation
- **IBus (Intelligent Input Bus)**: https://github.com/ibus/ibus — Linux input method framework & `IBusPropType` specification
- **GNOME Shell & Libadwaita**: [GNOME Human Interface Guidelines](https://developer.gnome.org/hig/) · [GNOME Shell `ibusCandidatePopup`](https://gitlab.gnome.org/GNOME/gnome-shell) · [Libadwaita](https://gnome.pages.gitlab.gnome.org/libadwaita/)
- **KenLM**: https://github.com/kpu/kenlm — Embedded quantized Trie n-gram language model & zero-copy `mmap` query engine
- **toml++ (`toml.hpp`)**: https://github.com/marzer/tomlplusplus — Header-only C++17 TOML parser for schemas and desktop preferences
- **Rime Ice (`rime-ice`)**: https://github.com/iDvel/rime-ice — Mandarin lexicon & dictionary reference
- **OpenCC**: https://github.com/BYVoid/OpenCC — Simplified/Traditional conversion table reference (converted to native `conv/*.tsv`)
- **Rime / librime**: https://github.com/rime/librime — Historical input method architecture reference

### Academic References / 学术参考

- **Dialect & Phonology**：广西大学硕士学位论文《玉林市高峰镇客家方言研究》、《廣韻》、Ferguson (1959) *Diglossia*。
- **Lexicon Fusion, Decoding & Language Models**：
  - Stone, M. (1961). *The Opinion Pool*. *The Annals of Mathematical Statistics*, 32(4), 1339–1342.
  - Chen, Z. & Lee, K.-F. (2000). *A New Statistical Approach to Chinese Pinyin Input*. ACL 2000.
  - Heafield, K. (2011). *KenLM: Faster and Smaller Language Model Queries*. WMT 2011.
  - Heafield, K. et al. (2013). *Scalable Modified Kneser-Ney Language Model Estimation*. ACL 2013.
  - Cho, K. et al. (2014). *Learning Phrase Representations using RNN Encoder–Decoder for Statistical Machine Translation* (GRU). EMNLP 2014.
  - Devlin, J. et al. (2014). *Fast and Robust Neural Network Joint Models for Statistical Machine Translation* (Self-Normalization). ACL 2014.
  - Grave, E., Joulin, A. & Usunier, N. (2017). *Improving Neural Language Models with a Continuous Cache*. ICLR 2017.
  - Li, X., Grandvalet, Y. & Davoine, F. (2018). *Explicit Inductive Bias for Transfer Learning with Convolutional Networks* (L2-SP). ICML 2018.
- **Authorship & Attribution**：应用图标所有者与高峰客语输入方案（`hakka`）作者为 **叶月绘梨依**。
- **License**: [GPLv3-or-later](LICENSE)
