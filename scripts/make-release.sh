#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# GOYO LIVE STUDIO 릴리스 만들기 (업데이트 파일, D-046)
#
# 기능·레이아웃을 바꿨거나 엔진(libobs)을 올렸을 때:
#   scripts/make-release.sh --bump patch --notes "바뀐 내용"
# 하면 버전을 올리고 빌드한 뒤 dist/ 에 두 파일을 만든다.
#   dist/GoyoLiveStudio-<버전>-macos-<arch>.zip   앱
#   dist/goyo-update.json                         업데이트 정보 (버전·엔진·SHA-256·크기·바뀐 내용)
# 두 파일을 같은 곳(웹 서버, GitHub 릴리스, 공유 폴더 등)에 올리고,
# 앱의 설정 › 업데이트… 에서 goyo-update.json 주소(또는 그 폴더)를 정하면 된다.
#
# 옵션:
#   --bump patch|minor|major   CMakeLists.txt의 버전을 올림 (생략하면 지금 버전 그대로)
#                              기능 추가 = minor, 고침·레이아웃 = patch, 엔진 업데이트 = minor 이상 권장
#   --notes "글"               바뀐 내용 (여러 줄 가능). --notes-file 파일 로도 가능
#   --out 폴더                 결과 폴더 (기본 dist)
#   --no-build                 빌드하지 않고 지금 build/app의 앱으로 만듦
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/build/app"
OUT="$ROOT/dist"
BUMP=""
NOTES=""
DO_BUILD=1

while [ $# -gt 0 ]; do
  case "$1" in
    --bump) BUMP="$2"; shift 2 ;;
    --notes) NOTES="$2"; shift 2 ;;
    --notes-file) NOTES="$(cat "$2")"; shift 2 ;;
    --out) OUT="$2"; shift 2 ;;
    --no-build) DO_BUILD=0; shift ;;
    *) echo "모르는 옵션: $1" >&2; exit 2 ;;
  esac
done

current_version() {
  sed -nE 's/^project\(GoyoLiveStudio VERSION ([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' "$ROOT/CMakeLists.txt"
}

VERSION="$(current_version)"
if [ -z "$VERSION" ]; then echo "CMakeLists.txt에서 버전을 찾지 못함" >&2; exit 1; fi

if [ -n "$BUMP" ]; then
  IFS=. read -r MA MI PA <<<"$VERSION"
  case "$BUMP" in
    major) MA=$((MA + 1)); MI=0; PA=0 ;;
    minor) MI=$((MI + 1)); PA=0 ;;
    patch) PA=$((PA + 1)) ;;
    *) echo "--bump 는 patch, minor, major 중 하나" >&2; exit 2 ;;
  esac
  NEW="$MA.$MI.$PA"
  sed -i '' -E "s/^project\(GoyoLiveStudio VERSION [0-9]+\.[0-9]+\.[0-9]+/project(GoyoLiveStudio VERSION $NEW/" "$ROOT/CMakeLists.txt"
  echo "버전: $VERSION → $NEW"
  VERSION="$NEW"
fi

if [ "$DO_BUILD" = 1 ]; then
  echo "빌드…"
  cmake -S "$ROOT" -B "$BUILD" -G Ninja >/dev/null
  cmake --build "$BUILD"
fi

APP="$BUILD/GoyoLiveStudio.app"
APP_VERSION="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$APP/Contents/Info.plist")"
if [ "$APP_VERSION" != "$VERSION" ]; then
  echo "앱 버전($APP_VERSION)이 $VERSION 과 다름. 다시 빌드하세요 (--no-build 빼기)" >&2
  exit 1
fi
codesign --verify --deep --strict "$APP"

# 엔진 버전: 서브모듈 태그 (예: 33.0.1)
ENGINE="$(git -C "$ROOT/external/obs-studio" describe --tags --exact-match 2>/dev/null || git -C "$ROOT/external/obs-studio" describe --tags)"
ARCH="$(lipo -archs "$APP/Contents/MacOS/GoyoLiveStudio")"
case "$ARCH" in
  arm64) KEYS="macos-arm64" ;;
  x86_64) KEYS="macos-x86_64" ;;
  *) KEYS="macos-arm64 macos-x86_64" ;; # universal
esac
ARCH_NAME="${ARCH// /-}"
MIN_OS="$(/usr/libexec/PlistBuddy -c 'Print :LSMinimumSystemVersion' "$APP/Contents/Info.plist" 2>/dev/null || echo 13.0)"

mkdir -p "$OUT"
ZIP_NAME="GoyoLiveStudio-$VERSION-macos-$ARCH_NAME.zip"
ZIP="$OUT/$ZIP_NAME"
rm -f "$ZIP"
echo "압축… ($ZIP_NAME)"
ditto -c -k --keepParent "$APP" "$ZIP"
SHA="$(shasum -a 256 "$ZIP" | cut -d' ' -f1)"
SIZE="$(stat -f %z "$ZIP")"

python3 - "$OUT/goyo-update.json" "$VERSION" "$ENGINE" "$MIN_OS" "$ZIP_NAME" "$SHA" "$SIZE" "$NOTES" $KEYS <<'PY'
import json, sys, datetime
out, version, engine, min_os, zip_name, sha, size, notes, *keys = sys.argv[1:]
asset = {"url": zip_name, "sha256": sha, "size": int(size)}
data = {
    "app": "GOYO LIVE STUDIO",
    "version": version,
    "date": datetime.date.today().isoformat(),
    "engine": engine,
    "minimum_os": {"macos": min_os},
    "notes": notes,
    "assets": {k: asset for k in keys},
}
with open(out, "w", encoding="utf-8") as f:
    json.dump(data, f, ensure_ascii=False, indent=2)
    f.write("\n")
PY

echo
echo "완료: 버전 $VERSION (엔진 libobs $ENGINE, $ARCH)"
echo "  $ZIP"
echo "  $OUT/goyo-update.json"
echo "두 파일을 같은 곳에 올리고, 앱의 설정 › 업데이트… 에서 goyo-update.json 주소를 정하세요."
