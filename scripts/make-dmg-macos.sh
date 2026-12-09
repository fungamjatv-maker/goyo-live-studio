#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# GOYO LIVE STUDIO 맥 배포 파일 만들기 (DMG)
#
#   scripts/make-dmg-macos.sh            빌드한 뒤 dist/GOYO-Live-Studio-<버전>-macOS.dmg
#   scripts/make-dmg-macos.sh --no-build 지금 build/app의 앱으로
#
# DMG 안: 앱, 응용 프로그램 폴더 바로 가기, 사용 설명서(docs/manual), "처음 열 때 읽어 주세요.txt".
# Apple 개발자 인증서가 없어 ad-hoc 서명이므로, 받은 사람은 처음 한 번
# 시스템 설정 › 개인정보 보호 및 보안 › "그래도 열기"를 눌러야 한다(읽어 주세요 파일에 안내).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/build/app"
OUT="$ROOT/dist"
DO_BUILD=1
[ "${1:-}" = "--no-build" ] && DO_BUILD=0

VERSION="$(sed -nE 's/^project\(GoyoLiveStudio VERSION ([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' "$ROOT/CMakeLists.txt")"
[ -n "$VERSION" ] || { echo "CMakeLists.txt에서 버전을 찾지 못함" >&2; exit 1; }

if [ "$DO_BUILD" = 1 ]; then
  echo "빌드…"
  cmake -S "$ROOT" -B "$BUILD" -G Ninja >/dev/null
  cmake --build "$BUILD"
fi

APP="$BUILD/GoyoLiveStudio.app"
APP_VERSION="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$APP/Contents/Info.plist")"
if [ "$APP_VERSION" != "$VERSION" ]; then
  echo "앱 버전($APP_VERSION)이 $VERSION 과 다름. 다시 빌드하세요" >&2
  exit 1
fi
codesign --verify --deep --strict "$APP"

STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT
ditto "$APP" "$STAGE/GoyoLiveStudio.app"
ln -s /Applications "$STAGE/응용 프로그램"
for pdf in "$ROOT"/docs/manual/*.pdf; do
  [ -f "$pdf" ] && cp "$pdf" "$STAGE/"
done
cat >"$STAGE/처음 열 때 읽어 주세요.txt" <<EOF
GOYO LIVE STUDIO $VERSION (macOS, Apple Silicon M1 이상, macOS 13 이상)

설치
  1. GoyoLiveStudio 아이콘을 옆의 "응용 프로그램" 폴더 위로 끌어 놓습니다.
  2. 응용 프로그램 폴더에서 GoyoLiveStudio를 엽니다.

처음 열 때 "열 수 없습니다" 또는 "확인할 수 없습니다"가 뜨면
  이 앱은 무료 오픈소스라 Apple 유료 개발자 인증을 받지 않았습니다. 한 번만 이렇게 허용하세요.
  1. 경고 창에서 "완료"(또는 "취소")를 누릅니다.
  2. 시스템 설정 › 개인정보 보호 및 보안을 엽니다.
  3. 아래쪽 "보안" 칸에 GoyoLiveStudio가 차단되었다는 문구가 보이면, 그 옆의 "그래도 열기"를 누르고 암호(또는 Touch ID)를 넣습니다.
  4. 다시 뜨는 창에서 "열기"를 누릅니다. 다음부터는 그냥 열립니다.

카메라 · 마이크 · 화면 기록 권한을 물으면 "허용"을 누르세요.
자세한 사용법은 함께 들어 있는 사용 설명서 PDF를 보세요.

무료 오픈소스 (GPL-2.0-or-later)
EOF

mkdir -p "$OUT"
DMG="$OUT/GOYO-Live-Studio-$VERSION-macOS.dmg"
rm -f "$DMG"
echo "DMG 만들기…"
hdiutil create -volname "GOYO LIVE STUDIO $VERSION" -srcfolder "$STAGE" -fs HFS+ -format UDZO -imagekey zlib-level=9 -ov "$DMG" >/dev/null
hdiutil verify "$DMG" >/dev/null
echo "완성: $DMG ($(du -h "$DMG" | cut -f1))"
