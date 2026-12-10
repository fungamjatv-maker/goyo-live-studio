# GOYO LIVE STUDIO
# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.28)

project(GoyoLiveStudio VERSION 0.8.18 LANGUAGES C CXX)
if(APPLE)
  enable_language(OBJCXX) # 카메라 형식 목록 (D-062)
endif()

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

if(WIN32)
  # windows.h의 min/max 매크로가 std::min/max와 부딪치지 않게, 유니코드 API 기본
  add_compile_definitions(NOMINMAX UNICODE _UNICODE)
endif()

include(cmake/GoyoObs.cmake)

set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 REQUIRED COMPONENTS Widgets Svg GuiPrivate) # GuiPrivate: 시험용 키 입력 (--macro-test)

# ---- core: libobs 위의 엔진 계층 (Qt UI에 의존하지 않음) ----
add_library(goyo-core STATIC
  src/core/AudioMeter.cpp
  src/core/AudioMixer.cpp
  src/core/AudioMeter.h
  src/core/AudioPlugins.cpp
  src/core/AudioPlugins.h
  src/core/Vst3Plugin.cpp
  src/core/BrowserPlayer.cpp
  src/core/ChatOverlay.cpp
  src/core/ChatOverlay.h
  src/core/SpeedTest.cpp
  src/core/SpeedTest.h
  src/core/VerticalCanvas.cpp
  src/core/VerticalCanvas.h
  src/core/YouTubeAuth.cpp
  src/core/YouTubeAuth.h
  src/core/BusAudio.cpp
  src/core/BusAudio.h
  src/core/BrowserPlayer.h
  src/core/InputAudio.cpp
  src/core/InputAudio.h
  src/core/Input.cpp
  src/core/Input.h
  src/core/ExternalOutputs.cpp
  src/core/ExternalOutputs.h
  src/core/Logging.cpp
  src/core/FastHevc.cpp
  src/core/FastHevc.h
  src/core/NdiInput.cpp
  src/core/NdiInput.h
  src/core/NdiOutput.cpp
  src/core/NdiOutput.h
  src/core/Logging.h
  src/core/MainThread.h
  src/core/ObsCore.cpp
  src/core/ObsCore.h
  src/core/Macros.cpp
  src/core/Macros.h
  src/core/TitlePresets.cpp
  src/core/TitlePresets.h
  src/core/Countdown.cpp
  src/core/Countdown.h
  src/core/Overlays.cpp
  src/core/Performance.cpp
  src/core/Playlist.cpp
  src/core/Playlist.h
  src/core/Performance.h
  src/core/Overlays.h
  src/core/Outputs.cpp
  src/core/Outputs.h
  src/core/SecretStore.h
  src/core/Studio.cpp
  src/core/SyncTestSource.cpp
  src/core/SyncTestSource.h
  src/core/Studio.h
  src/core/Switcher.cpp
  src/core/TitleDesign.cpp
  src/core/TitleDesign.h
  src/core/TitleTemplate.cpp
  src/core/TitleTemplate.h
  src/core/Switcher.h
  src/core/VideoMonitor.cpp
  src/core/VideoMonitor.h
  src/core/BusOutput.cpp
  src/core/BusOutput.h
  src/core/Updater.cpp
  src/core/Updater.h
  src/core/Slides.cpp
  src/core/WebController.cpp
  src/core/WebController.h
  src/core/Devices.cpp
  src/core/Devices.h
  src/core/LiveInput.cpp
  src/core/LiveInput.h
  src/core/IsoAudio.cpp
  src/core/IsoAudio.h
  src/core/MediaScan.cpp
  src/core/MediaScan.h
  src/core/MultiView.cpp
  src/core/MultiView.h
  src/core/WavWriter.cpp
  src/core/WavWriter.h
  src/core/Picture.cpp
  src/core/Picture.h
  src/core/Triggers.cpp
  src/core/Triggers.h
  src/core/Transitions.cpp
  src/core/Transitions.h
  src/core/Slides.h
  src/core/SlideshowSource.cpp
  src/core/SlideshowSource.h
)
target_include_directories(goyo-core PUBLIC src)
# VST3 플러그인 실행 (D-073): OBS 의존성에 들어 있는 Steinberg VST3 SDK (MIT)
set(GOYO_VST3_DIR "${GOYO_OBS_DEPS_DIR}/include/vst3sdk")
set(GOYO_VST3_HOSTING "${GOYO_VST3_DIR}/public.sdk/source/vst/hosting")
add_library(goyo-vst3 STATIC
  "${GOYO_VST3_DIR}/base/thread/source/flock.cpp"
  "${GOYO_VST3_DIR}/pluginterfaces/base/coreiids.cpp"
  "${GOYO_VST3_DIR}/pluginterfaces/base/funknown.cpp"
  "${GOYO_VST3_DIR}/pluginterfaces/base/conststringtable.cpp"
  "${GOYO_VST3_DIR}/pluginterfaces/base/ustring.cpp"
  "${GOYO_VST3_DIR}/public.sdk/source/common/commoniids.cpp"
  "${GOYO_VST3_DIR}/public.sdk/source/common/commonstringconvert.cpp"
  "${GOYO_VST3_DIR}/public.sdk/source/common/memorystream.cpp"
  "${GOYO_VST3_DIR}/public.sdk/source/vst/utility/stringconvert.cpp"
  "${GOYO_VST3_DIR}/public.sdk/source/vst/vstinitiids.cpp"
  "${GOYO_VST3_HOSTING}/connectionproxy.cpp"
  "${GOYO_VST3_HOSTING}/hostclasses.cpp"
  "${GOYO_VST3_HOSTING}/module.cpp"
  "${GOYO_VST3_HOSTING}/parameterchanges.cpp"
  "${GOYO_VST3_HOSTING}/pluginterfacesupport.cpp"
  "${GOYO_VST3_HOSTING}/plugprovider.cpp"
  "${GOYO_VST3_HOSTING}/processdata.cpp"
)
# VST3 SDK는 C++17 기준이다 (윈도우 module_win32.cpp가 C++20의 u8string 변화로 컴파일되지 않음)
set_target_properties(goyo-vst3 PROPERTIES AUTOMOC OFF CXX_STANDARD 17)
target_include_directories(goyo-vst3 SYSTEM PUBLIC "${GOYO_VST3_DIR}")
target_compile_definitions(goyo-vst3 PUBLIC $<IF:$<CONFIG:Debug>,DEVELOPMENT=1,RELEASE=1>)
target_compile_options(goyo-vst3 PRIVATE -w)
if(APPLE)
  target_sources(goyo-vst3 PRIVATE "${GOYO_VST3_HOSTING}/module_mac.mm" "${GOYO_VST3_DIR}/public.sdk/source/common/threadchecker_mac.mm")
  set_source_files_properties("${GOYO_VST3_HOSTING}/module_mac.mm" PROPERTIES COMPILE_OPTIONS -fobjc-arc)
  target_link_libraries(goyo-vst3 PUBLIC "-framework Cocoa")
elseif(WIN32)
  target_sources(goyo-vst3 PRIVATE "${GOYO_VST3_HOSTING}/module_win32.cpp" "${GOYO_VST3_DIR}/public.sdk/source/common/threadchecker_win32.cpp")
endif()
target_link_libraries(goyo-core PRIVATE goyo-vst3)
# NDI SDK 헤더 (MIT, 런타임은 실행 중에 찾아 연다: D-029)
target_include_directories(goyo-core PRIVATE external/ndi/include)
target_link_libraries(goyo-core PUBLIC OBS::libobs)
# 영상 파일의 p · i 알아내기 (D-088): libobs와 같은 FFmpeg (앱에 이미 들어 있다)
foreach(lib avformat avcodec avutil swresample)
  find_library(GOYO_LIB_${lib} NAMES ${lib} PATHS "${GOYO_OBS_DEPS_DIR}/lib" NO_DEFAULT_PATH REQUIRED)
  target_link_libraries(goyo-core PRIVATE "${GOYO_LIB_${lib}}")
endforeach()
target_include_directories(goyo-core SYSTEM PRIVATE "${GOYO_OBS_DEPS_DIR}/include")
# BUS A·B 장치 출력만 Qt Multimedia를 쓴다 (D-038, 공개 헤더에는 Qt 없음)
find_package(Qt6 REQUIRED COMPONENTS Multimedia)
target_link_libraries(goyo-core PRIVATE Qt6::Multimedia)
# 업데이트 확인·내려받기 (D-046)
find_package(Qt6 REQUIRED COMPONENTS Network)
target_link_libraries(goyo-core PRIVATE Qt6::Network)
# 유튜브 로그인(D-107): 구글에 등록한 데스크톱 앱의 클라이언트 ID · 비밀. 저장소에 넣지 않고 빌드할 때 환경 변수나 -D로 준다
# (-D로 주지 않았으면 다시 구성할 때마다 환경 변수에서 읽는다)
if(NOT GOYO_YT_CLIENT_ID)
  set(GOYO_YT_CLIENT_ID "$ENV{GOYO_YT_CLIENT_ID}")
endif()
if(NOT GOYO_YT_CLIENT_SECRET)
  set(GOYO_YT_CLIENT_SECRET "$ENV{GOYO_YT_CLIENT_SECRET}")
endif()
set_source_files_properties(src/core/YouTubeAuth.cpp PROPERTIES COMPILE_DEFINITIONS
  "GOYO_YT_CLIENT_ID=\"${GOYO_YT_CLIENT_ID}\";GOYO_YT_CLIENT_SECRET=\"${GOYO_YT_CLIENT_SECRET}\"")
set(GOYO_UPDATE_FEED "https://github.com/fungamjatv-maker/goyo-live-studio/releases/latest/download/goyo-update.json" CACHE STRING "기본 업데이트 주소 (GitHub 릴리스의 goyo-update.json, D-047)")
target_compile_definitions(goyo-core PRIVATE GOYO_VERSION="${PROJECT_VERSION}" GOYO_UPDATE_FEED="${GOYO_UPDATE_FEED}")
# 스트림 키 보관: macOS 키체인 / Windows 자격 증명 관리자 (D-025)
if(APPLE)
  target_sources(goyo-core PRIVATE src/core/SecretStore_mac.cpp src/core/Performance_mac.cpp src/core/Slides_mac.cpp src/core/FastHevc_mac.cpp src/core/Devices_mac.mm src/core/AudioUnitPlugin_mac.mm)
  set_source_files_properties(src/core/Devices_mac.mm src/core/AudioUnitPlugin_mac.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
  target_link_libraries(goyo-core PRIVATE "-framework Security" "-framework CoreFoundation" "-framework IOKit" "-framework ApplicationServices" "-framework ImageIO" "-framework Foundation" "-framework AVFoundation" "-framework CoreMedia" "-framework CoreVideo" "-framework VideoToolbox" "-framework AppKit" "-framework AudioToolbox" "-framework CoreAudioKit")
elseif(WIN32)
  target_sources(goyo-core PRIVATE src/core/SecretStore_win.cpp src/core/Performance_win.cpp src/core/Slides_win.cpp src/core/Devices_win.cpp)
  target_link_libraries(goyo-core PRIVATE Advapi32 pdh version shell32)
endif()
set_target_properties(goyo-core PROPERTIES AUTOMOC OFF)

# ---- ui + 앱 ----
# 사용 설명서 PDF (Settings › 사용 설명서에서 연다, D-101)
file(GLOB GOYO_MANUALS "${CMAKE_SOURCE_DIR}/docs/manual/*.pdf")
string(TIMESTAMP GOYO_BUILD_DATE "%Y-%m-%d")
add_executable(GoyoLiveStudio MACOSX_BUNDLE
  resources/goyo.qrc
  resources/licenses/VST3-SDK-LICENSE.txt
  ${GOYO_MANUALS}
  src/main.cpp
  src/ui/AudioMixerPanel.cpp
  src/ui/AudioSettingsDialog.cpp
  src/ui/PluginWidgets.cpp
  src/ui/PluginWidgets.h
  src/ui/AddInputDialog.cpp
  src/ui/AddInputDialog.h
  src/ui/SocialWindow.cpp
  src/ui/SocialWindow.h
  src/ui/SpeedTestDialog.cpp
  src/ui/SpeedTestDialog.h
  src/ui/VerticalWindow.cpp
  src/ui/VerticalWindow.h
  src/ui/ChatBoxEditor.h
  src/ui/ChatDesignPicker.h
  src/ui/CameraForm.cpp
  src/ui/CameraForm.h
  src/ui/SlideImporter.cpp
  src/ui/SlideImporter.h
  src/ui/SlideshowDialog.cpp
  src/ui/SlideshowDialog.h
  src/ui/StreamDialogs.cpp
  src/ui/StreamDialogs.h
  src/ui/AudioSettingsDialog.h
  src/ui/ChannelList.cpp
  src/ui/ChannelList.h
  src/ui/OutputDialogs.cpp
  src/ui/SoakRunner.cpp
  src/ui/SoakRunner.h
  src/ui/StatusBar.cpp
  src/ui/StatusBar.h
  src/ui/VideoFormats.h
  src/ui/OutputDialogs.h
  src/ui/BottomToolbar.cpp
  src/ui/BottomToolbar.h
  src/ui/DisplayWidget.cpp
  src/ui/DisplayWidget.h
  src/ui/CategoriesDialog.cpp
  src/ui/UpdateDialog.cpp
  src/ui/UpdateDialog.h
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
  src/ui/MultiViewEdit.cpp
  src/ui/MultiViewEdit.h
  src/ui/ProjectorWindow.cpp
  src/ui/ProjectorWindow.h
  src/ui/PropertiesDialog.cpp
  src/ui/PropertiesDialog.h
  src/ui/Theme.cpp
  src/ui/MacroWindow.cpp
  src/ui/MacroWindow.h
  src/ui/PlaylistWindow.cpp
  src/ui/PlaylistWindow.h
  src/ui/TitleDesigner.cpp
  src/ui/TitleDesigner.h
  src/ui/TitleEditor.cpp
  src/ui/TitleEditor.h
  src/ui/Theme.h
  src/ui/TopBar.cpp
  src/ui/TopBar.h
  src/ui/TransitionPanel.cpp
  src/ui/TransitionPanel.h
  src/ui/PictureTest.cpp
  src/ui/PictureTest.h
  src/ui/OverlaySettingsDialog.cpp
  src/ui/OverlaySettingsDialog.h
  src/ui/Managers.cpp
  src/ui/Managers.h
  src/ui/SettingsDialog.cpp
	src/ui/ShortcutDialog.cpp
  src/ui/SettingsDialog.h
  src/ui/Prefs.cpp
  src/ui/Prefs.h
  src/ui/VmixWidgets.cpp
  src/ui/VmixWidgets.h
  src/ui/InputSettingsDialog.cpp
  src/ui/InputSettingsDialog.h
)
target_link_libraries(GoyoLiveStudio PRIVATE goyo-core Qt6::Widgets Qt6::Svg Qt6::GuiPrivate)

# VST3 SDK(MIT) 라이선스 문구를 앱과 함께 배포한다 (D-073)
set_source_files_properties(resources/licenses/VST3-SDK-LICENSE.txt PROPERTIES MACOSX_PACKAGE_LOCATION Resources/licenses)
if(GOYO_MANUALS)
  set_source_files_properties(${GOYO_MANUALS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/manual)
endif()
target_compile_definitions(GoyoLiveStudio PRIVATE GOYO_BUILD_DATE="${GOYO_BUILD_DATE}")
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
if(WIN32)
  # OBS Studio와 같은 폴더 배치: <배포 폴더>/bin/64bit/GoyoLiveStudio.exe (cmake/windows/BundleObs.cmake)
  set(GOYO_DIST_DIR "${CMAKE_BINARY_DIR}/dist/$<CONFIG>")
  # 실행 파일 아이콘 · 버전 정보
  configure_file(resources/windows/goyo.rc.in "${CMAKE_BINARY_DIR}/goyo.rc" @ONLY)
  target_sources(GoyoLiveStudio PRIVATE "${CMAKE_BINARY_DIR}/goyo.rc")
  set_target_properties(GoyoLiveStudio PROPERTIES
    WIN32_EXECUTABLE ON
    RUNTIME_OUTPUT_DIRECTORY "${GOYO_DIST_DIR}/bin/64bit"
  )
  # 바뀐 파일만 복사하므로 매 빌드마다 돌린다 (스크립트만 바뀌어 실행 파일이 다시 링크되지 않아도 반영)
  add_custom_target(goyo-bundle ALL
    COMMAND "${CMAKE_COMMAND}"
      "-DDIST_DIR=${GOYO_DIST_DIR}"
      "-DOBS_BUILD_DIR=${GOYO_OBS_BUILD_DIR}"
      "-DOBS_CONFIG=${GOYO_OBS_CONFIG}"
      "-DOBS_DEPS_DIR=${GOYO_OBS_DEPS_DIR}"
      "-DQT_DEPS_DIR=${GOYO_QT_DEPS_DIR}"
      "-DLICENSE_DIR=${CMAKE_SOURCE_DIR}/resources/licenses"
      "-DMANUAL_DIR=${CMAKE_SOURCE_DIR}/docs/manual"
      -P "${CMAKE_SOURCE_DIR}/cmake/windows/BundleObs.cmake"
    COMMENT "OBS 런타임을 배포 폴더에 복사"
    VERBATIM
  )
  add_dependencies(goyo-bundle GoyoLiveStudio)
endif()
