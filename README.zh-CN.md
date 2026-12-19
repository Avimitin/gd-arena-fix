# GITADORA Arena Fix

[English](README.md)

用一台显示器玩 **GuitarFreaks** 或 **DrumMania**，也可以把机台的四路画面分配到不同显示器。刷新率高于 60 Hz 时，插件可修正动画速度，让音符移动更平滑。

已在 Windows x64 上使用 spice2x 和 GITADORA Delta `M32-007-2025122301` 测试。

[补丁选项卡](docs/config-gui.md#patches)提供实验性的[本地双人 GuitarFreaks](docs/guitar-two-player.md)、离线测试用的自动演奏，以及关闭左侧输出时在结算画面保留 Live2D 角色的选项。这三项默认关闭。

## 下载

| 版本 | 如何选择 |
| --- | --- |
| [实验版 · v0.1.25-beta.1](https://github.com/Avimitin/gd-arena-fix/releases/tag/v0.1.25-beta.1) | [下载 Windows x64 实验版](https://github.com/Avimitin/gd-arena-fix/releases/download/v0.1.25-beta.1/gd-arena-fix-0.1.25-beta.1-binary.zip)，体验改进后的 [GuitarFreaks 本地双人模式](docs/guitar-two-player.md)、[自定义击打特效](docs/config-gui.md#note-skins-and-hit-effects)和快速启动优化。 |
| [稳定版 · v0.1.24](https://github.com/Avimitin/gd-arena-fix/releases/tag/v0.1.24) | 支持 GuitarFreaks 和 DrumMania 的启动器、开机/自动启动、鼓垫操作、音符平滑、视频硬件解码、独立外观选项卡及实时预览、静态 Live2D 角色图片、自定义动态音符、图片/视频遮罩板和帧性能分析。 |
| [上一版 · v0.1.20](https://github.com/Avimitin/gd-arena-fix/releases/tag/v0.1.20) | 使用 `gd-arena-config.exe` 和原有启动脚本，详见[v0.1.20 安装指南](https://github.com/Avimitin/gd-arena-fix/blob/v0.1.20/README.zh-CN.md)。 |

## 下载与安装

1. 下载 [Windows x64 稳定版压缩包](https://github.com/Avimitin/gd-arena-fix/releases/download/v0.1.24/gd-arena-fix-0.1.24-binary.zip)或上方的实验版，解压到 `spice64.exe` 所在目录（通常是 `contents`），合并 `modules` 文件夹。**升级时请保留原有的 `modules/gd-arena-fix.ini`。**
2. 打开 **`gd-arena.exe`**，选择游戏。单屏使用时只需启用 **中央显示器**。
3. 点击 **中央显示器**，将 **游戏刷新率** 设为与显示器一致。默认渲染设置为 **4K、120 Hz**。如果掉帧，可先将渲染分辨率降到 1080p。
4. 如需在单屏上登录和输入密码，请在 **补丁** 中勾选 **启用键盘导航**，然后点击 **启动游戏** 或 **保存并启动**。

设置会自动保存，重启游戏后生效。原有启动脚本中的额外参数需手动填入[启动选项](docs/config-gui.md#start-game)。密码请留在 SpiceCfg 中。

| GuitarFreaks | DrumMania |
| --- | --- |
| ![GuitarFreaks 已关闭触摸屏输出](docs/images/guitarfreaks.png) | ![DrumMania 已启用全部四路输出](docs/images/drummania.png) |

## 常见问题

- **无法启动游戏？** 请在重启游戏前备份 `modules/gd-arena-fix.log`，每次启动都会重新生成日志。启动器需要安装 [WebView2](https://developer.microsoft.com/microsoft-edge/webview2/)。
- **帧率偏低？** 先玩一首歌，再打开[设置 → 显示诊断](docs/config-gui.md#display-diagnostics)。

[操作指南](docs/keyboard-navigation.md) · [多屏设置](docs/output-routing.md) · [自定义背景](docs/config-gui.md#backgrounds) · [角色替换](docs/config-gui.md#characters-experimental) · [INI 配置](gd-arena-fix.ini) · [构建与测试](docs/development.md#build)
