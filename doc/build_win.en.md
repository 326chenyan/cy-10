# Windows Build Guide

[简体中文](build_win.md) | English

## Current Dependency Model

Windows builds use the Google WebRTC static package under `third_party/webrtc`:

| Target OS | Architecture | WebRTC package | CMake preset |
| --- | --- | --- | --- |
| Windows 10/11 | x64 | `libwebrtc::win10_x64_m144_md` | `win64-msvc-release` / `win64-msvc-debug` |
| Windows 7 | x64 | `libwebrtc::win7_x64_m109_md` | `win64-msvc-win7-release` / `win64-msvc-win7-debug` |
| Windows 7 | x86 | `libwebrtc::win7_x86_m109_md` | `win32-msvc-release` / `win32-msvc-debug` |

Notes:

- The Windows WebRTC package is built with `clang-cl`, using the MSVC ABI and MSVC STL/CRT. It can link with official MSVC Qt binaries.
- Do not mix MinGW Qt with MSVC/clang-cl WebRTC artifacts.
- Official MSVC Qt packages usually use the dynamic CRT. The project defaults to `/MD`: `CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL`.
- `spdlog`, `libvterm`, and `libwebrtc` are static dependencies. Qt is deployed dynamically.
- OpenSSL is not a hard build requirement. CMake probes the Windows OpenSSL runtime by default, copies DLLs when found, and skips deployment when missing.

## Requirements

1. Visual Studio 2022 or later. The current WebRTC Windows package was built with the VS2022 toolchain. Windows 7 targets must use the VS2022 toolchain/runtime; do not build Win7 packages with VS2026 because the VS2026 runtime does not support Windows 7.
2. CMake 3.21+ for presets, or CMake 3.10+ for traditional commands.
3. Git.
4. MSVC Qt 5.9+, recommended Qt 5.15.2.
5. `third_party/webrtc` contains the Google WebRTC static package used by this project.

## Get the Source

```cmd
git clone <repository-url>
cd airan-desk
git submodule update --init --recursive
```

## Prepare Qt

Install MSVC Qt matching the target architecture, for example:

- x64: `C:/Qt/5.15.2/msvc2019_64`
- x86: `C:/Qt/5.15.2/msvc2019`

The corresponding CMake variable is:

```cmd
-DQt5_DIR=C:/Qt/5.15.2/msvc2019_64/lib/cmake/Qt5
```

## Optional OpenSSL

If the app needs HTTPS/WSS through Qt, installing the OpenSSL runtime is recommended:

- x64: `C:/Program Files/OpenSSL-Win64`
- x86: `C:/Program Files (x86)/OpenSSL-Win32`

Default behavior:

- `AIRAN_DEPLOY_OPENSSL_RUNTIME=ON`
- CMake searches for `libssl-*.dll` and `libcrypto-*.dll`
- Found DLLs are copied next to `airan-desk.exe`
- Missing DLLs only produce a status message and do not fail the build

Explicit path example:

```cmd
-DOPENSSL_ROOT_DIR="C:/Program Files/OpenSSL-Win64"
```

## Build with CMake Presets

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

## Build with Traditional CMake Commands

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

## Output Directory

After the build completes, the executable is located at:

```text
out/build/<preset>/release/airan-desk.exe
```

The build deploys:

- Qt DLLs and plugins through `windeployqt`.
- `conf/`
- `locale/`
- OpenSSL DLLs, when detected.

It does not deploy:

- WebRTC DLLs, because WebRTC is linked statically.
- spdlog DLLs, because spdlog is linked statically.

## Runtime Media Status

- Desktop capture uses libwebrtc `DesktopCapturer`.
- The Win10/Win11 package enables `RTC_ENABLE_WIN_WGC=1`, but WebRTC decides whether WGC, DXGI, or GDI is actually used.
- The app displays the actual capture backend from `DesktopFrame::capturer_id()` and no longer parses logs for it.
- Encoder and decoder names come from WebRTC RTCStats and no longer come from log parsing.
- Custom Windows/Linux hardware codec backends are not implemented yet. If the WebRTC package only reports software support, runtime uses software codec fallback.

## FAQ

### Qt5 Not Found

Check that `Qt5_DIR` points to `.../lib/cmake/Qt5`, and that the Qt architecture matches the WebRTC package architecture.

### `0xc000007b`

This is usually caused by mixing 32-bit and 64-bit dependencies. Check Qt, OpenSSL runtime, and target program architecture.

### Can I Use MinGW Qt?

No. The current Windows WebRTC package uses the MSVC ABI, so MSVC Qt is required.

### CRT Conflict During Link

Prefer unifying everything on `/MD`. The presets already set `WEBRTC_MSVC_RUNTIME=md` and `CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL`.
