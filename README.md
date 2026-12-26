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

**hkrime-ibus** 是 [hkrime](https://github.com/hazukieq/hkrime) 的官方 Linux 桌面端（IBus / GNOME）适配，内置零依赖 C++17 核心引擎 [hkrime-core](https://github.com/hazukieq/hkrime-core)，统一打包 [hkrime-builtin-schemas](https://github.com/hazukieq/hkrime-builtin-schemas) 全部 8 套公开方案（遵循 hkrime 方案规范 `.toml` / `.tsv` 与多方案共用词库），附带 GTK4 首选项（含关于/内置 Wiki、自定义配置目录与跨设备无损同步）、手写面板、符号面板、顶栏托盘切换方案与 GNOME Shell 候选窗主题扩展。

## 快速安装（Ubuntu 24.04 amd64）

从 [GitHub Releases](https://github.com/hazukieq/hkrime-ibus/releases) 下载 `.deb` 安装包后执行：

```bash
sudo apt install ./hkrime-ibus_*_ubuntu24.04_amd64.deb
gnome-extensions enable hkrime-theme@hazukieq   # 可选：启用 GNOME 候选窗主题
ibus restart
```

打开 **hkrime 首选项**（`hkrime-setup`）→ **引导**，一键部署内置 8 套方案并从 [hkrime-model](https://github.com/hazukieq/hkrime-model) 按需下载公开语法/精排/手写模型（SHA-256 校验），然后在系统输入源中添加 **HKRIME** 即可使用（快捷键 `Ctrl + Alt + /` 或 `F4` 打开快捷设置菜单，也可在顶栏托盘直接切换方案）。

> 用户数据与日志默认位于 `~/.config/ibus/hkrime/`，可在首选项「常规 → 目录与跨设备同步」中更换配置目录或绑定共享同步文件夹。

## 内存与重新部署

启动时由独立进程增量准备并校验已安装词典。常驻 IBus 引擎只在方案首次使用时激活词典、分词器和关联模型，已激活资源保留到重新部署或退出。同一代共享同一份词典映射和 KenLM 文件。切换过的方案仍可能增加常驻内存。

菜单重新部署通过后台任务启动独立编译进程。旧会话继续接收按键，组合、菜单和后台刷盘结束后再发布；发布前先刷盘并为全部活动客户端建立新会话。失败保留旧会话。构建期间重复点击会合并。首次启动仍需等待增量准备，首次切换需要打开并检查对应词典。

在独立 D-Bus、IBus 与临时配置目录验证延迟加载、组合中重部署、连续重建内存和缺词典失败回退。需要 PyGObject、ibus-daemon 和公开方案仓库。

```sh
ROUNDS=10 /usr/bin/python3 tests/ibus_deployment.py build/ibus-engine-hkrime ../hkrime-builtin-schemas
```

## 从源码构建

依赖：`cmake >= 3.18`、C++17 编译器、`libibus-1.0-dev`、`python3-gi`、`gir1.2-gtk-4.0`、`gir1.2-adw-1` 以及 [hkrime-core](https://github.com/hazukieq/hkrime-core) 源码。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DHKRIME_CORE_DIR=/path/to/hkrime-core \
  -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j
sudo cmake --install build
ibus restart

# 运行 GTK4 首选项自动化 UI 与配置测试
xvfb-run -a /usr/bin/python3 script/test-preferences.py
```

## 答疑解惑

### 1. 打字偶发卡顿、按空格不能即时上屏或突然连发粘键？
排查时请**优先检查一个极易被忽略的硬件隐蔽原因——2.4G 无线键盘射频干扰**：
- **如何辨别**：查看 `~/.config/ibus/hkrime/logs/ibus-YYYYMMDD.log` 中的 `[key]` 与 `[select]` 耗时。若引擎单键解码与空格上屏（`[select] src=space`）均在几毫秒内完成，但日志中出现某键按下约 500 ms 后以 30 ms 间隔连发（抬起包丢失触发内核自动重复），或体感上按空格隔半秒才响应，通常不是输入法卡顿，而是 **2.4G 无线接收器丢包/重传**。
- **常见诱因**：相邻 USB 3.0 接口插有手机数据线、高速 U 盘或扩展坞会产生强烈的 2.4GHz 宽频噪声，直接干扰无线键盘接收器。
- **解决方式**：改用有线连接、将 2.4G 接收器插到远离 USB 3.0 线缆的另一侧 USB 口（或加短延长线），并检查键盘电量；也可以用笔记本自带键盘快速对照排除。

### 2. 启用 GNOME 候选窗主题后界面异常或卡顿？
- 请避免与其它修改 IBus 候选窗的 GNOME 扩展（如 `ibus-tweaker`）同时启用，以免双重钩子冲突与重复排版。
- Wayland 下 GNOME Shell 会缓存已加载的扩展模块，更新 `hkrime-theme@hazukieq` 后需**注销重新登录**方可加载新版脚本。

### 3. 不需要中英混输候选如何关闭？
- 打开 **hkrime 首选项 → 常规 → 输入辅助 → 中英混输**（或按 `F4` / `Ctrl + Alt + /` 打开快捷菜单 → **开关**），关闭后仅保留中文候选。

## 生态与许可

- **Android 端**：[hkrime](https://github.com/hazukieq/hkrime) · **用户 Wiki**：[Hkrime Wiki](https://github.com/hazukieq/Hkrime/wiki)
- **Windows 桌面端**：[hkrime-win](https://github.com/hazukieq/hkrime-win)
- **核心引擎**：[hkrime-core](https://github.com/hazukieq/hkrime-core)
- **公开资源**：[hkrime-builtin-schemas](https://github.com/hazukieq/hkrime-builtin-schemas)（8 套方案） · [hkrime-model](https://github.com/hazukieq/hkrime-model)（公开模型）
- **方言资料**：[Yulin-gaofeng-hakka](https://github.com/hazukieq/Yulin-gaofeng-hakka)
- **上游致谢**：衍生自 [ibus-rime](https://github.com/rime/ibus-rime)；应用图标与高峰客语方案作者为 **叶月绘梨依**。
- **开源协议**：[GPLv3-or-later](LICENSE)
