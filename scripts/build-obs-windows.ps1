# libobs와 GOYO LIVE STUDIO에 필요한 OBS 공식 플러그인만 빌드한다 (Windows x64).
# OBS 소스는 수정하지 않고, CMake 옵션으로 필요 없는 기능만 끈다 (scripts/build-obs-macos.sh와 같은 구성).
# 사용법: powershell -ExecutionPolicy Bypass -File scripts\build-obs-windows.ps1 [Release|Debug|RelWithDebInfo]
param([string]$Config = 'Release')
$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $PSScriptRoot
$ObsSrc = Join-Path $Root 'external\obs-studio'
$ObsBuild = Join-Path $Root 'build\obs'

if (-not (Test-Path (Join-Path $ObsSrc 'CMakeLists.txt'))) {
	throw 'external/obs-studio 가 비어 있습니다. 먼저 실행: git submodule update --init --depth 1 external/obs-studio'
}

# OBS CMake는 plugins/obs-browser, plugins/obs-websocket 서브모듈 존재를 확인한다 (기능은 꺼도 파일은 필요)
# 윈도우 카메라 입력(win-dshow)은 deps/libdshowcapture/src 서브모듈이 필요하다
git -C $ObsSrc submodule update --init --depth 1 plugins/obs-browser plugins/obs-websocket deps/libdshowcapture/src
if ($LASTEXITCODE) { throw 'OBS 서브모듈을 받지 못했습니다' }
# libdshowcapture는 안에 서브모듈(capture-device-support)이 하나 더 있다
git -C (Join-Path $ObsSrc 'deps\libdshowcapture\src') submodule update --init --depth 1
if ($LASTEXITCODE) { throw 'libdshowcapture 서브모듈을 받지 못했습니다' }

# OBS는 git describe로 버전을 읽는다. 서브모듈을 얕게 받으면 태그가 없으므로 고정 태그만 따로 받는다
# (32비트 도우미용 하위 CMake 실행에는 명령줄 옵션이 넘어가지 않아 OBS_VERSION_OVERRIDE로는 부족하다)
git -C $ObsSrc fetch --depth 1 origin tag 33.0.1
if ($LASTEXITCODE) { throw 'OBS 버전 태그를 받지 못했습니다' }

# CMake 4는 오래된 cmake_minimum_required를 거부한다. 하위 CMake 실행에도 적용되도록 환경 변수로 준다
$env:CMAKE_POLICY_VERSION_MINIMUM = '3.5'

# 의존성(obs-deps, Qt6, CEF)은 OBS CMake가 buildspec.json의 고정 버전으로 external/obs-studio/.deps 에 내려받는다.
# 값에 점이 든 옵션은 PowerShell이 나누지 않도록 따옴표로 감싼다
cmake -S $ObsSrc -B $ObsBuild -G 'Visual Studio 17 2022' -A x64 `
	'-DCMAKE_SYSTEM_VERSION=10.0.22621' `
	-DENABLE_FRONTEND=OFF `
	-DENABLE_SCRIPTING=OFF `
	-DENABLE_BROWSER=ON `
	-DENABLE_WEBSOCKET=OFF `
	-DENABLE_AJA=OFF `
	-DENABLE_DECKLINK=ON `
	-DENABLE_VST=OFF `
	-DENABLE_VIRTUALCAM=OFF `
	-DENABLE_WEBRTC=OFF `
	-DENABLE_VLC=OFF `
	-DENABLE_SERVICE_UPDATES=OFF `
	-DENABLE_COMPAT_UPDATES=OFF
if ($LASTEXITCODE) { throw 'OBS CMake 구성 실패' }

cmake --build $ObsBuild --config $Config --parallel -- /nologo /verbosity:minimal
if ($LASTEXITCODE) { throw 'OBS 빌드 실패' }
# 브라우저 입력(obs-browser)의 CEF 도우미 obs-browser-page.exe 는 EXCLUDE_FROM_ALL 이라 따로 빌드한다 (D-050)
cmake --build $ObsBuild --config $Config --target obs-browser-helper -- /nologo /verbosity:minimal
if ($LASTEXITCODE) { throw '브라우저 도우미 빌드 실패' }

# 내려받은 의존성 압축 파일은 풀린 뒤 필요 없으므로 지워서 디스크를 아낀다
Remove-Item -ErrorAction SilentlyContinue (Join-Path $ObsSrc '.deps\*.zip'), (Join-Path $ObsSrc '.deps\*.tar.xz')

"OBS 빌드 완료: $ObsBuild ($Config)"
