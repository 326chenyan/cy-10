# Generated LibWebRTC CMake package.
include(CMakeFindDependencyMacro)

if(UNIX AND NOT APPLE AND NOT ANDROID)
  find_dependency(Threads)
endif()

include("${CMAKE_CURRENT_LIST_DIR}/LibWebRTCTargets.cmake")

if(NOT TARGET libwebrtc::webrtc)
  set(LibWebRTC_FOUND FALSE)
  set(LibWebRTC_NOT_FOUND_MESSAGE "No libwebrtc target matches the current platform/architecture. Use a concrete libwebrtc::<platform>_<arch>_<version> target or build that package first.")
endif()
