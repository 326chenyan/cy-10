# airan-desk

简体中文 | [English](README.en.md)

airan-desk 是一个基于 Qt5 和 Google WebRTC Native API 的远程桌面控制应用，支持桌面画面传输、远程键鼠控制、文件传输和远程终端。当前主要面向 Windows 和 Linux 桌面环境，macOS 保留源码入口但需要补齐 WebRTC 包后再验证。

## 项目简介

- 基于 **Qt5 + Google WebRTC 静态库 + spdlog + libvterm** 实现。
- 媒体、数据通道、带宽估计、丢包恢复、关键帧请求和音频设备由 libwebrtc 接管。
- 桌面采集使用 libwebrtc `DesktopCapturer`，不再使用旧的自研截屏链路。
- 文件传输和键鼠控制通过 WebRTC DataChannel 传输。
- 远程终端使用 Windows ConPTY / Linux 和 macOS forkpty，并使用原生 `libvterm + Qt Widgets` 渲染全屏 TUI。
- spdlog、libvterm、Google WebRTC 都按静态依赖接入；Qt 仍按官方动态库部署。
- Windows OpenSSL 运行时为可选依赖：CMake 默认探测，找到 `libssl-*.dll` / `libcrypto-*.dll` 就复制到输出目录，找不到也不会阻断构建。

> `CMakePresets.json` 需要 **CMake 3.21+**。`CMakeLists.txt` 仍兼容 CMake 3.10+ 的传统命令构建方式。

## 当前 WebRTC 架构

项目已经切换到 `third_party/webrtc` 下的 Google WebRTC 静态预编译包，不再使用 `webrtc-sdk/libwebrtc`。

Windows 包虽然使用 `is_clang=true` 构建，但使用的是 `clang-cl` 的 MSVC ABI 和 MSVC STL/CRT，可以和 MSVC 版 Qt 官方动态库链接。必须保证架构一致：`x86` 对 `x86`，`x64` 对 `x64`，`arm64` 对 `arm64`。不要混用 MinGW Qt 和 MSVC/clang-cl WebRTC 产物。

Linux 包默认使用 GNU libstdc++ ABI。当前 Linux 包按 Ubuntu 18.04+ 的 glibc floor 校验，运行环境也需要满足 Qt 自身的 glibc/libstdc++ 要求。

## 平台能力矩阵

| 平台 | WebRTC 包 | 桌面采集 | 编解码状态 |
| --- | --- | --- | --- |
| Windows 10/11 x64 | `win10_x64_m144_md` | libwebrtc 自动选择 WGC/DXGI/GDI；程序通过 `DesktopFrame::capturer_id()` 显示实际后端 | 当前使用 WebRTC builtin/Internal 工厂，日志和 UI 显示实际 encoder/decoder；硬编硬解需要后续自研工厂接入 |
| Windows 7 x86/x64 | `win7_x86_m109_md` / `win7_x64_m109_md` | libwebrtc GDI/DXGI 能力范围内自动选择；无 WGC | 以 WebRTC 软件编解码兜底为主 |
| Linux x64/arm64/armhf | `linux_*_m144_gnu` | libwebrtc DesktopCapturer，X11/Wayland 能力取决于 WebRTC 包和运行环境 | 当前以 WebRTC 软件编解码兜底为主；后续建议接 VAAPI/oneVPL/NVENC 自研工厂 |
| macOS | 源码保留构建入口 | 当前仍偏内测验证路径 | 需要真实设备继续验证 |

说明：

- Windows 10 包启用了 `RTC_ENABLE_WIN_WGC=1`，但最终是否使用 WGC 由 libwebrtc 的 capturer 选择逻辑和系统环境决定。
- UI 中的采集方式来自 WebRTC 帧回调里的 `capturer_id()`，不是解析 WebRTC 日志。
- UI 中的实际编码器/解码器来自 WebRTC RTCStats 的 `encoder_implementation` / `decoder_implementation`，不是解析日志。
- 当前的 `HardwareFirstVideoEncoderFactory` / `HardwareFirstVideoDecoderFactory` 是硬件优先的外层选择框架，但 Windows/Linux 的真实硬编硬解后端还没有自研实现；如果 WebRTC 包只报告 software，运行时仍会使用软件编解码兜底。

## 构建文档

- [Windows 编译指南](doc/build_win.md)
- [Linux 编译指南](doc/build_linux.md)
- [macOS 编译说明](doc/build_mac.md)

## 使用说明

### 启动前准备

1. 进入程序输出目录。
2. 确认以下资源目录存在：
   - `conf/`
   - `locale/`
3. 编辑 `conf/common.ini`，至少配置：
   - `signal_server.wsUrl`

示例：

```ini
[signal_server]
wsUrl = wss://your-signal-server.example/ws
```

### 多语言

可在 `conf/common.ini` 中配置界面语言：

```ini
[local]
language = auto
```

支持：

- `auto`：跟随系统语言，中文系统使用简体中文，其他系统使用英文。
- `zh_CN`：简体中文。
- `en_US`：英文。

### 启动程序

- Windows：运行 `release\airan-desk.exe`
- Linux：在输出目录运行 `./airan-desk`
- macOS：优先运行 `airan-desk.app`

### 基本使用流程

1. 启动被控端和控制端程序。
2. 确保双方都可以访问同一个信令服务器。
3. 在控制端输入目标连接信息并发起连接。
4. 连接成功后即可查看远程桌面并控制键鼠。
5. 如需传输文件，打开文件传输窗口发送。
6. 如需远程命令行，选择“终端”模式连接；`vim`、`top`、`htop` 等全屏 TUI 通过 PTY/ConPTY 和原生终端模拟器渲染。

## 依赖说明

主要依赖如下：

- [Qt5](https://www.qt.io/)：跨平台 GUI、网络、WebSocket 和本地化基础库。
- Google WebRTC：PeerConnection、DataChannel、音视频采集传输、拥塞控制、音频设备和 RTP/RTCP 能力。
- [spdlog](https://github.com/gabime/spdlog)：日志库，当前静态链接。
- [libvterm](https://github.com/neovim/libvterm)：终端控制序列解析与屏幕状态维护。

远程终端前端是 Qt Widgets 原生控件，不依赖 `QtWebEngine`。

第三方源码依赖通过 Git submodule 管理。首次克隆或更新依赖时执行：

```bash
git submodule update --init --recursive
```

## 许可证

详见 [LICENSE](LICENSE)。
