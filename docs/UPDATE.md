# 업데이트 만들기·적용하기 (D-046)

앱의 **설정 › 업데이트…** 에서 새 버전을 확인하고 설치한다. 새 버전은 아래 순서로 만든다.

## 1. 새 버전 만들고 올리기 (기능·레이아웃을 바꿨을 때)

저장소: https://github.com/fungamjatv-maker/goyo-live-studio (D-047). 바뀐 코드를 모두 커밋한 뒤:

```bash
scripts/make-release.sh --bump patch --publish --notes "바뀐 내용"
```

버전을 올려 빌드하고, 버전 커밋을 push한 뒤 GitHub 릴리스(태그 v<버전>)에 두 파일을 올린다. `gh` 로그인이 필요하다 (`gh auth status`).
앱은 기본으로 `https://github.com/fungamjatv-maker/goyo-live-studio/releases/latest/download/goyo-update.json` 을 보므로
따로 주소를 정할 필요가 없다. `--publish` 를 빼면 `dist/` 에 파일만 만든다 (다른 곳에 올릴 때).

- `--bump`: `patch`(고침·레이아웃), `minor`(기능 추가), `major`(큰 변화). CMakeLists.txt의 버전을 올리고 빌드한다.
- 결과: `dist/GoyoLiveStudio-<버전>-macos-arm64.zip` 와 `dist/goyo-update.json`.
- 버전을 올리지 않으면 앱이 새 버전으로 알아보지 못한다 (버전 비교로 판단).
- 버전을 올린 CMakeLists.txt는 커밋한다.

## 2. 올리기

`dist/` 의 두 파일을 **같은 곳**에 둔다. 아래 중 하나면 된다.

- 웹 서버 (https 권장): `https://example.com/goyo/goyo-update.json`
- GitHub 릴리스: 두 파일을 같은 릴리스에 올리고 `https://github.com/<계정>/<저장소>/releases/latest/download/goyo-update.json`
- 공유 폴더·이 컴퓨터의 폴더: 업데이트 창의 [폴더…]로 그 폴더를 고른다.

정보 파일 안의 앱 파일 주소는 상대 경로라서, 두 파일이 같은 곳에만 있으면 어디든 된다.

## 3. 앱에서 적용

1. 업데이트 주소는 기본으로 GitHub 릴리스다. 다른 곳을 쓸 때만 설정 › 업데이트… › 업데이트 주소에 `goyo-update.json` 주소(또는 폴더)를 넣는다.
2. [업데이트 확인] → 새 버전·엔진 버전·바뀐 내용 표시 → [내려받아 설치].
3. 앱이 닫히고 바꿔 끼운 뒤 다시 열린다. 열려 있던 프로젝트도 다시 연다.
4. 문제가 있으면 같은 창의 **[이전 버전으로 되돌리기]**. 되돌린 뒤 다시 바꾸는 것도 된다.

자동 확인(하루 한 번, 시작 5초 뒤)을 켜 두면, 새 버전이 있을 때 상단 **설정 ●** 이 초록으로 바뀐다.

### 설치가 막히는 경우
- 방송 송출·녹화 중: 멈춘 뒤 설치한다. 라이브 도중에 앱이 다시 시작되는 일은 없다.
- 저장하지 않은 프로젝트: 먼저 저장할지 묻는다 (취소하면 설치하지 않음).
- 앱 폴더에 쓸 권한이 없을 때 (예: 관리자만 쓸 수 있는 위치): 쓸 수 있는 곳으로 옮겨서 실행한다.
- 파일 크기나 SHA-256이 안 맞을 때, 번들 id·버전이 다를 때, 서명이 깨졌을 때: 설치하지 않는다.

기록: 도움말 › 로그 폴더 열기 › `update.log` (바꿔 끼우기), 그날 로그의 `[update]` 줄.

## 4. 엔진(libobs) 업데이트

OBS가 안정된 새 버전을 내면:

1. `external/obs-studio` 서브모듈을 새 **공식 태그**로 바꾼다 (`git -C external/obs-studio fetch --tags && git -C external/obs-studio checkout <태그>`).
   CLAUDE.md의 고정 태그(33.0.1)도 같이 고친다. libobs·플러그인 코드는 고치지 않는다.
2. `scripts/build-obs-macos.sh` 로 엔진을 다시 빌드하고 앱을 빌드한다. 의존성(.deps) 날짜가 바뀌면 `docs/BUILD.md`를 따른다.
3. 시험: 입력·전환·녹화·송출·오디오 버스 시험 (`docs/BUILD.md`의 시험 옵션들).
4. `scripts/make-release.sh --bump minor --notes "엔진 libobs <새 버전>"` 으로 릴리스.
   정보 파일의 `engine` 값이 바뀌므로 업데이트 창에 **엔진 변경** 경고가 함께 보인다.

## 정보 파일 형식 (`goyo-update.json`)

```json
{
  "app": "GOYO LIVE STUDIO",
  "version": "0.2.0",
  "date": "2026-12-04",
  "engine": "33.0.1",
  "minimum_os": { "macos": "13.0" },
  "notes": "바뀐 내용",
  "assets": {
    "macos-arm64": { "url": "GoyoLiveStudio-0.2.0-macos-arm64.zip", "sha256": "…", "size": 63266927 }
  }
}
```

## 아직 안 된 것
- Windows 설치 (사용자 지시로 Windows 작업은 나중에). Windows에서는 확인까지만 되고 설치는 "아직 지원하지 않음"으로 멈춘다.
- 배포 서명: 지금은 ad-hoc 서명이라 "서명이 깨지지 않았는지"만 본다. Developer ID로 서명하면 서명자(팀 ID)까지 확인하게 바꾼다.
  https 주소와 SHA-256으로 전송 중 손상·바뀜은 막지만, 업데이트를 올리는 곳 자체가 털리면 막지 못한다.
