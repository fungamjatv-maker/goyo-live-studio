# OBS(libobs) 빌드 결과와 OBS 사전 빌드 의존성(obs-deps, Qt6)을 찾는다.
# libobs는 scripts/build-obs-macos.sh 로 먼저 빌드되어 있어야 한다.

set(GOYO_OBS_SOURCE_DIR "${CMAKE_SOURCE_DIR}/external/obs-studio" CACHE PATH "obs-studio 소스 (submodule)")
set(GOYO_OBS_BUILD_DIR "${CMAKE_SOURCE_DIR}/build/obs" CACHE PATH "obs-studio 빌드 디렉터리")
set(GOYO_OBS_CONFIG "Release" CACHE STRING "앱에 넣을 OBS 빌드 구성 (Release/Debug/RelWithDebInfo)")

if(NOT EXISTS "${GOYO_OBS_BUILD_DIR}/libobs/libobsConfig.cmake")
  message(FATAL_ERROR "libobs 빌드를 찾을 수 없습니다: ${GOYO_OBS_BUILD_DIR}\n먼저 scripts/build-obs-macos.sh 를 실행하세요.")
endif()

# OBS CMake가 내려받은 사전 빌드 의존성 (버전은 obs-studio CMakePresets.json 이 고정)
if(WIN32)
  # .deps 에는 x64와 x86(32비트 캡처 도우미용)이 함께 있으므로 x64를 고른다
  file(GLOB GOYO_OBS_DEPS_DIR LIST_DIRECTORIES true "${GOYO_OBS_SOURCE_DIR}/.deps/obs-deps-[0-9]*-x64")
else()
  file(GLOB GOYO_OBS_DEPS_DIR LIST_DIRECTORIES true "${GOYO_OBS_SOURCE_DIR}/.deps/obs-deps-[0-9]*")
endif()
file(GLOB GOYO_QT_DEPS_DIR LIST_DIRECTORIES true "${GOYO_OBS_SOURCE_DIR}/.deps/obs-deps-qt6-*")
list(GET GOYO_OBS_DEPS_DIR 0 GOYO_OBS_DEPS_DIR)
list(GET GOYO_QT_DEPS_DIR 0 GOYO_QT_DEPS_DIR)
if(NOT GOYO_OBS_DEPS_DIR OR NOT GOYO_QT_DEPS_DIR)
  message(FATAL_ERROR "OBS 의존성(.deps)이 없습니다. scripts/build-obs-macos.sh 를 먼저 실행하세요.")
endif()
message(STATUS "OBS deps: ${GOYO_OBS_DEPS_DIR}")
message(STATUS "Qt6 deps: ${GOYO_QT_DEPS_DIR}")

list(APPEND CMAKE_PREFIX_PATH "${GOYO_OBS_DEPS_DIR}" "${GOYO_QT_DEPS_DIR}")
# libobsConfig.cmake 가 FindSIMDe 를 요구한다
list(APPEND CMAKE_MODULE_PATH "${GOYO_OBS_SOURCE_DIR}/cmake/finders")

# 우리 앱이 Debug로 빌드돼도 OBS는 GOYO_OBS_CONFIG 구성을 쓴다
foreach(_cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
  set(CMAKE_MAP_IMPORTED_CONFIG_${_cfg} ${GOYO_OBS_CONFIG} Release RelWithDebInfo Debug)
endforeach()

if(WIN32)
  # 윈도우의 libobs는 OBS가 함께 빌드한 w32-pthreads에 의존한다
  set(w32-pthreads_DIR "${GOYO_OBS_BUILD_DIR}/deps/w32-pthreads")
endif()

find_package(libobs REQUIRED CONFIG PATHS "${GOYO_OBS_BUILD_DIR}/libobs" NO_DEFAULT_PATH)
