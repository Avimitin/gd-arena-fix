# GITADORA Arena Fix

[English](README.md)

这是通过 spice2x 加载的 GITADORA GALAXY WAVE DELTA 显示插件，支持 GuitarFreaks 和 DrumMania。你可以把主屏、左屏、右屏和触摸屏分别送到指定的显示器，并单独设置渲染分辨率、刷新率和动画。插件在内存中生效，游戏原始文件会保留。

## 安装与启动

1. 从[最新发行版](https://github.com/Avimitin/gd-arena-fix/releases/latest)下载文件名以 `-binary.zip` 结尾的压缩包。
2. 将 `gd-arena-fix.dll`、`gd-arena-fix.ini` 和配置工具 `gd-arena-config.exe` 放在游戏的 `contents\modules` 目录下。升级时可以保留自己的 INI。
3. 使用**自定义输出路由**时，在现有的 spice2x 启动命令末尾追加 `-gdalayout 4 -k gd-arena-fix.dll`。使用路由的独占全屏时，请关闭 spice2x 的 **Windowed Mode** 和 **Force Single Adapter**。单屏玩家若要在主屏上使用 spice2x 的触摸屏叠加窗口，请改用 `-gdalayout 1 -k gd-arena-fix.dll`，保留**启用插件**并关闭**自定义输出路由**。设置面板会显示当前由谁管理输出；由 spice2x 管理时，插件仍会应用游戏刷新率和动画设置。
4. 打开 `gd-arena-config.exe`，在右上角选择 **简体中文**。配置完成后回到右侧的**设置**面板，点击**保存**，再启动或重启游戏。配置工具需要系统安装 [Microsoft Edge WebView2 Runtime](https://developer.microsoft.com/microsoft-edge/webview2/)。

## 选择要配置的屏幕

机台四周的标签显示各路输出当前的启用状态。沿连线可以找到对应屏幕。**点击屏幕或标签**都会放大该屏幕，并在右侧打开它的设置。即使屏幕是灰色的，也可以点击标签进行配置。按 **Esc** 或点击关闭按钮返回总设置。用键盘操作时，可按 **Tab** 选中标签，再按 **Enter** 打开。

| DrumMania · 四路输出均已启用 | GuitarFreaks · 触摸屏已停用 |
| --- | --- |
| ![DrumMania 机台及四路已启用的屏幕标签](docs/images/drummania.png) | ![GuitarFreaks 机台，右下方的触摸屏呈灰色](docs/images/guitarfreaks.png) |

## 分配显示器

新配置默认只启用主屏，在 Windows 主显示器上独占全屏显示。每路独占输出需要一台单独的显示器。点击**识别显示器**可在实际屏幕上看到编号。

使用 spice2x 的默认快捷键时，按 **F12** 可以在主屏上显示或隐藏帧率。

| 连接的显示器 | 配置示例 |
| --- | --- |
| 1 台 | 主屏独占全屏，其余输出关闭。 |
| 2 台 | 一台显示主屏，另一台显示触摸屏。 |
| 3 台 | 可分配给主屏、左屏、右屏；也可以只启用主屏和触摸屏，把第三台留给桌面或 OBS。 |
| 4 台 | 主屏、左屏、右屏、触摸屏各占一台。 |

如需在同一台显示器上展示多路画面，请把共享该显示器的各路输出都设为**无边框窗口**，然后分别设置大小和位置。触摸屏输出支持鼠标或触控选择。左右侧屏可各自关闭 Live2D 角色，同时保留舞台背景。[完整的显示器数量对照表与路由规则](docs/output-routing.md#how-many-monitors-do-i-need)

## 渲染与刷新率

点击中央显示器，面板顶部会直接显示**游戏渲染**设置。随附的 INI 使用 3840 × 2160、120 Hz、动画插值和平滑音符移动。游戏原始时序为 60 Hz。渲染分辨率也可以选 1280 × 720、1920 × 1080 或 2560 × 1440，以降低 GPU 负载。

**游戏刷新率**控制游戏时序，**输出刷新率**决定独占显示器请求的显示模式。编辑器提供 60、90、120、144、160、240 和 360 Hz。独占模式下，显示器必须支持所选分辨率和刷新率的组合。勾选**使用桌面刷新率**会沿用该显示器当前的刷新率。实际帧率取决于硬件与游戏设置。

## 配置文件与故障排查

要排查显示器刷新率或游戏输出帧率，请先实际游玩，再打开**设置 → 显示诊断**。报告列出最近一次采样估算的就绪帧率、游戏请求的刷新率、各启用输出的显示模式、spice2x 启动设置，以及 NVIDIA 驱动中的帧率上限和垂直同步策略。可手动选择 spice2x 日志，点击**复制报告**即可分享读数。

- 关闭**启用插件**、保存并重启，即可停用整个插件。已保存的显示器分配会保留。也可以从启动命令中移除 `-k gd-arena-fix.dll`。
- 编辑器可以通过 `gd-arena-config.exe --config "D:\cabinet\game.ini"` 打开其他配置。保存已有文件时会保留未知设置和注释，并在有更改时生成备份。游戏正常加载的是 DLL 同目录的 `gd-arena-fix.ini`。
- 如果没有画面，请先确认对应输出已启用、目标显示器已连接、独占输出分别使用不同的显示器。再查看 DLL 同目录的 `gd-arena-fix.log`。独占输出建立成功时，日志会记录目标显示器、分辨率、刷新率和 `Windowed=0`。
- 插件可以识别已支持版本上与挂钩位置无冲突的自定义补丁。遇到未识别的游戏版本或挂钩冲突时，可从日志查看原因。

## 本地构建

安装 Visual Studio 2022 的 x64 C++ 工具、Windows SDK 和 Python 3.10 或更高版本。运行 `python -m pip install -r requirements-dev.txt` 后执行 `build.cmd`，再用 `cmake --build --preset windows-release --target dist-zip` 打包。DLL、配置工具、默认 INI、ZIP 和 SHA-256 校验文件统一位于 `build/release/dist/`。[开发与测试指南](docs/development.md)
