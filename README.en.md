# airan-desk

[简体中文](README.md) | English

airan-desk is a remote desktop control application built on Qt5 and the Google WebRTC Native API. It supports desktop streaming, remote keyboard and mouse control, file transfer, and a remote terminal. The current primary desktop targets are Windows and Linux; macOS source entry points remain but need a WebRTC package before validation can resume.

## Overview

- Built with **Qt5 + Google WebRTC static libraries + spdlog + libvterm**.
- Media transport, data channels, bandwidth estimation, loss recovery, key-frame requests, and audio devices are handled by libwebrtc.
- Desktop capture uses libwebrtc `DesktopCapturer`; the old custom capture pipeline is no longer used.
- File transfer and input control run over WebRTC DataChannel.
- The remote terminal uses Windows ConPTY or Linux/macOS forkpty, with native `libvterm + Qt Widgets` rendering for full-screen TUI programs.
- spdlog, libvterm, and Google WebRTC are linked as static dependencies. Qt is still deployed as official dynamic libraries.
- Windows OpenSSL runtime deployment is optional: CMake probes it by default and copies `libssl-*.dll` / `libcrypto-*.dll` when found. Missing OpenSSL DLLs do not block the build.

> `CMakePresets.json` requires **CMake 3.21+**. `CMakeLists.txt` still supports the traditional CMake 3.10+ command workflow.

## Current WebRTC Architecture

The project now uses the Google WebRTC static package under `third_party/webrtc`. It no longer uses `webrtc-sdk/libwebrtc`.

Windows packages are built with `is_clang=true`, but they use `clang-cl` with the MSVC ABI and MSVC STL/CRT. They can link with official MSVC Qt binaries as long as the architecture matches: `x86` with `x86`, `x64` with `x64`, and `arm64` with `arm64`. Do not mix MinGW Qt with MSVC/clang-cl WebRTC artifacts.

Linux packages default to the GNU libstdc++ ABI. The current Linux package is checked against an Ubuntu 18.04+ glibc floor, and the runtime must also satisfy Qt's own glibc/libstdc++ requirements.

## Platform Capability Matrix

| Platform | WebRTC package | Desktop capture | Codec status |
| --- | --- | --- | --- |
| Windows 10/11 x64 | `win10_x64_m144_md` | libwebrtc automatically selects WGC/DXGI/GDI; the app displays the actual backend from `DesktopFrame::capturer_id()` | Uses WebRTC builtin/Internal factories today; logs and UI show the actual encoder/decoder. Real hardware encode/decode still needs custom factories |
| Windows 7 x86/x64 | `win7_x86_m109_md` / `win7_x64_m109_md` | libwebrtc selects within its GDI/DXGI capability range; WGC is unavailable | Mainly WebRTC software codec fallback |
| Linux x64/arm64/armhf | `linux_*_m144_gnu` | libwebrtc DesktopCapturer; X11/Wayland behavior depends on the WebRTC package and runtime session | Mainly WebRTC software codec fallback today; future custom factories should target VAAPI/oneVPL/NVENC |
| macOS | Source-level build entry remains | Still an internal-validation path | Needs further validation on real hardware |

Notes:

- The Windows 10 package enables `RTC_ENABLE_WIN_WGC=1`, but the final WGC/DXGI/GDI choice is made by libwebrtc's capturer logic and the runtime environment.
- The UI capture method comes from `capturer_id()` on captured frames, not from parsing WebRTC logs.
- The UI encoder/decoder names come from WebRTC RTCStats `encoder_implementation` / `decoder_implementation`, not from parsing logs.
- `HardwareFirstVideoEncoderFactory` and `HardwareFirstVideoDecoderFactory` provide the hardware-first selection shell, but real Windows/Linux hardware codec backends are not implemented yet. If the WebRTC package only reports software support, runtime still falls back to software codecs.

## Build Docs

- [Windows build guide](doc/build_win.en.md)
- [Linux build guide](doc/build_linux.en.md)
- [macOS build guide](doc/build_mac.en.md)

## Usage

### Before Launching

1. Enter the program output directory.
2. Make sure these resource directories exist:
   - `conf/`
   - `locale/`
3. Edit `conf/common.ini` and configure at least:
   - `signal_server.wsUrl`

Example:

```ini
[signal_server]
wsUrl = wss://your-signal-server.example/ws
```

### Language

The UI language is configured in `conf/common.ini`:

```ini
[local]
language = auto
```

Supported values:

- `auto`: follow the system language, using Simplified Chinese for Chinese systems and English otherwise.
- `zh_CN`: Simplified Chinese.
- `en_US`: English.

### Launching

- Windows: run `release\airan-desk.exe`
- Linux: run `./airan-desk` from the output directory
- macOS: prefer running `airan-desk.app`

### Basic Workflow

1. Start the controlled-side and controller-side programs.
2. Make sure both sides can access the same signaling server.
3. On the controller side, enter the target connection information and start the connection.
4. After the connection succeeds, you can view the remote desktop and control keyboard and mouse input.
5. To transfer files, open the file transfer window and send files from there.
6. To use a remote command line, choose Terminal mode. Full-screen TUI programs such as `vim`, `top`, and `htop` are handled through PTY/ConPTY plus the native terminal emulator.

## Dependencies

Main dependencies:

- [Qt5](https://www.qt.io/): cross-platform GUI, networking, WebSocket, and localization foundation.
- Google WebRTC: PeerConnection, DataChannel, audio/video capture and transport, congestion control, audio devices, and RTP/RTCP support.
- [spdlog](https://github.com/gabime/spdlog): logging library, currently linked statically.
- [libvterm](https://github.com/neovim/libvterm): terminal escape sequence parsing and screen state handling.

The remote terminal UI is a native Qt Widgets component and does not depend on `QtWebEngine`.

Third-party source dependencies are managed with Git submodules. After cloning or when updating dependencies, run:

```bash
git submodule update --init --recursive
```

## License

See [LICENSE](LICENSE).
