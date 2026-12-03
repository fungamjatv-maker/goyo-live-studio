# 시작 방법

## 1. 준비
- Claude Code 설치
  - Mac: `curl -fsSL https://claude.ai/install.sh | bash`
  - Windows(PowerShell): `irm https://claude.ai/install.ps1 | iex` (Git for Windows도 설치 권장)
- 개발 도구
  - Windows: Visual Studio 2026 (C++ 데스크톱 개발), CMake, Git
  - Mac: Xcode, CMake, Git
  - Qt6는 1단계에서 Claude Code가 필요한 버전을 알려줌

## 2. 이 폴더에서 Claude Code 실행
압축을 풀고 터미널에서:

```
cd goyo-live-studio
git init
claude
```

## 3. 아래 내용을 그대로 붙여 넣기

```
CLAUDE.md를 읽고 docs/design.png 이미지와 docs/DESIGN_SPEC.md를 확인한 다음,
docs/ROADMAP.md의 1단계부터 순서대로 진행해줘.
```

## 팁
- Shift+Tab으로 권한 모드를 바꾸면 덜 물어봄 (auto 모드 추천, 계정에 따라 없을 수 있음)
- Mac 버전은 Mac에서 빌드해야 함: Windows에서 작업 후 Mac에서 `git pull` → `claude` → "이 Mac에서 빌드하고 에러 고쳐줘"
- 빌드 에러가 나면 로그를 그대로 붙여 넣고 "원인 찾아서 고쳐줘"
- 화면이 디자인과 다르면 실행 화면 스크린샷을 붙여 넣고 "docs/design.png처럼 맞춰줘"
- 디자인 이미지를 바꾸려면 `docs/design.png` 파일만 교체하면 됨
