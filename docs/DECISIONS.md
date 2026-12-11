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

## D-014 입력 = 비공개 장면 하나 (2026-12-03, 3단계)
- 결정: `core::Input`은 비공개 장면(`obs_scene_create_private`) 하나와 그 안의 비공개 내용 소스 하나(카메라·미디어·타이틀 등)로 이루어진다.
  프리뷰·프로그램·오버레이·썸네일은 장면 소스(`source()`)를 그리고, 설정·오디오·미디어 제어·미터는 내용 소스(`content()`)를 쓴다.
  내용은 OBS의 "화면에 맞춤"과 같이 `OBS_BOUNDS_SCALE_INNER` + 가운데 정렬로 캔버스에 맞추고, 타이틀만 원래 크기로 화면 아래쪽 가운데(로워서드 위치)에 둔다.
  모든 입력은 장면에 `obs_source_inc_showing`을 걸어 항상 재생 상태로 둔다(하위 소스까지 함께 적용됨).
- 이유: ROADMAP 3단계 요구. 장면으로 감싸 두면 이후 한 입력 안에 레이어(배경+로고 등)를 더하거나 위치·크기를 조정해도
  스위처·오버레이·출력 쪽 코드는 그대로다. 비공개 소스라 OBS 소스 목록·이름 중복 규칙과 무관하고 이름을 자유롭게 바꿀 수 있다.
- 참고: libobs 33은 캔버스 없이 장면을 만들면 "Attempted to add Scene without specifying a canvas" 경고를 남기고 기본 캔버스를 쓴다.
  `obs_canvas_scene_create`는 공개(이름 있는) 장면만 만들 수 있어 비공개 장면을 유지하고 경고는 무시한다(동작은 기본 캔버스와 같음).

## D-015 오버레이 채널 1~4 (2026-12-03, 3단계)
- 결정: libobs 출력 채널 1~4에 각각 `fade_transition` 비공개 소스를 연결해 오버레이 채널로 쓴다.
  올리기 = `obs_transition_start(AUTO, 500ms, 입력 장면)`, 내리기 = 대상 `nullptr`로 페이드. 같은 입력을 다시 누르면 내린다.
- 이유: libobs는 출력 채널을 번호 순서로 겹쳐 그리므로 채널 0(프로그램 전환) 위에 자동으로 얹히고, 프로그램 화면·송출·녹화가 모두 같은 결과를 받는다.
  OBS의 다운스트림 키어 플러그인도 같은 방식이다. 입력 삭제 시에는 페이드 중이어도 `obs_transition_set(nullptr)`로 즉시 뗀다.

## D-016 입력 종류와 분류 (2026-12-03, 3단계)
| 종류 | OBS 소스 ID | 필터 탭 |
|---|---|---|
| 카메라 | `macos-avcapture` | 카메라 |
| 화면 캡처 | `screen_capture` (ScreenCaptureKit) | 미디어 |
| 미디어 | `ffmpeg_source` (로컬 파일, 반복, 다시 시작 안 함) | 미디어 |
| 이미지 | `image_source` | 미디어 |
| 타이틀 | `text_ft2_source_v2` | 타이틀 |
| SRT 수신 | `ffmpeg_source` 네트워크 입력 `srt://0.0.0.0:9000?mode=listener`, mpegts | 모바일 |
| 단색 | `color_source_v3` | (전체에서만) |
- (D-050에서 바뀜) 브라우저 입력은 이 단계에서 메뉴에 비활성으로만 둔다. CEF(obs-browser)는 번들 크기(수백 MB)와 별도 헬퍼 앱 서명 문제가 있고
  디스크 여유도 부족해 나중 단계에서 따로 붙인다.
- Windows 소스 ID(dshow_input 등)는 Windows 빌드 단계에서 같은 표에 추가한다.

## D-017 입력 설정 창은 obs_properties로 자동 생성 (2026-12-03, 3단계)
- 결정: `PropertiesDialog`가 내용 소스의 `obs_properties`를 읽어 편집 위젯을 만든다(OBS Studio의 속성 보기와 같은 방식).
  값을 바꾸면 `obs_property_modified` → `obs_source_update`로 바로 반영하고, 속성 목록이 바뀌면 다음 이벤트 루프에서 다시 그린다.
  취소하면 열 때 복사해 둔 설정으로 `obs_source_reset_settings`. 새 입력(파일 입력 제외)은 만든 직후 이 창을 열고, 취소하면 입력을 지운다(OBS와 동일).
- 예외 기록: ui는 core 공개 인터페이스만 쓰는 것이 원칙이나, 속성 창만은 `core::Input::properties()`가 돌려준 obs_properties를
  직접 읽는다. 플러그인마다 다른 수백 가지 설정을 core에서 다시 감싸는 것은 이득이 없고, 엔진 제어가 아닌 설정 데이터 읽기뿐이다.
- 설명 문자열은 libobs를 `ko-KR`로 시작했으므로 플러그인 번역(한국어)이 그대로 나온다.

## D-018 프로젝트 파일 (2026-12-03, 3단계)
- 결정: 확장자 `.goyo`, 내용은 obs_data JSON. `format: "goyo-live-studio-project"`, `version: 1`, 입력 목록(번호·이름·종류·즐겨찾기·볼륨·음소거·소스 설정),
  프로그램/프리뷰 번호, 오버레이 채널별 입력 번호, 전환 설정. 저장은 `obs_data_save_json_pretty_safe`(임시 파일 → 교체, 이전 파일은 `.bak`),
  열기는 `obs_data_create_from_json_file_safe`(손상 시 `.bak` 사용). OBS 프론트엔드의 장면 컬렉션 저장과 같은 방식이다.
- 최근 프로젝트 경로 목록은 QSettings에 둔다(비밀값이 아니므로 평문 무방). 스트림 키 등 비밀값은 프로젝트 파일에 넣지 않는다(5단계에서 키체인).
- 실행 인자: 프로젝트 파일 경로를 주면 열고, 없으면 빈 프로젝트. (D-020에서 `--demo` 테스트 입력 제거)

## D-019 macOS 메뉴 막대 (2026-12-03, 3단계)
- 결정: macOS에서는 시스템 메뉴 막대에 "파일"(새로 만들기·열기·저장·다른 이름으로, ⌘N/⌘O/⌘S/⇧⌘S)과 "입력 › 입력 추가"를 둔다.
  다른 OS는 메뉴 막대를 숨기고 design.png처럼 상단 바 버튼과 단축키만 쓴다.
- 이유: Mac 사용자에게 익숙하고, 단축키가 어느 위젯에 초점이 있든 동작한다.

## D-020 vMix식 입력 창 (2026-12-03, 3단계 보완)
- 사용자 요청: 미리 만든 테스트 입력(자막·영상) 없이 시작하고, 입력 창 디자인과 기능을 vMix처럼, 파일을 끌어다 놓아 입력 추가.
- 참고한 vMix 동작: 입력마다 Close / Quick Play / Cut / Loop, 오버레이 1~4, Audio, 설정(톱니) 버튼. 썸네일을 누르면 프리뷰,
  입력 이름을 누르면 설정. 탐색기에서 파일을 입력 목록 빈 곳에 끌어다 놓으면 입력 생성. 입력 번호 = 목록 위치.
- 결정:
  - 시작 시 입력 없음. `--demo`와 빌드 시 테스트 미디어 생성(GOYO_DEV_TEST_MEDIA) 제거.
  - 타일: 헤더(종류 아이콘·번호·이름·PGM/PVW·닫기) / 썸네일 / 미디어 위치 막대(누르면 이동) / QUICK PLAY·CUT·LOOP / 오버레이 1~4·오디오·미니 미터·설정.
  - 입력의 QUICK PLAY·CUT은 프리뷰를 거치지 않고 그 입력을 바로 프로그램으로 보내고 프리뷰는 그대로 둔다
    (`Switcher::sendToProgram`). 그 입력이 이미 프리뷰면 일반 전환과 같이 프리뷰·프로그램을 바꾼다.
  - LOOP는 로컬 미디어만. ffmpeg_source는 looping만 바뀌면 재생을 다시 시작하지 않는다(플러그인 소스 확인).
  - 번호 = 위치: 삭제·순서 변경 때 1부터 다시 매긴다(`Studio::renumber`). 프로젝트 파일 번호도 위치 순서.
  - 끌어다 놓기:
    - Finder 파일 → 입력 영역: 확장자로 미디어(영상·음악) / 이미지 구분, 여러 개면 각각 입력. `.goyo`는 프로젝트 열기.
    - 파일 → PREVIEW: 만들고 프리뷰로, → PROGRAM: 만들고 바로 CUT.
    - 입력 타일 → 다른 타일: 그 자리로 순서 변경, → PREVIEW: 프리뷰로, → PROGRAM: 바로 CUT.
    - 타일 끌기는 썸네일·헤더에서 시작(누르고 움직이면 끌기, 그냥 놓으면 선택). MIME `application/x-goyo-input`(입력 번호).
  - 입력 목록 끝에 "입력 추가 / 파일을 끌어다 놓기" 빈 칸(누르면 입력 종류 메뉴). 필터·검색 중에는 숨김.
- 이유: 사용자 요청과 vMix 사용 흐름. 썸네일은 네이티브 화면(obs_display)이라 끄는 동안 이름표 이미지를 따로 그린다.

## D-021 입력 창에서 분류 탭·검색 제거 (2026-12-03, 3단계 보완)
- 사용자 요청: vMix처럼 입력 창 위에 카메라·모바일·미디어 등의 분류 탭 없이, 빈 곳에서 바로 입력을 추가하는 방식.
- 확인한 vMix 동작: 모든 종류의 입력이 하나의 입력 목록에 놓이고, 입력 추가는 왼쪽 아래 Add Input 버튼과 빈 곳에 파일 끌어다 놓기.
  vMix의 색상 탭은 사용자가 직접 만들어 이름 붙이는 선택 기능이고, 고정된 종류별 필터가 아니다.
- 결정: design.png·ROADMAP의 필터 탭과 검색창을 없앤다(사용자 요청 우선). 입력 창은 테두리 있는 빈 목록 하나.
  빈 곳을 두 번 누르거나 오른쪽 클릭하면 입력 추가 메뉴, 입력이 없으면 가운데에 안내 문구. 목록 끝의 "입력 추가" 칸도 없앤다.
  입력 분류(category)와 즐겨찾기 값은 core·프로젝트 파일에 남겨 두어, 나중에 vMix식 사용자 탭을 만들 때 쓴다.

## D-022 vMix식 색 분류 탭·검색, 타일 모양, 오버레이 8채널 (2026-12-03, 3단계 보완, D-021 일부 대체)
- 사용자 요청: 입력 창 왼쪽 위의 vMix 색 탭을 디자인과 기능 모두 vMix와 같게 (vMix 화면 캡처 제공).
- 확인한 vMix 동작 (vMix 도움말 Categories, vMix 29 소식):
  회색 = 전체 입력, 빨강·초록·주황·보라·청록·파랑 6개 분류 색, 맨 오른쪽 돋보기 = 검색어를 묻고 이름이 맞는 입력만 보기.
  타일을 색 버튼에 끌어다 놓거나 입력 설정에서 분류를 정하고, 분류를 정하면 입력 설정 버튼이 그 색으로 바뀐다.
  vMix 29부터 오버레이 8채널, 타일에 GO 버튼.
- 결정:
  - core: 종류별 분류(Category, D-021에서 남겨 둔 값)를 없애고 `Input::ColorTag`(없음 + 6색)로 바꾼다.
    프로젝트 파일 입력 항목에 `"color"` 문자열("", "red" …)로 저장. 기존 파일은 값이 없으면 "분류 없음".
  - 입력 창 위 색 탭 8개(회색, 6색, 돋보기). 회색에 타일을 놓으면 분류 해제(vMix에는 없는 동작이지만 해제 방법이 필요).
    색으로 거른 결과가 비면 안내 문구. 타일 오른쪽 클릭 메뉴에도 "분류 색" 하위 메뉴.
  - 타일: 헤더는 번호 상자 + 이름 + X, 프로그램이면 초록·프리뷰면 주황·나머지 남색 (PGM/PVW 글자 뱃지와 종류 아이콘은 뺌).
    1줄 오버레이 1~4 · GO · CUT · LOOP, 2줄 오버레이 5~8 · AUDIO · 설정(분류 색). 썸네일 오른쪽에 세로 오디오 미터.
    QUICK PLAY는 vMix 29 이름에 맞춰 GO로 바꿈 (동작은 같음: 마지막 효과로 프로그램 전환, 프리뷰 유지).
  - 오버레이 채널 4 → 8 (libobs 출력 채널 1~8, MAX_CHANNELS 64 안). 즐겨찾기 메뉴는 vMix에 없어 메뉴에서 뺌(값은 남김).

## D-023 분류 이름 (vMix Input Categories 라벨) (2026-12-03, 3단계 보완)
- 사용자 요청: 색 탭에 이름을 넣을 수 있게.
- 확인한 vMix 동작 (도움말 Categories, help25·28·29): 분류 버튼을 오른쪽 클릭하면 "Input Categories" 창이 열리고
  기본 6색(과 사용자 분류)에 이름(label)을 붙인다. 회색 전체·검색 버튼은 이름을 바꾸지 않는다.
  선택한 분류는 탭과 입력 목록 사이의 같은 색 구분선으로 표시한다.
- 결정:
  - Studio가 분류 색마다 이름을 갖고, 프로젝트 파일 `"categories": [{"color","label"}]`로 저장. 새 프로젝트면 비움.
  - 색 탭 오른쪽 클릭(또는 메뉴 입력 › 입력 분류 이름…) → "입력 분류" 창: 색 견본 + 이름 칸 6줄, 비우면 색만 표시.
    메뉴 항목은 vMix에 없지만 macOS 메뉴 막대에서도 열 수 있게 함(백그라운드 자동 확인에도 쓰임).
  - 이름이 있는 탭은 색 위에 흰 글자로 이름을 보이며 글자만큼 넓어진다(최대 140px). 타일 메뉴·설정 버튼 도움말·빈 목록 안내도 이름을 쓴다.
  - 탭 아래 3px 구분선이 선택한 분류 색으로 바뀐다(전체 = 회색).
  - 회색 탭은 사용자 요청으로 기본부터 "전체" 글자를 보인다 (vMix는 글자 없는 회색 칸).
  - vMix의 사용자 분류(최대 16개 추가)는 아직 만들지 않음. 필요하면 이후에 추가.
- 구현 메모: 탭 오른쪽 클릭은 이벤트 필터 대신 `customContextMenuRequested`로 받는다
  (이벤트 필터로 받았을 때 시작 직후 분류 창이 저절로 뜨는 문제가 있었음).

## D-024 오디오 믹서 구조 (2026-12-04, 4단계)
- 확인한 libobs 동작 (33.0.1 소스):
  - `obs-audio.c audio_callback`: 출력 채널(view channel)에 올라간 소스와 그 활성 트리만 믹스한다.
    채널 소스가 root node, 장면·전환이 자식 소리를 섞는다 (`scene_audio_render`).
  - 같은 개별 오디오 소스가 트리에 두 번 이상 나오면 `push_audio_tree2`가 중복으로 표시하고,
    장면·전환에서는 빼고 root node로 한 번만 믹스한다 (`audio_is_duplicated`).
  - libobs 33에는 마스터 볼륨 API가 없다 (obs.h에 없음).
  - 모니터링은 `obs_source_set_monitoring_enabled`(set_monitoring_type은 deprecated).
    재생은 활성 소스만, 음소거는 무시, 소스 볼륨(user_volume)은 적용 (`coreaudio-output.c on_audio_playback`).
  - 트랙(믹서)은 `obs_source_set_audio_mixers` 비트. 소스 기본값은 0xFF(모든 트랙).
- 결정:
  - **버스 = 트랙**: MASTER = 트랙 1, BUS A = 트랙 2, BUS B = 트랙 3. 입력의 M/A/B 버튼이 audio_mixers 비트.
    새 입력은 MASTER만(vMix 기본). 5단계 녹화·송출은 이 트랙 번호를 인코더 믹서로 고른다.
  - **AFV**: 켜면 지금처럼 프로그램·오버레이 경로로만 소리가 난다(전환 효과와 함께 페이드).
    끄면 내용 소스를 "오디오 버스 장면"(출력 채널 9)에 보이는 항목으로 넣어 항상 믹스한다.
    같은 입력이 프로그램에도 있으면 libobs 중복 처리로 한 번만 섞인다 (실행 확인: CUT 전후 MASTER 레벨 같음).
    기본값: 오디오 장치 입력은 꺼짐, 나머지는 켜짐.
  - 오디오 버스 장면의 영상은 우리 코드에 등록한 필터 `goyo_audio_only_filter`(video_render가 아무것도 안 그림)로 막는다.
    별도 view/믹스를 만들면 영상 렌더링 비용이 들고, 장면 항목을 숨기면 소리도 빠지므로 이 방법을 택함.
  - **마스터 페이더**: 각 입력의 실제 볼륨 = 채널 페이더 × 마스터. 그래서 마스터가 BUS A/B에도 걸린다(제한, 문서화).
    입력 미터는 마스터 배율을 되돌려 채널 페이더 기준으로 보인다. MASTER/BUS 미터는 `obs_add_raw_audio_callback`(트랙별 믹스 결과).
  - **버스 볼륨(BUS A/B 페이더)**: libobs에 트랙별 볼륨이 없어 이번 단계는 레벨 표시만. 필요하면 출력 단계에서 처리.
  - **헤드폰**: libobs 모니터링 장치(앱 설정 QSettings에 저장, 프로젝트와 무관). 기본은 "사용 안 함"
    (vMix는 기본 장치로 내보내지만, 마이크 입력이 스피커로 나가 하울링이 날 수 있어 사용자가 고르게 함).
    솔로가 있으면 솔로 입력만, 없으면 MASTER로 나가고 음소거가 아닌 입력 전체를 모니터링 → 헤드폰 ≈ MASTER.
    실행 확인: 외장 헤드폰으로 BGM(440 Hz) 재생을 사용자가 직접 들어 확인함 (2026-12-04).
    한계: AFV 입력은 프로그램에 없으면 비활성이라 솔로해도 들리지 않는다(libobs가 비활성 소스는 재생하지 않음).
  - 페이더 눈금은 OBS 믹서와 같은 `obs_fader`(OBS_FADER_LOG, -96~0 dB).
  - 입력 종류에 "오디오 장치"(macOS coreaudio_input_capture / Windows wasapi_input_capture) 추가.
  - 프로젝트 파일: 입력에 `afv`, `buses`, 루트에 `audio.master_volume`. 솔로는 저장하지 않음.
  - "버스 라우팅" 줄: MASTER/BUS A/BUS B 중 오른쪽 버스 스트립에 보일 버스 선택. 믹스마이너스는 원격 게스트 단계로 미룸.
  - 화면 갱신: Studio의 setInput…/setMasterVolume → onAudioChanged → 믹서·타일·모니터 표시 갱신.

## D-025 녹화와 동시 송출 (2026-12-04, 5단계)
- 확인한 사실 (obs-studio 33.0.1 소스):
  - 프론트엔드 `BasicOutputHandler GetStreamOutputType`: 서비스 프로토콜 RTMP/RTMPS → `rtmp_output`, SRT/RIST → `ffmpeg_mpegts_muxer`.
  - 송출 시작 전 `obs_output_set_reconnect_settings(out, 25, 2)`(기본: 재접속 켬, 2초, 25회).
    출력 시그널 `reconnect`(timeout_sec) / `reconnect_success` / `stop`(code).
  - 단순 모드 녹화: Apple VT는 rate_control CRF, profile high, quality 50(높은 품질)/70.
    하이브리드 MP4 = `mp4_output`, 그 밖 = `ffmpeg_muxer`(별도 실행 파일 `obs-ffmpeg-mux`를 실행 파일과 같은 폴더에서 찾음).
  - 종료할 때 OBS는 동작 중인 출력이 있으면 확인 창을 띄우고, 출력 해제(강제 정지)로 끝낸다.
- 결정:
  - `core::Outputs`(Studio가 소유, 가장 먼저 파괴)가 채널·녹화를 관리. UI는 공개 함수와 onChanged만 쓴다.
  - **인코더 공유**: 송출 채널이 모두 영상·오디오 인코더 한 벌을 함께 쓴다(채널마다 출력·서비스만 따로).
    송출 중 인코더 설정은 바꾸지 않는다(`obs_encoder_active`면 그대로). 녹화는 품질 기준이라 따로 인코더 한 벌.
  - **하드웨어 인코더 자동 선택**: Mac VideoToolbox H.264. Windows는 NVENC(tex→ffmpeg) → AMF → QSV 순서. 없으면 x264.
    오디오 AAC: Mac CoreAudio AAC, 없으면 ffmpeg_aac. 믹서 0(MASTER 버스, 트랙 1).
  - 채널 서비스는 `rtmp_custom`(server + key)로 통일하고, YouTube/치지직은 services.json 주소를 프리셋으로 채운다.
    주소를 직접 고치면 프리셋은 "사용자 지정"으로 바뀐다.
  - 상태: 준비됨 / 연결 중 / 송출 중 / 재접속 중(n초 뒤) / 멈추는 중 / 오류. 출력 스레드 시그널은 값만 복사해
    MainThreadPoster로 넘기고, `alive_` weak_ptr로 파괴 뒤 실행을 막는다.
  - 채널 정지: 연결 중·재접속 중·멈추는 중이면 force stop(프론트엔드와 같음).
  - **스트림 키**: SecretStore(macOS 키체인 일반 암호, 서비스 `studio.goyo.live.secrets`, 계정 `stream-key/<채널 ID>` /
    Windows 자격 증명 관리자 `GOYO LIVE STUDIO/stream-key/<ID>`). 프로젝트 파일엔 채널 ID·이름·주소만 저장.
    설정 창은 저장된 키를 불러오지 않는다(바꿀 때만 입력). 키 존재 확인은 값을 읽지 않는 질의라 접근 허용 창이 뜨지 않는다.
    채널을 지우면 키도 지운다.
  - 프로젝트 파일 `outputs`: channels[], video_bitrate, audio_bitrate, record_folder(빈 값 = 기본 동영상 폴더), record_format, record_quality.
    `outputs`가 없는 옛 파일을 열거나 새 프로젝트를 만들면 지금 채널을 그대로 둔다.
  - 녹화 파일 이름 `GOYO yyyy-MM-dd HH-mm-ss.mp4|mkv`. 기본 형식은 하이브리드 MP4(갑자기 꺼져도 복구 가능).
  - `obs-ffmpeg-mux`를 BundleObs.cmake로 Contents/MacOS에 넣는다(MKV 녹화).
  - 화면: 오른쪽 패널 "송출 채널" 탭(추가·삭제·사용 체크·채널별 시작/정지·오류), 오디오 믹서 탭 아래 짧은 목록(design.png),
    툴바 녹화(녹화 중 hh:mm:ss, 빨강) / 방송 송출(방송 중 hh:mm:ss · n채널, 재접속이면 주황, ▼ 채널별 메뉴), 톱니 = 설정.
    메뉴 막대 "방송"에도 같은 명령. 종료할 때 송출·녹화 중이면 확인.
- 실행 확인 (2026-12-04, 로컬 ffmpeg RTMP 서버):
  - 송출 → 서버가 H.264 1920x1080 + AAC FLV 수신. 녹화와 동시 진행.
  - 서버를 끄면 "재접속 중", 다시 켜면 자동으로 "송출 중"으로 돌아오고 새 파일에 이어서 수신.
  - 녹화 MP4(28초)·MKV(25.8초) 모두 ffprobe로 H.264 1080p30 + AAC 확인. 종료 시 libobs 남은 메모리 할당 0.
- 한계·주의:
  - 개발 빌드는 ad-hoc 서명이라 다시 빌드하면 코드 서명이 바뀌어, 저장된 키를 읽을 때 macOS가 키체인 접근 허용을 묻는다
    (이때 앱이 대답을 기다림). 배포 빌드는 고정 서명(Developer ID)으로 해결 예정.
  - 채널마다 다른 비트레이트·해상도는 지원하지 않음(인코더 공유). BUS A/B 트랙 송출은 이후.

## D-026 상태바와 안정성 테스트 (2026-12-04, 6단계)
- 확인한 사실 (obs-studio 33.0.1):
  - OBS 통계 창(`OBSBasicStats::Update`)이 쓰는 값: `obs_get_active_fps`, `obs_get_average_frame_time_ns`,
    `obs_get_lagged_frames`/`obs_get_total_frames`(렌더 지연), `video_output_get_skipped_frames`/`get_total_frames`(인코딩 건너뜀),
    출력별 `obs_output_get_frames_dropped`, `os_cpu_usage_info_query`, `os_get_proc_resident_size`, `os_get_free_disk_space`.
    색 기준: fps 95%/80% 미만, 렌더 시간 > 프레임 시간의 75%/100%, 드롭 1%/5% 초과, 디스크 5 GB/1 GB 미만.
  - libobs에는 GPU 사용률 API가 없다.
  - 로그: OBS는 설정 폴더 logs/에 실행마다 파일, MaxLogs(기본 10)개만 남김. 크래시: `base_set_crash_handler`,
    Windows는 `obs_init_win32_crash_handler`가 콜 스택을 만들어 넘김. macOS는 OBS도 따로 처리하지 않음(시스템 보고서).
- 결정:
  - `core::Performance`가 위 값을 1초마다 모으고 `ui::StatusBar`가 design.png 배치로 보인다
    (● 1080p30 | 렌더 | CPU | GPU | 드롭 | 녹화 여유 …… 메모리 | 운영체제). 색 기준은 OBS와 같음.
    "드롭" = 렌더 지연 + 인코딩 건너뜀 + 네트워크 드롭 합계, 툴팁에 각각의 수와 비율.
  - GPU: macOS IOKit `IOAccelerator` → PerformanceStatistics "Device Utilization %"(권한 필요 없음),
    Windows PDH `\GPU Engine(*engtype_3D)\Utilization Percentage` 합 (Windows 코드는 아직 빌드 안 됨). 못 읽으면 "GPU –".
  - 로그(`core::logging`): `<설정 폴더>/logs/yyyy-MM-dd HH-mm-ss.txt`, 줄마다 시각, 10개 유지. Qt 경고도 같은 파일로.
    크래시: `<설정 폴더>/crashes/`. bcrash → crashHandler, macOS 시그널(SEGV/BUS/ILL/FPE/ABRT, 별도 스택,
    시그널 안전 함수만 사용: 콜 스택 + 최근 로그 200줄) 뒤 기본 처리로 되돌려 시스템 크래시 보고서도 남김.
    Windows는 `obs_init_win32_crash_handler`. 메뉴 도움말 › 로그 폴더 / 크래시 로그 폴더 열기.
    시험용 인자 `--crash-test`(3초 뒤 일부러 크래시).
  - 싱크 테스트 소스 `goyo_sync_test`(우리 코드에 등록, 입력 종류 "싱크 테스트"): 비동기 소스로 매초 100 ms 흰 화면 +
    같은 타임스탬프의 1 kHz 비프. 측정 도구 `scripts/sync-check.py`(번쩍임·비프 시작 시각의 차이).
  - 장시간 테스트 모드 `--soak`(ui::SoakRunner) + `scripts/soak-test.sh`: 입력 8개(싱크 2, 단색 2, 미디어 2, 타이틀 2),
    오버레이 1, 10초마다 CUT/FADE 전환, 로컬 RTMP 채널 2개(테스트 키는 키체인에 넣고 끝나면 지움), 녹화.
    간격마다 CSV(fps, 렌더 ms, CPU, GPU, 메모리, 렌더 지연·인코딩 건너뜀, 녹화 상태, 디스크, 채널별 상태·프레임·드롭·MB).
    디스크를 채우지 않도록 녹화는 10분 조각으로 끊고 테스트가 만든 이전 조각을 지운다(디스크 1 GB 미만이면 바로 끊음).
- 실행 확인 (Apple M1):
  - 상태바: 1080p30, 렌더 3.6~10 ms, CPU 6~9%, GPU 21~35%, 드롭 0, 메모리 약 360~440 MB.
  - 장시간 테스트 2.5분(30초 간격, 조각 1분): 30.00 fps 유지, 렌더 지연·인코딩 건너뜀·네트워크 드롭 모두 0,
    메모리 436→405 MB(늘지 않음), 녹화 조각 교체·삭제 정상, 종료 코드 0. 긴 시험(몇 시간)은 사용자 환경에서 실행.
  - 크래시 시험: SIGSEGV → crashes/에 콜 스택·최근 로그가 남음.
  - 싱크 측정: 기준 파일(ffmpeg로 만든 정확한 플래시·비프) 자체 0.0 ms.
    프로그램에 올려 녹화하면 소리가 영상보다 먼저 나옴: 싱크 소스 -56 ms(MP4), OBS 미디어 소스 -47 ms(MP4) / -45 ms(MKV), 흔들림 0.
    소스·파일 형식(MP4·MKV)과 무관하게 같으므로 libobs 렌더→인코딩 경로의 특성(영상 약 1.5프레임 늦음)으로 판단. libobs는 고치지 않는다.
    보정은 D-027.

## D-027 오디오 싱크 보정 (우리 오디오 지연 필터, 기본 70 ms)
- 문제: 프로그램 출력(녹화·송출)에서 소리가 영상보다 먼저 나옴. 실행할 때마다 -56 ~ -82 ms(평균 약 -74 ms),
  한 실행 안에서는 일정(흔들림 0). 실행마다 다른 것은 소스 프레임과 렌더 틱의 위상 차이(약 1프레임 범위)로 판단.
- `obs_source_set_sync_offset`은 시험 결과 효과가 들쭉날쭉해서 쓰지 않음(50 ms를 줘도 0~30 ms만 반영).
  libobs가 타임스탬프를 오디오 버퍼링·시간 맞춤에 흡수하기 때문(obs-source.c source_output_audio_data).
  libobs 저지연 오디오(fixed_buffering)도 시험했으나 차이 없음.
- 결정: 우리 코드에 오디오 필터 `goyo_audio_delay_filter`를 등록해 모든 입력에 붙인다.
  채널별 FIFO에 delay_ms만큼 무음을 미리 채우고, 들어온 샘플을 넣고 같은 개수를 꺼내 내보낸다(타임스탬프는 그대로).
  → 정확히 그만큼 늦어짐. 값 변경은 메인 스레드 update, 처리는 오디오 스레드라 mutex로 보호.
  필터는 AudioMixer가 입력마다 만들어 소유하고, 입력을 지우거나 믹서가 없어질 때 떼고 해제한다.
- 값: 프로젝트 `audio.sync_offset_ms`, 범위 0~1000 ms(지연 필터는 소리를 앞당길 수 없음), 기본 70 ms.
  메뉴 오디오 › 오디오 싱크 보정…에서 바꿈.
- 기본값 근거: 보정 없이 -79, -80, -67 / 50 ms일 때 -5, -23, -4 / 70 ms일 때 +16, -6, +20 ms (각 8초 녹화).
  70 ms면 남은 오차가 ±20 ms 안(1프레임 33 ms의 절반 이내). 소리가 빠른 쪽이 더 잘 느껴지므로(ITU-R BT.1359)
  조금 늦는 쪽으로 맞춤.
- 측정용 실행 인자 `--record-for <초>`: 프로젝트를 열고 그 시간만큼 녹화한 뒤 파일 경로를 로그에 남기고 종료.

## D-028 외부 출력 (7단계)
- 전체화면 출력 = `ui::ProjectorWindow`: OBS 프론트엔드 OBSProjector와 같은 방식(고른 화면 geometry → showFullScreen,
  Esc로 닫기, 닫아도 앱은 끝나지 않음). 화면은 기존 `DisplayWidget`(obs_display)을 그대로 써서 프로그램은
  ProgramOutput, 프리뷰는 Source 모드. 전체화면이면 커서를 숨김(vMix 외부 출력처럼). 한 화면에는 출력 창 하나.
- 하단 툴바 "외부 출력" 버튼(vMix External과 같은 역할): 설정에서 켠 출력(전체화면, DeckLink)을 한 번에 켜고 끈다.
  ▼ 메뉴에서 출력별 켜기·끄기, 프로그램/프리뷰 화면을 원하는 화면이나 창으로 띄우기. 모니터 패널의 모니터 버튼도 같은 메뉴.
  화면 "자동" = 메인 창이 있는 화면이 아닌 첫 화면, 없으면 창으로 (운영 화면을 덮지 않게).
- DeckLink = OBS 공식 decklink 플러그인의 `decklink_output`. 영상 공급은 OBS decklink-output-ui 플러그인과 같게
  (`obs_add_main_rendered_callback`에서 메인 텍스처를 장치 모드 크기 BGRA로 그려 스테이지 표면 3개로 읽고 별도
  video_output 큐에 넣음, 소리는 `obs_get_audio()`). decklink-output-ui 자체는 OBS 프론트엔드 API가 필요해 쓰지 않는다.
  드라이버가 없으면 모듈 로드가 실패하므로 `decklink_output` 형식이 있는지로 사용 가능 여부를 판단.
  모드 목록은 플러그인 규칙대로 프로젝트 fps와 같은 모드만.
- 설정은 프로젝트 "external"(fullscreen_enabled, screen(QScreen 이름), decklink_*)에 저장.
  켜짐 상태는 저장하지 않음(열자마자 화면을 덮지 않게).
- 확인(Apple M1, 모니터 1대): 프로그램·프리뷰 출력 창이 실시간으로 그려짐(오버레이 포함), 툴바 "외부 출력 중" 표시,
  끄면 창이 닫히고 종료 코드 0. DeckLink는 드라이버·장치가 없어 "드라이버 없음" 경로만 확인.
  두 번째 모니터 전체화면은 이 PC에 모니터가 하나라 사용자 확인 필요.
- 함께 고친 버그(D-027 오디오 지연 필터): filter_audio에서 `audio->data` 포인터를 우리 버퍼로 바꿨는데, 이 버퍼는
  소스가 bmalloc으로 가진 것이라 libobs가 종료 때 bfree하면서 크래시(SIGABRT). 제자리 처리로 바꿈.
  싱크 측정 결과는 같음(+14.5 ms).

## D-029 NDI 출력 (우리 코드, 런타임은 실행 중에 찾음)
- OBS 공식 플러그인에는 NDI가 없고, 널리 쓰는 DistroAV는 OBS 프론트엔드 API에 묶여 있어 그대로 쓸 수 없다.
  그래서 우리 코드(core/NdiOutput)에 obs_output `goyo_ndi_output`(OBS_OUTPUT_AV, 원본 영상·소리)을 등록한다.
- 헤더: NDI SDK 6.3 헤더(MIT, 헤더 파일에만 적용)를 `external/ndi/include`에 넣음. 런타임은 넣지 않는다
  (재배포 조건이 SDK 라이선스에 따르므로). NDI SDK 규칙대로 `NDI_RUNTIME_DIR_V6` 폴더 → macOS `/usr/local/lib/libndi.dylib`
  순서로 찾아 `NDIlib_v6_load`로 연다. 없으면 NDI 메뉴·설정만 비활성, 설정 창에 설치 안내.
- 영상: `obs_output_set_video_conversion`으로 NV12·Rec.709·제한 범위를 요청(NDI가 받는 YUV 형식), Y 다음에 UV가 오는
  연속 버퍼로 복사해 `send_send_video_async_v2`로 보냄(버퍼 2개 번갈아). 멈출 때 NULL 전송으로 비동기 전송을 끝낸 뒤 해제.
- 소리: FLTP(평면 float)를 채널별로 이어 붙여 `send_send_audio_v3`. clock_video/clock_audio는 끔(libobs가 실시간 속도로 줌).
- 이름: 설정의 NDI 이름(기본 "GOYO LIVE STUDIO"), 받는 쪽에는 "컴퓨터 이름 (GOYO LIVE STUDIO)".
- NDI SDK 라이선스 요구에 따라 설정 창에 상표 고지("NDI® is a registered trademark of Vizrt NDI AB").
- 확인(Apple M1, NDI 런타임 6.4.0.2): `scripts/ndi-check.cpp`로 받아 1920x1080 30 fps(8초에 241프레임),
  48 kHz 2채널(8.02초 분량), 싱크 테스트 입력의 소리-영상 차이 평균 -6.3 ms. 종료 코드 0.

## D-030 자막 템플릿 (8단계)
- 입력 종류 `template` 추가 (Input::Kind::Template). 기존 `title`(글자 하나)은 그대로 둔다.
- 내용 소스 = 우리 소스 `goyo_title_template`. 안에 비공개 장면을 만들어 도형과 글자를 배치하고 그 장면을 그린다.
  - 도형: 우리 소스 `goyo_shape` (단색 사각형·평행사변형, color_source_v3와 같은 sRGB·반투명 처리)
  - 글자: OBS `text_ft2_source_v2` (Mac Apple SD Gothic Neo, Windows 맑은 고딕). 상자 크기를 넘으면 줄이고(OBS_BOUNDS_MAX_ONLY)
    짧으면 왼쪽·가운데·오른쪽 정렬, 세로 가운데.
  - 하위 장면은 `enum_active_sources`로 알리고, 다시 만들 때 `obs_source_add/remove_active_child`로 활성·표시 상태를 넘긴다
    (OBS 전환 소스와 같은 방식). 장면 포인터는 렌더 스레드와 같이 쓰므로 잠금.
- 템플릿은 코드에 정의(1920x1080 기준 좌표, 캔버스 크기에 비례). 설정 = template, f_<필드>, accent·bar·accent_text·bar_text
  (OBS 색 0xAABBGGRR) → 입력 설정으로 프로젝트에 그대로 저장. 사용자 템플릿 파일(디자인 편집기)은 이후 단계.
- 글자·색만 바뀌면 해당 하위 소스만 obs_source_update(바뀐 것만, 글꼴을 다시 읽지 않음 → 깜빡임 없음),
  템플릿이 바뀌면 장면을 새로 만든다(글꼴 읽기로 한 프레임 늦을 수 있음, 템플릿 바꾸기는 드물다).
- 반투명 띠: libobs는 선형 공간에서 섞으므로 90%로는 배경이 많이 비쳐 96%로 함.
- 편집 창(ui::TitleEditor): vMix 타이틀 편집기처럼 고치는 대로 입력에 바로 반영(방송 중이면 방송에도), 취소하면 원래 설정으로.
  미리보기는 DisplayWidget(Source 모드)으로 그 입력을 그대로 그림.
- 하단 툴바 "타이틀": 누르면 프리뷰의 자막(없으면 첫 자막, 그것도 없으면 새 자막) 편집, ▼ 자막 입력 목록, ⚙ 새 자막.
- 확인: 로워서드·공지 띠·스코어·모서리 문구를 오버레이 1~4에 함께 올려 녹화 → 겹침 없이 design.png와 같은 모양,
  이름·직함 따로 확인. 편집 창에서 글자 변경·템플릿 변경·취소 → 정상, 종료 코드 0, 크래시 없음.

## D-031 플레이리스트 (9단계)
- core::Playlist (Studio 소유, Switcher 사용). 항목 = 입력 + 끝까지 재생 여부 + 시간 + 전환 효과.
  vMix Playlist처럼 항목을 Switcher::sendToProgram으로 프로그램에 올린다 (프리뷰는 건드리지 않음 → 운영자가 다음 장면을 준비할 수 있음).
- 진행 판단은 메인 스레드 QTimer(100 ms)가 Playlist::tick()을 부른다. libobs media_ended 시그널을 쓰지 않은 이유:
  미디어 입력은 보통 반복 재생(looping)이라 끝 시그널이 오지 않고, 시그널은 미디어 스레드에서 와서 어차피 메인 스레드로 넘겨야 함.
  - 미디어 끝: 상태 ENDED, 또는 시간이 뒤로 돌아감(반복), 또는 남은 시간 ≤ 전환 시간
  - 다시 재생 직후엔 이전 위치가 잠깐 보일 수 있어, 처음 부분(1.5초 안)을 본 뒤에만 끝을 판단 (3초가 지나도 못 보면 그냥 시작으로 봄)
- 다음 항목의 전환 시간만큼 먼저 넘긴다: 영상이 끝나는 순간 전환이 끝나도록 (CUT이면 0).
- 미디어 항목은 시작할 때 일시정지를 풀고 처음부터 재생. 이미 프로그램에 있는 입력이면 전환하지 않음.
- 지금 항목을 지우면 다음 항목으로, 입력이 지워지면 그 입력의 항목을 모두 뺀다 (Studio::removeInput).
- 저장: 프로젝트 "playlist" {loop, entries[{input 번호, until_end, duration_ms, effect}]}. 읽을 때는 번호를 다시 매기기 전에 찾는다.
- UI: 비모달 PlaylistWindow (닫아도 진행 계속). 하단 툴바 플레이리스트 버튼 = 시작·정지(진행 중 초록, "플레이리스트 2/3"), ⚙ = 창.
  macOS 표 머리글은 앱 스타일시트로는 흰색이 남아 머리글 위젯에 직접 스타일 지정.
- 확인 (--playlist-test): 5초 영상(끝까지, FADE) → 이미지 3초(CUT) → 자막 3초(WIPE), 반복으로 25초 녹화
  → 1초 간격 프레임으로 순서·시간 확인 (영상 5초, 이미지·자막 약 3초, 반복 시 영상이 처음부터), 종료 코드 0.

## D-032 매크로 (10단계)
- core::Macros (Studio 소유, 가장 먼저 파괴). 매크로 = 이름 + 단축키 + 단계 목록, 단계 = 동작 + 입력 + 값.
  vMix Shortcuts/Scripting 중 스크립트 언어 없이 "동작 목록"만: 운영자가 코드를 쓰지 않아도 되고, 동작은 이미 있는 core 공개 함수만 부른다.
- 동작 22개: 프리뷰로, 프로그램으로(효과), CUT, 자동 전환(효과), FTB, 오버레이 올리기·내리기·켜기/끄기(채널 1~8),
  녹화·송출 시작·정지, 플레이리스트 시작·정지·다음, 미디어 재생·일시정지·처음부터, 음소거·해제, 볼륨(%), 기다리기(초).
  - 볼륨 %는 모니터 패널 슬라이더와 같은 x³ 곡선 (100% = 0 dB).
  - 송출 시작은 툴바 버튼과 달리 묻지 않는다 (매크로는 미리 정한 동작). 실패하면 비모달 창으로 알리고 다음 단계로 계속.
- 실행: run()이 바로 기다리기 전까지 실행(단축키 반응이 타이머를 기다리지 않음), 기다리기 뒤는 메인 스레드 타이머(50 ms, 플레이리스트와 같은 타이머)가 이어서 실행.
  실행할 때 단계를 복사해 실행 중 편집해도 안전. 같은 매크로는 실행 중이면 다시 시작하지 않음, 다른 매크로는 동시에 실행 가능.
- 오류 알림을 매크로 실행 안에서 모달로 띄우면 이벤트 루프가 돌며 타이머가 다시 들어올 수 있어, 이벤트 루프로 미뤄 비모달로 띄운다.
- 저장: 프로젝트 "macros" [{name, shortcut, steps[{action(문자열 id), input 번호, value}]}]. 동작은 문자열로 저장해 나중에 동작이 늘거나 순서가 바뀌어도 파일이 맞음.
  모르는 동작은 건너뛰고, 없는 입력은 "입력 없음"(실행 때 그 단계만 실패로 알림). 입력이 지워져도 단계는 남기고 입력만 비움.
- 단축키: QKeySequence PortableText로 저장 (Mac은 Ctrl = ⌘). QShortcut(Qt::WindowShortcut)로 메인 창에만 등록 —
  매크로 창에서 키를 정할 때나 다른 창에서 글을 쓸 때 실행되지 않게. 파일 메뉴 단축키·다른 매크로와 겹치면 창에 경고.
- UI: 비모달 MacroWindow(왼쪽 목록, 오른쪽 이름·단축키·단계 표), 고치는 대로 바로 반영. 툴바 매크로 버튼 = 목록 메뉴(실행·멈춤), ⚙ = 창, 실행 중 초록.
- 확인 (--macro-test): 실제 키보드와 같은 경로(QWindowSystemInterface::handleShortcutEvent, Mac 플랫폼 플러그인과 같음)로 ⌘1을 눌러
  13단계 매크로 실행 → 녹화로 장면 순서·시간 확인 (이미지+자막 → 2초에 FADE로 영상 → 4.5초 자막 내림·WIPE로 이미지), 실행 중 다시 누르면 무시,
  저장한 파일의 매크로가 원본과 같음, 종료 코드 0. 이 키 입력 시험 때문에 Qt6::GuiPrivate를 링크 (시험 코드에서만 사용).

## D-033 화면을 vMix 배치로 (디자인 작업)
- 사용자 지시: "vMix처럼 세련되게, 위치까지 똑같이. 오디오 부분은 vMix와 완전히 다름". vMix 28 공식 사용 설명서의
  메인 화면·입력·오디오 믹서 스크린샷(vmix.com/help28: Getting Started, Inputs, Audio Mixer)을 보고 맞춤. 기능은 바꾸지 않음.
- 색: 보라 포인트를 없애고 vMix처럼 무채색 어두운 회색(#141414 바탕, #303030~#3a3a3a 버튼), 모서리 거의 없음, 글자 12px.
  프리뷰 주황 / 출력 초록은 그대로, 켜짐 = 초록, 선택·진행 = 파랑(#3d8bfd), 송출·녹화 중 = 빨강.
- 상단 바: 얇게(32px). 왼쪽 작은 로고·프로젝트·새로 만들기/열기/저장/다른 이름으로, 오른쪽 전체화면 ▾ · 설정 ▾ · ?
  (vMix: Preset·New·Open·Save·Save As … Fullscreen ▾ … Settings ▾ ?). 기능이 없던 리허설·작업 탭은 뺌.
  설정 ▾에 녹화·송출·외부 출력 설정, 헤드폰, 싱크 보정, 분류 이름, 플레이리스트, 매크로.
- 모니터: 얇은 색 제목 줄(22px, "PREVIEW 1 이름" / "OUTPUT 2 이름"), 아래 vMix 비디오 컨트롤
  (재생/일시정지 · 처음부터 · 위치 막대 · 타임코드 · L/R 미터 · 소리 · 볼륨). 외부 모니터 버튼은 제목 줄로.
- 전환 열: vMix처럼 푸른 회색 버튼 세로 (Quick Play · Cut · Fade ▾ · Merge ▾ · Wipe ▾ · FTB), 시간, 번호 1~8, T-bar.
- 입력 타일: vMix 두 줄 버튼 — 닫기 · Quick Play · Cut · Loop · ▸ / 1 2 3 4 · Audio · ⚙. 오버레이 5~8은 ▸ 메뉴로
  (vMix 타일도 1~4만 있음). 제목 줄은 프로그램 초록 / 프리뷰 주황 / 나머지 회색.
- 오디오 믹서 (가장 많이 바뀜): vMix처럼 [출력] 세로 띠 + MASTER · BUS A · BUS B 스트립, [입력] 세로 띠 + 입력 스트립.
  스트립 = 이름 / 왼쪽 버튼 열(⚙ 설정 · S 솔로 · ⇄ AFV · 🔊 소리) + dB 눈금 페이더 + L/R 미터 / dB / M A B.
  소리 버튼은 vMix처럼 초록 = 켜짐(음소거가 아님). MASTER 열에는 ⚙(헤드폰·싱크 보정 메뉴)와 🎧(헤드폰 장치).
  예전 "버스 라우팅" 줄(버스 하나만 골라 보기)은 버스 셋을 모두 보이게 바꿔 없앰. 송출 채널 짧은 목록도 뺌(송출 채널 탭에 그대로).
  위 탭은 vMix "Audio Mixer" 탭처럼 오른쪽 위 + 초록 줄.
- 하단 툴바: vMix처럼 톱니가 버튼 왼쪽, 순서 입력 추가 · 녹화 · 외부 출력 · 방송 송출 · 개별 녹화 · 플레이리스트 · 리플레이 · 타이틀 · 매크로.
  없는 기능은 "확장" 표시 대신 흐리게.
- 상태바: 22px 한 줄, 작은 글자.
- 화면 비교용 `--window-rect x,y,w,h` (창 위치·크기 고정해서 캡처).

## D-034 오디오 믹서를 vMix 모양으로 다듬기 (디자인 작업)
- 기준: vMix 공식 설명서의 Audio Mixer 그림. 글자·로고·그림은 가져오지 않고 배치와 모양만 따른다.
- 세로 띠 "출력"/"입력": 한 자씩 쌓지 않고 vMix처럼 글자를 왼쪽으로 90도 돌려 아래에서 위로 읽게.
- 페이더: 양쪽에 눈금 (촘촘한 짧은 눈금 + 0, -5, -10, -15, -20, -30, -40, -60 dB 긴 눈금, obs_fader 로그 위치).
- 미터: 세로 미터는 세그먼트 대신 검은 홈 안의 얇은 연속 막대 (초록 → 노랑 → 빨강) + 피크 유지 선(약 1초 머문 뒤 내려옴).
  입력 타일의 세로 미터도 같은 모양.
- dB 값·"트랙 N" 글자는 vMix처럼 화면에서 빼고 툴팁으로 (페이더 툴팁 = 현재 dB, 버스 이름 툴팁 = 오디오 트랙 번호).
- MASTER: 헤드폰 장치 버튼을 vMix처럼 맨 아래 줄(입력 스트립의 M·A·B와 같은 줄)로.
- 입력 스트립 이름 아래 좌우 균형(팬) 슬라이더 추가. libobs `obs_source_set_balance_value` (0 = 왼쪽, 0.5 = 가운데, 1 = 오른쪽,
  libobs가 사인 법칙으로 적용)를 그대로 쓴다. 두 번 누르면 가운데. 프로젝트에 "balance"로 저장 (없으면 0.5).
- 버스 스트립은 팬 줄·아래 줄 높이만큼 자리를 비워 모든 페이더 길이를 맞춘다.

## D-035 MASTER "i" 버튼과 소리 켜기/끄기 버튼
- vMix MASTER 스트립처럼 왼쪽 열을 설정 · (빈칸) · i · 스피커로.
- 스피커(소리 켜기/끄기): 초록 = 켜짐, 빨강 = 꺼짐. 마스터 볼륨과 같은 방식으로 모든 입력의 출력 배율에 0을 곱한다 (D-024).
  libobs에는 트랙별 볼륨이 없고 모든 트랙(MASTER·BUS A·BUS B)과 헤드폰 모니터링이 소스 볼륨을 함께 쓰므로,
  끄면 BUS A·B와 헤드폰도 함께 조용해진다. 버튼 툴팁에 적어 둔다. 프로젝트에 "master_muted"로 저장.
- "i": vMix 설명서에 이 버튼 설명이 없어 기능은 우리가 정했다. 누르면 작은 창으로 오디오 상태를 보여 준다
  (샘플레이트·채널·MASTER 볼륨/꺼짐·싱크 보정·헤드폰 장치·오디오 입력 수/꺼진 수·솔로 입력·트랙 번호). 바깥을 누르면 닫힌다.

## D-036 헤드폰 볼륨 다이얼 (D-040으로 대체됨)
- vMix처럼 MASTER 맨 아래 줄, 헤드폰 장치 버튼 옆에 둥근 다이얼 (0~100%, 초록 호 = 현재 값, 끌거나 휠로 돌림).
- libobs에는 모니터링 전용 볼륨이 없다: 모니터링(coreaudio-output.c / wasapi-output.c)은 소스 볼륨(user_volume)을 그대로 곱하고,
  녹화·송출 믹스도 같은 값을 쓴다. 필터도 둘 다에 걸린다. libobs를 고칠 수 없으므로
  **헤드폰으로 고른 장치 자체의 볼륨**을 바꾼다 (`core/DeviceVolume`):
  - macOS: CoreAudio UID → AudioDeviceID (kAudioHardwarePropertyTranslateUIDToDevice), 가상 메인 볼륨
    (kAudioHardwareServiceDeviceProperty_VirtualMainVolume). "default" = 시스템 기본 출력.
  - Windows: WASAPI 엔드포인트 id → IMMDevice → IAudioEndpointVolume::SetMasterVolumeLevelScalar.
- 결과: 같은 장치를 쓰는 다른 프로그램 소리도 함께 바뀐다 (툴팁에 적음). 헤드폰 전용 장치를 쓰는 보통의 운영에서는 문제 없음.
  나중에 우리 코드로 헤드폰 믹스를 따로 만들면(소스 오디오 콜백 + 자체 출력) 이 방식을 바꾼다.
- 값은 장치 상태라 프로젝트에 저장하지 않고, 1초마다 장치에서 다시 읽는다 (시스템 볼륨 키로 바꿔도 다이얼이 따라감).
  헤드폰을 안 골랐거나 장치가 볼륨 조절을 지원하지 않으면 흐리게.
- 확인: macOS에서 기본 장치·UID로 읽기, 같은 값 다시 쓰기, 없는 장치 실패. Windows 코드는 빌드·실행 확인 전.

## D-037 BUS A·B 볼륨
- libobs에는 트랙(믹서)별 볼륨이 없다 (audio-io에 믹스 배율 없음, 소스 볼륨은 모든 트랙에 같이 걸림). libobs를 고칠 수 없으므로
  **입력마다 "버스 보내기" 소스**(우리 코드 `goyo_bus_send`, 영상 없는 오디오 소스)를 BUS A·B용으로 하나씩 만든다.
  - 입력 내용 소스에 `obs_source_add_audio_capture_callback`을 달아, 필터·싱크 보정을 거친 소리(볼륨 적용 전)를
    `obs_source_output_audio`로 보내기 소스에 그대로 넘긴다 (같은 타임스탬프).
  - 보내기 소스는 오디오 버스 장면에 항상 보이는 항목으로 두고, 트랙 2(BUS A) 또는 3(BUS B)에만 섞는다.
    볼륨 = 입력 페이더 × 버스 볼륨. 입력 내용 소스 자체는 이제 트랙 1(MASTER)에만 섞는다.
  - 콜백에서 보내지 않는 경우: 입력 음소거, 입력의 A/B 버튼 꺼짐, 입력이 지금 믹스에 없음
    (AFV 켜짐 + 프로그램·오버레이에 없음 = `obs_source_active` 거짓).
  - 해제: 콜백을 먼저 떼고(libobs가 콜백 잠금을 잡으므로 돌아오면 더 불리지 않음) 장면 항목·소스를 놓는다.
- 결과 (vMix와 같게): 마스터 페이더·마스터 음소거는 BUS A·B에 걸리지 않는다 (D-024·D-035의 "마스터가 버스에도 걸림" 제한이 풀림).
- 제한: (AFV 전환 때 페이드 없음 → D-039에서 해결) 버스 보내기 소스는 입력마다 둘이라
  입력이 많으면 오디오 소스 수가 세 배가 된다. 지금 BUS A·B는 미터만 있고 밖으로 나가는 곳(오디오 출력 장치·녹화 트랙)은 아직 없다.
- 프로젝트: `audio.bus_a_volume`, `audio.bus_b_volume` (없으면 1.0).
- 확인 (`--bus-test 2`, BGM 입력): BUS A -6 dB 단계에서 BUS A만 정확히 6.0 dB 내려감, 마스터 음소거 중에도 BUS A 그대로,
  BUS A 0 → 무음, 입력 음소거 → 둘 다 무음, 입력 페이더 -6 dB → 둘 다 6 dB 내려감, AFV 켬(프로그램에 없음) → 둘 다 무음,
  A 버튼 끔 → BUS A만 무음. MASTER와 BUS A의 차이 29.5 dB = 그 프로젝트의 마스터 페이더 값.

## D-038 BUS A·B를 오디오 출력 장치로 내보내기
- vMix Audio Outputs처럼 BUS A·B마다 출력 장치를 하나씩 고른다. BUS A·B 스트립 맨 아래 스피커 버튼(메뉴: 내보내지 않음 + 장치 목록).
  켜져 있으면 초록. 장치 선택은 컴퓨터마다 다르므로 프로젝트가 아니라 앱 설정(`audio/busADeviceId` 등)에 저장, 시작할 때 다시 연다.
- libobs에는 믹스 트랙을 장치로 보내는 기능이 없다 (모니터링은 소스 단위, 장치 하나). 그래서 `core/BusOutput`:
  - `obs_add_raw_audio_callback(트랙)`으로 트랙 2(BUS A)·3(BUS B) 믹스를 받아 스테레오 인터리브로 링 버퍼(최대 200 ms)에 쌓고,
  - Qt Multimedia `QAudioSink`의 콜백 방식(`start(QSpan<float>)`, Qt 6.11)으로 장치 스레드가 꺼내 간다.
    40 ms 쌓인 뒤 재생을 시작하고, 모자라면 무음을 내며 다시 40 ms를 기다린다. 넘치면 오래된 것부터 버린다 (지연이 늘지 않게).
  - 장치 형식은 libobs 출력과 같은 샘플레이트·float 스테레오. 장치가 지원하지 않으면 오류로 알리고 켜지 않는다.
- Qt Multimedia를 고른 까닭: macOS·Windows를 한 코드로 처리하고 장치 목록·형식 처리를 Qt가 맡는다. core의 공개 헤더에는 Qt가 없고
  `BusOutput.cpp`만 Qt6::Multimedia를 쓴다 (goyo-core에 PRIVATE 링크). 맥 번들에 QtMultimedia·QtNetwork·QtConcurrent와
  `PlugIns/multimedia/libdarwinmediaplugin.dylib`를 넣는다. Windows 배포(Qt Multimedia 플러그인 복사)는 아직 확인 전.
- 해제 순서: 트랙 콜백 해제 → QAudioSink 정지 → 링 해제. AudioMixer가 소멸할 때 가장 먼저 멈춘다.
- 확인 (`--bus-out-test 5`, 시스템 기본 출력 = 외장 헤드폰, BUS A -50 dB로 거의 안 들리게): 5초 동안 장치가 5002 ms 재생,
  끊김 2번(시작 직후 버퍼가 차기 전), 장치로 보낸 피크 -73.8 dBFS = BGM -23.8 dB + BUS A -50 dB.
- 메뉴에서 장치를 고르는 클릭은 사람이 직접 확인 필요 (자동 클릭 도구가 팝업 메뉴를 열지 못함).

## D-039 AFV 전환 때 BUS A·B도 페이드
- D-037에서는 버스 보내기 소스를 오디오 버스 장면에만 두고 `obs_source_active(입력)`로 켜고 꺼서, 전환 때 BUS A·B가 페이드 없이 바로 바뀌었다.
- 바꾼 방법: 보내기 소스를 **입력 내용 소스와 똑같이 두 곳**에 넣는다.
  - 입력 장면(입력의 `source()`, 프로그램 전환과 오버레이 전환이 A/B로 쓰는 장면): 항상 보임.
    libobs 전환이 이 장면의 소리를 전환 종류의 곡선(페이드·와이프 1-t/t, FTB fade_to_color의 switch_point 곡선, T-bar 수동 값)으로
    섞으므로 BUS A·B가 MASTER와 같은 곡선으로 페이드된다. 따로 계산하지 않는다.
  - 오디오 버스 장면: AFV 꺼짐일 때만 보임 (항상 믹스). 같은 소스가 두 트리에 있으면 libobs가 한 번만 섞는다.
  - 콜백의 "입력이 활성인가" 검사는 뺀다 (믹스 여부는 장면 항목을 따라 libobs가 정함). 음소거·A/B 버튼만 콜백에서 거른다.
- 보내기 소스는 영상이 없어 입력 화면·썸네일에 영향이 없다 (화면 캡처로 확인).
- 확인 (`--bus-fade-test 1000`, BGM, 0.1초마다): 페이드로 올림, FTB, FTB 해제, 컷, 오버레이 1 올림·내림 모두에서
  MASTER와 BUS A가 같은 곡선으로 움직이고 차이가 29.5 dB(마스터 페이더 값)로 고정. 컷은 바로 무음.
  AFV 끔 + 프로그램에도 올림 → 레벨 그대로 (두 번 섞이지 않음). `--bus-test`의 이전 결과도 그대로.

## D-040 헤드폰 전용 믹스 (D-036 대체)
- D-036은 libobs 모니터링 + 장치 자체 볼륨이라, 다이얼이 같은 장치의 다른 프로그램 소리까지 바꿨다. vMix처럼 헤드폰만 따로 조절하도록 바꾼다.
- 헤드폰 믹스 = libobs 오디오 트랙 4 (`AudioMixer::kHeadphoneMix`, 녹화·송출에는 쓰지 않음).
  입력마다 BUS A·B와 같은 "보내기 소스"를 하나 더 두어(입력 장면 + 오디오 버스 장면, D-039와 같은 방식) 트랙 4에만 섞는다.
  - 솔로 없음: MASTER와 같은 소리. 입력의 M 버튼·음소거·AFV·전환 페이드·마스터 페이더·마스터 음소거를 따른다.
  - 솔로 있음: 솔로 입력만. vMix 기본값 AFL과 같이 페이더 뒤 소리이고 **입력이 음소거여도 들린다**.
    프로그램에 없어도 들리게 솔로인 동안은 오디오 버스 장면에서도 보이게 한다.
- 트랙 4를 `BusOutput`(D-038)으로 헤드폰 장치에 재생하고, 헤드폰 볼륨은 그 출력에만 곱한다 (`BusOutput::setGain`).
  다이얼 0~100 = 무음, -60 dB ~ 0 dB(dB로 고르게). 앱 설정 `audio/headphonesVolume`에 저장 (기본 100 = 0 dB).
- libobs 모니터링(`obs_source_set_monitoring_enabled`)은 더 쓰지 않는다 (모든 입력·보내기에서 끔). 장치 볼륨 코드(`core/DeviceVolume`)는 지웠다.
  장치 목록은 Qt Multimedia 장치 id를 쓰므로, 예전 libobs 장치 id로 저장된 헤드폰 설정은 다시 골라야 할 수 있다 (열기 실패는 조용히 "끔").
- **보내기는 끊지 않는다**: 처음에는 버튼·음소거·솔로에 따라 콜백에서 소리 넘기기를 멈췄는데, 다시 넘기기 시작하면 libobs가
  늦게 온 소리로 보고 전체 오디오 버퍼를 늘렸다 ("adding 64 milliseconds of audio buffering", 녹화·송출 싱크에도 영향).
  그래서 소리는 늘 넘기고, 들릴지는 보내기 소스의 `obs_source_set_muted`로 정한다 (BUS A·B 보내기도 같이 바꿈).
- 확인 (`--headphone-test 2`, 시스템 기본 출력에 헤드폰 볼륨 -50 dB로 거의 안 들리게): 헤드폰 -50 → -56 dB에서 헤드폰만 6 dB 내려가고
  MASTER 그대로, 마스터 페이더 -6 dB → 헤드폰도 -6 dB, 마스터 음소거 → 헤드폰 무음, 음소거된 입력 솔로 → 헤드폰에서 들림(AFL),
  솔로 해제 → 원래대로. 15초 재생 중 끊김 2번(시작 직후)뿐, 버퍼 늘림 없음. `--bus-test`·`--bus-fade-test`·`--record-for` 결과도 그대로.
- Windows: Qt Multimedia 배포(windeployqt)와 Windows 빌드 전체는 사용자 지시로 나중에 한다.

## D-041 화면 높이·오디오 믹서 크기를 vMix에 맞춤
- 기준: vMix 설명서 Getting Started 전체 화면(1245×743)과 Audio Mixer 그림(펼친 믹서 442×232).
  vMix는 PREVIEW·OUTPUT이 폭에 맞춘 16:9 높이이고(검은 띠 없음), 남은 높이(약 34%)가 입력·믹서 영역이다.
- 이전: 모니터:아래 = 44:40 비율이라 모니터 영상이 높이에 눌려 좌우 검은 띠가 생기고, 아래 영역(믹서)이 vMix보다 훨씬 길었다(창 높이의 40%).
- 바꿈: 모니터 줄 높이 = (모니터 폭 × 9/16) + 머리줄 22 + 조작줄 28. 창 크기가 바뀔 때마다 다시 계산하고, 아래 영역은 최소 220px를 남긴다.
  1672×973 창에서 아래 영역 약 36% (vMix 34%와 거의 같음).
- 믹서 폭: 고정 640px 대신 보이는 스트립 수에 맞춤 (`AudioMixerPanel::fitWidth`, 300~900px, 넘치면 가로 스크롤). 남는 폭은 입력 영역으로.
- BUS A·B 스트립: vMix처럼 쓰일 때만 보인다 (출력 장치가 정해졌거나 어떤 입력이 그 버스로 보내고 있을 때).
- 스트립: 입력·MASTER 폭 100px(vMix와 같음), BUS 72px, 세로 미터 10px, 세로 띠 22px·글자 15px.

## D-042 입력 타일 폭 고정·오디오 믹서 떼어 내기 (vMix와 같게)
- 입력 타일: 예전에는 4열 고정이라 창이 넓으면 타일이 늘어났다. vMix처럼 **타일 폭 260px 고정**,
  왼쪽부터 들어가는 만큼 채우고 남는 폭은 비워 둔다 (열 수 = 뷰포트 폭에 들어가는 개수, 창 크기가 바뀌면 다시 배치).
  높이는 예전처럼 두 줄이 보이게 하되 16:9 영상 높이보다 크게는 하지 않는다. 260px = vMix 기준 화면(1245폭)의 타일 약 210px를 우리 창 폭(1672)에 맞춘 값보다 조금 작게.
- 오디오 믹서 떼어 내기: vMix처럼 믹서 왼쪽 위 **핀 버튼**을 누르면 믹서(송출 채널 탭 포함)를 따로 떼어 낸 창으로 옮긴다.
  - 되돌리기: 핀을 다시 누르기, 창 닫기, 창 최소화 (vMix는 최소화하면 제자리로 돌아감).
  - 떼어 낸 동안 입력 영역이 아래 줄 전체 폭을 쓴다. 떼어 낸 창에서는 믹서 폭이 고정되지 않고 사용자가 창 크기를 정한다.
  - 떼어 둔 상태(`ui/mixerDetached`)와 창 위치·크기(`ui/mixerWindowGeometry`)는 앱 설정에 저장해 다음 실행에 그대로.
    앱 종료(⌘Q)로 창이 닫힐 때는 사용자가 되돌린 것이 아니므로 떼어 둔 상태를 그대로 기억한다 (닫기 이벤트의 spontaneous로 구분).
  - 창 닫기를 무시(ignore)하면 macOS 앱 종료가 취소되므로 닫힘은 받아들이고 믹서만 메인 창으로 옮긴다.
  - macOS에서는 창을 띄우기 전에 정한 크기가 무시되어(100×30으로 뜸) 띄운 뒤 크기·위치를 정한다.
  - 최소화 상태를 먼저 되살린 뒤 숨기면 빈 창이 다시 떠서, 최소화된 채로 숨기고 다음에 떼어 낼 때 최소화를 푼다.
  - 핀 신호는 clicked 대신 toggled (접근성 동작은 clicked 없이 토글만 함). 종료 때 떼어 낸 창(미터 포함)은 studio_ 해제 전에 지운다.
- 확인: 핀으로 떼어 내기 → 핀·닫기·최소화로 되돌리기, 다시 떼어 내기, 떼어 둔 채 종료 → 다음 실행에 떼어 낸 창으로 열림, 종료 시 남은 메모리 할당 0.

## D-043 입력 창도 떼어 내기 (오디오 믹서와 같은 방식)
- 사용자 지시: 입력(영상 타일) 창도 오디오 믹서처럼 떼어 낼 수 있게.
- 입력 색 탭 줄 왼쪽 끝에 같은 핀 버튼. 누르면 입력 창(색 탭 + 타일)을 "입력" 창으로 옮기고,
  핀·닫기·최소화로 되돌린다. 상태·위치는 `ui/inputsDetached`, `ui/inputsWindowGeometry`에 저장 (규칙은 D-042와 같음).
- 떼어 내기 코드는 믹서와 함께 쓰도록 `MainWindow::undockPanel`/`dockPanel`, 창은 `DetachedWindow` 하나로 합쳤다.
- 입력 창을 떼어 내면 믹서가 아래 줄 전체 폭을 쓴다 (`AudioMixerPanel::setFillWidth`). 믹서를 떼어 내면 입력 창이 전체 폭.
  둘 다 떼어 내면 아래 줄은 빈다 (모니터 높이는 폭에 맞춘 16:9 그대로).
- 썸네일(obs_display)은 창을 옮겨도 계속 나온다 (확인함). 종료 때 떼어 낸 입력 창도 studio_ 해제 전에 지운다.
- 확인: 입력 떼어 내기·핀으로 되돌리기, 둘 다 떼어 내기, 최소화로 되돌리기, 믹서를 떼어 둔 채 종료 → 상태 기억, 남은 메모리 할당 0.

## D-044 창을 키워도 아래 영역이 늘지 않게 (vMix와 같게), 입력 미터는 페이더 뒤 레벨
- 문제 (사용자 지적): 창을 세로로 키우면 남는 높이가 모두 아래 영역으로 가서 오디오 믹서 페이더가 길게 늘어났다.
  입력 타일도 칸만 커지고 아래가 비었다. D-041의 "남은 높이 = 아래 영역"이 vMix와 달랐다.
- vMix 확인 (설명서 Getting Started 전체 화면 1245×743, Inputs·Audio Mixer 페이지):
  입력 타일은 크기가 고정(약 210×183)이고, 아래 영역 높이는 **입력 줄 수**만큼이다.
  "dividing line"을 위아래로 끌어 보이는 줄 수를 바꾼다. 믹서 높이도 그 영역 높이(약 230px)이고, 남는 높이는 모니터 아래 빈 곳이 된다.
- 바꿈:
  - 입력 타일 크기 고정 260×224 (영상 칸 16:9, vMix 비율과 같음).
  - 아래 영역 높이 = 입력 줄 수에 딱 맞는 높이 (`InputPanel::heightForRows`). 기본 1줄.
    모니터와 아래 영역 사이 구분선을 끌면 줄 수가 바뀌고(1~6, 화면에 들어가는 만큼), 앱 설정 `ui/inputRows`에 저장한다.
  - 모니터 줄은 폭에 맞춘 16:9까지만 커지고, 남는 높이는 모니터와 구분선 사이 빈 곳이 된다.
  - 입력 창·믹서를 둘 다 떼어 내면 아래 영역과 구분선을 숨긴다.
- 입력 미터: 예전에는 obs_volmeter(소스 볼륨 = 페이더 × 마스터)를 써서, 마스터를 음소거하면 모든 입력 미터가 꺼졌다.
  vMix 입력 미터는 마스터와 상관없이 그 입력의 페이더 뒤 레벨이다. 그래서 입력 소스의 오디오 콜백
  (`obs_source_add_audio_capture_callback`, 볼륨 적용 전 데이터)에서 피크를 재고, 읽을 때 페이더 배율을 곱한다. 입력 음소거면 무음으로 보인다.
- 믹서 세로 띠 글자(출력·입력): 한글을 눕히면 읽기 어려워서 글자를 바로 세워 위아래로 쌓았다.

## D-045 모니터 아래 빈 곳 없애기 (D-044 고침)
- 문제 (사용자 지적): D-044에서 아래 영역 높이를 입력 줄 수에 고정했더니, 세로로 긴 창에서 모니터와 입력 사이에 큰 빈 곳이 생겼다.
- 바꿈: 아래 영역이 남는 높이를 모두 쓴다. 입력 타일은 고정 크기라 창이 길면 줄이 더 보인다.
  오디오 믹서만 고정 높이(입력 한 줄 높이, vMix 믹서 약 230px와 같은 크기)로 위에 붙여, 창을 키워도 페이더가 늘어나지 않는다.
- 구분선: 위로 끌면 입력 줄이 더 보이도록 모니터가 작아지고, 아래로 끌면 모니터가 16:9 크기까지 다시 커진다 (`ui/inputRows` = 최소로 보일 줄 수).

## D-046 업데이트 기능 (설정 › 업데이트…)
- 사용자 지시: 레이아웃·기능을 바꾸거나 OBS 엔진이 안정된 새 버전을 낼 때 쓸 업데이트 버튼을 설정에.
- 방식: 자체 업데이트 (Sparkle 같은 외부 프레임워크는 설치·서명 키 관리가 필요해서 지금은 쓰지 않음).
  OBS Studio도 macOS에서는 업데이트 정보 파일 + 내려받기 + 검증 + 교체 구조라 같은 흐름으로 했다.
  - 정보 파일 `goyo-update.json`: 버전·날짜·엔진(libobs) 버전·최소 OS·바뀐 내용·플랫폼별 파일(주소·SHA-256·크기).
    파일 주소는 정보 파일 기준 상대 경로 → 웹 서버·GitHub 릴리스·공유 폴더·로컬 폴더 어디든 된다 (기본 주소는 D-047).
  - 확인 → 내려받기(크기·SHA-256) → 준비(ditto로 풀기, 번들 id = studio.goyo.live, 버전 = 정보 파일, codesign --verify --deep --strict,
    격리 속성 지움) → 설치(앱이 끝나기를 기다리는 bash 도우미가 현재 앱 ↔ 새 앱을 맞바꾸고 다시 실행, 열린 프로젝트도 다시 엶).
  - 이전 버전은 앱 데이터 폴더 `backup/`에 보관. 되돌리기 = 현재 ↔ 보관 맞바꾸기 (다시 바꾸기도 됨).
  - 실패하면 도우미가 원래 앱을 제자리에 두고 다시 실행. 다음 시작 때 바뀌었는지 확인해 알림·로그(`update.log`, `[update]`).
  - 방송·녹화 중에는 설치 거부, 저장 안 한 프로젝트는 먼저 물음. 앱 폴더에 쓸 권한이 없거나 임시 위치(App Translocation)면 거부 (관리자 권한 상승은 하지 않음).
  - 엔진 버전이 바뀌는 업데이트는 창에 "엔진 변경" 경고.
  - 자동 확인: 하루 한 번, 시작 5초 뒤. 새 버전이 있으면 상단 "설정 ●"(초록). "이 버전 건너뛰기" 가능.
- core 계층(`core/Updater`)은 moc 없이 콜백, 창은 `ui/UpdateDialog`. Qt Network + TLS 플러그인(securetransport)을 번들에 넣음.
- 릴리스: `scripts/make-release.sh --bump patch|minor|major --notes "…"` → `dist/` 에 zip과 정보 파일. 엔진 업데이트 순서는 `docs/UPDATE.md`.
- 확인: 로컬 http 서버로 0.1.0 복사본 → 0.1.1 설치(내려받기·검사·교체·다시 실행, 이전 앱 종료 시 남은 메모리 할당 0, 다음 실행에 "0.1.0 → 0.1.1 성공"),
  되돌리기 0.1.1 → 0.1.0, SHA-256이 틀린 정보 파일은 설치하지 않음, 버전 올리기 스크립트. 시험 파일·설정은 지움.
- 남은 것: Windows 설치(사용자 지시로 나중에), Developer ID 서명 후 서명자 확인.

## D-047 업데이트 파일은 GitHub 릴리스에
- 사용자 선택: GitHub 릴리스. 공개 저장소 https://github.com/fungamjatv-maker/goyo-live-studio (GPL 오픈소스라 공개,
  공개 저장소여야 앱이 로그인 없이 내려받을 수 있음).
- 앱의 기본 업데이트 주소(CMake `GOYO_UPDATE_FEED`) = `…/releases/latest/download/goyo-update.json`.
  GitHub가 "최신 릴리스"의 파일로 돌려보내므로 주소는 늘 같고, 새 릴리스만 올리면 된다. 설정에서 다른 주소로 바꿀 수도 있다.
- GitHub 내려받기는 다른 호스트로 리다이렉트되므로, 정보 파일 안의 상대 주소는 리다이렉트된 최종 주소 기준으로 푼다.
- 릴리스: `scripts/make-release.sh --bump patch --publish --notes "…"` → 버전 커밋·push, 태그 v<버전>, zip과 정보 파일을 올림.

## D-048 개별 녹화(ISO)와 리플레이 빼기
- 사용자 지시 (2026-12-04): 리플레이는 만들지 않는다 → 하단 툴바 버튼과 아이콘을 뺐다. 개별 녹화는 만든다.
- 개별 녹화 = vMix MultiCorder처럼 고른 입력마다 파일 하나. 영상은 입력 그대로(전환·오버레이 없음, 입력의 장면 소스),
  소리는 MASTER(트랙 1). 입력마다 다른 소리를 넣으려면 입력 수만큼 오디오 트랙이 필요한데 libobs 트랙은 6개뿐이고
  이미 MASTER·BUS A·BUS B·헤드폰이 쓰므로, 모든 파일에 같은 MASTER 소리를 넣는다 (편집할 때 파일끼리 맞추기도 쉬움).
- 방식: 입력마다 libobs 뷰(`obs_view_create` + `obs_view_add2`, 메인 영상 설정 그대로) → 영상 인코더(녹화와 같은 하드웨어 인코더·품질)
  + AAC 인코더 → 녹화와 같은 출력(MP4 = mp4_output 하이브리드, MKV = ffmpeg_muxer). OBS 프론트엔드의 가상 카메라 "소스 출력"과 같은 구조.
  해제 순서도 OBS의 DestroyVirtualCamView와 같게: 출력 → 인코더 → `obs_view_remove` → 소스 비우기 → `obs_view_destroy`.
- 모두 만든 뒤 한꺼번에 시작해 파일들의 시작 시각을 맞춘다. 파일 이름 `GOYO <날짜 시각> ISO <번호> <입력 이름>.mp4`, 녹화 폴더.
- 폴더·형식·품질은 녹화 설정을 함께 쓴다 (녹화·개별 녹화 중에는 녹화 설정을 바꿀 수 없음).
- 대상 고르기: 입력마다 `iso` 값 (프로젝트에 저장). 새 입력 기본값은 카메라·화면·SRT만 켜짐(다시 볼 수 없는 실시간 영상), 오디오 입력은 대상 아님.
  하단 "개별 녹화" ⚙ 창에서 체크. 고른 입력이 없으면 버튼을 눌렀을 때 그 창이 열린다.
- 녹화 중 입력을 지우면 그 입력 파일만 그 자리에서 마무리(강제 정지해도 하이브리드 MP4/MKV는 파일 끝을 정리)하고 나머지는 계속.
- 녹화 중 표시: 버튼이 빨강 "개별 녹화 <입력 수> <시간>", 종료·업데이트 설치 때 녹화 중으로 확인. 방송 메뉴에 시작·정지·설정.
- 확인: 입력 4개 6초(MKV·MP4 모두 H.264 1920×1080 30fps + AAC, 4파일 소리 같음, 오버레이 없는 화면),
  녹화 중 입력 삭제(그 파일 1.9초로 마무리·나머지 계속), 버튼으로 시작·정지, 종료 때 남은 메모리 할당 0.
- 시험 옵션 `--iso-for <초>`.

## D-049 매크로에 개별 녹화 시작·정지
- 사용자 지시: 매크로에서 개별 녹화를 쓸 수 있게.
- 동작 `iso_start`("개별 녹화 시작"), `iso_stop`("개별 녹화 정지"). 입력·값 없음 (⚙에서 고른 입력 모두가 대상).
  녹화 시작·정지와 같은 규칙: 이미 개별 녹화 중이면 시작은 그대로 두고, 고른 입력이 없거나 일부 입력이 실패하면 매크로 오류로 알린다.
- 예: "녹화 시작 → 개별 녹화 시작 → 방송 송출 시작"을 단축키 하나로.
- 확인: 단축키로 "개별 녹화 시작 → 3초 기다리기 → 개별 녹화 정지" 실행 → 고른 입력 2개 3.0초 파일, 종료 때 남은 메모리 할당 0.

## D-050 웹 브라우저 입력 (obs-browser, CEF)
- 사용자 지시: 브라우저 입력. vMix의 Web Browser 입력처럼 웹페이지·로컬 HTML을 입력으로 쓴다 (채팅창, 점수판, 웹 그래픽).
- 엔진: OBS 공식 obs-browser 플러그인(2.27.5)과 CEF 7871(Chromium 150)을 그대로 쓴다 (코드 수정 없음).
  `scripts/build-obs-macos.sh`에서 `ENABLE_BROWSER=ON`, CEF는 OBS CMake가 고정 버전으로 내려받는다.
  도우미 앱 4개(일반·GPU·Plugin·Renderer)는 EXCLUDE_FROM_ALL 타깃이라 스크립트에서 따로 빌드한다.
- 번들 (`cmake/macos/BundleObs.cmake`): `Contents/Frameworks/Chromium Embedded Framework.framework`와 도우미.
  CEF는 도우미를 "Contents/Frameworks/<실행 파일 이름> Helper.app/Contents/MacOS/<실행 파일 이름> Helper"에서 찾으므로
  (cef_types.h `browser_subprocess_path` 설명) OBS가 만든 "OBS Helper…" 앱을 복사하면서 폴더·실행 파일·Info.plist 이름을
  "GoyoLiveStudio Helper…", 번들 id를 `studio.goyo.live.helper(.gpu|.plugin|.renderer)`로 바꾼다. 활성 상태 보기에도 우리 이름이 보인다.
  도우미는 CEF 프레임워크를 `../../..`(= Contents/Frameworks)에서 불러오므로 이름과 상관없다.
- obs-browser는 우리 앱과 같은 Qt(OBS 의존성 Qt 6.11.1)를 쓰므로 한 프로세스에서 문제없다. macOS에서는 Qt 이벤트 루프로 CEF를 돌린다(ENABLE_BROWSER_QT_LOOP).
  프런트엔드 API 콜백이 없어서 시작할 때 "obs_frontend_add_event_callback with no callbacks" 오류 줄이 남지만 동작에는 영향 없음.
- 코어 모듈 안전 목록에 `obs-browser` 추가. 캐시는 앱 데이터 폴더 `plugin_config/obs-browser`.
- 입력 종류 `browser`(browser_source). 기본값: 화면 크기(1920×1080), 소리는 오디오 믹서로(reroute_audio), 화면에 없어도 계속 실행
  (vMix처럼 다시 올릴 때 처음부터 로딩하지 않게), 올라갈 때 새로고침 안 함. 추가하면 설정 창에서 주소를 넣는다.
- 설정 창: 플러그인 속성을 그대로 쓰되 화면 글자만 우리 말로 바꾸고("OBS를 통해 오디오 조절" → "소리를 오디오 믹서로 보내기" 등),
  "페이지 권한"(웹페이지가 OBS 프런트엔드를 조작하는 obsstudio 자바스크립트 권한)은 이 앱에 그 기능이 없으므로 숨긴다.
  (플러그인 번역 파일은 고치지 않고 `PropertiesDialog`에서 표시할 때만 바꿈) 설정 창 속성 영역 배경을 어둡게 고침 (모든 입력 공통).
- 크기: 앱 번들 약 140 MB → 약 460 MB (CEF 프레임워크가 대부분), 업데이트 파일도 그만큼 커진다.
- 확인: 로컬 HTML(투명 배경·시계·애니메이션·한글) 프로그램 출력, 메뉴로 추가 → 주소(https://example.com) 입력 → 프리뷰 표시,
  도우미 프로세스 이름 "GoyoLiveStudio Helper…", 종료 때 도우미 모두 끝나고 남은 메모리 할당 0, codesign --verify --deep --strict 통과.

## D-051 웹 브라우저 입력을 프리뷰·프로그램 화면에서 직접 조작 (2026-12-04)
- 사용자 지시: vMix처럼 PVW·PGM 화면에서 유튜브 창을 눌러 전체 화면으로 바꿀 수 있게.
- vMix 설명서(help28 "Web Browser"): 입력 창이나 Preview/Output에서 마우스로 클릭·끌기, 키보드는 오른쪽 메뉴 "Keyboard Enabled"로 켬
  (켜면 vMix 단축키가 멈춤). 오른쪽 메뉴에 뒤로·앞으로·속성.
- 구현: OBS Studio 상호 작용 창(frontend/dialogs/OBSBasicInteraction.cpp)과 같은 방식으로
  `obs_source_send_mouse_click/move/wheel`, `obs_source_send_focus`, `obs_source_send_key_click`을 내용 소스에 보낸다.
  화면 좌표 → 캔버스 좌표(`VideoMonitor::mapToCanvas`, 그릴 때와 같은 계산) → 웹페이지 좌표(`Input::canvasToPage`, "비율 유지·가운데" 배치의 역계산).
  PGM 화면은 프로그램 입력에 보낸다 (오버레이는 무시).
- 오른쪽 단추는 웹페이지에 보내지 않고 메뉴: "키보드 사용"(켜면 ShortcutOverride를 받아 전환·매크로 단축키보다 웹페이지가 먼저, 제목 줄에 "⌨ 키보드 사용 중"),
  "새로 고침"(obs-browser의 refreshnocache 단추), "속성… (주소 바꾸기)". 키보드 사용은 저장하지 않는다.
- 뒤로·앞으로는 obs-browser가 공개한 기능(프로시저·속성)에 없어 플러그인을 고치지 않고는 만들 수 없으므로 뺐다.
- 입력 썸네일은 누르기 = 프리뷰 선택·끌기와 겹쳐서 조작을 넣지 않았다 (PVW·PGM에서 조작).
- 확인: 유튜브 주소 입력 → PVW에서 클릭·재생, PGM으로 보낸 뒤 플레이어 전체 화면 전환이 출력에 그대로 나옴.

## D-052 유튜브 입력: PGM에 올리면 자동 재생 (2026-12-04)
- 사용자 지시: 웹 브라우저 입력(유튜브)을 PGM으로 넘기면 무조건 자동 재생.
- 유튜브 일반 페이지는 바깥에서 "재생"만 시킬 수 없다 (k·스페이스는 재생/정지 전환이라 상태를 모르면 거꾸로 될 수 있음).
  obs-browser는 임의 자바스크립트 실행을 열어 두지 않았고, 플러그인은 고치지 않는다.
- 그래서 유튜브 영상 주소(watch?v=, youtu.be, shorts, live, embed)는 엔진 쪽에서만 앱이 만든 재생 페이지
  (`설정 폴더/browser/youtube-player.html?v=ID&t=초`, 유튜브 IFrame 플레이어 API, 화면 가득)로 바꿔 연다.
  obs-browser의 로컬 파일 주소(http://absolute/…)를 쓰고, 페이지 내용은 `core/BrowserPlayer.cpp`에 들어 있어 실행 때 같지 않으면 새로 쓴다.
- 설정 창·프로젝트 파일에는 사용자가 넣은 원래 주소가 그대로 보이고 저장된다 (`Input::toEngine/fromEngine`, 엔진 설정의 `goyo_user_url`).
- 재생 조건: obs-browser가 보내는 `obsSourceActiveChanged`(출력에 올라감/내려감) → 올라가면 재생, 내려가면 일시정지 (vMix 미디어의 자동 일시정지와 같음).
  페이지가 늦게 열린 경우를 위해 앱이 1초마다 `javascript_event`로 `goyoActive`를 보내고, 페이지는 상태가 "바뀔 때만" 움직인다
  (방송 중에 화면을 눌러 멈춘 것을 되돌리지 않게).
- 결과: 유튜브 화면 UI 없이 영상이 화면 가득 나오므로 전체 화면 버튼을 누를 필요도 없다. 유튜브가 아닌 웹페이지는 그대로 연다.
- 확인: 유튜브 주소 입력 → PVW에 대기(멈춤) → Cut으로 PGM → 바로 재생·소리, 다시 내리면 멈추고 소리 없음.

## D-053 전환 패널에 현재 시간·ON AIR 송출 시간 (2026-12-04)
- 사용자 지시 (예시 그림 4번 고침 끝에 확정): Quick Play 위에 "현재 시간", T바는 번호 버튼 바로 밑으로 올리고, 맨 아래에 ON AIR 송출 시간.
- 모양: 두 칸 같은 모양. 어두운 상자 + 빨간 테두리(#8c1f1f), 빨간 둥근 이름표(흰 글씨 "현재 시간" / "● ON AIR"), 빨간 큰 숫자(22px, 숫자 폭 고정 tnum).
  송출 전에는 ON AIR 칸만 회색 "OFF AIR"·흐린 00:00:00·회색 테두리.
- 두 칸 높이(66)와 이름표·시계 간격을 같게 (사용자 확인), 그만큼 T바를 조금 얇게(44).
- 현재 시간 칸 위쪽은 모니터 제목 줄 높이에서 시작, ON AIR 칸 아래쪽은 모니터 아래 조작줄 끝과 맞춘다.
- 송출 시간 = 송출 중(Live)인 채널 가운데 가장 먼저 시작한 채널부터 지난 시간 (아래 "방송 중" 버튼과 같은 기준).
  Live 채널이 하나도 없으면 OFF AIR. 시계는 200ms마다 보고 글자가 바뀔 때만 다시 그린다.
- 확인: 로컬 RTMP(ffmpeg 수신)로 송출 → ON AIR 빨강·시간 증가, 정지 → OFF AIR 회색.

## D-054 입력 오디오 L·R 나눠 조정 (vMix "Separate Mono") (2026-12-04)
- 사용자 지시: vMix처럼 오디오를 L과 R로 나눠 조정.
- vMix 설명서(help28 Audio Settings): 입력 오디오 설정의 "Channel"에서 SeparateMono를 고르면 왼쪽·오른쪽에 꽂은 마이크 두 개를
  믹서에서 각각 조정하고, 둘 다 좌우 양쪽에서 들린다.
- 구현: 우리 코드로 만든 libobs 오디오 필터 `goyo_channel_filter`(core/ChannelFilter)를 입력 내용 소스에 붙인다 (스테레오면 붙이지 않음).
  - 스테레오 / 왼쪽만(모노) / 오른쪽만(모노) / 좌우 따로 조정.
  - 좌우 따로: 출력 = L×L볼륨 + R×R볼륨 을 좌우 양쪽에. 채널별 볼륨은 원자 변수로 오디오 스레드에 넘김(잠금 없음).
  - 필터가 내용 소스에 있으므로 MASTER·BUS A·B·헤드폰·개별 녹화·미터 모두 같은 결과를 받는다 (보내기는 오디오 캡처 콜백 = 필터 뒤).
  - 채널별 미터는 필터가 채널 볼륨을 곱한 원래 피크를 기록하고, UI가 입력 페이더·음소거를 곱해 읽는다 (AudioMeter와 같은 기준).
- (D-055로 바뀜) 필터는 core/InputAudio의 처리 전·후 필터로 합쳐졌고, 채널은 톱니 → 오디오 설정 창에서 고른다.
- 화면(처음 구현, D-055 전): 믹서 입력 스트립의 설정(톱니) 단추 → 메뉴 "오디오 채널 ▸" (4가지) + "입력 설정…".
  좌우 따로면 스트립의 페이더 자리에 L·R 페이더와 미터가 나란히 나온다. 입력 페이더(프리뷰·프로그램 볼륨)는 그대로 전체에 곱해진다.
- 프로젝트 저장: "channel"(stereo/mono_left/mono_right/separate_mono), "gain_l", "gain_r".
- 확인: 왼쪽에만 소리가 있는 시험 음으로 녹화 → 스테레오는 왼쪽만, 좌우 따로는 양쪽에 같은 크기(원래 피크 그대로),
  L 볼륨 0.5는 6.0 dB 작아짐, 오른쪽만은 무음. 화면에서 L 미터만 움직임.

## D-055 입력 오디오 설정 창 (vMix "Audio Settings") 1차 (2026-12-04)
- 사용자 지시: D-054만으로는 부족하다. vMix처럼 입력별 오디오 설정에서 스테레오를 고른 채 L·R을 따로 조정하고,
  소리가 약하면 키울 게인이 있어야 한다. 1차부터 만든다.
- vMix 설명서(help28 Audio Settings) 구성: 왼쪽 탭(General · EQ · Compressor · Noise Gate · Channel Matrix · Channel Mixer ·
  Bus Mixer) | Pre·Post 미터 | 탭 내용, 아래 줄 Headphones 볼륨 · Show in Mixer · Solo PFL. 처리 순서는 채널 → EQ·컴프레서·게이트 → 게인.
- 1차 범위: 일반(형식 · 채널 · 게인 0~+24 dB · 자동 게인 · 지연 0~1000 ms), 채널 믹서(L·R 페이더 + 미터),
  버스 믹서(M·A·B 보내는 양 + 켜기/끄기), 처리 전/후 미터와 숫자, 아래 줄(헤드폰 볼륨 · 믹서에 보이기 · 솔로 PFL · 닫기).
  2차: EQ(10밴드)·컴프레서·노이즈 게이트를 처리 전·후 필터 사이에 넣는다. Channel Matrix는 쓰는 사람이 드물어 뺀다.
- 구현 (core/InputAudio):
  - 입력 내용 소스에 우리 필터 두 개를 붙인다: `goyo_input_pre`(처리 전 미터 → 채널 → 채널 믹서 L·R → 채널 미터),
    `goyo_input_post`(게인 → 자동 게인 → 처리 후 미터). 값은 원자 변수로 오디오 스레드에 넘김(잠금 없음).
    2차 필터는 둘 사이에 넣으면 된다.
  - 자동 게인: RMS를 따라가 -20 dBFS 목표, -12 ~ +24 dB, -55 dBFS 아래(무음)에서는 멈춤. 올릴 때는 천천히, 내릴 때는 빠르게.
  - 버스 보내는 양: M은 입력 소스 볼륨(페이더 × M × 마스터)에, A·B는 보내기 소스 볼륨에 곱한다. 헤드폰 볼륨은 헤드폰 보내기에만.
  - 지연은 obs 소스의 sync offset = 전체 오디오 싱크 보정 + 입력 지연.
  - 솔로 PFL이면 헤드폰 솔로에서 입력 페이더 앞 소리(아니면 기존대로 AFL).
  - "믹서에 보이기"를 끄면 믹서에서 스트립만 숨긴다 (소리는 그대로).
- 화면: 믹서 입력 스트립의 톱니를 누르면 바로 이 창이 열린다 (vMix와 같게, 메뉴 없음). 모달이 아니며 바꾸는 즉시 적용.
  한 번에 하나만 열고, 입력이 지워지면 닫는다. 입력 속성은 입력 칸의 톱니로 연다.
- 프로젝트 저장: channel, gain_l, gain_r, gain_db, auto_gain, delay_ms, bus_m_gain, bus_a_gain, bus_b_gain, headphones,
  mixer_visible, solo_pfl.
- 시험용 실행 옵션 `--audio-settings-test <탭>`: 소리가 있는 첫 입력의 창을 그 탭으로 연다.
- 확인 (L 440 Hz · R 1 kHz 시험 음을 녹화해 채널별 피크 측정): R 0.5 → R만 -6.0 dB, 게인 +6 → 둘 다 +6.0 dB,
  M 0.5 → -6.0 dB, 왼쪽만 + L 0.5 → 양쪽 -6.0 dB, 자동 게인은 -46 dBFS(RMS) 입력을 -20 쪽으로 계속 올림.

## D-056 송출 창을 vMix "Streaming" 창처럼 (1차) (2026-12-05)
- 사용자 지시: 방송 송출도 vMix를 분석해 똑같이. 화면 예시를 보고 "1차부터 만들어".
- vMix 설명서(help28 Streaming · StreamingSettings · StreamingQuality · StreamingMultipleDestinations ·
  IndependentStreamControl 등)에서 확인한 구성: 목적지 버튼 1~5, 프로필(추가·삭제), 목적지(플랫폼)·URL·스트림 키,
  품질 프리셋 + 톱니(비트레이트·인코딩 크기·코덱 H264/HEVC/AV1·프로필·키프레임·지연·CBR), x번 시작/정지,
  모두 시작/정지, 상태 보기, 방송 송출 버튼 ▾로 하나씩 시작/정지. 오류 난 목적지만 멈추고 나머지는 계속.
- 따라 하지 않음: FMLE(옛 방식) 관련, 플랫폼 계정 로그인으로 채널 고르기(플랫폼마다 API 등록 필요) → URL + 키로.
- 1차 구현:
  - core::Outputs: 목적지 최대 5개, 송출 프로필(목적지 묶음 + 품질, 하나만 쓰임. 추가하면 지금 프로필을 복사하고
    스트림 키도 새 목적지 ID로 복사, 지우면 키도 지움), 품질 항목 확장(프리셋 key · 비트레이트 · 인코딩 크기 ·
    코덱 · 키프레임 · 프로필 · CBR), 재접속 횟수.
  - 인코딩 크기: 출력과 다르면 obs_encoder_set_scaled_size + GPU 크기 조정(BICUBIC). 화면·녹화 크기는 그대로.
  - 코덱: 이 컴퓨터에 있는 하드웨어 인코더만 보여 준다. Mac은 VideoToolbox H.264/HEVC,
    Windows는 NVENC·AMF·QSV의 H.264/HEVC/AV1. 코덱을 바꾸면 송출 중이 아닐 때 인코더를 새로 만든다.
    CBR을 끄면 VideoToolbox는 ABR, 그 밖은 VBR.
  - 플랫폼 프리셋: YouTube · 치지직 · SOOP · Twitch(Asia Pacific Seoul) · Facebook · 사용자 지정 RTMP · SRT
    (주소는 plugins/rtmp-services/data/services.json). SRT·RIST는 키 없이 송출할 수 있게.
  - 품질 프리셋: 1080p 9 Mbps · 1080p 6 · 720p 4.5 · 720p 3 · 480p 1.5 (프레임 수는 출력 그대로).
  - 화면 (ui/StreamDialogs): 송출 설정 창(모달 아님, 하나만. 목적지 버튼 색 = 송출 중 빨강·재접속 주황·오류 진한 빨강·
    빈 곳 회색), 품질 창, 상태 창(1초마다 상태·송출 시간·비트레이트·버린 프레임·재접속). 목적지를 바꾸거나
    시작·닫을 때 고친 내용을 저장. 송출 중인 목적지·품질·프로필은 잠근다.
  - 방송 송출 ▾ 메뉴: 모두 시작 · 모두 정지 · 목적지별 시작/정지 · 상태 보기 · 송출 설정. 예전 채널 창·송출 설정 창은 없앰.
- 프로젝트 저장: outputs.stream_profiles[{name, channels[], quality_preset, video_bitrate, audio_bitrate, width, height,
  codec, keyframe_sec, profile, cbr}], active_stream_profile. 예전 파일(channels + 비트레이트)은 프로필 "기본"으로 읽는다.
- 시험용 실행 옵션: `--stream-for <초>`, `--stream-ui-for <초>`(송출·상태·품질 창도 띄움).
  127.0.0.1 목적지에 키가 없으면 시험 키 "test"를 잠깐 넣고 끝나면 지운다.
- 확인 (로컬 RTMP 두 곳 동시): 720p · 3 Mbps · H.264 Main → 두 곳 모두 1280×720 H.264 Main 약 3.1 Mbps, 키프레임 약 2초.
  HEVC 4 Mbps → 1920×1080 HEVC Main 약 4.1 Mbps. 버린 프레임 0. 서버가 없는 목적지는 그것만 오류.
- 2차: 목적지별 다른 품질("1번 품질 같이 쓰기" 끄기), 세로 9:16 자르기, 송출 지연, 영상 소스 고르기.

## D-058 송출 2차: 목적지 1~4 · 목적지별 품질 · vMix 품질 창 (2026-12-05)
- 근거: 사용자가 Parallels에 설치한 vMix 29(체험판)의 Streaming Settings · Streaming Quality · Advanced · Streaming Status 창을
  직접 열어 보고 배치와 목록을 옮겼다. 실행 파일 분해(리버스 엔지니어링)는 하지 않았다 (EULA·GPL 문제).
- 목적지 수: vMix는 5개지만 사용자 지시("2 3 4번까지만, 5번은 없애")대로 1~4.
- 송출 창 배치 (vMix와 같음): 프로필(추가·삭제) / 번호 1~4(고른 번호 초록, 송출 중 빨강) / 목적지 / URL / 스트림 이름 또는 키 /
  고급 / 1번 품질 같이 쓰기(2번부터) / 품질 + 톱니 / 아래 줄: 모두 시작 · N번 시작 · 상태 보기 · 저장 후 닫기.
  vMix "Application: FFMPEG" 자리는 우리 인코더 이름. 목적지 첫 항목 "없음"(vMix None): 고르면 URL·키 칸을 숨기고,
  저장하면 그 번호를 비운다(키체인 키도 지움). 이름 칸·"함께 시작" 체크·지우기 단추는 vMix에 없어 뺐다
  (이름은 플랫폼 이름, 사용자 지정이면 주소의 호스트).
- 품질 목록: vMix 29 목록 순서·값 그대로 (H264 720p 2.5Mbps AAC 128kbps가 기본, Facebook·Twitch 프리셋, 240p~2160p).
  이름에 프로필이 없는 것은 vMix 기본 Baseline, Twitch는 High. Twitter·Vertical 프리셋은 화면 자르기가 필요해 3차로.
  고른 값이 어느 프리셋과 같은지는 값으로 찾는다(matchPreset). 다르면 "사용자 지정 · …".
- 품질 창 (vMix Streaming Quality): 맨 위 영상 비트레이트(목록 50~30000 + 직접 입력) · 인코딩 크기 W×H · 오디오 비트레이트(64~320) /
  영상: 소스(프로그램만, 3차) · 포맷(H.264·HEVC·AV1 중 쓸 수 있는 것) · 프로필 · 프리셋(인코더 속도, 하드웨어는 기본) ·
  프레임 수 · 비율/자르기(원본만, 3차) / 오디오: AAC · 채널(MASTER · BUS A · BUS B = 믹서 트랙 1~3) /
  모든 목적지 공통 설정: 키프레임 간격 · 송출 지연 · CBR · 엄격한 CBR.
  vMix처럼 공통 설정은 1번 품질에서만 고치고, 다른 목적지는 1번 값을 쓴다(effectiveQuality).
  vMix의 Level · Threads · Network Buffer · NAL CBR · Keyframe Aligned는 FFmpeg x264 전용 값이라 넣지 않았다.
- 고급 (vMix Advanced): RTMP 인증 사용자 이름(프로젝트 파일) · 비밀번호(키체인 "stream-auth/<id>").
  rtmp_custom 서비스의 use_auth · username · password로 넘긴다. 프로필 복사·삭제·목적지 삭제 때 함께 복사·삭제.
- 인코더: 품질이 같은 목적지끼리 인코더 한 벌을 함께 쓴다. 시작 중(아직 active 전)인 출력이 쓰는 인코더 묶음을
  다른 품질 목적지를 시작할 때 지워 버리던 문제를 고쳤다 (상태가 Idle·Error가 아닌 출력이 쓰면 남김).
- 번호 단추는 clicked 대신 toggled로 받는다 (손쉬운 사용 AXPress는 clicked를 보내지 않음).
- 확인 (로컬 RTMP 세 곳 동시): 1번·3번 720p Baseline 2.5 Mbps(인코더 하나를 함께 씀, 바이트 수 같음),
  2번 따로 정한 480p 1 Mbps · AAC 96 kbps · BUS A. 버린 프레임 0.

## D-059 송출 3차: 세로·정사각형 자르기 · 영상 소스 · 1번 다중 비트레이트 (2026-12-05)
- 자르기 (vMix Aspect Ratio / Crop: 원본 · Square 1:1 · Vertical 9:16): 그 품질의 인코더 묶음이 자기 libobs 뷰를 가진다.
  비공개 장면에 메인 캔버스 출력 채널(0번 프로그램 전환 + 오버레이 채널, 영상 있는 것만)을 아래부터 쌓고
  왼쪽으로 (기준 폭 − 자른 폭)/2 만큼 밀어 가운데가 보이게 한다. 뷰의 기준 크기 = 자른 크기(1080p면 세로 608×1080),
  출력 크기 = 인코딩 크기(예 720×1280) → libobs가 GPU에서 맞춘다. 개별 녹화(D-048)와 같은 obs_view_add2 방식.
  전환 효과를 바꾸면 0번 채널 소스가 바뀌므로 libobs "channel_change" 시그널을 받아 장면을 다시 쌓는다.
  시그널은 메인 캔버스 채널 잠금을 잡은 채 오므로 장면은 다음 메인 스레드 차례(post_)에 고친다.
  추가 뷰는 mix_audio가 아니라 오디오가 두 번 섞이지 않는다 (obs-audio.c 확인).
- 영상 소스 (vMix Source): 프로그램 또는 입력 하나(번호). vMix의 Output 2~4 대신 입력을 바로 고른다 (예: 카메라 원본을 따로 송출).
  Studio가 inputSource·inputList 콜백을 채운다. 오디오는 품질 창의 채널(버스)을 따른다.
- 비율을 바꾸면 인코딩 크기도 그 비율로 바꿔 준다 (1280×720 → 세로 720×1280, 정사각형 720×720).
- 프리셋 추가: vMix Twitter Low/Recommended/Max 720p, Vertical 1280p 2.5·3.5 Mbps, 1920p 4.5·6 Mbps (Main).
- 1번 다중 비트레이트 (vMix Stream 1 Multi-Bitrate): 2~4번 목적지에서 고르면 1번 목적지의 서버 주소로,
  이 목적지의 스트림 이름(키)과 따로 정한 품질로 보낸다. URL 칸은 숨기고 "1번 품질 같이 쓰기"는 끈다.
  vMix의 Custom Multi-Bitrate는 사용자 지정 RTMP와 같아서 따로 두지 않았다.
- 넣지 않은 것: vMix 품질 창의 Level · Threads · Network Buffer · NAL CBR · Keyframe Aligned (FFmpeg x264 전용).
- 확인 (로컬 RTMP): 1번 1280×720 Baseline, 2번 세로 720×1280 Main(프로그램 가운데 + 자막 오버레이),
  4번 2번 입력만 정사각형 720×720. 1번 다중은 1번 서버(127.0.0.1:1935)로 접속 시도 확인
  (시험 서버가 연결 하나만 받아 오류는 정상). 송출 중 Cut으로 전환 효과·프로그램을 바꿔도 세로 화면이 새 프로그램을 따라감.
  40초 동안 버린 프레임 0.

## D-060 송출 창 남은 차이를 vMix에 맞춤 (2026-12-05)
- 송출 상태 창: vMix Streaming Status처럼 글자 창 + "로그 파일 보기"(앱 로그 폴더) · "닫기".
  위에는 목적지별 한 줄(상태 · 송출 시간 · kbps · 버린 프레임 · 재접속)과 품질·인코더, 아래에는 송출 기록
  (Outputs::streamLog, 상태가 바뀔 때마다 "[시:분:초] 번호 이름: 상태", 최근 200줄). 1초마다 고치고 읽던 자리를 지킨다.
- 품질 창: 영상 비트레이트 목록을 vMix와 같이 50~14000 (더 높은 값은 직접 입력). 단추 순서 저장 · 취소
  (QDialogButtonBox는 Mac에서 순서를 바꾸므로 직접 놓음). vMix에 없는 "프레임 수" 줄은 뺐다
  (Twitch 60·30 프리셋은 그대로 프레임 수를 정한다).
- 목적지 "사용자 지정 다중 비트레이트"(vMix Custom Multi-Bitrate): 사용자 지정 RTMP와 같고, 1번 품질을 같이 쓰지 않는다.
- 키프레임 0.5초는 넣지 않음: VideoToolbox·x264 플러그인의 keyint_sec가 정수(초)라 우리 코드로는 만들 수 없다
  (플러그인 수정 금지).
- 확인: 네 곳 동시 송출(원본 · 세로 · 사용자 지정 다중 480p · 2번 입력 정사각형) 25초, 버린 프레임 0, 상태 창에 기록 표시.

## D-061 입력 선택 창 · PowerPoint · 사진 슬라이드쇼 (2026-12-08)
- 근거: 사용자가 Parallels에 설치한 vMix 29의 Input Select와 Photos 입력의 SlideShow Settings를 직접 열어 보고 옮겼다.
- 입력 선택 창 (vMix Input Select): 왼쪽 종류 목록 · 오른쪽 종류별 내용 · 최근 파일 · 넣을 번호. "+ 입력 추가"는 이 창을 연다.
- PowerPoint: 설치된 Microsoft PowerPoint로 슬라이드를 그림으로 내보내 쓴다. 애니메이션과 들어 있는 영상은 재생되지 않는다.
  macOS는 복사본을 열어 PDF로 저장한 뒤 쪽마다 PNG, Windows는 COM Export(아직 실행 확인 전).
  결과는 <설정 폴더>/slides/에 두고 같은 파일이면 다시 쓴다. 프로젝트를 열 때 그림이 없으면 다시 만든다.
- 슬라이드쇼 소스는 우리 소스 "goyo_slideshow". OBS의 slideshow_v2는 원하는 장으로 바로 갈 수 없고, 설정을 바꾸면 첫 장으로
  돌아가며, 전환 중에 누른 넘김을 무시한다(소스 확인). 읽기는 작업 스레드가 앞뒤 한 장씩 미리 하고, 두 장을 셰이더 하나로 섞는다.
- 설정 창 (vMix SlideShow Settings): 자동 넘김 간격(초) · 효과(없음 · Fade · Slide · Wipe) · 효과 시간(밀리초) · 검은 여백 · 슬라이드 그림
  (지금 장 초록 테두리, 누르면 그 장으로). vMix에 없는 넘김 단추 · 장 수 · 자동 넘김 단추 · 반복을 한 줄 더 두었다(사용자 요청).
  기본값은 vMix와 같이 손 넘김 · 2초 · Fade · 500밀리초. 반복은 사진만 켜고, 발표는 마지막 장에서 첫 장으로 돌아가지 않게 끈다.
  간격은 장이 나타나기 시작한 때부터 잰다(효과 시간 포함).
- 화면 비율(발표만, 사용자 지시): 16:9 · 4:3 두 가지만. 늘리지 않는다. 16:9는 화면을 꽉 채우고 넘치는 위아래를 자른다.
  4:3은 양옆이 여백. 4:3에 가까운 파일(A4 등)은 4:3에서 자르지 않고 다 보여 주고, 16:9 파일은 양옆을 잘라 4:3으로 만든다.
  처음 값은 가져올 때 파일 비율이 가까운 쪽. 슬라이드는 여백 없이 화면을 덮는 크기로 내보낸다.
- 모니터 아래 줄을 vMix 순서로 바꿈: 위치 막대 · 시간(슬라이드는 "3 / 20") · 처음부터 · 이전 · 다음 · 재생. 이전·다음은 슬라이드쇼만.
  슬라이드쇼의 재생 단추는 자동 넘김 켜기/끄기.
- Space · Enter = 다음 슬라이드: 출력 중인 슬라이드쇼, 없으면 프리뷰의 슬라이드쇼. 설정 창에서는 그 창의 입력.
  글이나 숫자를 넣는 칸, 다른 창, 웹페이지로 글쇠를 보내는 중에는 원래대로. 매크로 단축키가 같은 글쇠면 매크로가 먼저.
- 확인: `--add-input-test <발표 파일>`로 20장짜리 발표의 넘김 · 바로 가기 · 글쇠 · 자동 넘김 · 마지막 장 멈춤 · 반복.

## D-062 카메라 입력을 vMix와 같게 (2026-12-08)
- 근거: vMix 29의 Input Select > Camera를 직접 열어 보고, 사용 설명서의 Camera · Live Pause를 확인했다.
- 카메라 칸(CameraForm)은 입력 선택 창과 카메라 설정 창(톱니, vMix의 Change)이 함께 쓴다. 순서는 vMix와 같다:
  카메라 · 입력 · 해상도 · 프레임 수 · 인터레이스 · 영상 형식 · 오디오 장치 · 오디오 입력 · 오디오 형식. 해당 없는 칸은 회색.
- 해상도 · 프레임 수 · 영상 형식은 vMix처럼 모든 값을 늘어놓지 않고 그 카메라가 지원하는 값만 보여 준다. 처음 값은 1920x1080과
  방송 화면의 프레임 수. 형식 "기본값"은 NV12 → UYVY → YUY2 … 순서로 고른다. macos-avcapture의 supported_format 값은 플러그인과
  글자까지 같아야 하므로 Devices_mac.mm에서 같은 규칙으로 만든다 (OBS 버전을 올릴 때 AVCaptureDeviceFormat+OBSListable.m 확인).
  프레임 수는 장치가 알려 준 분수 그대로 넘긴다 (USB 카메라의 30.00003을 30으로 넘기면 플러그인이 거절한다).
- 인터레이스: 켜면 libobs YADIF(위 필드 먼저). vMix는 i 프레임 수를 고를 때만 확인란이 나오지만, macOS는 i 여부를 알려 주지 않아 늘 보인다.
- 오디오 장치: 내장 오디오 · 없음 · 다른 오디오 장치. macOS에서는 카메라의 마이크나 HDMI 소리가 따로 된 오디오 장치라서 플러그인만으로는
  소리가 나지 않는다(전에 있던 "소리도 받기"는 효과가 없었다). 한 몸인 장치(linkedDevices, 없으면 같은 이름)를 찾아 비공개 오디오 소스로 받고
  카메라 소스에 넣어 준다(live::AudioFeed). 믹서·지연·버스는 카메라 입력 그대로 쓴다. 이전 프로젝트의 카메라는 "없음"으로 열린다.
- Blackmagic DeckLink: 드라이버가 있으면 카메라 목록에 함께 나온다(decklink-input). 이때 입력(SDI·HDMI) · 오디오 입력 · 오디오 형식을 고를 수
  있고, 해상도와 프레임 수는 한 항목이다. 만든 뒤에 컴퓨터 카메라 ↔ DeckLink로 바꾸려면 입력을 새로 추가해야 한다(엔진 소스가 다름).
- 일시정지(vMix Live Pause): 카메라 · 화면 캡처 · 싱크 테스트 타일의 Loop 자리와 모니터의 재생 단추, 매크로의 일시정지/재생.
  화면만 멈추고 소리는 계속 나며, 개별 녹화는 멈춤 필터가 없는 장면(isoSource)을 녹화해 움직이는 화면이 남는다. 저장하지 않는다.
- 넣지 않은 것: Use VMR(Windows DirectShow 전용), 카메라 이름 옆 연필 단추.
- 확인: `--camera-test`(가짜 카메라 · 시험 신호). 이 맥에 카메라 · 마이크 · DeckLink가 없어 실제 장치로는 아직 확인하지 못했다.

## D-063 화면 글자를 vMix식 영문으로 (2026-12-08, 사용자 지시)
- 메뉴 · 단추 · 창 · 도움말 · 오류 문구를 모두 영어로 바꿨다. vMix에 같은 것이 있으면 vMix의 말을 쓴다
  (영국식 철자 Colour · Centre 포함. 개별 녹화 = MultiCorder, 방송 송출 = Stream, 프로그램 = Output, 프로젝트 = Preset).
- libobs 언어도 en-US로 바꿔 플러그인 설정 항목이 영어로 나온다. Info.plist의 권한 안내와 기본 언어도 영어.
- 번역 파일(.qm)은 두지 않았다. 언어는 하나(영어)뿐이다. 로그와 자동 시험 문구, 주석, 커밋은 한국어 그대로.

## D-064 vMix Input Settings 창 (색·키·효과·위치·레이어·트리거) (2026-12-08)
- 타일의 톱니바퀴는 이제 모든 입력에서 vMix와 같은 Input Settings 창을 연다 (검은 왼쪽 탭 + 흰 페이지 + 아래 실시간 화면, 바꾸면 바로 적용).
  카메라·주소·제목·슬라이드 같은 종류별 설정은 General의 **Change**와 타일 메뉴로 연다.
- 화면 처리는 우리 필터 `goyo_look` 하나가 맡는다 (Colour Adjust → Key → Correction → Effects). 값이 모두 기본이면 필터는 그대로 통과시켜 부담이 없다.
  여러 OBS 필터를 쌓지 않은 이유: 값 범위가 vMix와 다르고, 입력마다 렌더 패스가 늘어난다.
- 입력 장면 구조: 내용 → rawScene(화면 맞춤) → pictureScene(멈춤·색·지연 필터) → scene(위치 + 레이어 10개). 레이어는 `goyo_view`가 다른 입력 장면을 보여 준다.
  서로 물리는 레이어는 libobs의 재귀 검사로 거절한다.
- 개별 녹화(ISO)는 실시간 입력의 처리 전 화면을 쓴다.
- 트리거는 매크로 동작을 그대로 쓴다. 영상의 자동 재생·일시정지도 같은 곳(`Triggers`)에서 처리.
- 넣지 않은 것: Tally Lights·PTZ 탭(장비가 없어 확인할 수 없음), Flatten Layers(우리 구조에서는 항상 켜진 것과 같음).

## D-065 vMix 전환 효과·오버레이 설정 (2026-12-08)
- 우리 전환 소스 `goyo_transition` 하나가 셰이더로 vMix 효과 19가지를 그린다. 효과 번호는 프로젝트에 저장하므로 순서를 바꾸지 않고 뒤에 붙인다.
- 가운데 전환 단추 4개: ▾에서 효과와 시간을 고른다 (기본 Fade 500 · Merge 1000 · Wipe 1000 · CubeZoom 1000 ms). T-bar는 첫 단추의 효과.
  예전 페이드 종류(검은 화면 지나기)와 닦아내기 종류(대각선·원)는 vMix에 없어 뺐다.
- Merge: 앞뒤 화면에 모두 있는 입력은 자리·크기를 이어서 움직이고 나머지는 페이드.
- Stinger 1~8은 OBS의 stinger 전환. 영상 입력의 파일을 쓴다.
- 오버레이 8채널마다 효과·효과 시간·자동으로 내리는 시간·화면 속 화면·테두리·투명도.
- 시험: `--picture-test <폴더>`가 픽셀을 재고 효과마다 중간 화면을 그림으로 남긴다.

## D-066 입력 선택 창 채우기 (2026-12-08)
- 새 종류: List(영상·소리 파일을 차례로, 우리가 파일을 바꿔 준다. `Triggers::tick`), Image Sequence / Stinger(FFmpeg의 번호 붙은 그림 묶음, 투명 유지),
  Output · Preview 입력(Add Input ▾).
- 화면 캡처는 디스플레이·창·앱 목록에서 바로 고른다. 목록은 권한을 묻지 않는 방법(CGWindowList)으로 얻는다.
- Stream / SRT: vMix와 같은 종류 이름, Buffer(SRT latency · RTSP max_delay), Low Latency Mode, 최근 주소. 비밀번호가 든 주소는 최근 목록에 남기지 않는다.
- 넣지 않은 것: DVD(맥에 장치 없음), NDI/OMT(별도 라이선스 라이브러리), Instant Replay(사용자 결정), Video Delay(몇 초 분량의 화면을 담을 메모리가 너무 큼),
  Virtual Set(vMix의 그림), Video Call · Zoom(보류), Telestrator.

## D-067 메인 화면을 vMix와 같게 (2026-12-08)
- 위 · 아래 단추 줄, 입력 타일(접기 포함), 오버레이 번호(프리뷰 입력을 켜고 끔)를 vMix 배치로. Overlay Settings · Statistics · Audio Bus Manager · Triggers Manager · Snapshot · Lock · Basic 추가.
- Last: 바뀐 것이 있으면 60초마다, 그리고 끝낼 때 설정 폴더의 `last.goyo`에 저장. 시험 실행에서는 저장하지 않는다.

## D-068 Settings 창 · Web Controller (2026-12-08)
- Settings 탭 10개. 프로그램 설정은 QSettings, 출력 크기 · 프레임 수는 다음 실행부터 적용.
- Web Controller는 기본 꺼짐, 포트 8088. 비밀번호는 키체인에만 두고, 읽지 못하면 서버를 켜지 않는다. 다른 사이트에서 온 `/api` 요청은 거절.
  https가 아닌 주소에는 브라우저가 sec-fetch-site를 보내지 않으므로 Origin · Referer도 본다. curl로 명령 · 상태 · 비밀번호 · 거절을 확인 (`--show web:포트[:비밀번호]`).

## D-069 Recording Setup · MultiCorder (2026-12-08)
- 형식 MP4 · MOV · MKV, 파일 이름, 코덱, 품질 또는 비트레이트, 하드웨어 인코더, 오디오 버스 · 비트레이트, New File Every. 개별 녹화도 같은 설정을 쓴다.
- 파일 나누기: mp4/mov 출력의 `max_time_sec`는 키프레임이 그 시각 1 ms 안에 있어야만 동작해서 나뉘지 않았다.
  시간은 `Outputs::tick()`에서 재고 출력의 `split_file` 명령을 부른다. 70초 녹화(MOV)와 68초 개별 녹화(MKV)에서 1분마다 나뉘는 것을 확인.

## D-070 PlayList를 vMix와 같게 (2026-12-08)
- 이름 붙은 플레이리스트 여러 개, 왼쪽 Available Inputs · 오른쪽 Playlist 창, Loop · Begin from selected item · Clear Overlays · Manual Mode.
- 항목마다 시작 위치 · 길이(0 = 영상 끝까지, 영상이 아니면 Next를 누를 때까지) · 전환과 시간 · 보일 곳(Output 또는 오버레이 1~8).
- 플레이리스트가 올린 입력은 "자동 재생 · 처음부터" 처리(Triggers)를 건너뛴다. 건너뛰지 않으면 시작 위치가 0으로 되돌아갔다.
- 목록이 하나이던 예전 프로젝트도 그대로 열린다.

## D-071 EQ · 컴프레서 · 노이즈 게이트 (2026-12-08)
- 입력 오디오 뒤 필터에서 게이트 → EQ(10밴드, ±12 dB, RBJ 피킹) → 컴프레서 → 게인 순서. vMix처럼 게인은 컴프레서 뒤.
- 440 Hz 소리를 녹음해 확인: 500 Hz +12 dB → +10.3 dB, 4 kHz +12 dB → 변화 없음, 문턱 -38 dB 10:1 → -17.2 dB, 게이트 문턱보다 작은 소리 → 무음.
- MASTER · BUS A · BUS B에도 같은 처리를 넣었다 → D-072.

## D-072 MASTER · BUS 오디오 설정 창 (2026-12-08)
- vMix처럼 MASTER 톱니가 "Audio Settings - Master" 창을 연다 (BUS A·B도 톱니 추가). General(채널·게인·자동 게인·지연) · EQ · Compressor · Noise Gate · Channel Mixer.
  입력 창과 같은 창(`AudioSettingsDialog`)을 쓰고, 버스 믹서·헤드폰·믹서에 보이기·PFL은 입력 창에만 있다.
- 모양은 vMix 설명서(help29 AudioSettings)의 그림 기준: 남색 Pre/Post, 하늘·초록 막대, dBFS 눈금, 값이 막대 아래. 실제 vMix의 Master 창은
  열어 보지 못했으므로(가상 컴퓨터에서 뒤에서 누르는 클릭이 전달되지 않음) 탭 구성은 설명서의 입력 창에서 입력 전용 항목을 뺀 것이다.
- 톱니에 있던 Headphones Device는 헤드폰 단추와 Audio 메뉴에, Audio Delay는 Audio 메뉴에 그대로 있다.
- 소리 처리 (`BusAudio`): libobs에는 섞은 뒤의 트랙을 바꾸는 자리가 없다. libobs를 고치지 않고, 공개 API `audio_output_open`으로 우리 오디오 출력을 열어
  트랙 1~4를 받아 처리한 뒤 내보낸다. 녹화·개별 녹화·송출 인코더, NDI·DeckLink, 장치 출력, 미터는 모두 `BusAudio::audio()`를 쓴다 (`obs_get_audio()`를 쓰면 처리 전 소리가 나간다).
  블록의 시각을 그대로 넘겨 싱크는 바뀌지 않는다.
- 버스 페이더와 마스터 음소거도 여기로 옮겼다 (전에는 입력 볼륨에 곱함): 효과 뒤에 걸리고, 한 블록에 걸쳐 부드럽게 바뀐다.
- 헤드폰은 솔로가 없으면 MASTER와 같은 설정·페이더, 솔로 중에는 솔로 입력의 소리 그대로.
- 확인 (440 Hz 녹음, 기준 -21.1 dB): EQ 500 Hz -12 → -31.4, 컴프레서 20:1 -40 dB → -41.2, 게이트 → 무음, 게인 +6 → -15.1, 채널 믹서·페이더 절반 → -27.1.
  개별 녹화 +6 → -15.1, 로컬 RTMP 송출 +12 → -9.1, BUS A 설정은 MASTER에 걸리지 않음.
  싱크 측정 3번씩: 0.4.0 +5.3 / +4.4 / -33.8 ms, 새것 -5.1 / +5.8 / -4.4 ms. 마스터 지연 200 ms → +209.9 ms. 종료 시 남은 메모리 0.
- 없는 것: Channel Matrix (Plugins는 D-073에서 넣음). NDI·DeckLink로 나가는 소리는 장비가 없어 듣고 확인하지 못했다.

## D-073 오디오 Plugins 탭: VST3 · Audio Unit (2026-12-08)
- vMix Plugins 탭과 같은 구성: 목록(체크 = 켜기), + / - , ▲▼ 순서, 편집 창. 입력, MASTER, BUS A, BUS B 모두 같은 탭을 쓴다.
- vMix는 VST3만 쓰지만, Mac에는 Audio Unit 효과가 기본으로 들어 있으므로 함께 쓸 수 있게 했다 (`AudioUnitPlugin_mac.mm`).
- VST3는 obs-deps에 있는 VST3 SDK 3.8.0(MIT)의 호스팅 코드를 `goyo-vst3` 정적 라이브러리로 묶어 쓴다. 라이선스 문구는 앱의 Resources/licenses에 넣는다.
- 처리 순서: 채널 믹서 → 플러그인 → 게이트 → EQ → 컴프레서 → 게인 → 자동 게인.
- 헤드폰: 솔로가 없고 모든 입력의 헤드폰 볼륨이 1.0이면 처리가 끝난 MASTER 소리를 그대로 쓴다 (플러그인을 두 번 돌리지 않음).
- 이 컴퓨터에 없는 플러그인은 "(not available)"로 남기고 저장된 설정을 지우지 않는다.
- 확인 (기준 -21.1 dB, 시험용 -6 dB 플러그인): 입력 -27.1, BUS A만 -27.1이고 MASTER는 -21.1. 편집 창 열기·닫기·다시 열기, 순서 바꾸기, 지우기, 입력 삭제, 프로젝트 다시 열기 뒤 종료 정상, 남은 메모리 0.
- 확인하지 못한 것: Add Plugin 창에서 OK를 눌러 추가하는 동작, 시중의 VST3 플러그인, Windows.

## D-074 메뉴의 세부 창 검수 (2026-12-08)
- vMix 설명서(help29)의 그림·글과 우리 창을 나란히 비교했다. 실제 vMix 프로그램과 비교한 것은 아니다.
- 새로 만들거나 배치를 바꾼 것: Input Categories(사용자 분류 16개), Shortcuts 쪽과 Add Shortcut, Audio · Audio Outputs · Alerts 쪽, Triggers Manager,
  Audio Bus Manager, Statistics, PlayList, MultiCorder.
- 새 기능: 새 입력의 기본 버스·자동 믹스·PFL·지연, Fade To Black includes Audio, Master 출력 장치, 믹서 분류 거르기, 마우스 휠로 페이더 움직이지 않기.
  - Fade To Black includes Audio는 vMix 그림처럼 기본이 켜짐이다. 전에는 항상 켜 둔 입력의 소리가 암전 중에도 나갔다.
  - Master 장치가 헤드폰 장치와 같으면 Master 쪽을 조용히 한다 (같은 소리가 두 번 나지 않게).
  - MultiCorder 창은 vMix처럼 확인·취소 없이 바로 적용된다. 형식·오디오·폴더는 Record와 같은 설정을 쓴다 (vMix는 따로).
- 고친 버그: 흰 표에 흰 글씨, 보이지 않는 체크 상자, 잘린 "Mouse Click Action"·"Colour Key" 글자.
- vMix와 아직 다른 것: 보조 버스 2개(vMix A~G), 송출 4개(vMix 5개), External 출력 1개에 Audio Channels·Delay 없음, 설정의 Outputs/MultiView·Performance·Decoders·
  Tally Lights·Scripting 쪽 없음, MIDI·단축키 템플릿 없음, Statistics 열이 적음, MultiCorder의 입력별 소리·입력별 폴더·WAV 녹음 없음,
  Automatically Mix Audio는 새 입력에만 적용, Audio Gap Handling·Voice Shortcuts·Meters Pre-Fader 기본값 없음,
  Fade To Black includes Audio를 꺼도 화면을 따라가는 입력은 조용해짐.

## D-075 자막 직접 입력 · Title Designer (2026-12-08)
- Input Select의 Title: 고른 자막의 글자를 그 자리에서 넣는다 (아래에 글자 칸과 미리보기). OK를 누르면 편집 창 없이 바로 입력이 된다.
  "Text only"는 여러 줄 글자를 바로 치는 자막이고, 첫 줄이 입력 이름이 된다 (전에는 `title` 종류 + OBS 글자 설정 창. 옛 프로젝트의 `title`은 그대로 열린다).
- Title Designer (vMix GT Designer에 해당): 글자 · 사각형 · 그림을 마우스로 놓아 만든다. New Title로 처음부터, Edit로 기본 템플릿을 복사해서 시작한다.
  My Titles = `<설정 폴더>/titles/<id>.json`. 자막 편집 창의 Edit Design은 그 입력의 디자인만 고친다.
- 디자인은 새 입력 종류가 아니라 `template` 입력의 설정이다 (template = "custom", design = JSON, f_<키> = 글자). 프로젝트 파일에 디자인이 들어 있으므로
  My Titles에서 지우거나 다른 컴퓨터로 옮겨도 열린다. 단 그림은 파일 경로만 저장한다.
- 그리기: 기본 템플릿은 하위 소스로 장면을 만들지만, 직접 만든 디자인은 QPainter로 한 장을 그려 텍스처로 올린다 (`titles::paint` 하나로 디자인 창·목록·방송).
  OBS 글자 소스는 여러 줄 가운데 정렬이 안 되기 때문이다. 그림은 작업 스레드에서 만들어 렌더 스레드가 기다리지 않는다.
- 고친 버그: Snapshot이 반투명한 곳의 색을 틀리게 저장했다 (선형 공간에서 곱한 알파를 Qt 형식으로 읽음). 방송·녹화 색은 원래 맞았다.
- 확인: 오버레이로 올린 자막의 녹화 색이 계산과 같음(105, 115, 225), 편집 창에서 글자·템플릿 바꾸기와 취소, 남은 메모리 0.
  디자인 창의 끌기·크기·가운데 붙기·화살표·되돌리기·저장은 창만 띄운 시험 프로그램으로 확인.
- 없는 것: 나타나기·사라지기 애니메이션, 흐르는 글자(Ticker), 카운트다운, Title Presets, vMix .gtzip 파일 열기.

## D-076 전체 디자인 다듬기 (2026-12-08)
- 색은 vMix 설명서의 메인 화면 그림에서 잰 값으로 통일했다: 바탕 `#1e2328`, 막대 `#0a0f14`, 단추 `#293038`/`#3e4854`, 전환 단추 `#404b56`/`#607081`,
  Output·켜짐 `#006400`, Preview `#ff8c00`, 분류 색 `#8b0000 #006400 #ff8c00 #800080 #0087ff #191970`. 전에는 중성 회색과 푸른 회색이 섞여 있었다.
  Settings > Display에서 Preview·Output 색을 직접 고른 사람은 그 색이 유지된다.
- 메인: 위 단추에 테두리, 머리줄은 [번호] 이름 + 오른쪽에 작은 PREVIEW/OUTPUT, 전환 단추는 모두 같은 높이(20~35), 하단 툴바는 창 폭 전체의 검은 줄,
  입력 타일의 화면은 위아래 검은 띠 없이 16:9.
- 가운데 열은 높이가 모자라면 시계를 한 줄로 줄이고, 더 모자라면 시계 → T-Bar 순서로 감춘다 (1280x720에서 겹치던 것).
- 창: OK · Cancel 순서와 크기를 같게, 표 제목은 왼쪽 정렬, 숫자 칸 화살표를 다시 그림, 설명 글은 작은 회색, 이름표의 ":"와 굵은 글씨를 없앰.
- `theme::install()`의 AlignedStyle(QProxyStyle): macOS 기본 스타일이 위젯을 몇 px 밀어 배치하는 것을 끈다 (체크박스와 입력 칸의 왼쪽 선이 맞음).

## D-077 자막 움직임: 나타나기 · 사라지기, 흐르는 글자, 카운트다운 (2026-12-08)
- 효과: Fade, 네 방향 Slide, Wipe, Zoom. 자막 전체의 In/Out은 모든 자막(기본 템플릿 포함), 물체마다의 In/Out과 늦추기는 직접 만든 자막만.
  전체 움직임은 입력 설정 `in_move`·`in_ms`·`out_move`·`out_ms`, 나머지는 디자인 JSON에 저장. 옛 프로젝트는 움직임 없음.
- vMix처럼 오버레이로 올리면 In, 내리면 Out, 출력으로 보내면 In. 움직임이 있는 자막은 채널 효과를 쓰지 않는다(다른 입력과 맞바꿀 때는 둘 다).
  Out은 누르는 즉시 내린 것으로 보고 화면만 끝까지 남긴다. T-Bar, 프로젝트 열기, 이미 다른 곳에 보이는 자막은 움직임을 시작하지 않는다.
- 그리기: 움직이지 않는 물체들은 전처럼 한 장, 움직이는 물체는 따로 그려 두고 GPU에서 옮긴다. 자막 전체가 움직이는 동안만 한 번 더 그린다.
- 흐르는 글자: 속도는 vMix와 같은 수(4 = 1초에 120픽셀)지만 시간으로 계산하므로 프레임 수와 상관없이 같다. 글자를 바꾸면 처음부터(vMix Replace).
  줄바꿈은 빈칸으로 이어 붙이고, 긴 글자는 2048픽셀씩 나눠 그린다(최대 64장).
- 카운트다운(`core/Countdown`): 자막마다 하나, 설정은 `cd_...`. 진행 상태는 저장하지 않는다. 글자를 정하지 않으면 시간처럼 생긴 글자를 쓴다.
  트리거 OnCountdownCompleted, 매크로·단축키에 Start/Pause/Stop Countdown과 Title TransitionIn/Out.
- 기본 자막 추가: Ticker, Credits, Countdown.
- 확인: `--picture-test`에 자막 움직임·흐르는 글자·카운트다운 시험 추가. 1080p30 녹화에서 흐르는 글자가 59프레임 모두 4픽셀씩 이동.
- 없는 것: Title Presets, 여러 카운트다운을 한 자막에, 흐르는 글자의 끝없이 잇기, vMix .gtzip 파일 열기.

## D-078 Title Presets: 자막 글자 묶음 (2026-12-08)
- 자막 하나에 글자를 여러 벌 저장하고 고른다 (`core/TitlePresets`). 글자만 저장하고 색·디자인·움직임은 저장하지 않는다 (vMix와 같음).
- 자막 입력 설정의 `presets`·`preset`에 넣어 프로젝트에 함께 저장되고, 편집 창 Cancel로 되돌아간다. 자막 디자인을 바꿔도 지우지 않는다.
- 고르는 곳: 편집 창의 Presets 목록, 타일 오른쪽 클릭 > Title Presets, 단축키·매크로·트리거의 Select / Next / Previous Title Preset.
  번호는 1부터. Next는 끝에서 처음으로 돈다 (vMix 설명서에는 끝에서 어떻게 되는지 없음). 시작한 카운트다운의 시간은 바꾸지 않는다.
- 편집 창: 누르면 바로 글자가 바뀐다(다른 칸처럼 방송에도 바로). `+` 새로 저장, `−` 지우기, Update는 고른 것에 덮어쓰기(vMix에는 없는 단추), 끌어서 순서 바꾸기.
- CSV: 첫 줄은 글자 이름. 불러오면 뒤에 더한다. 한국어 엑셀이 CP949로 저장하므로 UTF-8이 아니면 CP949로 읽고, 내보낼 때는 BOM을 붙인 UTF-8.
  vMix가 내보낸 CSV는 실제 파일로 확인하지 못했다.
- 확인: `--picture-test`에 CSV·고르기·저장·편집 창 시험 추가.

## D-079 MultiView: 여러 입력을 한 화면에 (2026-12-08)
- 프리뷰·출력·입력을 한 화면에 모아 다른 모니터나 창으로 보여 준다 (`core/MultiView`). 방송·녹화 화면과는 상관없다. vMix처럼 두 벌(MultiView, MultiView2)이고
  프로젝트에 저장한다. 저장된 값이 없는 예전 프로젝트는 기본 배치.
- 배치: Preview/Output + 8, + 14, + 2, 입력 하나, Legacy(이름·미터 없이 테두리 색). 입력 하나 배치가 무엇을 보여 주는지는 vMix 설명서에 없어 1번 칸의 입력으로 정했다.
- Customise Layout: 이름 위치, 프리뷰·출력 이름, 출력 미터의 버스, 입력만 보기, 눌러서 프리뷰로 고르기, 칸마다 입력 번호 또는 "종류의 몇 번째".
  Mix와 Replay가 없으므로 Preview/Output Mix 항목은 없다.
- 여는 곳: Fullscreen 메뉴, External 메뉴, 외부 출력 설정의 Fullscreen > Source. DeckLink·NDI는 계속 Output만 내보낸다.
- 내용은 메인 스레드가 30 ms마다 새로 만들어 통째로 바꾸고, 렌더 스레드는 그 묶음만 읽는다. 입력 칸은 뷰포트를 따로 두어 칸 밖으로 나가지 않는다.
  버스 최대값은 읽으면 지워지므로 MultiView용 자리(reader 2)를 따로 두고, 창이 여럿이면 한 번 읽어 나눠 쓴다.
- 확인: `--picture-test`에 칸 색·미터·누르기·종류로 고르기·입력 지우기·저장 시험 추가. `--show multiview:1:배치`, `--show customise`.
  두 번째 모니터의 전체화면은 확인하지 못했다(창으로만 확인).

## D-080 MultiCorder 보강: 입력 소리 · WAV · 폴더 (2026-12-08)
- MultiCorder 설정(형식·소리·New File Every·폴더·WAV)을 녹화 설정에서 떼어 냈다 (vMix와 같음). 코덱·화질·파일 이름은 녹화 설정을 같이 쓴다.
  0.7.0까지의 프로젝트는 형식·소리·나누기를 녹화 설정에서 가져온다.
- Audio의 기본은 Input: 입력마다 자기 소리만 담는다 (`core/IsoAudio`). EQ·플러그인 뒤, 페이더·음소거·AFV 앞의 소리라 방송에서 음소거한 입력도 녹음된다.
  블록 시각은 프로그램 소리의 것을 그대로 쓰고, 늦게 오는 소리를 위해 300 ms 뒤에 인코더로 넘긴다(싱크는 그대로).
- 목록에 Output을 더했다. Output의 소리는 늘 MASTER. 소리를 버스로 고르면 모든 입력이 그 버스의 소리를 담는다.
- 입력마다 저장 폴더를 따로 둘 수 있다 (줄을 고르고 Change Recording Folder, 고르지 않으면 모두).
- WAV File Record: 영상 파일 옆에 16비트 스테레오 WAV를 하나 더 (`core/WavWriter`). 녹화에도 같은 설정이 있다.
  머리말을 1초마다 고쳐 갑자기 꺼져도 열리고, 4 GB가 되기 전에 다음 파일로 넘긴다.
- 싱크: 시험 소스에서 입력 소리가 프로그램 소리보다 21 ms(한 블록) 이르다. libobs가 제때 못 온 소리를 한 블록 미루는 동작(obs-audio.c `discard_audio`) 때문이고,
  입력 녹화는 소스가 준 시각을 지킨다. 한 프레임 안이라 그대로 둔다.
- 고친 버그: 고른 입력이 없을 때 Start를 누르면 MultiCorder 창이 열려야 하는데 열리지 않았다.
- 확인: `--picture-test`에 저장·폴더·녹화 중 입력 지우기, `--iso-for`로 1분 나누기(영상·WAV)와 사인파 끊김 0.

## D-081 오디오 버스 C · D, 버스를 Master로 보내기 (2026-12-08)
- BUS C·D를 더했다 (MASTER + A ~ D). vMix는 G까지 있지만 libobs의 오디오 트랙이 6개(`MAX_AUDIO_MIXES`)이고 하나는 헤드폰이 쓴다.
  E ~ G를 만들려면 전환 페이드와 AFV까지 우리가 따로 섞어야 해서 하지 않았다.
- 버스 번호 = 트랙 번호(0부터), 헤드폰은 마지막 트랙(6번). 버스 수는 `AudioOptions::kBuses` 한 곳에서 정한다. A·B의 저장 이름은 그대로라 예전 프로젝트가 그대로 열린다.
- 버스 아래 M 단추: 그 버스의 결과(설정·페이더 뒤)를 MASTER와 헤드폰에도 섞는다. `BusAudio`가 여섯 트랙을 다 받은 뒤 A ~ D → MASTER → 헤드폰 순서로 처리한다.
  솔로 중에는 헤드폰에 더하지 않는다. 입력을 M과 A로 함께 보내고 A의 M도 켜면 두 번 섞여 커진다.
- 믹서: A·B 단추 오른쪽 클릭 메뉴에서 A ~ D를 고르고 Show all Bus Buttons로 다섯 단추를 모두 보인다 (앱 설정).
- Audio Outputs의 Enabled: 장치 없이 버스 스트립만 켠다. 우리 버스는 늘 섞이고 있으므로 소리에는 차이가 없다. 쓰는 입력이 있으면 전처럼 저절로 보인다.
- 녹화·송출·MultiCorder·MultiView 미터·Audio Bus Manager·Bus Mixer·Default Bus에서 C·D를 고를 수 있다.
- 확인: `--picture-test`에 버스마다 실제로 나가는 소리 크기, M 단추, 솔로, 저장 시험. `--bus-test`, `--bus-fade-test`, `--headphone-test`.
- 시작할 때 쌓는 동안의 무음까지 끊김으로 세던 것을 고쳤다. 그래도 남은 드문 끊김은 D-082.

## D-082 장치로 듣는 소리의 끊김: 오디오 스레드 우선순위 (2026-12-08)
- 헤드폰·버스 장치 출력이 가끔 한 번 끊겼다 (21초 시험 10번에 2~4번). 시각을 적어 보니 장치 쪽이 아니라 libobs 오디오 스레드와 우리 버스 스레드가 50~110 ms씩 늦게 깨어났다.
- Windows의 libobs는 오디오 스레드를 "Audio" 우선순위로 올리지만 macOS에서는 하지 않는다. libobs는 고치지 않고, 두 스레드가 부르는 우리 콜백에서
  스레드 자신의 QoS를 USER_INTERACTIVE로 한 번 올린다. 장치 쪽 여유(40 ms)는 그대로라 듣는 지연은 늘지 않는다.
- OBS Studio처럼 App Nap을 끈다 (`LSAppNapIsDisabled`). 창이 가려져도 macOS가 앱을 늦추지 않는다.
- 확인: `--headphone-test 2` 10번 모두 끊김 0. 8코어에 바쁜 일 12개를 함께 돌리면 14번 중 1번 (한 번).

## D-083 Mix 입력: 본 출력과 따로 움직이는 작은 스위처 (2026-12-08)
- vMix의 Mix 입력을 만들었다 (Add Input 화살표 > Mix, 최대 15개). 입력마다 프리뷰·출력·Cut·전환이 따로 있고, 본 출력이 1번 Mix라 이름은 Mix2부터.
- `Switcher`를 그대로 쓴다. 출력 채널 0 대신 Mix 입력의 화면(소리를 넘기지 않는 `goyo_view`, Silent)에 전환을 연결한다.
  소리를 아무도 섞지 않으면 libobs가 전환의 소리 쪽을 끝내지 못하므로 영상이 끝날 때 `obs_transition_set`으로 함께 끝낸다.
  화면 어디에도 그려지지 않아 끝 신호가 오지 않는 전환은 메인 타이머가 끝낸다.
- vMix의 제한을 따른다: Mix가 보여 주는 입력의 소리는 나가지 않고(소리가 필요하면 그 입력의 자동 믹스를 끈다), 영상 자동 재생·정지와 자막의 움직임도 시작하지 않으며, T-bar가 없다.
- 타일: 프리뷰와 출력을 나란히 보이고 오른쪽에 Preview·Output 목록, Cut, 전환(화살표로 효과·시간). 오른쪽 클릭 메뉴의 Show Output Only는 출력만 보인다.
  MultiView 칸도 타일과 같다. 그 밖의 모든 곳(본 출력·송출·녹화·레이어)에는 섞은 화면만 나간다.
- 단축키·매크로·트리거의 Preview Input, Active Input, Cut, Transition, Overlay에 Mix 값을 더했다. 가리키던 Mix를 지우면 본 출력으로 바뀌지 않고 실패로 끝난다.
  Mix의 오버레이는 이 방법으로만 올리고, 채널 설정(PiP·효과·시간)은 본 출력과 같은 것을 쓴다. Stinger도 쓸 수 있다.
- 내보내기: Fullscreen·External 메뉴에 Mix마다 항목, 외부 출력 설정의 Source에서 입력 하나를 고를 수 있다. 송출 품질의 Source는 전부터 입력을 고를 수 있다.
  DeckLink·NDI는 계속 Output만 내보낸다. (D-085에서 바뀜)
- 서로 물리는 입력(Mix 2 안의 Mix 3 안의 Mix 2)은 vMix처럼 한 프레임 늦춰 보여 주지 않고 거절한다.
- MultiView의 Preview/Output 칸을 다른 Mix로 바꾸는 항목은 만들지 않았다. (D-085에서 만듦)
- 확인: `--picture-test`에 색·모든 효과·오버레이·Stinger·물림·소리·저장·입력 지우기·타일 단추 시험.

## D-084 방송 · 녹화 중에는 컴퓨터가 잠들지 않게 (2026-12-08)
- 송출(재접속 중 포함), 녹화, MultiCorder, DeckLink, NDI, 전체 화면·MultiView 같은 외부 모니터 창 가운데 하나라도 켜져 있으면 컴퓨터와 화면의 자동 잠자기를 막는다.
  OBS Studio처럼 libobs의 `os_inhibit_sleep`을 쓴다 (Windows도 같은 함수). 모두 끝나면 원래 설정대로 돌아간다.
- OBS는 시작·정지마다 수를 세지만 우리는 `Studio::tick()`(50 ms)이 출력 상태를 보고 켜고 끈다. 오류로 끝난 출력 때문에 계속 깨어 있는 일이 없다.
- 설정 항목은 두지 않았다. 노트북 뚜껑을 닫거나 직접 잠자기를 누르는 것은 막지 못한다.
- 확인: `--record-for`, `--iso-for`, `--external-test` 중 `pmset -g assertions`에 NoDisplaySleepAssertion이 생기고 끝나면 사라진다. 출력이 없으면 생기지 않는다. 송출은 따로 재지 않았다.

## D-085 Mix를 NDI · DeckLink로 내보내기, MultiView에서 크게 보기 (2026-12-08)
- 외부 출력 설정의 DeckLink·NDI에 Source를 더했다. Output(기본) 또는 영상이 있는 입력 하나. 내보내는 중에는 다른 항목처럼 바꿀 수 없다.
- NDI는 개별 녹화처럼 입력 하나짜리 `obs_view`의 영상을 보낸다. DeckLink는 OBS decklink-ui의 프리뷰 출력처럼 입력을 따로 그려 보낸다.
- 소리는 고른 화면과 상관없이 Master다 (Mix에는 소리가 없다).
- 고른 입력을 지우면 Output으로 바뀌지 않고 검은 화면을 보낸다. 설정에는 "Input not found"로 남고 저장된다.
- MultiView의 Customise Layout에 Preview/Output Mix를 더했다 (1 Output, 2부터 Mix 입력). 큰 칸의 화면·이름, 작은 칸의 색, 눌러서 고르기가 그 Mix를 따른다.
  Mix 번호로 저장하며, 없는 번호면 큰 칸을 비운다. 눌러도 서로 물리는 입력은 고르지 않는다.
- 확인: `--picture-test`에 색·저장·지우기·누르기 시험. NDI는 `build/ndi-check GOYO-TEST`로 받아 Mix → Cut → Output → Mix → 지움의 색을 확인했다.
  DeckLink는 장비가 없어 실제 신호를 확인하지 못했다.

## D-086 출력 크기 · 프레임 속도를 켜 둔 채 바꾸기 (2026-12-08)
- 하단 상태바의 1080p30을 누르면 Output Size마다 Master Frame Rate를 고르는 메뉴가 열린다. 목록은 Settings > Display와 같다(`ui/VideoFormats.h`).
  이름과 자리는 vMix 설명서의 Display 설정을 따랐다. 설명서에는 고를 수 있는 값의 목록과 상태바에 대한 설명이 없어, 상태바 메뉴는 우리가 정했다.
- 다시 시작하지 않고 바로 적용한다 (D-068에서는 다시 시작해야 했다). OBS Studio처럼 `obs_reset_video`를 부른다.
  프레임 속도만 바꾸면 입력은 그대로다. 크기를 바꾸면 배치·자막·슬라이드가 새 크기로 만들어지도록 지금 상태를 임시 파일에 담았다가 다시 연다.
  그래서 재생 중인 영상은 처음부터 다시 시작한다. 프로젝트 파일과 "저장 안 됨" 표시는 건드리지 않는다.
- 녹화·송출·MultiCorder·DeckLink·NDI 중에는 바꿀 수 없다 (libobs도 거절한다). 값은 앱 설정이며 프로젝트마다 따로 저장하지 않는다.
- 녹화 인코더는 다음 녹화에도 다시 쓰므로 시작할 때마다 지금 영상에 연결한다. 글자 타이틀 입력은 화면 크기에 맞춰 커진다.
- 확인: `--picture-test`에서 1080p30 → 1080p59.94 → 2160p59.94 → 720p50으로 바꾸며 화면 자리와 녹화 파일(ffprobe)의 크기·프레임 속도.
- 성능 (M1, 다른 GOYO 앱 하나가 함께 떠 있을 때): 입력 1개는 2160p59.94에서 정상, 입력 3개는 2160p29.97 정상·59.94는 약 31 fps,
  Mix까지 쓰면 2160p29.97도 약 20 fps, 1080p59.94는 정상. 4K에서 화면을 덜 그리는 최적화는 하지 않았다.

## D-087 1080p와 1080i (2026-12-08)
- vMix 설명서 "Interlaced Support"를 따랐다. Master Frame Rate에 50i · 59.94i · 60i를 더했다 (1920x1080에서만). 하단 표시는 1080i59.94.
- 화면은 1초에 50 · 59.94 · 60장을 그린다. NDI는 두 장에서 한 줄씩 번갈아 25 · 29.97 · 30프레임의 인터레이스로 엮어 보낸다 (위 필드 먼저).
- 녹화와 송출은 프로그레시브(59.94p)다. vMix도 MP4는 프로그레시브만 되고, 인터레이스 녹화는 AVI · MPEG-2에만 있다. 우리는 그 두 형식이 없어 만들지 않았다.
- 인터레이스 입력: 카메라의 Interlaced, MOV · MXF 영상의 Video is Interlaced는 방송 화면이 50 이상이면 필드마다 한 장(yadif 2x), 낮으면 한 장으로 합친다(yadif).
  다른 영상 파일은 vMix처럼 Blend. 프레임 속도를 바꾸면 바로 다시 정한다.
- DeckLink: OBS 플러그인이 방송 화면과 프레임 수가 같은 모드만 시작하므로 59.94로 그리면서 1080i59.94로 내보낼 수 없다.
  Master Frame Rate를 29.97p로 하면 1080i59.94 모드로 나간다 (신호만 인터레이스, 움직임은 29.97). 설정 창에 적어 두었다.
- 4K 녹화가 밀린 뒤에는 libobs가 인코더를 놓는 데 5초쯤 걸려, 크기를 바꿀 때 10초까지 기다린다.
- 확인: 움직이는 막대(1장에 8픽셀)를 NDI로 받아 홀수 줄이 8픽셀 앞섬 (`build/ndi-check GOYO-FIELD`), 인터레이스 MOV를 녹화해 59.94에서 8픽셀 · 29.97에서 16픽셀씩
  고르게 움직이고 줄무늬가 없음. 실제 인터레이스 카메라와 DeckLink로는 확인하지 못했다.

## D-088 영상 파일의 p · i 자동으로 알아내기 (2026-12-08)
- 영상 입력과 List는 파일 앞의 12장을 풀어 프레임에 적힌 인터레이스 표시와 필드 차례를 읽는다 (`core/MediaScan`, libobs와 같은 FFmpeg).
  인터레이스면 바로 필드 처리를 켠다 (D-087과 같은 방식). 따로 읽어 화면이 멈추지 않고, 보통 50 ms 안에 끝난다. List는 파일이 바뀔 때마다 다시 정한다.
- 입력 설정의 Video Scan에서 결과를 보고 바꿀 수 있다 (Auto · Progressive · Interlaced). 표시가 잘못 적힌 파일을 위한 것이다.
  입력 추가 창의 Video is Interlaced는 Interlaced로 정하는 것과 같다.
- vMix는 MOV · MXF만 필드를 나누고 나머지는 Blend지만, 우리는 모든 파일을 같은 방식으로 나눈다.
- libobs의 yadif 2x는 아래 필드 먼저인 영상의 차례를 뒤섞는다. 이런 파일은 50 이상일 때 linear 2x를 쓴다 (조금 덜 선명하다).
- 카메라 · SRT 같은 실시간 입력은 자동으로 알아내지 않는다. 카메라는 Interlaced를 직접 켠다.
- 확인: H.264 · MPEG-2 · ProRes의 위 · 아래 필드 먼저, 프로그레시브, 소리 파일. 아래 필드 먼저 파일을 59.94p로 녹화해 막대가 고르게 움직임.
  M1에서 인터레이스 영상 여러 개를 1080p59.94로 함께 돌리면 프레임을 놓친다 (다른 GOYO 앱이 함께 떠 있을 때 3 ~ 5개에서 17 ~ 50%).

## D-089 4K와 여러 입력에서 프레임을 놓치지 않게 (2026-12-08)
- 원인: 입력마다 장면이 세 겹(내용 → raw → picture → 장면)인데, libobs는 장면을 장면에 바로 넣으면 효과가 없어도 화면 크기 텍스처를 한 장씩 거친다.
  입력 하나에 4K 텍스처 두 장을 프레임마다 그리고 있었다. 작은 타일에만 보이는 입력도 같았다.
- 장면 사이에 `goyo_view`(Nested)를 두어 바로 그린다. libobs는 고치지 않는다.
- 색·키·효과를 쓰는 입력은 프레임마다 한 번만 화면 크기로 그려 타일·프리뷰·출력이 나눠 쓴다 (바로 그리면 효과를 여러 번 계산한다).
- 자막·타이틀·슬라이드·Mix·Virtual은 내용이 화면 밖으로 나갈 수 있어 안쪽 텍스처 한 장을 그대로 둔다 (밖으로 나간 부분을 잘라야 한다).
- 측정 (M1, 2160p59.94, 다른 GOYO 앱 하나가 함께 떠 있을 때, 녹화·송출 없음, 약 8초):

  | 구성 | 전 | 후 |
  |---|---|---|
  | 입력 3개 | 30.5 fps, 놓침 278 / 508 | 59.94 fps, 0 / 479 |
  | 입력 5개 (Mix 2개) | 19.3 fps, 323 / 482 | 59.94 fps, 5 / 479 (GPU 98%) |
  | 1080p59.94 영상 6개 | 27.0 fps, 244 / 453 | 59.94 fps, 0 / 477 |
  | 인터레이스 영상 4개 + 영상 2개 | 22.6 fps, 282 / 451 | 55.9 fps, 26 / 511 |

  1080p59.94에서는 전에도 놓치지 않던 구성의 GPU 사용이 88 ~ 93%에서 69 ~ 75%로 줄었다.
- 모니터 · 타일의 배경색을 0A0A0E에서 완전한 검정으로 바꿨다. 텍스처를 거치지 않게 되자 Mix 타일의 빈 곳이 010101에서 0E0A0A로 밝아졌다.
  앱이 넘기는 sRGB 상태는 전과 같아서, 맥의 OpenGL이 지우기를 다음 그리기와 합치기 때문으로 본다 (드라이버 안은 확인하지 못함). 검정은 어느 쪽이든 같다.
- 확인: `--picture-test`에서 반투명 그림을 그대로 · 옮기고 돌림 · 자름 · 색 조절로 예전 방식과 비교해 픽셀 차이 0.

## D-090 오디오 믹서는 아래 줄로, 막대로 화면 나누기 (2026-12-08)
- 사용자 지시: 믹서가 입력 수만큼 옆으로 늘어나지 말고 아래로, 옆 막대로 폭을, PREVIEW · OUTPUT 아래 막대로 높이를 조절.
- 입력 스트립은 폭에 들어가는 만큼 놓고 다음 줄로 넘어간다. 넘치면 세로로 스크롤한다. MASTER · BUS는 첫 줄에 남는다. D-041의 가로 스크롤은 없앴다.
- 믹서는 아래 영역 높이를 모두 쓰지만 스트립 한 줄의 높이는 그대로라 페이더가 늘어나지 않는다 (D-044). 자리가 모자랄 때만 줄인다. 떼어 낸 창에서는 창 높이를 줄 수로 나눈다.
- 입력과 믹서 사이의 세로 막대: 믹서 폭 (`ui/mixerWidth`). 스트립 하나부터 입력 타일 하나를 남길 때까지. 정하지 않으면 스트립 3개까지.
- 모니터 아래 가로 막대: 높이를 자유롭게 (`ui/monitorShare`, 창 크기가 바뀌어도 같은 비율). 전환 단추가 잘리지 않는 265px부터 스트립이 잘리지 않을 때까지.
  입력 줄 수에 맞춰 움직이던 방식(`ui/inputRows`, D-044)은 없앴다. 정하지 않으면 전처럼 폭에 맞춘 16:9.
- 막대를 두 번 누르면 처음 크기로.
- 확인: `--show layout:믹서:모니터[:reset|detach|dock]`이 막대에 마우스 이벤트를 보내 끌어 봄. 끝까지 · 두 번 누르기 · 믹서 떼고 되돌리기 · 1280x720 창.

## D-091 4K 녹화 시험 (2026-12-08)
- `--soak`에 `--soak-format 폭:높이:분자:분모`, `--soak-project 파일`, `--soak-no-stream`을 더했다. 스피커로는 소리를 내지 않고, 자동 저장 · 시작 설정도 건드리지 않는다.
- 2160p29.97 H.264, 입력 8개(4K59.94 영상 2개), 10초마다 전환, 1시간: 렌더 지연 44 / 107,881, 인코더 건너뜀 71 / 107,898 (0.07%), 메모리는 360 ~ 1450 MB를 오르내리고
  계속 늘지 않음. 녹화 파일 3개로 나눠 저장, 종료 때 남은 메모리 할당 0.
- **2160p59.94 녹화는 M1에서 되지 않는다.** 인코더가 프레임의 76 ~ 95%를 건너뛰어 같은 장면이 반복된다 (파일 길이와 프레임 수는 정상으로 보인다).
  인코더만 따로 재면 H.264 56 fps, HEVC 52 fps로 59.94에 모자라고, libobs는 반복된 프레임도 다시 인코딩해 따라잡지 못한다.
  HEVC는 PrioritizeEncodingSpeedOverQuality를 켜면 83 fps지만 OBS의 VideoToolbox 인코더에는 이 설정이 없다. 쓰려면 우리 인코더를 따로 만들어야 한다 (아직 안 함).

## D-092 4K 50 ~ 60 녹화: 속도 우선 HEVC 인코더 (2026-12-08)
- 문제: D-091. M1에서 OBS의 VideoToolbox 인코더는 4K59.94를 따라가지 못해 같은 장면이 반복됐다.
- 우리 인코더 `goyo_hevc_fast` (`core/FastHevc_mac.cpp`): 하드웨어 HEVC를 속도 우선으로 열고 B 프레임을 쓰지 않는다. OBS 플러그인은 고치지 않는다.
- 출력이 4K이고 1초 45장 이상이면 녹화와 MultiCorder는 고른 코덱과 상관없이 이것으로 녹화한다. H.264로는 되지 않으므로 선택지를 두지 않고 Recording Setup에 적어 둔다.
  그 밖의 크기 · 속도는 전과 같다. 저장된 코덱 설정은 바꾸지 않는다. Windows에는 없다.
- 시험 (M1, 2160p59.94): 건너뛴 프레임이 입력 3개 1 / 2420, 1080p59.94 영상 6개 10 / 31155 (8분 40초, 렌더 지연 163), Mix 2개 0. 전에는 76 ~ 95%였다.
  막대가 프레임마다 고르게 움직임, MP4 · MOV · MKV 디코딩, AVFoundation에서 재생 가능, 크기를 바꾸면 인코더도 바뀜 (`--picture-test`).
- 화질: 망델브로 2초를 40 Mbps로 인코딩한 PSNR이 H.264 29.91, HEVC 29.79, 속도 우선 HEVC 29.80 dB.
- 한계 (M1): 4K59.94 H.264 영상 2개를 함께 재생하면 건너뜀 7%, 렌더 지연 9%. 함께 송출하면 1080p29.97은 정상, 1080p59.94나 4K는 인코더가 모자라 녹화가 반복된다 (80 ~ 98%).
  4K59.94 입력을 여러 개 MultiCorder로 녹화하는 것은 시험하지 않았다 (인코더 속도로는 한 개까지).
- 찾은 문제 (D-093에서 고침): 소리 싱크 보정 70 ms(D-027)는 30 fps에서 잰 값이라 59.94 · 50에서는 소리가 약 47 ~ 57 ms 늦다. 인코더와 상관없다 (1080p H.264도 54 ms).
  송출 품질 기본값은 이름이 720p인데 크기가 0(출력 크기 그대로)이라 실제로는 출력 크기로 나간다.

## D-093 소리 맞춤을 프레임 속도에 맞추고 송출 기본 품질을 720p로 (2026-12-08)
- **재는 도구가 틀려 있었다.** 싱크 테스트 입력이 프레임 길이(나노초, 버림)를 더해 가서 30 · 60 fps에서는 번쩍임이 비프보다 정확히 한 프레임 늦었고,
  29.97 · 59.94에서는 번쩍임이 정각 뒤 첫 프레임에 나와 0 ~ 1프레임 늦었다. D-027의 70 ms는 이 값으로 잰 것이라 30 fps에서도 약 25 ms 컸다.
  이제 프레임 번호로 시각을 구하고, 비프를 번쩍이는 프레임의 시각에 시작한다. `sync-check.py`는 파일이 번쩍이는 도중에 시작하면 그 번쩍임을 빼고 잰다.
- 다시 재니 필요한 지연은 2프레임 - 오디오 한 묶음(1024샘플, 21 ms)과 맞는다: 25 → 59, 29.97 · 30 → 45, 50 → 19, 59.94 · 60 → 12 ms.
  입력의 프레임 속도가 아니라 마스터 프레임 속도를 따른다 (59.94에서 25 · 29.97 · 30 입력을 재어 확인).
- 기본을 자동(`audio.sync_auto`)으로. 프레임 속도를 바꾸면 다시 정한다. Settings › Audio의 Audio Delay 옆 Auto를 끄면 직접 정한다.
  메뉴의 Audio Delay는 따로 있던 창을 없애고 이 화면을 연다. 예전 파일은 70이면 자동, 다른 값이면 그대로. 새 프로젝트는 자동으로 돌아간다.
- 결과 (소리 - 영상, 1080p, 세 번씩): 25 +3 ~ +6, 29.97 +2 ~ +4, 30 -1 ~ +19, 50 +3 ~ +5, 59.94 +2, 60 +2 ~ +12 ms. 2160p59.94 +2 ms.
  29.97 입력을 59.94에서 쓰면 -12 ~ -14 ms. 동영상 파일은 30에서 +27 ~ +37, 59.94에서 -13 ~ +12 ms (시험 파일 자체의 오차 +2 ~ +9 ms 포함).
- 남은 흔들림: 드물게 소리가 오디오 한 묶음(약 21 ms)만큼 먼저 나온다 (2160p59.94에서 -19 → +3, 29.97 입력에서 여섯 번 중 한 번 -36 ms). 실제 카메라와 마이크로는 재지 않았다.
- 송출 기본 품질: 이름은 720p 2.5Mbps인데 크기가 0이라 출력 크기로 나갔다(4K면 4K). 기본 크기를 1280x720으로 하고, 이름이 있는 품질인데 크기가 0인 예전 파일은 열 때 이름대로 고친다.
  Custom에서 출력 크기 그대로(0)로 둔 것은 바꾸지 않는다. 확인: 2160p29.97 출력에서 로컬 RTMP 서버가 1280x720으로 받음 (새 기본값 · 예전 파일).

## D-094 카메라 · 마이크 권한을 장치를 열기 전에 받기 (2026-12-09)
- 실제 카메라(Cam Link 4K)를 처음 넣을 때 macOS 권한 창의 답보다 카메라를 먼저 열고 있었다 (로그로 1초 차이 확인). 업데이트로 앱이 바뀌어도 다시 묻는다.
  OBS Studio처럼 장치를 열기 전에 묻고 답을 기다린다 (`devices::requestAccess`). 꺼져 있으면 입력을 넣은 뒤 켜는 곳을 알려 준다.
- 이때 화면이 검었던 원인은 권한이 아니라 USB였다. 카드가 USB 2.0 허브(480 Mbps)에 꽂혀 받은 데이터가 0이었다.
  알려 준 형식 1920x540 29.97 YUY2만 해도 497 Mbps가 필요하다. 권한 순서를 고친 것이 검은 화면을 고치는지는 따로 확인하지 못했다.
- 확인용: `--show camera`가 카메라가 준 프레임의 크기 · 밝기 · 시각을 1초마다 로그에 남긴다. 프레임이 없으면 "프레임 없음".

## D-095 소리 맞춤 자동: 카메라는 한 프레임 적게 (2026-12-09)
- 실제 카메라(Cam Link 4K 1080p29.97, 카메라에 꽂은 외부 마이크, 마스터 30)로 손뼉을 녹화해 재니 자동 45 ms에서 소리가 손이 붙은 첫 장면보다 27 ~ 33 ms 늦었다.
  (손은 그 장면보다 평균 반 장 먼저 닿으므로 실제로는 약 45 ~ 50 ms.) 10 ms로 낮추니 -14 ms, 실제로는 약 +3 ms.
- 원인: D-093의 값은 프레임을 쌓았다가 시각에 맞춰 보여 주는 입력으로 잰 것이다. 카메라 플러그인은 프레임을 쌓지 않고 바로 보여 주어(async unbuffered) 영상이 한 프레임 일찍 나온다.
- 싱크 테스트 입력에 `unbuffered` 설정을 넣어 같은 방식으로 재고, 자동 값을 둘로 나눴다. 쌓는 입력은 2프레임, 바로 보여 주는 입력은 1프레임에서 오디오 한 묶음(21 ms)을 뺀다:
  25 → 19, 29.97 · 30 → 12, 50 이상 → 0 ms. 구분은 입력 종류가 아니라 `obs_source_async_unbuffered`로 한다.
- 직접 정한 값(Auto 끔)은 전처럼 모든 입력에 똑같이 걸린다. 소리만 있는 입력(맥에 바로 꽂은 마이크)은 쌓는 입력 값 그대로이고, 재지 않았다.
- 결과 (소리 - 영상, 1080p, 바로 보여 주는 시험 입력): 25 +3 ~ +6, 29.97 +2 ~ +4, 30 0 ~ +23 (드물게 +33), 50 +4 ~ +5, 59.94 +7 ~ +8 ms. 쌓는 입력은 29.97 · 59.94에서 +3 ~ +5 ms 그대로.
- 새 자동 값(12 ms)으로 같은 카메라에서 손뼉 20번을 다시 녹화: 손이 붙은 첫 장면보다 평균 -9 ms (표준편차 14), 실제로는 약 +8 ms. 카메라는 이 한 대로만 쟀다.

## D-096 송출 기본 품질을 1080p 6 Mbps로 (2026-12-09)
- 사용자 지시. 새 프로젝트의 기본이 720p 2.5 Mbps(vMix 기본)에서 1080p 6 Mbps · AAC 128 kbps로 바뀐다. 품질 목록과 나머지 설정은 그대로.
- 이미 저장한 프로젝트는 저장된 품질을 그대로 쓴다.
- 같이 고침: 값이 같은 프리셋이 둘이면(1080p 6Mbps와 Facebook 1080p 6Mbps) 앞의 것이 골라진 것처럼 보였다. 이제 고른 이름을 보여 준다.

## D-097 송출 중 빠진 프레임을 시각과 함께 기록 (2026-12-09)
- 첫 유튜브 방송(720p 2.5 Mbps, 11분)에서 1008개(4.9%)가 빠졌는데 끝난 뒤의 합계만 남아 언제 빠졌는지 알 수 없었다.
- 목적지마다 10초 단위로 세어, 빠졌으면 개수와 그동안의 전송 속도를 앱 로그와 Streaming Status 창에 남긴다. 괜찮아도 1분마다 전송 속도와 누적을 로그에 남긴다.
  다시 접속해 누적값이 줄면 거기부터 다시 센다. 10초가 되기 전에 멈춘 마지막 구간은 끝날 때의 합계에만 들어간다.
- 확인: 이 맥 안의 RTMP 서버 앞에서 20초 동안 1.5 Mbps로 늦춤 (1080p 6 Mbps). 그 구간의 세 줄에 167 + 285 + 13 = 465개로 합계와 같고, 나머지 구간에는 빠진 줄이 없다.

## D-098 NDI 입력 (2026-12-09)
- vMix의 "NDI / OMT / Desktop Capture"처럼 Add Input의 "NDI / Desktop Capture"에 Network · Local Desktop Capture 두 쪽을 둔다.
  Network는 네트워크의 NDI 원본을 작은 그림과 이름(위: 원본 이름, 아래: 컴퓨터 이름)으로 늘어놓고, Low Bandwidth Mode · Audio Only를 고른다.
  두 번 누르면 바로 추가된다. 런타임이 없으면 ndi.video 링크와 함께 알린다. OMT · PsF · Increase Buffer Size는 넣지 않는다.
- 우리 소스 goyo_ndi_input (core/NdiInput). 런타임은 NDI 출력과 같은 것을 함께 쓴다 (NdiOutput::runtime()).
  입력 타일의 오른쪽 클릭 메뉴에 NDI Source(원본 바꾸기) · Low Bandwidth Mode · Audio Only. 설정은 프로젝트에 저장된다.
- 화면과 소리 맞추기: NDI SDK가 권하는 FrameSync를 먼저 썼으나 화면과 소리를 따로 맞춰, 같은 조건에서도 어긋남이 -32 ~ +49 ms로 오락가락했다.
  그래서 프레임마다 붙어 오는 "보낸 시각"을 우리 시계로 옮겨(가장 빨리 도착한 때 기준, 1초에 0.5 ms까지만 따라감) 화면과 소리에 똑같이 쓴다.
  - 화면: 그 시각 + 40 ms에 libobs로 넘기고 libobs는 쌓지 않는다(카메라와 같은 "바로 보여 주기", Auto 소리 맞춤도 카메라와 같다).
    보낸 쪽과 방송의 프레임 속도가 같으면 넘기는 때가 방송 프레임 경계에 걸리지 않게 비켜, 한 프레임 건너뛰기 · 되풀이가 생기지 않게 한다.
  - 소리: 끊김 없이 잇고, 두 시계가 벌어지면 0.1% 안에서 늘이고 줄여(swresample) 따라간다. 늦게 와서 모자랐으면 조금 비우고 제자리에 다시 놓는다
    (그대로 이으면 libobs 안에서 밀린 채 굳는다). 화면이 다음 방송 프레임을 기다리는 만큼 소리를 10 ms 늦춘다.
- 잰 값 (이 맥 안, 시험 송신기 → NDI → 녹화, scripts/sync-check.py): 25 · 29.97 · 50 · 59.94 fps 모두 대부분 ±반 프레임 안, 한 번 재는 동안 흔들림 0.1 ~ 0.5 ms.
  보낸 쪽 시계가 ±0.05% 다를 때 60초 동안 소리는 끊기지 않고 화면만 한 프레임 안에서 천천히 움직였다가 한 번 넘어간다.
  기계가 바쁠 때(부하 4 이상) 드물게 한 박자 튀었다가 저절로 돌아온다.
- 색: NDI 라이브러리는 SD · HD · 4K 모두 Rec.709로 푼다(같은 UYVY를 보내 BGRX로 받아 확인). 우리도 크기와 상관없이 709 제한 범위. 투명(BGRA) · 인터레이스(SDK가 풀어 줌) · 모노 · 4채널(앞 두 채널) 확인.
- 원본이 꺼지면 마지막 화면이 남고, 같은 이름으로 다시 나타나면 저절로 이어진다. 프로젝트를 먼저 열고 원본을 나중에 켜도 된다.
- 방송 중 · 준비 중을 보낸 쪽에 알린다(NDI tally: 카메라의 빨간 불 · 초록 불). 오버레이에 올라가 있어도 방송 중.
- macOS의 로컬 네트워크 권한: Info.plist에 NSLocalNetworkUsageDescription · NSBonjourServices(_ndi._tcp).
- 시험: --picture-test에 우리 NDI 출력을 받아 보는 시험(찾기 · 화면 · 바뀜 따라가기 · 저장 후 다시 열기 · 원본이 꺼져도 마지막 화면).
- 아직 확인 못 함: 다른 컴퓨터나 NDI 카메라에서 실제 네트워크(유선 · 무선)로 받기, NDI HX(압축) 원본, 4K 원본을 여러 개 받을 때의 부하.

## D-099 윈도우 판 (2026-12-09)
- 빌드: Parallels 윈도우 11 (ARM, x64 에뮬레이션)에 VS 2022 C++ 빌드 도구와 CMake. `scripts/build-obs-windows.ps1`이 obs-studio 33.0.1을 프론트엔드 없이 빌드한다
  (브라우저 · DeckLink 켬, VST · 가상 캠 · WebRTC · VLC 끔). CMake 4는 CMAKE_POLICY_VERSION_MINIMUM을 환경 변수로 줘야 x86 하위 구성까지 전해진다.
- 배포 폴더는 OBS의 rundir 구조를 그대로 따른다(bin/64bit · core/<모듈> · data). libobs 윈도우 로더가 현재 폴더 기준 `../../core`를 찾으므로
  시작할 때 현재 폴더를 실행 파일 폴더로 옮긴다. 모듈 하나가 없으면 그 뒤를 찾지 않으므로 frontend-tools도 함께 둔다. `goyo-bundle` 대상이 OBS · Qt 파일을 복사한다.
- 장치: 카메라는 dshow_input, 디스플레이는 monitor_capture, 창은 window_capture. 목록과 형식은 각 플러그인의 속성에서 읽는다.
  modified 콜백은 obs_property_modified로 하나씩 차례대로 불러야 한다(apply_settings는 거꾸로 부른다).
  프레임 수 범위를 알려 주지 않는 장치(Cam Link 4K)는 방송 화면 프레임 수를 고른다. Application(앱 소리) 입력은 윈도우에 없다.
  카메라 소리는 dshow가 직접 내므로 이름으로 소리 장치를 짝짓지 않는다(두 번 들림).
- MSVC: 긴 문자열(16 KB) 제한 때문에 테마를 qss 리소스로 옮김. VST3 SDK는 C++17. NOMINMAX · UNICODE.
- 실행 파일 아이콘과 버전 정보(resources/windows).
- 확인: 앱이 뜨고 맥과 같은 화면. Cam Link 4K 1080p YUY2 설정이 오류 없이 들어감(같은 VM의 vMix가 카메라를 쓰고 있어 그림은 못 봄).
  디스플레이 캡처 그림 나옴. --picture-test 대부분 통과(VM 에뮬레이션이 느려 시간에 민감한 몇 개가 가끔 실패).
- 설치 파일: Inno Setup 7 (`installer/windows/goyo.iss`, `scripts/make-installer-windows.ps1`) → dist/GOYO-Live-Studio-Setup-<버전>.exe (약 170 MB).
  Program Files\GOYO Live Studio에 배포 폴더를 그대로 넣고, 시작 메뉴 · 바탕 화면 바로 가기, 한국어 · 영어 안내, GPL 사용권 화면.
  VC++ 런타임(VS 빌드 도구에 든 vc_redist.x64)을 함께 넣고 14.40 미만일 때만 조용히 설치한다. 64비트 윈도우 10 이상만.
  AppId는 고정(업데이트 설치 · 제거의 열쇠). 사용자 설정 · 로그는 %APPDATA%에 있으므로 제거해도 남는다.
  서명하지 않았으므로 처음 받을 때 SmartScreen 경고가 뜰 수 있다. 처음 실행은 윈도우 보안 검사로 느리다(VM에서 약 2분, 두 번째부터 1.5초).
- 아직: NDI 런타임 경로, 윈도우 업데이트 확인(현재 업데이트 정보는 맥 zip만).

## D-100 맥 배포 파일(DMG)과 사용 설명서 (2026-12-09)
- 사용자 지시: 맥에서도 나눠 줄 수 있게. `scripts/make-dmg-macos.sh` → dist/GOYO-Live-Studio-<버전>-macOS.dmg (약 190 MB, Apple Silicon, macOS 13 이상).
  안에 앱 · 응용 프로그램 폴더 바로 가기 · 사용 설명서 PDF(docs/manual) · "처음 열 때 읽어 주세요.txt".
- 자동 업데이트용 zip(make-release.sh)은 그대로 둔다. DMG는 처음 설치하는 사람용.
- Apple 개발자 인증서가 없어 ad-hoc 서명이고 공증(notarization)도 없다. 받은 파일은 Gatekeeper가 막으므로(spctl: rejected)
  시스템 설정 › 개인정보 보호 및 보안 › "그래도 열기"로 한 번 허용하라고 읽어 주세요 파일에 적었다. 없애려면 Apple Developer Program 가입 후 서명 · 공증이 필요하다.
- 확인: DMG를 붙여 앱을 다른 폴더로 복사 → 서명 검증 통과, 모듈 모두 읽힘, 예시 프로젝트(입력 6개) 열림.
- 사용 설명서: 한국어 PDF 20쪽(docs/manual). vMix와 다른 기능에 "GOYO 전용" 표시, 부록에 vMix 비교표.

## D-101 설정의 사용 설명서 · About 화면, 윈도우 자동 업데이트 (2026-12-09)
- Settings 왼쪽 목록에 "사용 설명서"(About 바로 위)와 새 About을 둔다.
  - 사용 설명서: docs/manual의 PDF를 앱과 함께 배포(맥 Resources/manual, 윈도우 배포 폴더의 manual)하고 단추로 기본 PDF 보기 프로그램에서 연다. 차례를 함께 보여 준다.
  - About: 로고 · 판 이름, 버전 · 빌드 날짜 · 플랫폼 · 엔진, 업데이트 확인 · 릴리스 노트 · 상태 글, 등록 키 자리, 제작 정보(감자통LAB 제작 · 제작 현일웅, 가운데 크게).
  - 버전은 컴파일할 때 새겨지는 값(GOYO_VERSION, GOYO_BUILD_DATE)이라 업데이트로 새 앱이 깔리면 저절로 바뀐다.
  - 등록 키 칸과 Register 단추는 자리만 두고 꺼 둔다. 나중에 키 기능을 붙일 때 키는 비밀값 규칙대로 키체인 · 자격 증명 관리자에 둔다.
  - "무단 복사 금지"는 사용자 요청대로 넣었다. 다만 GPL-2.0-or-later 프로그램이므로 복사 · 재배포를 법적으로 막지 못한다(사용자에게 알림).
- 윈도우 자동 업데이트: 업데이트 정보(goyo-update.json)의 자산 windows-x64 = Inno Setup 설치 파일.
  - 내려받은 뒤 크기 · SHA-256을 확인하고, 설치 파일의 버전 정보(파일 버전 · 제품 이름)가 업데이트 정보와 같은지 한 번 더 본다.
  - ShellExecuteEx로 /SILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /UPDATE=1 실행 후 앱을 닫는다.
    관리자 권한(UAC)은 설치 파일이 묻는다. /UPDATE=1이면 goyo.iss의 [Run]이 설치 뒤 앱을 다시 띄운다(원래 사용자 권한).
  - 되돌리기(이전 버전 보관)는 아직 맥만 된다. 윈도우는 이전 설치 파일을 다시 실행하면 된다.
  - 0.8.1 이하 윈도우 판에는 이 기능이 없으므로 0.8.2는 한 번 손으로 설치해야 한다.
- make-release.sh --windows <설치 파일>: 설치 파일을 같은 릴리스에 올리고 업데이트 정보에 windows-x64를 넣는다.

## D-102 웹 브라우저 입력 하드웨어 가속 (2026-12-09)
- 윈도우에서 웹 브라우저 입력이 검게만 나온다는 보고. obs-browser는 libobs 개인 데이터(obs_apply_private_data)의
  BrowserHWAccel을 모듈을 읽을 때 보는데, 우리 앱은 이 값을 넣지 않아 늘 꺼져 있었다(GPU 합성 끔 → 일부 그래픽 카드에서 검은 화면,
  VM에서도 렌더 시간 148 ms).
- OBS Studio(OBSApp::OBSInit)와 같게 libobs 시작 직후 BrowserHWAccel을 넣고, 기본값도 OBS처럼 켬. 문제 있는 그래픽 카드 목록은
  obs-browser가 스스로 끈다.
- Settings › Options에 "Web Browser hardware acceleration (restart required)" 켜기/끄기. CEF는 한 번만 시작되므로 다시 시작해야 바뀐다.
- 확인: 맥 · 윈도우 VM에서 구글 페이지가 프리뷰 · 출력에 나옴, VM 렌더 시간 1.8 ms.

## D-103 윈도우 빌드: VS 2026 · 경고를 오류로 다루지 않음 (2026-12-09)
- 결정: OBS 빌드 스크립트가 설치된 VS(2026/2022)와 가장 새 Windows SDK(10.0.22621 이상)를 스스로 고르고, OBS 구성에 `CMAKE_COMPILE_WARNING_AS_ERROR=OFF`를 준다.
- 이유: MSVC 14.52가 libobs/obs-properties.c에 C4244(double→bool) 경고를 내고 OBS 기본 설정(/WX)이 이를 오류로 만든다. OBS 소스는 수정 금지라 빌드 옵션으로만 피한다. 이 PC에는 SDK 22621이 없고 26100만 있어 버전 고정도 풀었다.

## D-105 윈도우 앱 안 업데이트는 진행 창 없이 (2026-12-10)
- 사용자 지시: 업데이트할 때 새로 설치하는 것처럼 보이지 않게.
- 설치 파일을 /SILENT 대신 /VERYSILENT로 부른다. 관리자 확인(UAC)만 뜨고, 설치가 끝나면 goyo.iss의 [Run]이 앱을 다시 띄운다.
- 업데이트를 부르는 쪽(설치된 앱) 코드이므로 0.8.6을 설치한 다음 업데이트부터 적용된다.

## D-106 유튜브 채팅 오버레이 (2026-12-10)
- 사용자 요청: PRISM Live처럼 채팅을 화면에 띄우기, 유튜브부터. PRISM의 코드 · 디자인은 가져오지 않고 우리 디자인으로 만든다.
- 새 입력 종류를 만들지 않고 웹 브라우저 입력을 쓴다. 주소 goyo-chat://youtube?v=영상ID&style=…를
  Input::toEngine이 앱이 쓴 로컬 페이지(설정 폴더/browser/chat-overlay.html)로 바꾼다 (유튜브 재생 페이지 D-052와 같은 방식).
  저장 · 불러오기 · 레이어 · 오버레이 · 전환 등 기존 기능을 그대로 쓴다.
- 채팅은 앱(ChatFeeds, UI 스레드 1초 타이머)이 YouTube Data API v3로 받는다: videos.list(liveStreamingDetails) → activeLiveChatId,
  liveChatMessages.list를 유튜브가 알려 주는 pollingIntervalMillis 간격으로. 받은 메시지는 obs-browser의 javascript_event
  (goyoChat 이벤트)로 그 입력의 페이지에만 넣는다. libobs · obs-browser는 고치지 않는다.
- 인증은 OAuth 대신 API 키 (공개 방송 채팅 읽기만 필요, 사용자가 Google Cloud에서 키 하나만 만들면 됨).
  키는 비밀값 저장소에만 두고 페이지 주소 · 프로젝트 · 로그에 넣지 않는다 (오류 로그에 주소가 든 errorString을 쓰지 않음).
- 처음 연결 때는 지난 메시지 중 마지막 5개만 보인다. 방송이 끝나면(403/404) 1분 뒤 다시 찾는다.
- (같은 날 수정) 사용자마다 Google Cloud에서 키를 만드는 것은 여러 곳에서 쓰기에 불편하다는 사용자 판단에 따라,
  기본은 키 없는 방식: 유튜브 공식 팝업 채팅(youtube.com/live_chat?is_popout=1&v=…)을 열고 템플릿을 obs-browser의 CSS 칸으로 입힌다
  (chat_overlay::pageCss). 사용자 CSS는 goyo_user_css에 따로 두어 프로젝트에는 사용자 CSS만 저장된다.
  API 키 방식은 "Advanced" 선택(src=api)으로만 남긴다. 유튜브가 채팅 페이지 구조를 바꾸면 템플릿 CSS만 고쳐 업데이트한다.

## D-107 소셜 창 (vMix Social 방식) · 유튜브 로그인 · 채팅 상자 위치 (2026-12-10)
- 사용자 지시: vMix처럼 댓글을 골라 자막으로 띄우기 + 구글 로그인, 채팅 오버레이의 위치 · 크기 조절(PRISM처럼), PlayList 옆에 실행 단추.
- 하단 툴바 PlayList 옆 "Social" 단추 → 소셜 창: Incoming(들어온 댓글) → Queue(대기열) → Go Live(고른 Title 입력의 첫 글자 칸 = 이름,
  둘째 칸 = 내용을 채우고 오버레이 1~4에 올림) · Off · Auto Queue(모든 댓글을 바로 대기열로) · Auto Play(간격마다 대기열을 하나씩, 비면 내림).
- 로그인: 데스크톱 앱 OAuth 2.0 (PKCE, 127.0.0.1 임시 주소로 코드 받기), 범위 youtube.readonly. 새로 고침 토큰은 비밀값 저장소에만.
  주소를 비우면 로그인한 계정의 지금 방송(liveBroadcasts.list mine)을 찾는다. 사용자마다 키를 만들 필요가 없다.
- 앱 등록 값(클라이언트 ID · 비밀)은 저장소에 넣지 않고 빌드할 때 환경 변수 GOYO_YT_CLIENT_ID · GOYO_YT_CLIENT_SECRET로 넣는다.
  등록 값이 없는 빌드는 로그인 단추가 안내만 한다. 공개 배포 전에 Google OAuth 심사가 필요하다(심사 전에는 "확인되지 않은 앱" 경고, 시험 사용자 100명).
- 채팅 오버레이 상자 위치 · 크기: 주소의 x · y · w · h(화면 대비 %). 입력 설정 General에 화면 모양 편집기를 두어
  상자를 끌어 옮기고 가장자리 · 모서리로 크기를 바꾼다(PRISM 방식). 모양 · 글자 크기 · 줄 수 · 시간 · 정렬 · 사진도 같은 곳에서.

## D-108 키 · 로그인 없이 채팅 읽기 · 디자인 견본 고르기 (2026-12-10)
- 사용자 요청: Social이 로그인 없이 동작하게, PRISM처럼 디자인 견본을 보고 고르기.
- YouTubePublicChat: 유튜브 팝업 채팅 페이지(live_chat?is_popout=1)에서 ytInitialData · clientVersion · 이어받기 토큰을 읽고,
  youtubei/v1/live_chat/get_live_chat을 유튜브가 알려 주는 timeoutMs 간격으로 부른다. 키 · 로그인 없음.
  공식 API가 아니므로 유튜브가 바꾸면 고쳐야 한다(사용자에게 알리고 동의받음). 메시지 id로 중복을 거른다.
- 새 YouTube Chat 입력은 src=public: 앱이 읽은 메시지를 우리 오버레이 페이지에 넣으므로 디자인을 자유롭게 바꿀 수 있다.
  src가 없는 예전 입력은 유튜브 채팅 창 + CSS(page) 그대로. Social 창은 주소가 있으면 공개 채팅, 비면 로그인 계정의 지금 방송.
- 디자인 8개: Bubble · Card · Neon · Glass · Name Tag · Line · Pop · Plain Text. 입력 추가 창과 입력 설정 General에
  견본 그림 타일(ChatDesignPicker)로 보여 주고 눌러서 고른다. PRISM의 그림 · 코드는 쓰지 않고 우리가 그린 견본.

## D-109 Original 디자인 (2026-12-10)
- 사용자 요청: 꾸미지 않은 원래 유튜브 댓글 모양도 디자인으로, 기본으로.
- 디자인 목록 첫 칸(기본)에 Original. 고르면 유튜브 팝업 채팅 창을 그대로 열고(page 방식) 위치 · 크기만 CSS로 정하고
  글 쓰는 칸만 숨긴다. 주소가 비어 있는 미리 보기는 오버레이 페이지에서 비슷한 모양(흰 바탕 · 회색 이름)으로.

## D-110 송출: 주소는 앱 전체 설정, 끊기면 바로 다시 붙이기, 신호 약함은 주황 (2026-12-10)
- 사용자 지시: "기존 스트리밍 주소가 삭제 돼던데 vmix는 그냥 살아있는거 같은데", "신호가 약하면 빨간색에서 주황색으로", "신호가 끊기면 바로 재시도해서 붙여놓고", "vMix나 프리즘 참조해서 최상으로"
- 주소가 사라진 까닭: 송출 목적지 · 품질 · 프로필이 프로젝트(프리셋) 파일에만 저장되어, 새 프리셋이나 목적지 없는 프로젝트를 열면 함께 바뀌었다
- 결정 1 (vMix처럼): 송출 설정은 앱 전체 설정 `설정 폴더/streaming.json`. 시작할 때 프로젝트보다 먼저 읽고, 바뀌면 1초 안에 쓴다(종료 때도). 스트림 키는 지금처럼 키체인에만
  - 이 파일에 목적지가 있으면 프로젝트를 열어도 송출 설정은 바꾸지 않는다. 프로젝트에는 계속 써 둔다(예전 버전 호환)
  - 옮겨 오기: 파일이 없거나 목적지가 없으면 처음 연 프로젝트의 목적지를 쓰고, 그것을 파일로 남긴다
- 결정 2 (재접속): OBS 프론트엔드 기본(2초 기다림, 25회, 늘어나는 간격)은 vMix · PRISM보다 느리다
  - libobs 재접속은 그대로 쓰되 기다림 0초 · 3회 (송출 지연 버퍼 유지, 엔진은 고치지 않음)
  - 그래도 안 되면 앱이 출력을 다시 시작: 바로 → 1초 → 1초 → 이후 2초마다, 사용자가 멈출 때까지 계속
  - 한 번이라도 붙었던 송출만 다시 붙인다(처음부터 주소 · 키가 틀리면 오류로 끝). 주소 형식 오류 · 지원 안 함은 다시 하지 않는다
  - 멈춤을 누르면 기다림도 그만둔다. 앱 종료 때도 다시 붙이지 않는다
- 결정 3 (상태 색): 송출 중 빨강, 최근 2초 사이 프레임이 빠졌거나 혼잡(obs_output_get_congestion)이 0.3보다 크면 4초 동안 주황 "Weak Signal", 재접속 중은 지금처럼 진한 노랑
## D-111 입력 추가 창을 빨리 열고, 카메라 목록은 vMix처럼 정리 (2026-12-10)
- 사용자 지시: "입력에 카메라 리스트도 vmix 참조해서 리스트 vmix처럼 정리해줘", "add input 누르면 창이 열리는데 시간이 너무 길다"
- 잰 값: 창 여는 데 2.1초 중 카메라 페이지가 2.0초 (카메라 · DeckLink 목록 1.1초, 고른 장치의 형식 0.9초). 다른 페이지는 모두 합쳐 0.1초
- 결정 1: 카메라 페이지는 Camera를 처음 고를 때 만든다 ("Searching for cameras..." 안내 뒤). 창은 0.09초에 열린다
- 결정 2: 카메라 목록과 장치별 형식은 앱이 켜져 있는 동안 기억한다. 카메라를 새로 꽂으면 Camera 옆 Refresh로 다시 읽는다 (입력 설정 창의 Change도 같은 목록을 쓴다)
- 결정 3 (vMix처럼 정리): 이 PC에서 22개가 섞여 나오던 목록을 묶음 제목으로 나눈다
  - Blackmagic DeckLink (DeckLink 플러그인 장치. 플러그인 목록의 빈 첫 줄은 뺀다)
  - Video Capture Devices (웹캠 · 캡처 카드)
  - Virtual Cameras (vMix Video, PRISM, OBS 등 다른 프로그램의 가상 카메라): 맨 아래
  - DeckLink 장치가 있으면 같은 카드의 DirectShow 이름(Blackmagic WDM Capture, Decklink Video Capture)은 숨긴다. 지금 입력이 쓰는 장치는 남긴다
  - 묶음 안은 번호까지 자연 정렬 ("(2)"가 "(10)"보다 앞). 처음 값은 첫 장치
## D-112 자동 비트레이트 (2026-12-10)
- 사용자 지시: 다른 송출 프로그램 조사 뒤 "1번 자동 비트레이트부터 만들어줘"
- OBS 엔진의 Dynamic Bitrate(obs-outputs rtmp-stream)를 OBS 프론트엔드(SimpleOutput/AdvancedOutput)와 같이 출력 설정 `dyn_bitrate`로 켠다. 엔진은 고치지 않는다
  - 보내기가 밀리면 영상 비트레이트를 낮추고, 4초마다 10%씩 올려 보며 되돌린다 (인코더 설정 `bitrate`를 바꿈)
- 송출 품질 창에 "Auto Bitrate" (기본 켬, 예전 설정도 켬). 키프레임 · CBR처럼 모든 목적지 공통
- 켜는 조건: RTMP 목적지 · CBR · 송출 지연 없음 (엔진이 지연과 함께 못 씀). 인코더를 여러 목적지가 같이 쓰면 먼저 켠 목적지만 조절한다 (두 출력이 한 인코더의 비트레이트를 서로 바꾸지 않게)
- 표시: 낮아진 동안 송출 단추가 주황 "Weak Signal  시간  2.6 Mbps", 목적지 목록 "weak signal, 2600 kbps", 송출 상태 창 "Auto bitrate 2600 / 6000 kbps", 바뀔 때마다 기록 한 줄
- 시험 (이 PC의 ffmpeg RTMP 서버를 0.4배 속도로 받게 해 느린 인터넷을 흉내): 6000 → 2600 → 1800 kbps로 낮춰 45초 동안 버린 프레임 0, 끊김 0

## D-110 보완: 재접속 간격 (2026-12-10)
- libobs 재접속을 0초로 하면 앞 연결 정리(end_data_capture)가 끝나기 전에 다시 시작해 실패하는데, libobs 재접속 스레드는 그 실패를 확인하지 않아 "재접속 중"에서 멈춘다 (시험에서 13초 동안 멈춤 확인)
- 그래서 libobs 재접속은 1초 간격(가장 짧은 값) 3회, 그 뒤 앱이 바로 → 1초 → 2초마다 계속
- 감시: 12초 넘게 재접속 중이면 출력을 강제로 끄고 앱이 새로 시작한다
- 시험: 서버를 3초 끊으면 돌아온 뒤 약 2초, 15초 끊으면 돌아온 뒤 1.2초 만에 다시 송출. 버린 프레임 0
- 자동 시험(--stream-for 등)은 앱 전체 송출 설정을 읽지 않는다 (시험 송출이 실제 방송 주소로 나가지 않게)
## D-113 세로 화면 (9:16) 따로 꾸미기 · 가로와 동시 송출 (2026-12-10)
- 사용자 지시: "세로 화면 따로 꾸미기 … 유튜브도 가로와 쇼츠용으로 송출 … 댓글도 가로처럼 … 스트림 화면에서 선택 … 아주 잘 보이게"
- 조사: YouTube는 한 방송을 가로(16:9)와 세로(9:16)로 함께 받는다 (YouTube Studio 방송 설정의 듀얼 스트림 → 세로 스트림 키, 채팅은 하나). Aitum Vertical(OBS)·Streamlabs Dual Output·Restream도 세로 캔버스를 따로 두고 함께 송출
- 구현: 소스 "goyo_vertical"(1080x1920) 하나가 세로 화면을 직접 그린다. 프로그램은 메인 화면 텍스처(바로 앞 프레임)를 써서 다시 그리지 않으므로 가볍다
  - 꾸밈 4가지: Blur Fill(흐린 배경 + 가로 화면), Full Crop(9:16 자르기 · 좌우 이동), Split(위 프로그램 + 아래 입력), Card(둥근 카드 · 그림자 · 색 테두리)
  - 흐린 배경: 메인 화면을 480x270 → 160x90으로 줄인 뒤 가로 · 세로 가우스 흐림 두 번 (셰이더 직접, 비용 작음)
  - 채팅: 고른 채팅 입력의 브라우저 설정을 복사한 세로용 브라우저 소스 (같은 디자인). 자리는 세로 칸 전체(x·y·w·h 무시), 글자 배율(기본 1.3)로 휴대폰에서 크게. 댓글 받기(ChatFeeds)가 이 소스에도 같은 메시지를 보낸다
- 목적지마다 "Screen: 16:9 Landscape / 9:16 Vertical" (송출 설정 창과 세로 화면 창 둘 다). 목적지 종류에 "YouTube Shorts (Vertical 9:16)" 추가 (주소는 YouTube와 같음, 고르면 세로)
  - 세로 목적지는 품질의 가로 · 세로를 바꿔 1080x1920으로 인코딩 (인코더 따로). 기존 "자르기 뷰"와 같은 방식(obs_view_add2)
- 하단 막대 송출 단추 바로 옆 "9:16 Vertical" 단추 (꺼짐 어두운 분홍~보라, 켜짐 밝은 분홍~보라, 세로 송출 중 빨강 + 시간, 약하면 주황) → 세로 화면 창
- 세로 화면 창: 왼쪽 휴대폰 모양 실시간 미리보기 + 쇼츠 앱이 가리는 곳(위 상태 줄 · 오른쪽 단추 · 아래 제목) 분홍 표시(송출엔 안 나감), 오른쪽 꾸밈 그림 단추 · 자리 · 채팅 · 목적지
- 꾸밈은 프로젝트 파일 "vertical"에 저장, 목적지의 화면 선택은 streaming.json(채널 "canvas")
- 시험: 이 PC의 ffmpeg RTMP 서버가 1080x1920(9:16) H.264를 받음, 받은 화면이 미리보기와 같음
## D-113 보완: 쇼츠는 따로 목적지로 (2026-12-10)
- 사용자 보고: "쇼츠가 분리가 안 되고 같이 먹는다". 확인해 보니 목적지가 1번 YouTube 하나뿐인데 그것을 9:16으로 바꿔, 가로 방송 키로 세로 화면만 나갔다
- 스트림 키 하나에는 화면 하나만 나간다. 가로 + 쇼츠는 목적지 두 개 (1번 YouTube 16:9 + 2번 YouTube Shorts 9:16, 세로 키)
- 세로 화면 창에 "+ Add YouTube Shorts Destination" (송출 설정 창이 빈 번호에 YouTube Shorts · 9:16을 골라 열리고 키 칸에 커서)
- 쇼츠가 아닌 목적지를 9:16으로 바꾸면 경고: 쇼츠 목적지 추가(기본) / 그래도 바꾸기 / 취소- 하단 9:16 단추도 다른 단추처럼 톱니 + 본체: 본체는 9:16 목적지만 송출 시작 · 정지 (가로 목적지는 그대로), 톱니는 세로 화면 창. 9:16 목적지가 없으면 본체도 세로 화면 창을 연다
- 시험 훅 --show vtour:폴더 (꾸밈 4가지, 큰 채팅, 쇼츠 추가 창, 경고 창, 단추 송출 시작 · 정지를 차례로 그림 저장). 창을 직접 그리므로 다른 창에 가려도 된다
- 시험: 가로(1935) + 세로(1936) 동시 송출 → 1920x1080과 1080x1920이 따로 받아짐. 단추 송출은 세로 목적지만 Streaming, 가로는 Ready
## D-114: 송출 설정 창에 저장된 키를 ●●●로 보여 줌 (2026-12-10)
- 사용자 보고: "한번 입력한 스트림 키가 왜 저장이 안 되나, vMix는 저장돼 있는데". 확인해 보니 키는 Windows 자격 증명 관리자에 저장돼 있었지만 창을 다시 열면 키 칸이 늘 비어 있어 저장 안 된 것처럼 보였다
- vMix처럼 저장된 키를 키 칸에 가려서(●●●) 채운다. 돋보기로 볼 수 있다. 고치지 않으면 다시 저장하지 않는다
- 키는 여전히 키체인에만 있다 (streaming.json · 프로젝트에는 안 씀)
## D-115: Stream 단추 = 16:9, 9:16 단추 = 쇼츠, 따로 송출 (2026-12-10)
- 사용자 지시: "가로 스트림 누르면 같이 스트림되지 않고 개별적으로". 전에는 Stream이 가로 · 세로 목적지를 모두 켰다
- Outputs::Group(All · Landscape · Vertical): startStreaming · stopStreaming · isStreaming에 묶음 인자. 기본값 All (종료 · 시험 · 송출 설정 창 Start All은 그대로 전부)
- Stream 단추 · 상태 글자 · 목적지 1~4 단추는 16:9 목적지만. 9:16 단추는 쇼츠만. 서로 영향 없음 (정지 확인 창도 "다른 쪽은 계속" 안내)
- Stream ▾: Start Landscape (16:9) / Start Shorts (9:16) / Start Landscape + Shorts Together / Stop All. 목적지 목록에 [9:16] 표시
- 같은 서버(호스트+포트) · 같은 키로 이미 나가는 목적지가 있으면 시작을 막는다 (한 키 = 화면 하나, 둘이 서로 끊음). 송출 설정 창에서 같은 키를 저장하면 경고
- 시험 훅 --show sepstream:폴더. 결과: Stream → 가로만, 9:16 → 쇼츠 추가, 가로 정지 → 쇼츠 계속, 같은 키 → 막힘. 1935=1920x1080, 1936=1080x1920
## D-112 보완: NVENC baseline에서 자동 비트레이트가 실제로 안 바뀌던 문제 (2026-12-10)
- 실제 YouTube 두 방송(가로+쇼츠) 중 "nvEncReconfigureEncoder ... Reconfiguration of number of B-frames not supported"가 1~2초마다. 설정값만 바뀌고 인코더는 6 Mbps 그대로라 YouTube 상태 "나쁨"
- baseline 프로필은 B-프레임이 없는데 NVENC 기본값 bf=2가 남아 재설정이 거부됨 → baseline이면 bf=0
- 시험: 느린 서버(-readrate 0.4)로 6000 → 200 kbps까지 내려가고 NVENC 오류 0, 가로가 쇼츠의 약 1/4 바이트만 보냄
## D-106 보완: YouTube Chat 입력 창 정리 (2026-12-10)
- 사용자: "주소 입력 부분이 너무 길고 창이 작다", "하얀 바탕도 없애 줘, 잘 안 보인다"
- 흰 바탕 → 어두운 바탕(#161b21). 스크롤 안 페이지라 밝은 규칙이 늦게 닿아 글자가 흐렸다
- 주소 칸은 460px + Paste 단추, 디자인 견본은 3×3, 작은 값은 한 줄, 위치 상자는 384x216 고정
- 이 페이지를 고르면 창을 1060x860까지 키운다 (화면보다 크지 않게). 시험 훅 --show add:chat:파일
## D-116: 인터넷 속도 측정 + 방송 상태 경고 막대 (2026-12-10)
- 사용자 선택: "방송 중 화질 · 인터넷 안정" (오늘 가로 + 쇼츠 두 방송에서 자동 비트레이트가 화질을 계속 오르내림)
- 속도 측정 (Stream ▾ › Test Internet Speed…): Cloudflare 공개 속도 측정 서버(speed.cloudflare.com/__up)에 의미 없는 바이트를 4갈래로 10초 올려 보내고, 처음 2초를 뺀 평균. 지연은 __down?bytes=0 세 번 중 가장 짧은 값. 사용자 정보는 보내지 않는다. 송출 중에는 회선을 나눠 쓰므로 막는다
  - OBS 자동 구성 마법사의 대역폭 시험은 Twitch 전용(?bandwidthtest)이라 YouTube에는 못 쓴다 → 공개 측정 서버를 썼다
- 권장 화질: 올리기 속도의 75%만 쓰고(YouTube 권장 여유), 목적지마다 오디오 몫을 뺀 뒤 16:9는 1.5몫, 9:16은 1몫으로 나눈다. 16:9 800~6000, 9:16 800~4500 kbps. 1080p에 모자라면 720p를 권하는 안내
  - "Apply Recommended": 1번 품질(공통) + 나머지 목적지는 각자 품질로. 송출 중에는 막는다 (다음 송출부터)
- 경고 막대: 자동 비트레이트가 정한 값보다 15% 넘게 낮추거나, 프레임이 빠지거나, 재접속 중이면 4초 뒤 모니터 위에 주황(재접속은 빨강) 막대. 10초 괜찮으면 내린다. Hide는 회복할 때까지 숨김
  - "Fix Quality for Next Stream": 목적지별 최근 60초 실제 전송 평균의 합으로 권장 (그 값의 90%가 되게)
- core는 moc를 안 쓰므로 SpeedTest는 신호 대신 콜백
- 시험: 이 PC 9.3 Mbps → 16:9 3.8 / 9:16 2.5 Mbps 권장, 적용 확인 (시험 모드라 streaming.json 안 바뀜). 느린 서버(-readrate 0.4)로 막대 표시 확인. 훅 --show speed:폴더, health:폴더
## D-117: 쇼츠 클립 저장 — 수동 (2026-12-10)
- 사용자 요청: "쇼츠 클립 저장도 작업해, 물론 수동으로 작동하게"
- 9:16 창 맨 위 "Shorts Clips": Clip Buffer 켜기/끄기(사용자가 켬) · 길이 15/30/45/60/90초 · Save Clip(누를 때만 저장) · Open Folder. 저절로 저장하는 것은 없다
- libobs 공식 replay_buffer 출력(메모리에 최근 N초, proc "save", 신호 "saved", get_last_replay)을 그대로 썼다. 세로 화면 소스 → 자기 뷰(1080x1920) → H.264 8 Mbps CBR, 키프레임 1초(잘린 첫 부분이 짧게) + AAC 160 kbps(MASTER). 송출 인코더와 따로라 송출 화질·자동 비트레이트에 영향이 없다
- 저장 위치: 녹화 폴더\Shorts Clips, 파일 이름 "Shorts 날짜 시각.mp4". 저장 중에 다시 누르면 막는다
- 웹 컨트롤(스트림덱·휴대폰): StartShortsClipBuffer / StopShortsClipBuffer / SaveShortsClip. 길이는 QSettings shortsClip/seconds
- 해제 순서: 신호 끊기 → 출력 → 인코더 → 뷰 (Iso와 같은 순서). 종료(shutdown) 때 정지
- 시험: --show clip:폴더 → 1080x1920 h264+aac 8.4초 파일, 겹친 저장 막힘, 정지 확인
## D-118: 클린 녹화 · 클린 외부 출력 · DeckLink 2 (2026-12-10)
- 사용자 요청: "크린 녹화 항목, 자막이나 댓글 빠진 크린만 녹화, 마스터와 크린을 컴퓨터 녹화도 하고 블랙매직 등 장치로도 빼게"
- 클린의 뜻: 본 출력에서 오버레이 1~8(자막 · 채팅 · 그래픽)을 뺀 화면 = libobs 출력 채널 0(프로그램 전환)만. 오버레이 단추로 올리지 않고 출력 장면에 직접 넣은 것은 남는다 (툴팁에 안내)
- 녹화 (Recording Setup › Picture): Master / Clean / Master + Clean. 클린 파일 이름에 CLEAN. 둘 다면 같은 코덱·품질로 두 번째 출력(goyo_record_clean)을 따로 돌린다. 클린이 실패해도 마스터는 계속
  - 클린 화면은 obs_view(채널 0) → 녹화에 쓸 때만 만들고, 녹화가 모두 끝나면 놓는다(렌더 비용). 멈춤 신호 때는 출력이 아직 활성일 수 있어 1초 tick에서도 다시 본다. 채널 0이 바뀌면 따라간다(channel_change)
- 외부 출력 (External Output): DeckLink · NDI Source에 "Clean" 추가. DeckLink는 1, 2 두 출력 — 예) 1 = Master, 2 = Clean을 서로 다른 단자로. 같은 장치는 막는다. External 단추는 켜 둔 출력을 모두 시작
  - DeckLink 클린은 입력 하나를 내보낼 때와 같은 길(drawInput)로 채널 0 소스를 그린다. NDI 클린은 자기 뷰
  - 프로젝트 저장: record_feed, external.decklink_input_clean / ndi_input_clean, external.decklink2{...}
- 시험: cleanrec(마스터 파일엔 채팅, 클린 파일엔 없음 확인, 클린만 녹화), dlclean(이 PC DeckLink Duo 2 (1)=마스터, (2)=클린 5초, 오류 없음 — SDI 화면 자체는 못 봄), cleandlg(창 그림)
## D-116 보충: 하단 Speed Test 단추 (2026-12-10)
- 사용자 요청: 속도 측정 창도 Social 옆에 단추로. 하단 툴바 Social 오른쪽에 [톱니] Speed Test (둘 다 같은 창)
- 방송 중에 누르면 측정 대신 이번 방송의 최근 60초 실제 전송으로 권장 화질 (측정은 회선을 나눠 써서 막는다)
- 경고 막대와 같은 조건에서 단추 글자 · 색이 바뀐다: Weak Internet(주황), Connection Lost(빨강). 막대를 Hide해도 단추에는 남는다
## D-119: 마이크 노이즈 제거 · 자동 덕킹 (2026-12-11)
- 사용자 요청: "마이크 노이즈 제거 + 자동 덕킹 (말하면 배경음악이 저절로 작아짐)". 입력 오디오 설정 창에 Noise Removal · Ducking 쪽 추가 (입력만, 버스에는 없음)
- 노이즈 제거: OBS 공식 noise_suppress_filter_v2를 그대로 쓴다 (libobs · 플러그인 수정 없음). Off / AI(RNNoise, 말소리 권장) / Light(Speex, 세기 -60~-5 dB)
  - 처리 순서: 앞 필터(채널) → 노이즈 제거 → 뒤 필터(플러그인 · 게이트 · EQ · 컴프 · 게인 · AGC · 덕킹). 잡음을 먼저 지워야 게이트 · 컴프가 제대로 동작
  - libobs 필터 배열은 처리 순서의 거꾸로(새 필터 0번, 오디오는 끝부터)라 앞 필터 칸 바로 앞(index-1)에 둔다. index+1은 배열 밖이라 충돌했다
  - 방식을 바꾸면 필터를 새로 만든다 (OBS 필터는 이미 만든 RNNoise/Speex 상태를 바꾸지 않음). 세기만 바뀌면 update
- 자동 덕킹: 입력마다 Voice(말하면 음악을 줄임, 기준 -40 dBFS) · Music(누가 말하면 줄어듦, -15 dB) 체크
  - 뒤 필터 안에서 처리. 목소리 입력은 처리 뒤 RMS가 기준을 넘으면 공용 원자 변수에 "마지막 말한 시각"을 적는다. 음소거 · 페이더 0이면 말해도 무시 (obs_filter_get_parent)
  - 음악 입력은 그 시각이 0.4초 안이면 목표로 줄인다. 내려갈 때 시정수 0.1초, 올라올 때 0.5초 — 숨 쉬는 사이에 튀지 않고 약 1초 뒤 돌아온다. 둘 다 체크한 입력은 자기를 줄이지 않는다
  - 덕킹은 입력 단계라 MASTER · 버스 · 녹화 모두에 같이 적용. 창에 Speaking/Quiet, Now -x dB 표시
- 저장: 입력 오디오 항목 denoise, denoise_level, duck_voice, duck_threshold, duck_music, duck_amount
- 시험: --show duck:폴더 (3초 소리/3초 조용 voice.wav + music.wav, voice에 AI 노이즈 제거) → 말할 때 음악 -15.0 dB(0.5초 안), 멈추면 약 1초 뒤 0 dB, 목소리 음소거 뒤 덕킹 없음. 창 그림 확인
## D-120: 채팅 오버레이 맨 위 잘림 · 디자인 다듬기 (2026-12-11)
- 사용자: "댓글 맨 위가 잘린다, 댓글 디자인 세련되게". 상자는 아래부터 쌓이고 넘친 것은 위로 밀려나 반쯤 잘린 채 보였다
- 고침: 메시지를 넣을 때마다(그리고 창 크기 · 글꼴이 바뀔 때) 상자 위로 넘친 메시지를 그리기 전에 뺀다 (fit). 새 메시지 하나는 항상 남긴다. 긴 댓글은 4줄까지만 (상자를 혼자 차지하지 않게)
- 디자인: 9개 이름(키)은 그대로 두어 기존 프로젝트가 그대로 열린다. 공통으로 이름을 작은 줄로, 배지 HOST · MOD · MEMBER 알약, 사진이 없으면 이름 색 동그라미 + 첫 글자, 부드러운 등장(튀지 않음)과 옆으로 사라짐, 슈퍼챗 그라데이션 카드
  - Bubble 흐림 유리 말풍선, Card 흰 카드 + 색 막대, Neon 얇은 빛 테두리, Glass 밝은 유리, Name Tag 이름표(배지 겹침 정리), Line 옅어지는 띠, Pop 꼬리 말풍선, Plain 외곽선 글자
- 디자인 고르기 견본 그림도 새 모양에 맞춤(색 프로필, Line 띠). 새 입력의 기본 디자인은 사용자 지시로 Original 유지. 저장된 주소에 디자인 값이 없으면 실제 화면과 같은 Bubble을 고른 것으로 보인다
- 시험: chatlook 훅(9개 디자인을 출력에 올려 저장, 상자를 낮게 잡아 넘치게) — 모두 맨 위가 온전, 세로 화면(vtour) 카드 배치에서도 확인. mainshot 훅 추가(메인 창 저장)
## D-121: 최종 검수 (2026-12-11)
- 사용자: "프로그램 전반적인 최종 검수, 디자인이나 기능을 최종 배포본으로"
- 창 31개 시험 훅을 차례로 띄웠다 닫음: 충돌 0. 로그 경고는 libobs 기본 경고(캔버스 · 모듈 safe list · CoreAudio 등)와 Qt 글꼴 크기 경고 1건(입력 설정 창, 동작 영향 없음)뿐
- 기능: 클린 녹화(마스터+클린, 클린만), 쇼츠 클립(저장 · 겹친 저장 막힘 · 동영상 폴더에 남는 파일 0), 덕킹 다시 확인. 송출 훅은 설정에 실제 유튜브 채널이 있어 돌리지 않음
- 화면: 창 18개를 그림으로 저장해 검토(GOYO_TEST_GRAB 환경 변수 추가: 떠 있는 창을 저장하고 끝냄, 시험 전용)
- 고친 것: 입력 설정 창(밝은 바탕)에서 고른 채팅 디자인 이름이 흰 글자라 안 보이던 것 → 진한 파랑 바탕. --audio-settings-test 탭 번호 설명을 새 탭(노이즈 제거 · 덕킹)에 맞춤
- 그대로 둔 것: 설정의 "사용 설명서" 탭 이름(한국어 설명서, D-100), 경로의 ₩ 표시(한국어 윈도 글꼴의 역슬래시)
## D-122: Fullscreen 단추를 상단 막대 가운데로, 파란색 (2026-12-11)
- 사용자 지시: "fullscreen 버튼을 중앙으로 옮기고 파란색으로, vMix 위치처럼"
- 왼쪽 묶음(로고 · 프로젝트 · New … Last)과 오른쪽 묶음(Pause Inputs … ?) 너비가 달라 레이아웃 사이에 두면 한가운데가 아니다.
  그래서 레이아웃에서 빼고 resizeEvent에서 막대 한가운데에 놓는다. 창이 좁아 왼쪽 단추와 겹치면 그 오른쪽 끝에 붙인다
- 색: #1f6fd1 바탕 + 흰 굵은 글자 (theme.qss QToolButton#FullscreenButton, 마우스 올림 · 메뉴 열림 색 포함)
## D-123: 사용 설명서 다시 쓰기 (2026-12-11)
- 사용자 지시: "settings의 사용설명서도 업데이트 해주고 보다 자세히 다시 잘 만들어줘 빠진 기능 없이"
- 예전 PDF(20쪽, 12장)는 원본이 저장소에 없었다. 이제 원본을 docs/manual/source/manual.html(+ img/)에 두고
  scripts/make-manual.ps1(Edge 헤드리스 인쇄)로 docs/manual/GOYO-Live-Studio-사용설명서.pdf를 만든다. 고칠 때는 HTML을 고치고 스크립트를 다시 돌린다
- 31쪽, 19장 + 부록. D-119까지의 기능을 모두 넣었다: 상단 막대 · 하단 툴바 · 상태 막대 단추 하나하나, Add Input 종류 전체, Input Settings 탭,
  전환 효과 이름(Transitions.cpp kLabels와 같게), 자막 · Title Designer · Presets, 오디오 설정 탭 전체 · 노이즈 제거 · 덕킹, 클린 녹화 · MultiCorder,
  송출 목적지(Outputs.cpp 프리셋과 같게) · 자동 비트레이트 · 재접속 · 속도 측정 · 경고 막대, 세로 화면 · 쇼츠 송출 · 클립, 채팅 디자인 9가지 · Social,
  External · DeckLink 1/2 · NDI · MultiView, PlayList · Mix, 단축키 · 매크로 · 트리거 · Web Controller, Settings 탭, 방송 전 점검표, 증상별 문제 해결
- 이름과 메뉴는 코드에서 확인한 것만 적었다 (Settings ▾ · ? 메뉴, 효과 목록, 입력 설정 탭)
- 그림은 개인 경로가 보이지 않는 시험 화면만 썼다
- Settings › 사용 설명서 차례를 19장 두 줄로 바꿨다
- 윈도우 배포 복사(BundleObs.cmake)가 docs/manual 폴더 전체를 복사해 source까지 들어가서, PDF만 복사하게 고쳤다 (맥은 원래 *.pdf만)
## D-124: 업데이트 창 단추 글자 잘림 (2026-12-11)
- 0.8.19 업데이트 중 발견: 새 버전을 찾으면 단추가 5개로 늘어 "wnload and Inst", "heck for Update"처럼 잘렸다
- 단추마다 스타일 적용 뒤 굵은 글자 폭 + 32를 최소 폭으로 (fitText). 레이아웃 최소 폭이 커져 창이 그만큼 넓어진다. 되돌리기 단추는 글자가 바뀔 때마다 다시 맞춘다
- 시험 훅 --show updatedlg:파일 (단추를 모두 보이게 하고 가장 작은 크기로 그림 저장) → 6개 모두 글자 온전
## D-125: About 제작 정보에 A/S 문의 주소 (2026-12-11)
- 사용자 지시: "제작 · 현일웅"을 "제작/ A/S 문의는 fungamjatv@gmail.com"으로 (D-101의 제작 정보 바꿈). 주소는 마우스로 골라 복사할 수 있다
- 0.8.21은 GitHub에만 올리고 PC 앱 업데이트는 사용자가 직접 한다