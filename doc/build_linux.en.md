# Linux Build Guide

[简体中文](build_linux.md) | English

## Current Dependency Model

Linux builds use the Google WebRTC static package under `third_party/webrtc`:

| Architecture | WebRTC package | CMake preset |
| --- | --- | --- |
| x64 | `libwebrtc::linux_x64_m144_gnu` | `linux-x64` |
| arm64 | `libwebrtc::linux_arm64_m144_gnu` | `linux-arm64` |
| armhf | `libwebrtc::linux_armhf_m144_gnu` | `linux-armhf` |

Notes:

- The current Linux WebRTC package defaults to the GNU libstdc++ ABI, not libc++.
- The package is checked against an Ubuntu 18.04+ glibc floor. Runtime environments must also satisfy Qt's own glibc/libstdc++ requirements.
- `spdlog`, `libvterm`, and `libwebrtc` are static dependencies.
- Linux builds statically link `libstdc++` and `libgcc` by default through `STATIC_LINK_LIBSTDCPP=ON`.

## Support Scope

- `linux-x64`: the primary path for common Ubuntu/Debian x86_64 desktops.
- `linux-arm64` / `linux-armhf`: can be built natively or cross-compiled; cross builds require target-architecture Qt and a matching sysroot.
- `linux-x86`: the preset still exists for 32-bit compiler flags, but `third_party/webrtc` does not currently provide a Linux x86 package, so this is not a recommended path.

`CMakePresets.json` requires CMake 3.21+. Traditional commands work with CMake 3.10+.

## Dependencies

### Ubuntu / Debian

```bash
sudo apt update
sudo apt install \
    build-essential \
    cmake \
    git \
    pkg-config \
    qtbase5-dev \
    libqt5svg5-dev \
    libqt5websockets5-dev \
    qttools5-dev \
    qttools5-dev-tools \
    libasound2-dev \
    zlib1g-dev
```

If you use distro Qt 5.9/5.15, `CMAKE_PREFIX_PATH` is usually not needed. If you use a custom Qt install, pass its path to CMake.

## Get the Source

```bash
git clone <repository-url>
cd airan-desk
git submodule update --init --recursive
```

## Build with CMake Presets

### x64

```bash
cmake --preset linux-x64
cmake --build --preset linux-x64
```

### arm64

```bash
cmake --preset linux-arm64
cmake --build --preset linux-arm64
```

### armhf

```bash
cmake --preset linux-armhf
cmake --build --preset linux-armhf
```

## Build with Traditional CMake Commands

### x64

```bash
cmake -S . -B out/build/linux-x64 \
 -DCMAKE_BUILD_TYPE=Release \
 -DCMAKE_C_COMPILER=gcc \
 -DCMAKE_CXX_COMPILER=g++
cmake --build out/build/linux-x64 -j$(nproc)
```

If Qt is not in the default search path, add:

```bash
-DCMAKE_PREFIX_PATH=/path/to/qt5
```

### Cross-compile arm64 / armhf

Install cross compilers first:

```bash
sudo apt install \
    gcc-aarch64-linux-gnu g++-aarch64-linux-gnu \
    gcc-arm-linux-gnueabihf g++-arm-linux-gnueabihf
```

Cross builds also need target-architecture Qt and a sysroot. Example:

```bash
cmake -S . -B out/build/linux-arm64 \
 -DCMAKE_BUILD_TYPE=Release \
 -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc \
 -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++ \
 -DCMAKE_FIND_ROOT_PATH=/path/to/sysroot \
 -DCMAKE_PREFIX_PATH=/path/to/target/qt5
cmake --build out/build/linux-arm64 -j$(nproc)
```

## Output and Install

Default output:

```bash
out/build/linux-x64/release/airan-desk
```

Install system-wide:

```bash
sudo cmake --build out/build/linux-x64 --target install
sudo udevadm control --reload-rules
sudo udevadm trigger
```

The install target installs:

- executable
- desktop entry
- default config files
- `uinput` rules
- current-user autostart template

For remote desktop, prefer starting inside the real desktop session rather than as a root/system service. A desktop session inherits `DISPLAY` / `WAYLAND_DISPLAY` / D-Bus and similar environment, which gives screen capture and input injection the best chance of working reliably.

Enable login autostart for the current user:

```bash
mkdir -p ~/.config/autostart
cp /usr/local/share/airan-desk/airan-desk-autostart.desktop ~/.config/autostart/airan-desk.desktop
```

Start immediately in headless mode:

```bash
/usr/local/bin/airan-desk --no-ui
```

Disable autostart for the current user:

```bash
rm -f ~/.config/autostart/airan-desk.desktop
```

## Runtime Configuration

The build output copies:

- `conf/`
- `locale/`

Before running, edit `conf/common.ini`:

```ini
[signal_server]
wsUrl = wss://your-signal-server.example/ws
```

Start:

```bash
./airan-desk
```

## Runtime Media Status

- Desktop capture is handled by libwebrtc `DesktopCapturer`.
- The app displays the actual capture backend from `DesktopFrame::capturer_id()` in WebRTC frame callbacks and no longer parses logs for it.
- Encoder and decoder names come from WebRTC RTCStats.
- Custom Linux VAAPI/oneVPL/NVENC hardware codec factories are not implemented yet. If the WebRTC package only reports software support, runtime uses software codec fallback.

## FAQ

### Qt5 Svg or WebSockets Not Found

Install:

```bash
sudo apt install libqt5svg5-dev libqt5websockets5-dev
```

### Keyboard or Mouse Injection Does Not Work

Make sure the uinput rule is installed and reloaded:

```bash
sudo udevadm control --reload-rules
sudo udevadm trigger
```

Log out and back into the desktop session before testing again.

### Wayland Capture Issues

The project now delegates capture to libwebrtc. Wayland support depends on the WebRTC package, desktop environment, portal/PipeWire runtime, and launch method. Prefer running inside a real desktop session and avoid launching directly from SSH or a system service.
