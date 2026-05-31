# macOS Build Notes

[简体中文](build_mac.md) | English

## Current Status

The macOS source path still has Qt/CMake entry points, CoreGraphics input injection, and `.app` bundle configuration. However, after the migration to the Google WebRTC static package, the current `third_party/webrtc` tree does not provide a macOS WebRTC package, and `cmake/deps/LibWebRTC.cmake` does not select an Apple target yet.

For now, macOS should be treated as pending and unverified:

- It is not a ready-to-build official platform.
- A macOS Google WebRTC static package and CMake target must be added first.
- Screen capture, audio, input injection, Retina behavior, and multi-monitor coordinates must be revalidated on real macOS hardware.

## Expected Dependencies

When macOS build support is restored, the recommended environment is:

- macOS 12+
- Xcode Command Line Tools
- CMake 3.21+
- Qt 5.15.x
- macOS Google WebRTC static package

Basic Homebrew setup:

```bash
xcode-select --install
brew install cmake
brew install qt@5
```

If you use the official Qt installer, you can use that Qt path instead.

## Required WebRTC Package Work

`third_party/webrtc` needs macOS package contents similar to:

- `include/<milestone>/...`
- `lib/macos/<arch>/...`
- `meta/macos/<arch>/...`
- CMake targets such as `libwebrtc::macos_x64_m144` / `libwebrtc::macos_arm64_m144`

`cmake/deps/LibWebRTC.cmake` also needs an `APPLE` branch that selects x64 or arm64 based on `CMAKE_SYSTEM_PROCESSOR`.

## Expected Build Flow

After the macOS WebRTC package is added, the expected command flow should look like:

```bash
cmake -S . -B out/build/macos \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=/path/to/Qt/5.15.2/clang_64
cmake --build out/build/macos --config Release -j$(sysctl -n hw.ncpu)
```

If `.app` deployment is enabled:

```bash
cmake --build out/build/macos --target mac_bundle --config Release
```

## First Launch Permissions

A macOS remote desktop tool needs at least:

- Screen Recording permission.
- Accessibility permission.
- Input Monitoring permission on some macOS versions.
- Gatekeeper approval for unsigned builds.

These permissions must be tested on real hardware; a successful build alone is not enough.

## Suggested Restoration Order

1. Add the macOS WebRTC static package and CMake target.
2. Get a minimal app build running.
3. Verify PeerConnection/DataChannel.
4. Verify desktop capture and remote rendering.
5. Verify keyboard/mouse injection, Retina, and multi-monitor coordinates.
6. Handle signing, notarization, and release packaging last.
