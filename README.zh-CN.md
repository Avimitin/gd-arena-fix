# GITADORA Arena Fix

[English](README.md)

适用于 Windows 的 **GITADORA Delta** 启动器和插件，配合 spice2x 使用。可在同一界面配置并启动 **GuitarFreaks** 或 **DrumMania**。

## 功能

- 单人游玩时可用[键盘和数字小键盘](docs/keyboard-navigation.md)完全替代触摸屏。机台的四路画面可自由组合，分配到一台或多台显示器。
- 解锁 60 FPS 以上的帧率，硬件支持时可达 360 FPS。
- 独立于显示器分辨率选择 720p 至 4K 的渲染分辨率，降低渲染分辨率可减少 GPU 负载。
- 自定义 Live2D 角色、背景视频和音符皮肤。
- 吉他和贝斯可启用 [Hand Sync](docs/hand-sync.md)，拨弦后最多有 100 毫秒按准品键。
- 在启动器中查看[游戏性能报告](docs/frame-profiling.md)，通过帧耗时、CPU、GPU 和内存图表排查卡顿。
- 在 Delta 中恢复[双吉他合奏模式](docs/guitar-two-player.md)，支持本地双人分屏游玩（实验性功能）。

## 启动器截图

### GuitarFreaks

![GuitarFreaks 已关闭触摸屏输出](docs/images/guitarfreaks.png)

### DrumMania

![DrumMania 已启用全部四路输出](docs/images/drummania.png)

### Live2D

![Live2D 角色设置与结算画面预览](docs/images/live2d.png)

## 安装

已在 Windows x64 上使用 spice2x 和 GITADORA Delta `M32-007-2025122301` 测试。启动器需要 [WebView2 运行时](https://developer.microsoft.com/microsoft-edge/webview2/)。

1. 下载[稳定版](https://github.com/Avimitin/gd-arena-fix/releases/download/v0.1.24/gd-arena-fix-0.1.24-binary.zip)或[测试版压缩包](https://github.com/Avimitin/gd-arena-fix/releases/download/v0.1.25-beta.2/gd-arena-fix-0.1.25-beta.2-binary.zip)。
2. 解压到 `spice64.exe` 所在目录（通常是 `contents`），合并 `modules` 文件夹。**升级时请保留原有的 `modules/gd-arena-fix.ini`。**

## 启动

1. 打开 `gd-arena.exe`，选择 **GuitarFreaks** 或 **DrumMania**。
2. 启用需要的画面。单屏游玩时只启用 **中央显示器**。
3. 点击 **中央显示器**，将 **游戏刷新率** 设为与显示器刷新率一致。
4. 如需在没有触摸屏的情况下登录，请在 **补丁** 中勾选 **启用键盘导航**。
5. 点击 **启动游戏** 或 **保存并启动**。
