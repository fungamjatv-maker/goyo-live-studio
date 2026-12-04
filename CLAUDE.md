# GOYO LIVE STUDIO — Claude Code 작업 규칙

## 목표
- 이름: GOYO LIVE STUDIO. vMix 스타일 라이브 스위처, 비상업 오픈소스(GPL-2.0-or-later)
- 엔진: OBS Studio의 libobs + OBS 공식 플러그인. UI: Qt6 Widgets로 직접 만듦 (OBS Studio의 UI는 사용 안 함)
- 대상: Windows 10+ x64, macOS (Apple Silicon 우선). 하나의 코드베이스, CMake로 빌드
- 작업 순서와 단계별 요구사항: `docs/ROADMAP.md`

## 디자인 기준 (중요)
- 2026-12-04 사용자 지시: 화면 배치·모양은 **vMix와 같게** (D-033, 현재 화면 `docs/screenshots/vmix-layout.png`).
  아래 design.png는 기능 구성(어떤 버튼·패널이 있는지) 참고용이고, 위치·모양이 vMix와 다르면 vMix를 따른다.
  vMix 화면은 공식 사용 설명서(vmix.com/help28)의 스크린샷으로 확인. vMix 로고·상표·그림은 쓰지 않는다
- 목표 화면: `docs/design.png` (1672x941). UI 작업을 시작하기 전에 반드시 이 이미지를 Read 도구로 열어 직접 확인할 것
- 화면 구성 설명: `docs/DESIGN_SPEC.md`. 이미지와 설명이 다르면 이미지를 우선
- 이미지 속 영상 내용(인물, 스튜디오 사진)은 예시일 뿐. 실제로는 각 입력의 실시간 영상이 들어감
- 이미지 하단의 "예시 화면 · 성능 수치는 샘플" 문구처럼, 숫자들은 모두 샘플 값

## 절대 규칙
- libobs와 OBS 플러그인 코드는 수정 금지. obs-studio 공식 태그(33.0.1)를 `external/obs-studio` git submodule로 고정
- 필요한 기능은 우리 코드나 별도 플러그인으로 구현
- 프로그램 이름·로고에 "OBS" 상표 사용 금지
- libobs 객체는 생성/해제(참조 카운트) 짝을 반드시 맞출 것
- 렌더/오디오 스레드에서 Qt UI를 직접 건드리지 말 것 (Qt 시그널/QueuedConnection으로 UI 스레드에 전달)
- 출력·인코더·재접속·종료 처리는 OBS Studio 프론트엔드 코드를 참고해 같은 방식으로 구현
- 모르는 API는 추측하지 말고 `external/obs-studio` 소스나 공식 문서에서 확인한 뒤 사용
- 스트림 키 등 비밀값은 평문 저장 금지 (Windows 자격 증명 관리자 / macOS 키체인)

## 구조
- `src/core`: libobs 초기화, 입력/오버레이 모델(vMix식 Input 개념), 오디오 버스, 출력 관리
- `src/ui`: Qt 화면 (프리뷰, 프로그램, 전환 패널, 입력 썸네일, 오디오 믹서, 송출 채널, 상태바)
- core와 ui는 분리. ui는 core의 공개 인터페이스만 사용

## 작업 방식
- `docs/ROADMAP.md`의 단계 순서대로 진행
- 각 단계: 구현 → 빌드 → 실행 확인 → git commit → 다음 단계
- 설계 판단은 스스로 결정하고, 결정과 이유를 `docs/DECISIONS.md`에 기록
- 다음 경우에만 멈추고 사용자에게 질문:
  1. 프로그램 설치나 관리자 권한이 필요할 때
  2. 같은 빌드 에러를 3번 고쳐도 해결되지 않을 때
  3. 화면을 사람이 직접 봐야 확인할 수 있을 때
- 주석과 커밋 메시지는 한국어
