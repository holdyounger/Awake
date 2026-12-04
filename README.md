# Awake

A tiny Windows tray utility that keeps your PC awake — rewritten in pure C/Win32.

参考原 C# 版（109 KB，.NET 运行时）用 C 语言重写，双架构产物各约 **37–39 KB**，无任何运行时依赖。

## Features

- **防睡眠/锁屏**：`SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED | ES_AWAYMODE_REQUIRED)`
- **托盘三态切换**：屏幕常亮+防睡眠 / 仅防睡眠 / 停用，菜单弹在光标处
- **单实例**：命名 mutex，重复启动自动退出
- **explorer 重启自恢复**：监听 `TaskbarCreated` 广播自动重挂托盘图标
- **老系统兼容**：`NOTIFYICONDATAW` cbSize 三级降级重试（兼容 Win7 时代 32 位壳层）
- **架构标识**：x64/x86 产物 VERSIONINFO 各自带架构描述

## Downloads

从 [Releases](../../releases) 下载对应架构：

| File | Architecture | Size |
|---|---|---|
| `Awake_x64.exe` | 64-bit Windows | ~39 KB |
| `Awake_x86.exe` | 32-bit Windows | ~37 KB |

## Usage

1. 双击运行，托盘出现图标，启动时气泡提示当前模式
2. 左/右键点击托盘图标弹出菜单，切换模式或退出
3. 如托盘看不到图标，检查任务栏「隐藏的图标」折叠区（^），拖出常显即可

## Build

要求：任意 Visual Studio（2017+ 均可，含 MSVC 与 Windows SDK）。

```bat
build.bat
```

`build.bat` 通过 `vswhere` 自动定位最新 VS，一次产出 `Awake_x64.exe` 与 `Awake_x86.exe`（`/NODEFAULTLIB` 无 CRT、`/O1` 优化体积）。GitHub Actions 会自动构建并发布（推 `v*` tag 触发 Release）。

## Icon

Icon 使用 [Microsoft Fluent Emoji](https://github.com/microsoft/fluentui-emoji)（MIT License）3D "Sun" 素材，重采样为 16/32/48/64 多尺寸 DIB。

## License

[MIT](LICENSE)
