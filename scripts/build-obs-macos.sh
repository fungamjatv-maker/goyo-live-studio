#!/usr/bin/env bash
# libobs와 GOYO LIVE STUDIO에 필요한 OBS 공식 플러그인만 빌드한다 (macOS).
# OBS 소스는 수정하지 않고, CMake 옵션으로 필요 없는 기능만 끈다.
# 사용법: scripts/build-obs-macos.sh [Release|Debug|RelWithDebInfo]
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CONFIG="${1:-Release}"
OBS_SRC="$ROOT/external/obs-studio"
OBS_BUILD="$ROOT/build/obs"

if [[ ! -f "$OBS_SRC/CMakeLists.txt" ]]; then
  echo "external/obs-studio 가 비어 있습니다. 먼저 실행: git submodule update --init --depth 1 external/obs-studio" >&2
  exit 1
fi

# OBS CMake는 plugins/obs-browser, plugins/obs-websocket 서브모듈 존재를 확인한다 (기능은 꺼도 파일은 필요)
git -C "$OBS_SRC" submodule update --init --depth 1 plugins/obs-browser plugins/obs-websocket

# OBS는 macOS에서 Xcode 생성기만 지원한다.
# 의존성(obs-deps, Qt6)은 OBS CMake가 CMakePresets.json의 고정 버전으로 external/obs-studio/.deps 에 내려받는다.
cmake -S "$OBS_SRC" -B "$OBS_BUILD" -G Xcode \
  -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
  -DENABLE_FRONTEND=OFF \
  -DENABLE_SCRIPTING=OFF \
  -DENABLE_BROWSER=ON \
  -DENABLE_WEBSOCKET=OFF \
  -DENABLE_AJA=OFF \
  -DENABLE_DECKLINK=ON \
  -DENABLE_VST=OFF \
  -DENABLE_VIRTUALCAM=OFF \
  -DENABLE_SYPHON=OFF \
  -DENABLE_WEBRTC=OFF \
  -DENABLE_VLC=OFF \
  -DENABLE_SERVICE_UPDATES=OFF

cmake --build "$OBS_BUILD" --config "$CONFIG" -- -quiet
# 브라우저 입력(obs-browser)의 CEF 도우미 앱 4개는 EXCLUDE_FROM_ALL 이라 따로 빌드한다 (D-050).
# 앱 번들에 넣을 때 이름을 "GoyoLiveStudio Helper…"로 바꾼다 (cmake/macos/BundleObs.cmake)
cmake --build "$OBS_BUILD" --config "$CONFIG" \
  --target browser-helper browser-helper_gpu browser-helper_plugin browser-helper_renderer -- -quiet

# 내려받은 의존성 압축 파일은 풀린 뒤 필요 없으므로 지워서 디스크를 아낀다
rm -f "$OBS_SRC"/.deps/*.tar.xz

echo "OBS 빌드 완료: $OBS_BUILD ($CONFIG)"
