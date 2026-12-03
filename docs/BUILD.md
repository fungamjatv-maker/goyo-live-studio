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
- 디스크 여유 공간 약 3 GB (소스 51 MB + 의존성 약 470 MB + OBS 빌드 약 300 MB + 앱 약 140 MB, 압축 파일 임시 공간)

### 1) 소스 받기
```bash
git submodule update --init --depth 1 external/obs-studio
```

### 2) libobs와 필요한 OBS 플러그인 빌드
```bash
scripts/build-obs-macos.sh
```
- OBS는 macOS에서 Xcode 생성기만 지원하므로 Xcode 프로젝트로 빌드한다 (`build/obs`).
- OBS Studio UI, 스크립팅, 브라우저 소스(CEF), obs-websocket, AJA, DeckLink, VST, 가상 카메라, Syphon, WebRTC, VLC는 끈다.
- 빌드되는 플러그인: coreaudio-encoder, image-source, mac-avcapture(+legacy), mac-capture, mac-videotoolbox,
  obs-ffmpeg, obs-filters, obs-outputs, obs-transitions, obs-x264, rtmp-services, text-freetype2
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
- `--demo`: 개발용 테스트 입력(단색, 테스트 패턴 영상, 타이틀)으로 시작
- 프로젝트 파일 경로(`*.goyo`)를 주면 그 프로젝트를 열고 시작

### 개발용 테스트 미디어
`ffmpeg`가 PATH에 있으면 앱 빌드 시 `build/app/test-media/goyo-test-pattern.mp4`(테스트 패턴 + 1kHz 비프, 30초)를 만들어
`--demo` 실행 시 2번 테스트 입력으로 쓴다. 끄려면 `-DGOYO_DEV_TEST_MEDIA=OFF`.

## Windows (예정)
- Visual Studio 2022 이상, CMake, Git
- `scripts/build-obs-windows.ps1` (작성 예정): 같은 CMake 옵션으로 Visual Studio 생성기 사용
- `cmake/GoyoObs.cmake`의 의존성 경로 규칙은 Windows `.deps` 폴더 이름(`obs-deps-*-x64`)에 맞춰 확장 예정
