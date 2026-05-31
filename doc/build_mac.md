# macOS 编译说明

简体中文 | [English](build_mac.en.md)

## 当前状态

macOS 代码路径仍保留了 Qt/CMake 入口、CoreGraphics 输入注入和 `.app` bundle 配置，但在切换到 Google WebRTC 静态包后，当前 `third_party/webrtc` 尚未提供 macOS WebRTC 包，`cmake/deps/LibWebRTC.cmake` 也没有 macOS 目标选择分支。

因此，当前 macOS 文档按“待补齐/待验证”处理：

- 暂不作为可直接编译的正式平台。
- 需要先补齐 macOS Google WebRTC 静态库包和 CMake target。
- 需要在真实 macOS 设备上重新验证屏幕采集、音频、输入注入、Retina 和多显示器坐标。

## 预期依赖

后续恢复 macOS 构建时，建议环境为：

- macOS 12+
- Xcode Command Line Tools
- CMake 3.21+
- Qt 5.15.x
- macOS 版 Google WebRTC 静态库包

Homebrew 基础工具示例：

```bash
xcode-select --install
brew install cmake
brew install qt@5
```

如果使用 Qt 官方安装器，也可以直接使用官方 Qt 路径。

## 需要补齐的 WebRTC 包

需要在 `third_party/webrtc` 下增加类似以下能力：

- `include/<milestone>/...`
- `lib/macos/<arch>/...`
- `meta/macos/<arch>/...`
- CMake target，例如 `libwebrtc::macos_x64_m144` / `libwebrtc::macos_arm64_m144`

同时需要在 `cmake/deps/LibWebRTC.cmake` 中增加 `APPLE` 分支，按 `CMAKE_SYSTEM_PROCESSOR` 选择 x64 或 arm64 包。

## 预期构建方式

macOS WebRTC 包补齐后，预期命令类似：

```bash
cmake -S . -B out/build/macos \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=/path/to/Qt/5.15.2/clang_64
cmake --build out/build/macos --config Release -j$(sysctl -n hw.ncpu)
```

如果启用 `.app` 部署，预期使用：

```bash
cmake --build out/build/macos --target mac_bundle --config Release
```

## 首次运行权限

macOS 作为远程桌面工具，至少需要处理：

- 屏幕录制权限。
- 辅助功能权限。
- 部分系统版本还可能需要输入监控权限。
- 未签名应用的 Gatekeeper 放行。

这些权限必须在真实设备上验证，不能只依赖编译通过。

## 后续恢复建议

恢复 macOS 支持时建议按这个顺序处理：

1. 先补齐 macOS WebRTC 静态包和 CMake target。
2. 完成最小可启动构建。
3. 验证 PeerConnection/DataChannel。
4. 验证桌面采集和远端渲染。
5. 验证键鼠注入、Retina 和多显示器坐标。
6. 最后再处理签名、公证和正式发布流程。
