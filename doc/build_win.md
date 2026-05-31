# Windows 编译指南

简体中文 | [English](build_win.en.md)

## 当前依赖模型

Windows 版本使用 `third_party/webrtc` 下的 Google WebRTC 静态库：

| 目标系统 | 架构 | WebRTC 包 | CMake Preset |
| --- | --- | --- | --- |
| Windows 10/11 | x64 | `libwebrtc::win10_x64_m144_md` | `win64-msvc-release` / `win64-msvc-debug` |
| Windows 7 | x64 | `libwebrtc::win7_x64_m109_md` | `win64-msvc-win7-release` / `win64-msvc-win7-debug` |
| Windows 7 | x86 | `libwebrtc::win7_x86_m109_md` | `win32-msvc-release` / `win32-msvc-debug` |

说明：

- WebRTC Windows 包由 `clang-cl` 构建，使用 MSVC ABI 和 MSVC STL/CRT，可以和 MSVC 版 Qt 官方动态库链接。
- 不要混用 MinGW Qt 和 MSVC/clang-cl WebRTC 产物。
- Qt 官方 MSVC 包通常使用动态 CRT，项目默认使用 `/MD`：`CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL`。
- `spdlog`、`libvterm`、`libwebrtc` 为静态依赖；Qt 为动态部署。
- OpenSSL 不是强制构建依赖。CMake 默认探测 Windows OpenSSL 运行时，找到就复制 DLL，找不到就跳过。

## 环境要求

1. Visual Studio 2022 及以上。当前 WebRTC Windows 包是 VS2022 工具链产物；Win7 目标必须使用 VS2022 工具链/运行时，不要用 VS2026 构建 Win7 包，因为 VS2026 运行时不支持 Win7。
2. CMake 3.21+ 推荐使用 Preset；CMake 3.10+ 可使用传统命令。
3. Git。
4. Qt 5.9+ MSVC 版本，推荐 Qt 5.15.2。
5. `third_party/webrtc` 已包含当前项目使用的 Google WebRTC 静态预编译包。

## 获取源码

```cmd
git clone <repository-url>
cd airan-desk
git submodule update --init --recursive
```

## 准备 Qt

安装与目标架构一致的 MSVC Qt，例如：

- x64：`C:/Qt/5.15.2/msvc2019_64`
- x86：`C:/Qt/5.15.2/msvc2019`

对应 CMake 变量为：

```cmd
-DQt5_DIR=C:/Qt/5.15.2/msvc2019_64/lib/cmake/Qt5
```

## 可选 OpenSSL

如果程序需要通过 Qt 使用 HTTPS/WSS，建议安装 OpenSSL 运行时：

- x64：`C:/Program Files/OpenSSL-Win64`
- x86：`C:/Program Files (x86)/OpenSSL-Win32`

默认行为：

- `AIRAN_DEPLOY_OPENSSL_RUNTIME=ON`
- CMake 查找 `libssl-*.dll` 和 `libcrypto-*.dll`
- 找到后复制到 `airan-desk.exe` 同级目录
- 未找到时仅输出提示，不影响编译

如需显式指定：

```cmd
-DOPENSSL_ROOT_DIR="C:/Program Files/OpenSSL-Win64"
```

## 使用 CMake Presets 构建

### Windows 10/11 x64

```cmd
cmake --preset win64-msvc-release
cmake --build --preset win64-msvc-release --config Release
```

### Windows 7 x64

```cmd
cmake --preset win64-msvc-win7-release
cmake --build --preset win64-msvc-win7-release --config Release
```

### Windows 7 x86

```cmd
cmake --preset win32-msvc-release
cmake --build --preset win32-msvc-release --config Release
```

## 使用传统 CMake 命令

### Windows 10/11 x64

```cmd
cmake -S . -B out\build\win64-msvc-release -G "Visual Studio 17 2022" -A x64 ^
 -DQt5_DIR=C:/Qt/5.15.2/msvc2019_64/lib/cmake/Qt5 ^
 -DWEBRTC_WINDOWS_PLATFORM=win10 ^
 -DWEBRTC_MILESTONE=m144 ^
 -DWEBRTC_MSVC_RUNTIME=md ^
 -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL
cmake --build out\build\win64-msvc-release --config Release
```

### Windows 7 x64

```cmd
cmake -S . -B out\build\win64-msvc-win7-release -G "Visual Studio 17 2022" -A x64 ^
 -DQt5_DIR=C:/Qt/5.15.2/msvc2019_64/lib/cmake/Qt5 ^
 -DWEBRTC_WINDOWS_PLATFORM=win7 ^
 -DWEBRTC_MILESTONE=m109 ^
 -DWEBRTC_MSVC_RUNTIME=md ^
 -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL
cmake --build out\build\win64-msvc-win7-release --config Release
```

### Windows 7 x86

```cmd
cmake -S . -B out\build\win32-msvc-release -G "Visual Studio 17 2022" -A Win32 ^
 -DQt5_DIR=C:/Qt/5.15.2/msvc2019/lib/cmake/Qt5 ^
 -DWEBRTC_WINDOWS_PLATFORM=win7 ^
 -DWEBRTC_MILESTONE=m109 ^
 -DWEBRTC_MSVC_RUNTIME=md ^
 -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL
cmake --build out\build\win32-msvc-release --config Release
```

## 输出目录

构建完成后，可执行文件位于：

```text
out/build/<preset>/release/airan-desk.exe
```

构建后会自动部署：

- Qt DLL 和插件，由 `windeployqt` 处理。
- `conf/`
- `locale/`
- OpenSSL DLL，如果已探测到。

不会部署：

- WebRTC DLL，因为当前使用静态库。
- spdlog DLL，因为当前静态链接。

## 运行时媒体状态

- 桌面采集使用 libwebrtc `DesktopCapturer`。
- Win10/Win11 包启用 `RTC_ENABLE_WIN_WGC=1`，但实际 WGC/DXGI/GDI 选择由 WebRTC 决定。
- 程序通过 `DesktopFrame::capturer_id()` 显示当前实际采集后端，不再解析日志。
- 编码器和解码器名称来自 WebRTC RTCStats，不再解析日志。
- 当前 Windows/Linux 尚未接入自研硬编硬解实现；如果 WebRTC 包只报告 software，实际会使用软件编解码兜底。

## 常见问题

### 找不到 Qt5

确认 `Qt5_DIR` 指向 `.../lib/cmake/Qt5`，并且 Qt 架构与 WebRTC 包架构一致。

### `0xc000007b`

通常是 32/64 位依赖混用导致。检查 Qt、OpenSSL 运行时和目标程序架构。

### MinGW Qt 可以用吗

不可以。当前 WebRTC Windows 包是 MSVC ABI，必须使用 MSVC 版 Qt。

### 链接时 CRT 冲突

优先统一到 `/MD`。Preset 已设置 `WEBRTC_MSVC_RUNTIME=md` 和 `CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL`。
