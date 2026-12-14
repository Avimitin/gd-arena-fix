# GITADORA Arena Fix

[English](README.md)

用一台显示器玩 **GuitarFreaks** 或 **DrumMania**，也可以把机台的四路画面分配到不同显示器。刷新率高于 60 Hz 时，插件可修正动画速度，让音符移动更平滑。

已在 Windows x64 上使用 spice2x 和 GITADORA Delta `M32-007-2025122301` 测试。

源码版新增[补丁选项卡](docs/config-gui.md#patches)，提供离线测试用的自动演奏和[本地双人 GuitarFreaks](docs/guitar-two-player.md)。这两项默认关闭，以下发布包尚未包含这些功能。

## 下载

| 版本 | 如何选择 |
| --- | --- |
| [GuitarFreaks + DrumMania 测试版 · v0.1.21-beta.2](https://github.com/Avimitin/gd-arena-fix/releases/tag/v0.1.21-beta.2) | 新增鼓垫操作和帧性能分析，改进音符平滑和视频硬件解码。 |
| [稳定版 · v0.1.20](https://github.com/Avimitin/gd-arena-fix/releases/tag/v0.1.20) | 使用 `gd-arena-config.exe` 和原有启动脚本，详见[稳定版安装指南](https://github.com/Avimitin/gd-arena-fix/blob/v0.1.20/README.zh-CN.md)。 |

## 启动测试版

1. 下载 [Windows x64 压缩包](https://github.com/Avimitin/gd-arena-fix/releases/download/v0.1.21-beta.2/gd-arena-fix-0.1.21-beta.2-binary.zip)，解压到 `spice64.exe` 所在目录（通常是 `contents`），合并 `modules` 文件夹。**升级时请保留原有的 `modules/gd-arena-fix.ini`。**
2. 打开 **`gd-arena.exe`**，选择游戏。单屏使用时只需启用 **中央显示器**。
3. 点击 **中央显示器**，将 **游戏刷新率** 设为与显示器一致。默认渲染设置为 **4K、120 Hz**。如果掉帧，可先将渲染分辨率降到 1080p。
4. 如需在单屏上登录和输入密码，请勾选 **启用键盘导航**。beta.2 版在 **按键绑定** 中设置，当前源码版在 **补丁** 中设置。点击 **启动游戏** 或 **保存并启动**。

设置会自动保存，重启游戏后生效。原有启动脚本中的额外参数需手动填入[启动选项](docs/config-gui.md#start-game)。密码请留在 SpiceCfg 中。

| GuitarFreaks | DrumMania |
| --- | --- |
| ![GuitarFreaks 已关闭触摸屏输出](docs/images/guitarfreaks.png) | ![DrumMania 已启用全部四路输出](docs/images/drummania.png) |

## 常见问题

- **无法启动游戏？** 请在重启游戏前备份 `modules/gd-arena-fix.log`，每次启动都会重新生成日志。启动器需要安装 [WebView2](https://developer.microsoft.com/microsoft-edge/webview2/)。
- **帧率偏低？** 先玩一首歌，再打开[设置 → 显示诊断](docs/config-gui.md#display-diagnostics)。

[操作指南](docs/keyboard-navigation.md) · [多屏设置](docs/output-routing.md) · [自定义背景](docs/config-gui.md#backgrounds) · [角色替换](docs/config-gui.md#characters-experimental) · [INI 配置](gd-arena-fix.ini) · [构建与测试](docs/development.md#build)
