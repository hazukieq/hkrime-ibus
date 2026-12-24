<p align="center">
  <img src="assets/poster.jpg" alt="hkrime-ibus banner" width="100%" />
</p>

<h1 align="center">hkrime-ibus</h1>

<p align="center">
  <b>Linux Desktop (IBus / GNOME) Frontend for <a href="https://github.com/hazukieq/hkrime">hkrime</a></b><br/>
  Powered by <a href="https://github.com/hazukieq/hkrime-core"><code>hkrime-core</code></a> · GTK4 / Libadwaita Preferences · GNOME Shell Candidate Theme
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-GPLv3--or--later-blue.svg" alt="License: GPLv3-or-later" /></a>
  <img src="https://img.shields.io/badge/Desktop-GNOME%20%2F%20Wayland-4A86CF.svg" alt="GNOME / Wayland" />
  <img src="https://img.shields.io/badge/UI-GTK4%20%2B%20Libadwaita-3584E4.svg" alt="GTK4 + Libadwaita" />
</p>

---

**hkrime-ibus** 是 [hkrime](https://github.com/hazukieq/hkrime) 的官方 Linux 桌面端（IBus / GNOME）适配，内置零依赖 C++17 核心引擎 [hkrime-core](https://github.com/hazukieq/hkrime-core)，支持高峰客语、雾凇拼音及任意 `.toml` / `.tsv` 方案，附带 GTK4 首选项、手写面板、符号面板与 GNOME Shell 候选窗主题扩展。

## 快速安装（Ubuntu 24.04 amd64）

从 [GitHub Releases](https://github.com/hazukieq/hkrime-ibus/releases) 下载 `.deb` 安装包后执行：

```bash
sudo apt install ./hkrime-ibus_*_ubuntu24.04_amd64.deb
gnome-extensions enable hkrime-theme@hazukieq   # 可选：启用 GNOME 候选窗主题
ibus restart
```

打开 **hkrime 首选项**（`ibus-setup-hkrime`）→ **引导**，一键部署内置方案并按需下载公开语法模型，然后在系统输入源中添加 **HKRIME** 即可使用（快捷键 `Ctrl + Shift + /` 切换方案）。

> 用户数据与日志位于 `~/.config/ibus/hkrime/`。

## 从源码构建

依赖：`cmake >= 3.18`、C++17 编译器、`libibus-1.0-dev`、`python3-gi`、`gir1.2-gtk-4.0`、`gir1.2-adw-1` 以及 [hkrime-core](https://github.com/hazukieq/hkrime-core) 源码。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DHKRIME_CORE_DIR=/path/to/hkrime-core \
  -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j
sudo cmake --install build
ibus restart
```

## 生态与许可

- **Android 端**：[hkrime](https://github.com/hazukieq/hkrime)
- **核心引擎**：[hkrime-core](https://github.com/hazukieq/hkrime-core)
- **方言资料**：[Yulin-gaofeng-hakka](https://github.com/hazukieq/Yulin-gaofeng-hakka)
- **上游致谢**：衍生自 [ibus-rime](https://github.com/rime/ibus-rime)；应用图标与高峰客语方案作者为 **叶月绘梨依**。
- **开源协议**：[GPLv3-or-later](LICENSE)
