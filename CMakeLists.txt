cmake_minimum_required(VERSION 3.10)

project(airan-desk VERSION 1.0.0 LANGUAGES C CXX)

include(GNUInstallDirs)

if(POLICY CMP0074)
    cmake_policy(SET CMP0074 NEW)
endif()

if(POLICY CMP0077)
    cmake_policy(SET CMP0077 NEW)
endif()

if(POLICY CMP0079)
    cmake_policy(SET CMP0079 NEW)
endif()

if(MSVC)
    add_definitions(-DUNICODE -D_UNICODE)
    add_compile_options(/utf-8 /FS)
endif()

set(ENABLE_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
endif()

# Enable automoc, autouic, and autorcc for Qt project
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

# Detect 64-bit vs 32-bit
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(ARCH_64 TRUE)
else()
    set(ARCH_64 FALSE)
endif()

# Dependencies
include(cmake/deps/Qt5.cmake)
include(cmake/deps/OpenSSL.cmake)

set(THIRD_PARTY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party")

# Third-party dependencies
include(cmake/deps/Spdlog.cmake)
include(cmake/deps/LibWebRTC.cmake)
include(cmake/deps/LibVTerm.cmake)
include(cmake/ProjectSources.cmake)

set(QM_FILES)
if(Qt5LinguistTools_FOUND)
    qt5_add_translation(QM_FILES ${TS_FILES})
    add_custom_target(translations ALL DEPENDS ${QM_FILES})
else()
    message(WARNING "Qt5 LinguistTools not found; application translation .qm files will not be generated automatically")
endif()

if(WIN32)
    list(APPEND EXTRA_LIBS
        advapi32 bcrypt ole32 shell32 psapi opengl32 gdi32 secur32 crypt32 user32 wtsapi32 winmm
    )
    list(APPEND SRC_FILES
        src/util/input_util_events_win.cpp
    )
    list(APPEND EXTRA_DEFINITIONS
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )
    if(MSVC)
        list(APPEND EXTRA_DEFINITIONS
            _SILENCE_STDEXT_ARR_ITERS_DEPRECATION_WARNING
        )
    endif()
elseif(APPLE)
    enable_language(OBJCXX)
    list(APPEND EXTRA_LIBS
        "-framework Carbon" "-framework CoreGraphics"
        "-framework AudioToolbox" "-framework VideoToolbox" "-framework CoreVideo"
        "-framework CoreMedia" "-framework AVFoundation" "-framework CoreFoundation"
        "-framework Security" "-framework QuartzCore" "-framework OpenGL"
        "-framework ScreenCaptureKit"
        util
    )
    list(APPEND SRC_FILES
        src/util/input_util_events_macos.cpp
        src/webrtc/system_audio_loopback_worker_macos.mm
    )
elseif(UNIX)
    # Linux 默认静态链接 libstdc++/libgcc，减少运行环境差异。
    option(STATIC_LINK_LIBSTDCPP "Link libstdc++ and libgcc statically on Linux" ON)

    # 输入事件通过 uinput 发送，不再依赖 XTest；桌面采集由 libwebrtc DesktopCapturer 负责。
    list(APPEND EXTRA_LIBS
        pthread dl rt m z asound util
    )
    list(APPEND SRC_FILES
        src/util/input_util_events_linux.cpp
    )

    message(STATUS "Desktop capture is provided by libwebrtc DesktopCapturer")

else()
    list(APPEND SRC_FILES
        src/util/input_util_events_fallback.cpp
    )
endif()

# Windows UAC manifest（requireAdministrator）—— 嵌入资源文件以避免 UIPI 阻断 SendInput
if(WIN32)
    set(RC_FILE "${CMAKE_CURRENT_SOURCE_DIR}/resource/windows/main.rc")
    # RC 编译时需要能找到 uac.manifest，指定资源目录作为 include 路径
    if(MSVC)
        set(CMAKE_RC_FLAGS "${CMAKE_RC_FLAGS} /I\"${CMAKE_CURRENT_SOURCE_DIR}/resource/windows\" /I\"${CMAKE_CURRENT_SOURCE_DIR}/resource/icons/windows\"")
    else()
        set(CMAKE_RC_FLAGS "${CMAKE_RC_FLAGS} -I\"${CMAKE_CURRENT_SOURCE_DIR}/resource/windows\" -I\"${CMAKE_CURRENT_SOURCE_DIR}/resource/icons/windows\"")
    endif()
endif()

# Add executable
if(WIN32)
    add_executable(${PROJECT_NAME} WIN32
        ${SRC_FILES}
        ${HDR_FILES}
        ${UI_FILES}
        ${RESOURCE_FILES}
        ${RC_FILE}
    )
elseif(APPLE)
    add_executable(${PROJECT_NAME} MACOSX_BUNDLE
        ${SRC_FILES}
        ${HDR_FILES}
        ${UI_FILES}
        ${RESOURCE_FILES}
        ${RC_FILE}
    )
else()
    add_executable(${PROJECT_NAME}
        ${SRC_FILES}
        ${HDR_FILES}
        ${UI_FILES}
        ${RESOURCE_FILES}
        ${RC_FILE}
    )
endif()

if(TARGET translations)
    add_dependencies(${PROJECT_NAME} translations)
endif()

if(MSVC)
    # main.rc 已嵌入 MANIFEST，关闭链接器自动生成以避免 CVT1100 重复资源
    set_property(TARGET ${PROJECT_NAME} APPEND_STRING PROPERTY LINK_FLAGS " /MANIFEST:NO")
endif()

# 立即为主可执行文件设置输出目录，确保不会落到 third_party/bin
if(UNIX AND NOT APPLE)
    set_target_properties(${PROJECT_NAME} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/release"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/debug"
    )
else()
    set_target_properties(${PROJECT_NAME} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/debug"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/release"
    )
endif()

# Include directories
target_include_directories(${PROJECT_NAME}
    PRIVATE
    src
    ${LIBWEBRTC_INCLUDE_DIR}
)

# Link libraries
target_link_libraries(${PROJECT_NAME}
    PRIVATE
    Qt5::Core
    Qt5::Gui
    Qt5::Svg
    Qt5::Widgets
    Qt5::WebSockets
    spdlog
    libwebrtc
    vterm
    ${EXTRA_LIBS}
)

target_compile_definitions(${PROJECT_NAME}
    PRIVATE
    AIRAN_DESK_VERSION="${PROJECT_VERSION}"
    ${EXTRA_DEFINITIONS}
)

if(UNIX AND NOT APPLE)
    target_compile_definitions(${PROJECT_NAME}
        PRIVATE
        AIRAN_DESK_INSTALL_DATADIR="${CMAKE_INSTALL_FULL_DATADIR}/airan-desk"
    )
endif()

if(MSVC AND NOT ARCH_64)
    set_property(TARGET ${PROJECT_NAME} APPEND_STRING PROPERTY LINK_FLAGS " /SAFESEH:NO")
elseif(UNIX AND NOT APPLE AND STATIC_LINK_LIBSTDCPP)
    message(STATUS "Static linking libstdc++ and libgcc enabled for ${PROJECT_NAME}")
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        set_property(TARGET ${PROJECT_NAME} APPEND_STRING PROPERTY LINK_FLAGS " -static-libstdc++ -static-libgcc")
    endif()
endif()

set(CMAKE_SKIP_RPATH OFF)

# 设置 RPATH，让程序优先从相对路径查找动态库
if(UNIX AND NOT APPLE)
    # Linux: 设置 RPATH 为 $ORIGIN（可执行文件所在目录）
    # 因为库文件会被拷贝到可执行文件目录，所以只需要 $ORIGIN
    set_target_properties(${PROJECT_NAME} PROPERTIES
        BUILD_RPATH "$ORIGIN"
        INSTALL_RPATH "$ORIGIN"
    )
endif()

# 设置可执行文件输出目录（兼容单/多配置）
if(MSVC)
    set_target_properties(${PROJECT_NAME} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/debug"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/release"
        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/release"
        RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}/release"
    )
else()
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        set_target_properties(${PROJECT_NAME} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/debug")
    else()
        set_target_properties(${PROJECT_NAME} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/release")
    endif()
endif()

if(APPLE)
    set_target_properties(${PROJECT_NAME} PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "airan-desk"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.wxalh.airan-desk"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    )
endif()

# Windows: 拷贝 DLL 到输出目录（如果存在）
if(WIN32)
    # 拷贝 OpenSSL DLL（如果存在）
    if(AIRAN_OPENSSL_RUNTIME_DLLS)
        add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${AIRAN_OPENSSL_RUNTIME_DLLS}
            "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
        )
    endif()

    # 拷贝 Qt DLL（使用 windeployqt 工具自动部署）
    get_target_property(_qt5_qmake_location Qt5::qmake IMPORTED_LOCATION)
    get_filename_component(_qt5_install_prefix "${_qt5_qmake_location}" DIRECTORY)
    get_filename_component(_qt5_install_prefix "${_qt5_install_prefix}" DIRECTORY)
    set(_qt5_windeployqt "${_qt5_install_prefix}/bin/windeployqt.exe")

    if(EXISTS "${_qt5_windeployqt}")
        set(_qt5_windeployqt_env)
        if(MSVC AND CMAKE_GENERATOR_INSTANCE AND EXISTS "${CMAKE_GENERATOR_INSTANCE}/VC")
            list(APPEND _qt5_windeployqt_env "VCINSTALLDIR=${CMAKE_GENERATOR_INSTANCE}/VC/")
        endif()
        add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E env ${_qt5_windeployqt_env} "${_qt5_windeployqt}"
            "$<TARGET_FILE:${PROJECT_NAME}>"
            COMMENT "正在使用 windeployqt 部署 Qt 依赖..."
        )
    else()
        message(WARNING "未找到 windeployqt 工具, Qt DLL 需要手动拷贝")
    endif()
endif()

if(APPLE)
    get_target_property(_qt5_qmake_location Qt5::qmake IMPORTED_LOCATION)
    if(_qt5_qmake_location)
        get_filename_component(_qt5_install_prefix "${_qt5_qmake_location}" DIRECTORY)
        get_filename_component(_qt5_install_prefix "${_qt5_install_prefix}" DIRECTORY)
        set(_qt5_macdeployqt "${_qt5_install_prefix}/bin/macdeployqt")

        if(EXISTS "${_qt5_macdeployqt}")
            add_custom_target(mac_bundle
                COMMAND "${_qt5_macdeployqt}" "$<TARGET_BUNDLE_DIR:${PROJECT_NAME}>" -verbose=1
                DEPENDS ${PROJECT_NAME}
                COMMENT "正在使用 macdeployqt 部署 macOS app bundle..."
            )
        else()
            message(WARNING "未找到 macdeployqt 工具, macOS .app 依赖需要手动部署")
        endif()
    endif()
endif()

# Copy shared runtime libraries to the executable folder
if(TARGET spdlog AND SPDLOG_BUILD_SHARED)
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:spdlog>
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
    )
endif()

add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_CURRENT_SOURCE_DIR}/resource/locale"
    "$<TARGET_FILE_DIR:${PROJECT_NAME}>/locale"
)

if(QM_FILES)
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>/locale"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${QM_FILES}
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>/locale"
    )
endif()

add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_CURRENT_SOURCE_DIR}/resource/conf"
    "$<TARGET_FILE_DIR:${PROJECT_NAME}>/conf"
)

if(UNIX AND NOT APPLE)
    set(UDEV_RULES_INSTALL_DIR "/etc/udev/rules.d" CACHE PATH "Install directory for udev rule files")

    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/resource/linux/airan-desk.desktop.in"
        "${CMAKE_CURRENT_BINARY_DIR}/airan-desk.desktop"
        @ONLY
    )
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/resource/linux/airan-desk-autostart.desktop.in"
        "${CMAKE_CURRENT_BINARY_DIR}/airan-desk-autostart.desktop"
        @ONLY
    )

    install(TARGETS ${PROJECT_NAME}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/airan-desk.desktop"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications
    )
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/airan-desk-autostart.desktop"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/airan-desk
    )
    install(FILES resource/linux/60-airan-desk-uinput.rules
        DESTINATION ${UDEV_RULES_INSTALL_DIR}
    )
    install(DIRECTORY resource/icons/hicolor/
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor
        FILES_MATCHING PATTERN "*.png"
    )
    install(DIRECTORY resource/conf/
        DESTINATION ${CMAKE_INSTALL_DATADIR}/airan-desk/conf
        FILES_MATCHING
            PATTERN "*.ini"
            PATTERN "*.qss"
    )
    install(FILES resource/locale/qtbase_zh_CN.qm
        DESTINATION ${CMAKE_INSTALL_DATADIR}/airan-desk/locale
    )
    if(QM_FILES)
        install(FILES ${QM_FILES}
            DESTINATION ${CMAKE_INSTALL_DATADIR}/airan-desk/locale
        )
    endif()
endif()
