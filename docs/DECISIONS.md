# 설계 결정 기록

## D-001 macOS 먼저 개발 (2026-12-03)
- 결정: macOS(Apple Silicon)에서 먼저 개발·검증하고, Windows 빌드는 macOS 기능이 안정된 뒤 맞춘다.
- 이유: 사용자 요청. 현재 개발 장비가 Mac. 코드와 CMake는 처음부터 플랫폼 분기를 두되, 실제 빌드 확인은 Mac만 한다.

## D-002 obs-studio를 별도 CMake 빌드로 분리 (2026-12-03)
- 결정: obs-studio를 우리 CMake 프로젝트에 `add_subdirectory`로 넣지 않고, `scripts/build-obs-macos.sh`로 먼저
  따로 빌드한 다음 빌드 트리의 `libobsConfig.cmake`를 `find_package(libobs)`로 가져온다.
- 이유:
  - OBS CMake는 최상위 프로젝트 전제(bootstrap, 버전·서명·번들 설정)이고 macOS에서는 Xcode 생성기를 강제한다.
    우리 앱은 Ninja 등 아무 생성기로 빌드할 수 있게 하려면 분리하는 편이 단순하다.
  - OBS 소스를 고치지 않고(절대 규칙) CMake 옵션만으로 필요 없는 기능을 끌 수 있다.
  - OBS는 자주 다시 빌드할 필요가 없어서, 앱 반복 빌드가 빨라진다.

## D-003 Qt와 서드파티 의존성은 OBS가 고정한 사전 빌드본 사용 (2026-12-03)
- 결정: Qt 6.11.1과 FFmpeg 등은 OBS 33.0.1이 `CMakePresets.json`에 고정한 obs-deps를 그대로 쓴다. Homebrew Qt는 쓰지 않는다.
- 이유: OBS 플러그인과 같은 바이너리를 써야 ABI·버전 충돌이 없고, Mac/Windows 모두 같은 버전으로 맞출 수 있다.

## D-004 macOS 앱 번들 배치 (2026-12-03)
- 결정: `GoyoLiveStudio.app/Contents/Frameworks`에 libobs.framework, libobs-opengl/metal, obs-deps dylib, Qt 프레임워크를,
  `Contents/PlugIns`에 OBS 플러그인(.plugin)과 Qt 플러그인(platforms, styles, imageformats)을 둔다. `Resources/qt.conf`로 Qt 플러그인 경로 지정.
- 이유: OBS 바이너리의 rpath가 `@executable_path/../Frameworks`로 고정되어 있고, libobs 33의 코어 모듈 로더
  (`libobs/obs-core-modules-loader-mac.m`)가 `[NSBundle mainBundle] builtInPlugInsURL`에서 `<이름>.plugin`을 찾는다.
  OBS.app과 같은 배치다.

## D-005 frontend-tools 모듈은 로드하지 않음 (2026-12-03)
- 결정: libobs의 코어 모듈 목록은 빌드 시 켜진 플러그인으로 고정되며 frontend-tools(Qt 기반 OBS Studio 도구 창)가 포함된다.
  파일은 번들에 넣되(없으면 로더가 이후 모듈 로드를 중단함), `obs_add_safe_module`로 필요한 모듈만 허용해 로드되지 않게 한다.
- 이유: OBS Studio 프론트엔드 API에 의존하는 기능이라 우리 앱에서는 의미가 없고, 숨은 창 객체를 만든다.

## D-006 초기 비디오·오디오 설정과 렌더러 (2026-12-03)
- 결정: 1920x1080 30p, NV12, Rec.709 Partial, Bicubic, 48 kHz 스테레오. macOS 렌더러는 `libobs-opengl.dylib`.
- 이유: ROADMAP 1단계 요구. 렌더러는 OBS Studio 기본값(Metal은 OBS에서도 실험 기능)과 맞춘다.
  그래픽 모듈 이름은 OBS 프론트엔드처럼 실제 파일 이름을 넘긴다 (확장자가 없으면 libobs가 `.so`를 붙임).

## D-007 core / ui 분리 (2026-12-03)
- 결정: `src/core`(정적 라이브러리 goyo-core)는 libobs에만 의존하고 Qt에 의존하지 않는다. `src/ui`는 core의 공개 헤더만 사용한다.
- 이유: CLAUDE.md 구조 규칙. libobs 로그 콜백 등 다른 스레드에서 오는 호출이 UI를 직접 건드리지 않도록 경계를 분명히 한다.
