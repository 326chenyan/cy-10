# Linux 编译指南

简体中文 | [English](build_linux.en.md)

## 当前依赖模型

Linux 版本使用 `third_party/webrtc` 下的 Google WebRTC 静态库：

| 架构 | WebRTC 包 | CMake Preset |
| --- | --- | --- |
| x64 | `libwebrtc::linux_x64_m144_gnu` | `linux-x64` |
| arm64 | `libwebrtc::linux_arm64_m144_gnu` | `linux-arm64` |
| armhf | `libwebrtc::linux_armhf_m144_gnu` | `linux-armhf` |

说明：

- 当前 Linux WebRTC 包默认使用 GNU libstdc++ ABI，不是 libc++。
- 包按 Ubuntu 18.04+ 的 glibc floor 校验，运行环境还需要满足 Qt 自身的 glibc/libstdc++ 要求。
- `spdlog`、`libvterm`、`libwebrtc` 为静态依赖。
- Linux 上默认静态链接 `libstdc++` 和 `libgcc`，由 `STATIC_LINK_LIBSTDCPP=ON` 控制。

## 支持范围

- `linux-x64`：主要验证路径，适合普通 Ubuntu/Debian x86_64 桌面。
- `linux-arm64` / `linux-armhf`：可原生构建，也可交叉编译；交叉编译需要目标架构 Qt 和 sysroot。
- `linux-x86`：Preset 仍保留 32 位编译参数，但当前 `third_party/webrtc` 没有 Linux x86 包，实际不作为推荐路径。

`CMakePresets.json` 需要 CMake 3.21+，传统命令可使用 CMake 3.10+。

## 基础依赖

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

如果使用发行版 Qt 5.9/5.15，通常不需要额外设置 `CMAKE_PREFIX_PATH`。如果使用自带 Qt，需要把 Qt 路径传给 CMake。

## 获取源码

```bash
git clone <repository-url>
cd airan-desk
git submodule update --init --recursive
```

## 使用 CMake Presets 构建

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

## 使用传统 CMake 命令

### x64

```bash
cmake -S . -B out/build/linux-x64 \
 -DCMAKE_BUILD_TYPE=Release \
 -DCMAKE_C_COMPILER=gcc \
 -DCMAKE_CXX_COMPILER=g++
cmake --build out/build/linux-x64 -j$(nproc)
```

如果 Qt 不在系统默认搜索路径，添加：

```bash
-DCMAKE_PREFIX_PATH=/path/to/qt5
```

### 交叉编译 arm64 / armhf

先安装交叉编译器：

```bash
sudo apt install \
    gcc-aarch64-linux-gnu g++-aarch64-linux-gnu \
    gcc-arm-linux-gnueabihf g++-arm-linux-gnueabihf
```

交叉编译还需要目标架构 Qt 和 sysroot。示例：

```bash
cmake -S . -B out/build/linux-arm64 \
 -DCMAKE_BUILD_TYPE=Release \
 -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc \
 -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++ \
 -DCMAKE_FIND_ROOT_PATH=/path/to/sysroot \
 -DCMAKE_PREFIX_PATH=/path/to/target/qt5
cmake --build out/build/linux-arm64 -j$(nproc)
```

## 输出与安装

默认输出：

```bash
out/build/linux-x64/release/airan-desk
```

安装到系统：

```bash
sudo cmake --build out/build/linux-x64 --target install
sudo udevadm control --reload-rules
sudo udevadm trigger
```

`install` 会安装：

- 可执行文件。
- 桌面入口。
- 默认配置文件。
- `uinput` 规则。
- 当前用户自启动模板。

远程桌面建议在真实桌面会话内启动，不建议作为 root/system 服务启动。桌面会话会继承 `DISPLAY` / `WAYLAND_DISPLAY` / DBus 等环境，屏幕采集和输入注入更可靠。

启用当前用户登录后自启动：

```bash
mkdir -p ~/.config/autostart
cp /usr/local/share/airan-desk/airan-desk-autostart.desktop ~/.config/autostart/airan-desk.desktop
```

立即以无界面模式启动：

```bash
/usr/local/bin/airan-desk --no-ui
```

取消当前用户自启动：

```bash
rm -f ~/.config/autostart/airan-desk.desktop
```

## 运行配置

构建输出目录会复制：

- `conf/`
- `locale/`

运行前编辑 `conf/common.ini`：

```ini
[signal_server]
wsUrl = wss://your-signal-server.example/ws
```

启动：

```bash
./airan-desk
```

## 运行时媒体状态

- 桌面采集由 libwebrtc `DesktopCapturer` 负责。
- 程序通过 WebRTC 帧回调里的 `DesktopFrame::capturer_id()` 显示实际采集后端，不再解析日志。
- 编码器和解码器名称来自 WebRTC RTCStats。
- 当前 Linux 尚未接入自研 VAAPI/oneVPL/NVENC 硬编硬解工厂；如果 WebRTC 包只报告 software，实际会使用软件编解码兜底。

## 常见问题

### 找不到 Qt5 Svg 或 WebSockets

安装：

```bash
sudo apt install libqt5svg5-dev libqt5websockets5-dev
```

### 无法注入键鼠

确认安装了 uinput 规则，并重新加载：

```bash
sudo udevadm control --reload-rules
sudo udevadm trigger
```

重新登录桌面会话后再测试。

### Wayland 下采集异常

当前项目采集入口交给 libwebrtc。Wayland 是否可用取决于 WebRTC 包、桌面环境、portal/pipewire 运行环境和启动方式。优先在真实桌面会话内运行，不要从 SSH 或 system 服务中直接启动。
