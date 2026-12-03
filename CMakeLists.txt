# GOYO LIVE STUDIO
# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.28)

project(GoyoLiveStudio VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "빌드 구성" FORCE)
endif()

if(APPLE)
  set(CMAKE_OSX_DEPLOYMENT_TARGET 13.0 CACHE STRING "최소 macOS 버전")
  if(NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES arm64)
  endif()
endif()

include(cmake/GoyoObs.cmake)

find_package(Qt6 REQUIRED COMPONENTS Widgets Svg)

# ---- core: libobs 위의 엔진 계층 (Qt UI에 의존하지 않음) ----
add_library(goyo-core STATIC
  src/core/AudioMeter.cpp
  src/core/AudioMeter.h
  src/core/Input.cpp
  src/core/Input.h
  src/core/MainThread.h
  src/core/ObsCore.cpp
  src/core/ObsCore.h
  src/core/Overlays.cpp
  src/core/Overlays.h
  src/core/Studio.cpp
  src/core/Studio.h
  src/core/Switcher.cpp
  src/core/Switcher.h
  src/core/VideoMonitor.cpp
  src/core/VideoMonitor.h
)
target_include_directories(goyo-core PUBLIC src)
target_link_libraries(goyo-core PUBLIC OBS::libobs)
set_target_properties(goyo-core PROPERTIES AUTOMOC OFF)

# ---- ui + 앱 ----
add_executable(GoyoLiveStudio MACOSX_BUNDLE
  resources/goyo.qrc
  src/main.cpp
  src/ui/BottomToolbar.cpp
  src/ui/BottomToolbar.h
  src/ui/DisplayWidget.cpp
  src/ui/DisplayWidget.h
  src/ui/InputPanel.cpp
  src/ui/InputPanel.h
  src/ui/InputTile.cpp
  src/ui/InputTile.h
  src/ui/LevelMeter.cpp
  src/ui/LevelMeter.h
  src/ui/MainWindow.cpp
  src/ui/MainWindow.h
  src/ui/MonitorPanel.cpp
  src/ui/MonitorPanel.h
  src/ui/PropertiesDialog.cpp
  src/ui/PropertiesDialog.h
  src/ui/Theme.cpp
  src/ui/Theme.h
  src/ui/TopBar.cpp
  src/ui/TopBar.h
  src/ui/TransitionPanel.cpp
  src/ui/TransitionPanel.h
)
target_link_libraries(GoyoLiveStudio PRIVATE goyo-core Qt6::Widgets Qt6::Svg)

# ---- 개발용 테스트 미디어 (ffmpeg로 생성: 테스트 패턴 + 1kHz 비프) ----
option(GOYO_DEV_TEST_MEDIA "개발용 테스트 미디어 파일을 만들어 테스트 입력으로 사용" ON)
if(GOYO_DEV_TEST_MEDIA)
  find_program(GOYO_FFMPEG ffmpeg)
  if(GOYO_FFMPEG)
    set(GOYO_TEST_MEDIA "${CMAKE_BINARY_DIR}/test-media/goyo-test-pattern.mp4")
    add_custom_command(
      OUTPUT "${GOYO_TEST_MEDIA}"
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/test-media"
      COMMAND "${GOYO_FFMPEG}" -loglevel error -y
        -f lavfi -i "testsrc2=size=1920x1080:rate=30:duration=30"
        -f lavfi -i "sine=frequency=1000:beep_factor=4:sample_rate=48000:duration=30"
        -c:v libx264 -preset veryfast -crf 28 -pix_fmt yuv420p -c:a aac -b:a 128k -ac 2 -shortest
        "${GOYO_TEST_MEDIA}"
      COMMENT "테스트 미디어 생성"
      VERBATIM
    )
    add_custom_target(goyo-test-media DEPENDS "${GOYO_TEST_MEDIA}")
    add_dependencies(GoyoLiveStudio goyo-test-media)
    target_compile_definitions(GoyoLiveStudio PRIVATE GOYO_TEST_MEDIA_PATH="${GOYO_TEST_MEDIA}")
  else()
    message(STATUS "ffmpeg가 없어 테스트 미디어를 만들지 않습니다 (단색 테스트 입력만 사용)")
  endif()
endif()

if(APPLE)
  set_target_properties(GoyoLiveStudio PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/cmake/macos/Info.plist.in"
    MACOSX_BUNDLE_GUI_IDENTIFIER "studio.goyo.live"
    MACOSX_BUNDLE_BUNDLE_NAME "GOYO LIVE STUDIO"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    BUILD_WITH_INSTALL_RPATH ON
    INSTALL_RPATH "@executable_path/../Frameworks"
  )
  # OBS 런타임(libobs, 플러그인, 의존 라이브러리, Qt)을 번들에 넣는다
  add_custom_command(TARGET GoyoLiveStudio POST_BUILD
    COMMAND "${CMAKE_COMMAND}"
      "-DAPP_BUNDLE=$<TARGET_BUNDLE_DIR:GoyoLiveStudio>"
      "-DOBS_BUILD_DIR=${GOYO_OBS_BUILD_DIR}"
      "-DOBS_CONFIG=${GOYO_OBS_CONFIG}"
      "-DOBS_DEPS_DIR=${GOYO_OBS_DEPS_DIR}"
      "-DQT_DEPS_DIR=${GOYO_QT_DEPS_DIR}"
      "-DQT_CONF=${CMAKE_SOURCE_DIR}/cmake/macos/qt.conf"
      -P "${CMAKE_SOURCE_DIR}/cmake/macos/BundleObs.cmake"
    COMMENT "OBS 런타임을 앱 번들에 복사"
    VERBATIM
  )
endif()
