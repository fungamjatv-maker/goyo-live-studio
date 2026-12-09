# 빌드 방법

현재 개발·검증 순서는 **macOS(Apple Silicon) 먼저**, Windows는 이후 (DECISIONS.md D-001 참고).

## 엔진과 의존성 버전

| 항목 | 버전 | 출처 |
|---|---|---|
| obs-studio (libobs + 공식 플러그인) | 33.0.1 태그 | `external/obs-studio` submodule |
| obs-deps (FFmpeg 8, x264, mbedTLS, SRT, RIST, FreeType, SIMDe 등) | 2026-10-23 | OBS CMake가 자동 다운로드 |
| Qt | 6.11.1 (obs-deps-qt6 2026-10-23) | OBS CMake가 자동 다운로드 |
| CMake | 3.28 이상 (OBS 요구: 3.28~3.30, 4.x에서도 동작 확인) | |

의존성 버전은 `external/obs-studio/CMakePresets.json`의 `dependencies` 항목에 고정되어 있고,
OBS CMake 구성 단계에서 `external/obs-studio/.deps/`에 내려받아 풀린다.
Qt를 따로 설치하지 않고 이 Qt를 그대로 쓴다 (OBS 플러그인과 같은 Qt 바이너리를 쓰기 위해).

## macOS

### 필요한 도구
- Xcode 26.5 이상 (OBS 33.0.1 요구 사항, macOS SDK 26.5 이상)
- CMake, Ninja, Git (Homebrew: `brew install cmake ninja`)
- 디스크 여유 공간 약 4 GB (소스 51 MB + 의존성 약 470 MB + CEF 약 410 MB + OBS 빌드 약 480 MB + 앱 약 460 MB, 압축 파일 임시 공간)

### 1) 소스 받기
```bash
git submodule update --init --depth 1 external/obs-studio
```

### 2) libobs와 필요한 OBS 플러그인 빌드
```bash
scripts/build-obs-macos.sh
```
- OBS는 macOS에서 Xcode 생성기만 지원하므로 Xcode 프로젝트로 빌드한다 (`build/obs`).
- OBS Studio UI, 스크립팅, obs-websocket, AJA, VST, 가상 카메라, Syphon, WebRTC, VLC는 끈다.
- 브라우저 소스(obs-browser)는 켠다 (D-050). CEF는 OBS CMake가 CMakePresets.json의 고정 버전(7871)으로 `.deps`에 내려받고,
  CEF 도우미 앱 4개(`browser-helper*`, EXCLUDE_FROM_ALL)는 스크립트가 따로 빌드한다.
  앱 번들에 넣을 때 `Chromium Embedded Framework.framework`와 도우미를 `Contents/Frameworks`에 두고 도우미 이름을 `GoyoLiveStudio Helper…`로 바꾼다.
- 빌드되는 플러그인: coreaudio-encoder, image-source, mac-avcapture(+legacy), mac-capture, mac-videotoolbox,
  obs-ffmpeg, obs-filters, obs-outputs, obs-transitions, obs-x264, rtmp-services, text-freetype2, obs-browser
  (frontend-tools는 OBS 코어 모듈 목록 때문에 빌드·번들은 되지만 로드하지 않음)

### 3) 앱 빌드
```bash
cmake -S . -B build/app -G Ninja
cmake --build build/app
```
빌드 후 단계에서 `cmake/macos/BundleObs.cmake`가 libobs, 그래픽 모듈, OBS 플러그인, 의존 dylib, Qt를
`build/app/GoyoLiveStudio.app` 안으로 복사하고 ad-hoc 서명한다.

### 4) 실행
```bash
build/app/GoyoLiveStudio.app/Contents/MacOS/GoyoLiveStudio
```
터미널에 libobs 버전과 로드된 모듈 목록이 출력된다.
- 인자 없이 실행하면 입력이 없는 빈 프로젝트로 시작한다 (입력은 "입력 추가" 또는 파일 끌어다 놓기로 만든다)
- 프로젝트 파일 경로(`*.goyo`)를 주면 그 프로젝트를 열고 시작

## 로그와 테스트 도구 (6단계)
- 일반 로그: `~/Library/Application Support/GOYO Live Studio/logs/` (최근 10개). 앱 메뉴 도움말 › 로그 폴더 열기
- 크래시 로그: 같은 폴더의 `crashes/` (콜 스택 + 최근 로그 200줄)
- 장시간 테스트: `scripts/soak-test.sh 2h 60s [미디어 파일]`
  - 로컬 RTMP 수신기 2개(ffmpeg)를 띄우고 입력 8개 + 송출 2개 + 녹화를 돌린 뒤 스스로 종료
  - 결과 CSV: `~/Library/Application Support/GOYO Live Studio/soak/soak-*.csv`
  - 녹화는 `soak/rec/`에 10분 조각으로 남기고 이전 조각은 지운다 (`SOAK_SEGMENT_MIN`으로 조각 길이 변경)
- 싱크 측정: 입력 추가 › 싱크 테스트(플래시·비프)를 프로그램에 올려 녹화한 뒤 `scripts/sync-check.py <파일>`
  - 자동 측정: `GoyoLiveStudio <프로젝트.goyo> --record-for 8` (녹화 후 종료, 로그에 "[test] 녹화 끝: <경로>")
  - 개별 녹화: `GoyoLiveStudio <프로젝트.goyo> --iso-for 6` (고른 입력을 따로 녹화 후 종료, 로그에 "[test] 개별 녹화 끝: <번호> <경로>", D-048)
  - 보정 값: 메뉴 오디오 › 오디오 싱크 보정… (기본 70 ms, D-027)
- 외부 출력 확인: `GoyoLiveStudio <프로젝트.goyo> --external-test 8` (프로그램·프리뷰 출력 창을 띄우고 DeckLink 시작을 시도한 뒤 종료, 로그에 "[test] …")
- DeckLink: OBS 빌드에서 `ENABLE_DECKLINK=ON` (scripts/build-obs-macos.sh). 장치 드라이버(Blackmagic Desktop Video)는
  사용자가 설치하며, 없으면 decklink 모듈이 로드되지 않고 설정 창에 안내가 나온다
- NDI: 헤더는 `external/ndi/include`(NDI SDK 6.3 헤더, MIT)에 들어 있어 빌드에 따로 필요한 것은 없다.
  실행하려면 NDI 런타임 설치: https://downloads.ndi.tv/SDK/NDI_SDK_Mac/libNDI_for_Mac.pkg (→ /usr/local/lib/libndi.dylib),
  Windows는 http://ndi.link/NDIRedistV6 (NDI_RUNTIME_DIR_V6 환경 변수 폴더)
- 자막 편집 창 확인: `GoyoLiveStudio <자막 입력이 있는 프로젝트> --title-editor-test 7` (첫 자막의 편집 창을 열어 글자·템플릿을 바꾼 뒤 취소하고 종료)
- 플레이리스트 확인: `GoyoLiveStudio <프로젝트> --playlist-test 25` (프로젝트의 플레이리스트, 없으면 모든 입력으로 반복 플레이리스트를 만들어 녹화하며 진행하고 종료)
- 매크로 확인: `GoyoLiveStudio <매크로가 있는 프로젝트> --macro-test 14` (매크로 창을 띄우고 단축키가 있는 첫 매크로를 키 입력으로 실행, 끝에 `<프로젝트>.saved.goyo`로 저장하고 종료)
- 버스 볼륨 확인: `GoyoLiveStudio <BUS A가 켜진 입력이 있는 프로젝트> --bus-test 2` (BUS A 볼륨·마스터 음소거·입력 음소거·페이더·AFV를 단계마다 바꾸며 트랙 1·2 최고 레벨을 로그에 남기고 종료, 저장 안 함)
- 버스 장치 출력 확인: `GoyoLiveStudio <BUS A가 켜진 입력이 있는 프로젝트> --bus-out-test 5` (BUS A를 시스템 기본 출력으로 -50 dB로 내보내 재생 시간·끊김·피크를 로그에 남기고 종료, 앱 설정은 바꾸지 않음)
- 버스 페이드 확인: `GoyoLiveStudio <BUS A가 켜진 입력이 있는 프로젝트> --bus-fade-test 1000` (그 입력을 AFV로 두고 페이드·FTB·컷·오버레이를 1000 ms로 실행하며 MASTER·BUS A 레벨을 0.1초마다 로그에 남기고 종료, 저장 안 함)
- 헤드폰 확인: `GoyoLiveStudio <오디오 입력이 둘 있는 프로젝트(하나는 BUS A 켜짐)> --headphone-test 2` (헤드폰을 시스템 기본 출력으로 -50 dB 이하로 내보내며 헤드폰 볼륨·마스터·솔로 단계마다 레벨을 로그에 남기고 종료, 앱 설정은 바꾸지 않음)
- 업데이트 확인: `GoyoLiveStudio <프로젝트> --update-test dialog|install|rollback` (설정의 업데이트 주소로 확인. install은 새 버전을 내려받아 바꿔 끼우고 다시 실행, rollback은 보관된 이전 버전으로. 실제 앱이 바뀌므로 복사본으로 시험할 것, docs/UPDATE.md)
- 화면 캡처 비교: `GoyoLiveStudio <프로젝트> --window-rect 40,80,1672,941` (창 위치·크기 고정)
- NDI 수신 확인 도구: `clang++ -std=c++17 -O2 -I external/ndi/include scripts/ndi-check.cpp -o build/ndi-check` 후
  앱에서 NDI 출력을 켜고 `build/ndi-check GOYO 8` (해상도·fps·소리·싱크 표시)

## Windows (2026-12-09 VS 2026 + MSVC 14.52로 빌드·실행 확인)

### 필요한 도구
- Visual Studio 2026(또는 2022) + "C++를 사용한 데스크톱 개발" 워크로드, Windows SDK 10.0.22621 이상
- Git, CMake 3.28 이상. PATH에 없으면 휴대용 판을 `tools\git`(MinGit), `tools\cmake`에 풀어 두고 PATH 앞에 붙인다 (`tools/`는 git 제외)

### 빌드와 실행
```powershell
git submodule update --init --depth 1 external/obs-studio
powershell -ExecutionPolicy Bypass -File scripts\build-obs-windows.ps1 Release
cmake -S . -B build\app -G "Visual Studio 18 2026" -A x64
cmake --build build\app --config Release --parallel
build\app\dist\Release\bin\64bit\GoyoLiveStudio.exe
```
- OBS 빌드 스크립트는 VS 버전(`GOYO_VS_GENERATOR`로 바꿀 수 있음)과 가장 새 Windows SDK를 스스로 고른다
- 새 MSVC가 OBS 33.0.1 코드에 새 경고를 내므로 OBS 빌드는 `CMAKE_COMPILE_WARNING_AS_ERROR=OFF` (D-103)
- 로그: `%APPDATA%\GOYO Live Studio\logs\`
