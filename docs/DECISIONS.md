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

## D-008 프리뷰·프로그램 구조 (2026-12-03, 2단계)
- 결정: 프로그램 = libobs 출력 채널 0에 연결된 전환(transition) 소스. 프리뷰는 출력과 무관하게 선택된 입력을
  `obs_source_video_render`로 직접 그린다. 프로그램 화면은 `obs_render_main_texture_src_color_only`로 최종 출력을 그린다.
- 이유: OBS Studio의 스튜디오 모드와 같은 구조라 송출·녹화 출력과 프로그램 화면이 항상 일치한다.

## D-009 vMix 방식 전환 (2026-12-03, 2단계)
- 결정: 전환이 끝나면 프리뷰와 프로그램 입력을 서로 바꾼다. CUT은 `obs_transition_set`(즉시), FADE/WIPE는 `obs_transition_start`(AUTO),
  T-bar는 MANUAL 모드 + `obs_transition_set_manual_time` (끝 10%에서 놓으면 완료, 처음 10%면 취소, 중간이면 유지).
  FTB는 대상 소스 없이(nullptr) 페이드하고, 다시 누르면 원래 프로그램으로 페이드한다.
  전환 종류를 바꿀 때는 OBS의 `SetTransition`처럼 `obs_transition_swap_begin/end`를 쓴다.
- 이유: vMix 사용 흐름과 같게 하면서, 전환 처리 자체는 OBS 프론트엔드 코드와 같은 API 사용법을 따른다.
- 전환 종료 시그널(`transition_video_stop`)은 그래픽 스레드에서 오므로 core는 주입된 `MainThreadPoster`로 메인 스레드에 넘기고,
  ui는 이를 Qt QueuedConnection으로 구현한다 (core는 Qt를 모름).

## D-010 효과 메뉴 구성 (2026-12-03, 2단계)
- FADE ▼: 크로스 페이드(`fade_transition`), 검정 경유 페이드(`fade_to_color_transition`)
- WIPE ▼: OBS 루마 와이프(`wipe_transition`)의 linear-h / linear-v / linear-topleft / iris 이미지
- MERGE ▼: 버튼만 두고 비활성 (이후 단계)
- QUICK PLAY: 마지막으로 누른 효과(FADE 또는 WIPE)로 자동 전환

## D-011 레벨 미터 스레드 처리 (2026-12-03, 2단계)
- 결정: `obs_volmeter` 콜백(오디오 스레드)은 원자 변수에 최대 피크만 기록하고, UI는 33ms 타이머로 읽어 그린다.
- 이유: 오디오 스레드에서 Qt를 건드리지 않는다는 절대 규칙. 시그널을 초당 수십 번 보내는 것보다 단순하고 가볍다.

## D-012 입력 2단계 임시 구조 (2026-12-03, 2단계)
- 결정: 2단계의 `core::Input`은 OBS 소스 하나를 감싼다. 모든 입력은 생성 시 `obs_source_inc_showing`으로 항상 재생 상태로 둔다
  (vMix처럼 프리뷰에 올리지 않아도 영상이 흐름). 미디어 입력은 `restart_on_activate=false`.
  번호 버튼 1~8로 프리뷰를 고른다. 3단계에서 "입력 = 장면" 구조로 확장한다.
- 테스트 입력: 단색, 그리고 ffmpeg로 빌드 시 만드는 테스트 패턴+비프 영상(`build/app/test-media`). ffmpeg가 없으면 두 번째도 단색.

## D-013 macOS 창 제목 표시줄 (2026-12-03, 2단계)
- 결정: macOS는 시스템 제목 표시줄(신호등 버튼)을 그대로 쓰고, design.png 오른쪽 위의 최소화/최대화/닫기 버튼은 macOS 외 OS에서만 표시.
- 이유: 프레임 없는 창은 macOS의 창 크기 조절·전체 화면·Mission Control 동작을 직접 구현해야 해서 비용이 크고, Mac 사용자에게 익숙한 방식이 낫다.
