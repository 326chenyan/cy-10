# LibWebRTC CMake package

Usage:

```cmake
list(APPEND CMAKE_PREFIX_PATH "/path/to/out")
find_package(LibWebRTC CONFIG REQUIRED)
target_link_libraries(your_target PRIVATE libwebrtc::webrtc)
```

Concrete targets are also available, for example:

```cmake
libwebrtc::win7_x86_m109_md
libwebrtc::win7_x86_m109_mt
libwebrtc::win10_x64_m144_md
libwebrtc::win10_x64_m144_mt
libwebrtc::linux_x64_m144_gnu
libwebrtc::linux_x64_m144_libcxx
libwebrtc::android_arm64_v8a_m144
```

For Windows x64 the default target is `win10_x64_m144_<runtime>`. Runtime is
selected from `LIBWEBRTC_MSVC_RUNTIME`, then `CMAKE_MSVC_RUNTIME_LIBRARY`, and
defaults to `/MD`. Set
`LIBWEBRTC_WINDOWS_FAMILY=win7` before `find_package()` if an application must
link the Windows 7 M109 x64 package on a modern build host.

For Linux, `libwebrtc::webrtc` defaults to the GNU libstdc++ ABI target. Set
`LIBWEBRTC_LINUX_STL=libcxx` before `find_package()` to select libc++ packages.
